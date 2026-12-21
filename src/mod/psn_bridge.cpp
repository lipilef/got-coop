#include "psn_bridge.h"
#include "iat_hook.h"
#include "../common/config.h"
#include "../common/logger.h"

#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <unordered_map>

namespace gotcoop {

namespace {

constexpr uintptr_t kFakePsPcModuleTag = 0x00000000C009B5FCULL;

PsnBridgeConfig g_cfg{};
PsnSignalSendFn g_signal_sender;
std::mutex g_psn_mutex;
bool g_installed = false;
std::string g_peer_name;
std::string g_virtual_session_id = "gotcoop-local-session-0001";
std::unordered_map<std::string, std::string> g_last_signals;

struct VirtualConnection {
    std::string host;
    INTERNET_PORT port = 0;
    bool is_psn = false;
};

struct VirtualRequest {
    std::string host;
    std::string method;
    std::string path;
    bool is_psn = false;
    bool response_ready = false;
    std::string response_body;
    size_t read_offset = 0;
};

std::unordered_map<HINTERNET, VirtualConnection> g_conns;
std::unordered_map<HINTERNET, VirtualRequest> g_reqs;

// Original function pointers
using FnLoadLibraryA = HMODULE(WINAPI*)(LPCSTR);
using FnLoadLibraryExA = HMODULE(WINAPI*)(LPCSTR, HANDLE, DWORD);
using FnLoadLibraryW = HMODULE(WINAPI*)(LPCWSTR);
using FnLoadLibraryExW = HMODULE(WINAPI*)(LPCWSTR, HANDLE, DWORD);
using FnGetProcAddress = FARPROC(WINAPI*)(HMODULE, LPCSTR);

using FnWinHttpConnect = HINTERNET(WINAPI*)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
using FnWinHttpOpenRequest = HINTERNET(WINAPI*)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR*, DWORD);
using FnWinHttpSendRequest = BOOL(WINAPI*)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
using FnWinHttpReceiveResponse = BOOL(WINAPI*)(HINTERNET, LPVOID);
using FnWinHttpQueryHeaders = BOOL(WINAPI*)(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
using FnWinHttpReadData = BOOL(WINAPI*)(HINTERNET, LPVOID, DWORD, LPDWORD);
using FnWinHttpCloseHandle = BOOL(WINAPI*)(HINTERNET);

FnLoadLibraryA g_orig_LoadLibraryA = nullptr;
FnLoadLibraryExA g_orig_LoadLibraryExA = nullptr;
FnLoadLibraryW g_orig_LoadLibraryW = nullptr;
FnLoadLibraryExW g_orig_LoadLibraryExW = nullptr;
FnGetProcAddress g_orig_GetProcAddress = nullptr;

FnWinHttpConnect g_orig_WinHttpConnect = nullptr;
FnWinHttpOpenRequest g_orig_WinHttpOpenRequest = nullptr;
FnWinHttpSendRequest g_orig_WinHttpSendRequest = nullptr;
FnWinHttpReceiveResponse g_orig_WinHttpReceiveResponse = nullptr;
FnWinHttpQueryHeaders g_orig_WinHttpQueryHeaders = nullptr;
FnWinHttpReadData g_orig_WinHttpReadData = nullptr;
FnWinHttpCloseHandle g_orig_WinHttpCloseHandle = nullptr;

std::atomic<int> g_mapped_exports{0};
std::atomic<int> g_unmapped_exports{0};
std::unordered_map<std::string, int> g_telemetry_counts;

// Silent default return (0 / SCE_OK) for unmapped & per-frame polling PsPcSdk exports.
int32_t __cdecl StubPsPcSilentOk() {
    return 0;
}

void LogTelemetryCall(const char* name) {
    int count = 0;
    {
        std::lock_guard<std::mutex> lock(g_psn_mutex);
        count = ++g_telemetry_counts[name];
    }
    if (count <= 15) {
        GOT_LOG_INFO("psn-sdk", "%s() [call #%d] -> 0", name, count);
    }
}

// Identity stubs (distinct account IDs for Host vs Guest on same PC!)
int32_t __cdecl StubNpGetState(int32_t /*user_id*/, int32_t* out_state) {
    if (out_state) *out_state = 2; // SignedIn
    return 0;
}

int32_t __cdecl StubNpGetAccountIdA(int32_t /*user_id*/, uint64_t* out_id) {
    if (out_id) {
        *out_id = g_cfg.is_host ? 0x1000000000000001ULL : 0x1000000000000002ULL;
    }
    return 0;
}

int32_t __cdecl StubNpGetOnlineId(int32_t /*user_id*/, char* out_buf) {
    if (out_buf) {
        std::memset(out_buf, 0, 20);
        std::string name;
        {
            std::lock_guard<std::mutex> lock(g_psn_mutex);
            name = g_cfg.local_player_name;
        }
        if (name.empty()) name = g_cfg.is_host ? "HostP1" : "GuestP2";
        size_t n = name.size() < 16 ? name.size() : 16;
        std::memcpy(out_buf, name.data(), n);
    }
    return 0;
}

int32_t __cdecl StubNpGetAccountCountryA(int32_t /*user_id*/, char* out_country) {
    if (out_country) {
        out_country[0] = 'u';
        out_country[1] = 's';
        out_country[2] = '\0';
    }
    return 0;
}

// Rate-limited Milestone 2 telemetry stubs for Legends WebAPI / Signaling / RUDP
int32_t __cdecl StubWebApi2CreateRequest() { LogTelemetryCall("sceNpWebApi2CreateRequest"); return 0; }
int32_t __cdecl StubWebApi2SendRequest() { LogTelemetryCall("sceNpWebApi2SendRequest"); return 0; }
int32_t __cdecl StubSigInit() { LogTelemetryCall("sceNpSessionSignalingCrossplayInitialize"); return 0; }
int32_t __cdecl StubSigActivateSession() { LogTelemetryCall("sceNpSessionSignalingCrossplayActivateSession"); return 0; }
int32_t __cdecl StubSigEstablishConn() { LogTelemetryCall("sceNpSessionSignalingCrossplayEstablishConnection"); return 0; }
int32_t __cdecl StubRudpInit() { LogTelemetryCall("sceRudpInit"); return 0; }
int32_t __cdecl StubRudpCreateContext() { LogTelemetryCall("sceRudpCreateContext"); return 0; }
int32_t __cdecl StubRudpBind() { LogTelemetryCall("sceRudpBind"); return 0; }
int32_t __cdecl StubRudpInitiate() { LogTelemetryCall("sceRudpInitiate"); return 0; }

// Local stubs for PsPcSdk.dll exports
int32_t __cdecl StubPsPcIsSupportedPlatform() {
    GOT_LOG_INFO("psn", "[stub] scePsPcIsSupportedPlatform() -> 1 (supported)");
    return 1;
}

int32_t __cdecl StubPsPcInitialize(void* /*params*/) {
    GOT_LOG_INFO("psn", "[stub] scePsPcInitialize() -> 0 (SCE_OK, PSN-less local mode)");
    return 0;
}

int32_t __cdecl StubPsPcInitializeInternal(void* /*a*/, void* /*b*/) {
    GOT_LOG_INFO("psn", "[stub] scePsPcInitializeInternal() -> 0 (SCE_OK)");
    return 0;
}

int32_t __cdecl StubPsPcTerminate() {
    GOT_LOG_INFO("psn", "[stub] scePsPcTerminate() -> 0");
    return 0;
}

int32_t __cdecl StubPsPcSetDeviceDataCollectionSetting(int32_t setting) {
    GOT_LOG_INFO("psn", "[stub] scePsPcSetDeviceDataCollectionSetting(%d) -> 0", setting);
    return 0;
}

int32_t __cdecl StubPsPcHookApiCall(void* /*a*/, void* /*b*/, void* /*c*/) {
    GOT_LOG_DEBUG("psn", "[stub] scePsPcHookApiCall() -> 0");
    return 0;
}

std::string ToLowerA(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool IsPsnHost(const std::string& host) {
    std::string l = ToLowerA(host);
    return l.find("playstation.net") != std::string::npos ||
           l.find("playstation.com") != std::string::npos ||
           l.find("sonyentertainmentnetwork.com") != std::string::npos ||
           l.find("np.community") != std::string::npos ||
           l.find("np.ac.playstation") != std::string::npos;
}

bool IsPsnPath(const std::string& path) {
    std::string l = ToLowerA(path);
    return l.find("sessionmanager") != std::string::npos ||
           l.find("playersession") != std::string::npos ||
           l.find("matchmaking") != std::string::npos ||
           l.find("userprofile") != std::string::npos ||
           l.find("entitlement") != std::string::npos ||
           l.find("np:") != std::string::npos;
}

bool IsPsPcSdkPathA(LPCSTR path) {
    if (!path) return false;
    return ToLowerA(path).find("pspcsdk.dll") != std::string::npos;
}

bool IsPsPcSdkPath(LPCWSTR path) {
    if (!path) return false;
    std::wstring w(path);
    std::transform(w.begin(), w.end(), w.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return w.find(L"pspcsdk.dll") != std::wstring::npos;
}

std::string BuildSyntheticPsnJson(const VirtualRequest& req) {
    std::string l = ToLowerA(req.path);
    if (l.find("playersessions") != std::string::npos || l.find("sessionmanager") != std::string::npos) {
        std::string members = std::string("[{\"onlineId\":\"") + g_cfg.local_player_name +
                              "\",\"accountId\":\"1000000000000001\",\"platform\":\"PC\"}";
        if (!g_peer_name.empty()) {
            members += ",{\"onlineId\":\"" + g_peer_name +
                       "\",\"accountId\":\"1000000000000002\",\"platform\":\"PC\"}";
        }
        members += "]";
        return "{\"sessionId\":\"" + g_virtual_session_id +
               "\",\"nonPsnLeader\":{\"onlineId\":\"" + g_cfg.local_player_name +
               "\"},\"players\":" + members + ",\"maxPlayers\":2,\"gotCoopEmulated\":true}";
    }
    if (l.find("entitlement") != std::string::npos) {
        return "{\"entitlements\":[],\"gotCoopEmulated\":true}";
    }
    if (l.find("userprofile") != std::string::npos) {
        return "{\"onlineId\":\"" + g_cfg.local_player_name +
               "\",\"accountId\":\"1000000000000001\",\"gotCoopEmulated\":true}";
    }
    return "{\"status\":\"ok\",\"gotCoopEmulated\":true}";
}

HMODULE WINAPI HookLoadLibraryA(LPCSTR name) {
    if (g_cfg.enabled && IsPsPcSdkPathA(name)) {
        GOT_LOG_INFO("psn", "Intercepted LoadLibraryA('%s') -> returning local PsPcSdk stub handle", name);
        return reinterpret_cast<HMODULE>(kFakePsPcModuleTag);
    }
    return g_orig_LoadLibraryA(name);
}

HMODULE WINAPI HookLoadLibraryExA(LPCSTR name, HANDLE file, DWORD flags) {
    if (g_cfg.enabled && IsPsPcSdkPathA(name)) {
        GOT_LOG_INFO("psn", "Intercepted LoadLibraryExA('%s') -> returning local PsPcSdk stub handle", name);
        return reinterpret_cast<HMODULE>(kFakePsPcModuleTag);
    }
    return g_orig_LoadLibraryExA(name, file, flags);
}

HMODULE WINAPI HookLoadLibraryW(LPCWSTR name) {
    if (g_cfg.enabled && IsPsPcSdkPath(name)) {
        GOT_LOG_INFO("psn", "Intercepted LoadLibraryW('%s') -> returning local PsPcSdk stub handle",
                     WideToUtf8(name).c_str());
        return reinterpret_cast<HMODULE>(kFakePsPcModuleTag);
    }
    return g_orig_LoadLibraryW(name);
}

HMODULE WINAPI HookLoadLibraryExW(LPCWSTR name, HANDLE file, DWORD flags) {
    if (g_cfg.enabled && IsPsPcSdkPath(name)) {
        GOT_LOG_INFO("psn", "Intercepted LoadLibraryExW('%s') -> returning local PsPcSdk stub handle",
                     WideToUtf8(name).c_str());
        return reinterpret_cast<HMODULE>(kFakePsPcModuleTag);
    }
    return g_orig_LoadLibraryExW(name, file, flags);
}

FARPROC WINAPI HookGetProcAddress(HMODULE mod, LPCSTR proc_name) {
    const uintptr_t tag = reinterpret_cast<uintptr_t>(mod);
    if (g_cfg.enabled && tag == kFakePsPcModuleTag && proc_name && !IS_INTRESOURCE(proc_name)) {
        FARPROC mapped = nullptr;
        // Core PsPcSdk lifecycle
        if (std::strcmp(proc_name, "scePsPcIsSupportedPlatform") == 0) mapped = reinterpret_cast<FARPROC>(&StubPsPcIsSupportedPlatform);
        else if (std::strcmp(proc_name, "scePsPcInitialize") == 0) mapped = reinterpret_cast<FARPROC>(&StubPsPcInitialize);
        else if (std::strcmp(proc_name, "scePsPcInitializeInternal") == 0) mapped = reinterpret_cast<FARPROC>(&StubPsPcInitializeInternal);
        else if (std::strcmp(proc_name, "scePsPcTerminate") == 0) mapped = reinterpret_cast<FARPROC>(&StubPsPcTerminate);
        else if (std::strcmp(proc_name, "scePsPcSetDeviceDataCollectionSetting") == 0) mapped = reinterpret_cast<FARPROC>(&StubPsPcSetDeviceDataCollectionSetting);
        else if (std::strcmp(proc_name, "scePsPcHookApiCall") == 0) mapped = reinterpret_cast<FARPROC>(&StubPsPcHookApiCall);
        // Identity stubs
        else if (std::strcmp(proc_name, "sceNpGetState") == 0) mapped = reinterpret_cast<FARPROC>(&StubNpGetState);
        else if (std::strcmp(proc_name, "sceNpGetAccountIdA") == 0) mapped = reinterpret_cast<FARPROC>(&StubNpGetAccountIdA);
        else if (std::strcmp(proc_name, "sceNpGetOnlineId") == 0) mapped = reinterpret_cast<FARPROC>(&StubNpGetOnlineId);
        else if (std::strcmp(proc_name, "sceNpGetAccountCountryA") == 0) mapped = reinterpret_cast<FARPROC>(&StubNpGetAccountCountryA);
        // Silent per-frame pollers / dialog status checks
        else if (std::strcmp(proc_name, "sceCommonDialogIsUsed") == 0 ||
                 std::strcmp(proc_name, "sceMsgDialogGetStatus") == 0 ||
                 std::strcmp(proc_name, "sceSigninDialogGetStatus") == 0 ||
                 std::strcmp(proc_name, "sceNpCommerceDialogGetStatus") == 0 ||
                 std::strcmp(proc_name, "sceNpCheckCallback") == 0 ||
                 std::strcmp(proc_name, "sceVoiceChatProcessEvent") == 0 ||
                 std::strcmp(proc_name, "sceRudpProcessEvents") == 0 ||
                 std::strcmp(proc_name, "sceSystemServiceReceiveEvent") == 0) {
            mapped = reinterpret_cast<FARPROC>(&StubPsPcSilentOk);
        }
        // Rate-limited Milestone 2 Legends telemetry
        else if (std::strcmp(proc_name, "sceNpWebApi2CreateRequest") == 0) mapped = reinterpret_cast<FARPROC>(&StubWebApi2CreateRequest);
        else if (std::strcmp(proc_name, "sceNpWebApi2SendRequest") == 0) mapped = reinterpret_cast<FARPROC>(&StubWebApi2SendRequest);
        else if (std::strcmp(proc_name, "sceNpSessionSignalingCrossplayInitialize") == 0) mapped = reinterpret_cast<FARPROC>(&StubSigInit);
        else if (std::strcmp(proc_name, "sceNpSessionSignalingCrossplayActivateSession") == 0) mapped = reinterpret_cast<FARPROC>(&StubSigActivateSession);
        else if (std::strcmp(proc_name, "sceNpSessionSignalingCrossplayEstablishConnection") == 0) mapped = reinterpret_cast<FARPROC>(&StubSigEstablishConn);
        else if (std::strcmp(proc_name, "sceRudpInit") == 0) mapped = reinterpret_cast<FARPROC>(&StubRudpInit);
        else if (std::strcmp(proc_name, "sceRudpCreateContext") == 0) mapped = reinterpret_cast<FARPROC>(&StubRudpCreateContext);
        else if (std::strcmp(proc_name, "sceRudpBind") == 0) mapped = reinterpret_cast<FARPROC>(&StubRudpBind);
        else if (std::strcmp(proc_name, "sceRudpInitiate") == 0) mapped = reinterpret_cast<FARPROC>(&StubRudpInitiate);

        if (mapped) {
            g_mapped_exports.fetch_add(1);
            return mapped;
        }
        int u = g_unmapped_exports.fetch_add(1) + 1;
        GOT_LOG_DEBUG("psn", "Unmapped PsPcSdk export: %s -> silent stub(0)", proc_name);
        if (u == 1 || u == 50 || u == 150 || u == 210) {
            GOT_LOG_INFO("psn", "PsPcSdk export resolution progress: mapped=%d unmapped_silent=%d",
                         g_mapped_exports.load(), u);
        }
        return reinterpret_cast<FARPROC>(&StubPsPcSilentOk);
    }
    return g_orig_GetProcAddress(mod, proc_name);
}

HINTERNET WINAPI HookWinHttpConnect(HINTERNET session, LPCWSTR server_name, INTERNET_PORT port, DWORD reserved) {
    HINTERNET h = g_orig_WinHttpConnect(session, server_name, port, reserved);
    if (h && server_name) {
        std::string host = WideToUtf8(server_name);
        bool psn = IsPsnHost(host);
        {
            std::lock_guard<std::mutex> lock(g_psn_mutex);
            g_conns[h] = VirtualConnection{host, port, psn};
        }
        if (psn) {
            GOT_LOG_INFO("psn-http", "Tracked PSN host connect: %s:%u", host.c_str(), static_cast<unsigned>(port));
        }
    }
    return h;
}

HINTERNET WINAPI HookWinHttpOpenRequest(
    HINTERNET connect,
    LPCWSTR verb,
    LPCWSTR object_name,
    LPCWSTR version,
    LPCWSTR referrer,
    LPCWSTR* accept_types,
    DWORD flags) {
    HINTERNET h = g_orig_WinHttpOpenRequest(connect, verb, object_name, version, referrer, accept_types, flags);
    if (h) {
        std::string method = verb ? WideToUtf8(verb) : "GET";
        std::string path = object_name ? WideToUtf8(object_name) : "/";
        std::lock_guard<std::mutex> lock(g_psn_mutex);
        auto it = g_conns.find(connect);
        std::string host = (it != g_conns.end()) ? it->second.host : "";
        bool psn = (it != g_conns.end() && it->second.is_psn) || IsPsnPath(path);
        g_reqs[h] = VirtualRequest{host, method, path, psn, false, "", 0};
        if (psn) {
            GOT_LOG_INFO("psn-http", "Intercepted PSN request: %s https://%s%s",
                         method.c_str(), host.c_str(), path.c_str());
        }
    }
    return h;
}

BOOL WINAPI HookWinHttpSendRequest(
    HINTERNET request,
    LPCWSTR headers,
    DWORD headers_len,
    LPVOID optional,
    DWORD optional_len,
    DWORD total_len,
    DWORD_PTR context) {
    PsnSignalSendFn sender_copy;
    std::string signal_json;
    bool intercepted = false;
    {
        std::lock_guard<std::mutex> lock(g_psn_mutex);
        auto it = g_reqs.find(request);
        if (g_cfg.enabled && g_cfg.block_official_http && it != g_reqs.end() && it->second.is_psn) {
            intercepted = true;
            it->second.response_body = BuildSyntheticPsnJson(it->second);
            it->second.read_offset = 0;
            it->second.response_ready = true;

            std::string body_preview;
            if (optional && optional_len > 0) {
                size_t copy_len = optional_len < 1024 ? optional_len : 1024;
                body_preview.assign(static_cast<const char*>(optional), copy_len);
            }
            signal_json = "{\"type\":\"psn_http\",\"method\":\"" + it->second.method +
                          "\",\"path\":\"" + it->second.path + "\",\"bodyLen\":" +
                          std::to_string(optional_len) + "}";
            sender_copy = g_signal_sender;
            GOT_LOG_INFO("psn-http", "Blocked outbound Sony call -> synthesized local JSON (%zu bytes) for %s",
                         it->second.response_body.size(), it->second.path.c_str());
        }
    }

    if (intercepted) {
        if (sender_copy) {
            sender_copy(signal_json);
        }
        return TRUE;
    }
    return g_orig_WinHttpSendRequest(request, headers, headers_len, optional, optional_len, total_len, context);
}

BOOL WINAPI HookWinHttpReceiveResponse(HINTERNET request, LPVOID reserved) {
    {
        std::lock_guard<std::mutex> lock(g_psn_mutex);
        auto it = g_reqs.find(request);
        if (it != g_reqs.end() && it->second.response_ready) {
            return TRUE;
        }
    }
    return g_orig_WinHttpReceiveResponse(request, reserved);
}

BOOL WINAPI HookWinHttpQueryHeaders(
    HINTERNET request,
    DWORD info_level,
    LPCWSTR name,
    LPVOID buffer,
    LPDWORD buffer_len,
    LPDWORD index) {
    {
        std::lock_guard<std::mutex> lock(g_psn_mutex);
        auto it = g_reqs.find(request);
        if (it != g_reqs.end() && it->second.response_ready) {
            DWORD base_info = info_level & 0xFFFFu;
            if (base_info == WINHTTP_QUERY_STATUS_CODE) {
                if (info_level & WINHTTP_QUERY_FLAG_NUMBER) {
                    if (buffer && buffer_len && *buffer_len >= sizeof(DWORD)) {
                        *static_cast<DWORD*>(buffer) = 200;
                        *buffer_len = sizeof(DWORD);
                        return TRUE;
                    }
                    if (buffer_len) *buffer_len = sizeof(DWORD);
                    SetLastError(ERROR_INSUFFICIENT_BUFFER);
                    return FALSE;
                }
                const wchar_t* ok_str = L"200";
                DWORD bytes = static_cast<DWORD>((std::wcslen(ok_str) + 1) * sizeof(wchar_t));
                if (buffer && buffer_len && *buffer_len >= bytes) {
                    std::memcpy(buffer, ok_str, bytes);
                    *buffer_len = bytes - sizeof(wchar_t);
                    return TRUE;
                }
                if (buffer_len) *buffer_len = bytes;
                SetLastError(ERROR_INSUFFICIENT_BUFFER);
                return FALSE;
            }
            if (base_info == WINHTTP_QUERY_CONTENT_LENGTH) {
                DWORD clen = static_cast<DWORD>(it->second.response_body.size());
                if (info_level & WINHTTP_QUERY_FLAG_NUMBER) {
                    if (buffer && buffer_len && *buffer_len >= sizeof(DWORD)) {
                        *static_cast<DWORD*>(buffer) = clen;
                        *buffer_len = sizeof(DWORD);
                        return TRUE;
                    }
                    if (buffer_len) *buffer_len = sizeof(DWORD);
                    SetLastError(ERROR_INSUFFICIENT_BUFFER);
                    return FALSE;
                }
            }
            SetLastError(ERROR_WINHTTP_HEADER_NOT_FOUND);
            return FALSE;
        }
    }
    return g_orig_WinHttpQueryHeaders(request, info_level, name, buffer, buffer_len, index);
}

BOOL WINAPI HookWinHttpReadData(
    HINTERNET request,
    LPVOID buffer,
    DWORD bytes_to_read,
    LPDWORD bytes_read) {
    {
        std::lock_guard<std::mutex> lock(g_psn_mutex);
        auto it = g_reqs.find(request);
        if (it != g_reqs.end() && it->second.response_ready) {
            size_t avail = (it->second.read_offset < it->second.response_body.size())
                               ? (it->second.response_body.size() - it->second.read_offset)
                               : 0;
            DWORD n = static_cast<DWORD>(avail < bytes_to_read ? avail : bytes_to_read);
            if (n > 0 && buffer) {
                std::memcpy(buffer, it->second.response_body.data() + it->second.read_offset, n);
                it->second.read_offset += n;
            }
            if (bytes_read) *bytes_read = n;
            return TRUE;
        }
    }
    return g_orig_WinHttpReadData(request, buffer, bytes_to_read, bytes_read);
}

BOOL WINAPI HookWinHttpCloseHandle(HINTERNET handle) {
    {
        std::lock_guard<std::mutex> lock(g_psn_mutex);
        g_reqs.erase(handle);
        g_conns.erase(handle);
    }
    return g_orig_WinHttpCloseHandle(handle);
}

} // namespace

bool InstallPsnBridgeHooks(HMODULE target_module, const PsnBridgeConfig& cfg) {
    if (g_installed) return true;
    if (!target_module) return false;
    g_cfg = cfg;
    if (!g_cfg.enabled) {
        GOT_LOG_INFO("psn", "PSN local bridge disabled in config");
        return false;
    }

    int k32_hooks = 0;
    k32_hooks += HookModuleImport(target_module, "KERNEL32.dll", "LoadLibraryA", &HookLoadLibraryA, reinterpret_cast<void**>(&g_orig_LoadLibraryA)) ? 1 : 0;
    k32_hooks += HookModuleImport(target_module, "KERNEL32.dll", "LoadLibraryExA", &HookLoadLibraryExA, reinterpret_cast<void**>(&g_orig_LoadLibraryExA)) ? 1 : 0;
    k32_hooks += HookModuleImport(target_module, "KERNEL32.dll", "LoadLibraryW", &HookLoadLibraryW, reinterpret_cast<void**>(&g_orig_LoadLibraryW)) ? 1 : 0;
    k32_hooks += HookModuleImport(target_module, "KERNEL32.dll", "LoadLibraryExW", &HookLoadLibraryExW, reinterpret_cast<void**>(&g_orig_LoadLibraryExW)) ? 1 : 0;
    k32_hooks += HookModuleImport(target_module, "KERNEL32.dll", "GetProcAddress", &HookGetProcAddress, reinterpret_cast<void**>(&g_orig_GetProcAddress)) ? 1 : 0;

    int http_hooks = 0;
    http_hooks += HookModuleImport(target_module, "WINHTTP.dll", "WinHttpConnect", &HookWinHttpConnect, reinterpret_cast<void**>(&g_orig_WinHttpConnect)) ? 1 : 0;
    http_hooks += HookModuleImport(target_module, "WINHTTP.dll", "WinHttpOpenRequest", &HookWinHttpOpenRequest, reinterpret_cast<void**>(&g_orig_WinHttpOpenRequest)) ? 1 : 0;
    http_hooks += HookModuleImport(target_module, "WINHTTP.dll", "WinHttpSendRequest", &HookWinHttpSendRequest, reinterpret_cast<void**>(&g_orig_WinHttpSendRequest)) ? 1 : 0;
    http_hooks += HookModuleImport(target_module, "WINHTTP.dll", "WinHttpReceiveResponse", &HookWinHttpReceiveResponse, reinterpret_cast<void**>(&g_orig_WinHttpReceiveResponse)) ? 1 : 0;
    http_hooks += HookModuleImport(target_module, "WINHTTP.dll", "WinHttpQueryHeaders", &HookWinHttpQueryHeaders, reinterpret_cast<void**>(&g_orig_WinHttpQueryHeaders)) ? 1 : 0;
    http_hooks += HookModuleImport(target_module, "WINHTTP.dll", "WinHttpReadData", &HookWinHttpReadData, reinterpret_cast<void**>(&g_orig_WinHttpReadData)) ? 1 : 0;
    http_hooks += HookModuleImport(target_module, "WINHTTP.dll", "WinHttpCloseHandle", &HookWinHttpCloseHandle, reinterpret_cast<void**>(&g_orig_WinHttpCloseHandle)) ? 1 : 0;

    g_installed = (k32_hooks > 0 || http_hooks > 0);
    GOT_LOG_INFO("psn", "PSN-less bridge hooks installed (KERNEL32=%d/5, WINHTTP=%d/7, block_sony_http=%d)",
                 k32_hooks, http_hooks, g_cfg.block_official_http ? 1 : 0);
    return g_installed;
}

void SetPsnSignalSender(PsnSignalSendFn fn) {
    std::lock_guard<std::mutex> lock(g_psn_mutex);
    g_signal_sender = std::move(fn);
}

void SetPsnSessionIdentity(bool is_host, const std::string& local_name, const std::string& peer_name) {
    std::lock_guard<std::mutex> lock(g_psn_mutex);
    g_cfg.is_host = is_host;
    if (!local_name.empty()) g_cfg.local_player_name = local_name;
    g_peer_name = peer_name;
}

void OnRemotePsnSignalReceived(const std::string& json_signal) {
    {
        std::lock_guard<std::mutex> lock(g_psn_mutex);
        g_last_signals["last"] = json_signal;
    }
    GOT_LOG_INFO("psn-relay", "Remote PSN session signal received: %s", json_signal.c_str());
}

} // namespace gotcoop
