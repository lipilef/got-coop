#include "psn_bridge.h"
#include "psn_session_store.h"
#include "iat_hook.h"
#include "../common/config.h"
#include "../common/logger.h"

#include <winhttp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace gotcoop {

namespace {

constexpr uintptr_t kFakePsPcModuleTag = 0x00000000C009B5FCULL;
constexpr size_t kMaxPsPcSlots = 256;

PsnBridgeConfig g_cfg{};
PsnSignalSendFn g_signal_sender;
std::recursive_mutex g_psn_mutex;
bool g_installed = false;
PsnSessionStore g_store;
std::unordered_map<std::string, std::string> g_last_signals;
std::unordered_set<std::string> g_logged_http_connects;

// PSPC SDK state machine
std::atomic<int32_t> g_signin_status{0}; // 0=NONE, 1=INITIALIZED, 2=RUNNING, 3=FINISHED
std::atomic<int64_t> g_next_handle{1};
std::atomic<int64_t> g_next_web_req_id{1};

using FnNpStateCallbackA = void(__cdecl*)(int32_t user_id, int32_t state, void* userdata);
std::atomic<uintptr_t> g_state_cb_addr{0};
std::atomic<uintptr_t> g_state_cb_userdata{0};
std::atomic<bool> g_state_cb_fired{false};

// Verified 14-arg x64 ABI for SceNpWebApi2PushEventCallback at GhostOfTsushima.exe+0x545140
// (pDataType is arg 9 -> caller [rsp+0x40] -> callee [rsp+0x70] after push rbx; sub rsp, 0x20).
using FnWebApi2PushEventCb = void(__cdecl*)(
    int32_t user_ctx_id,
    int32_t cb_id,
    const char* np_service_name,
    uint32_t np_service_label,
    const void* to_addr,
    const void* to_online_id,
    const void* from_addr,
    const void* from_online_id,
    const char* data_type,
    const char* data,
    size_t data_len,
    const void* extd_data,
    size_t extd_data_num,
    void* user_arg);

struct PushEventCallbackEntry {
    int32_t user_ctx_id = 0;
    int32_t cb_id = 0;
    uintptr_t cb_addr = 0;
    void* userdata = nullptr;
};

std::vector<PushEventCallbackEntry> g_push_callbacks;
std::vector<std::string> g_pending_push_events;

struct VirtualWebApiRequest {
    std::string api_group;
    std::string path;
    std::string method;
    std::string response_body;
    size_t read_offset = 0;
};

std::unordered_map<int64_t, VirtualWebApiRequest> g_web_reqs;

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

int32_t LocalUserId() {
    std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
    return g_store.LocalUserId();
}

uint64_t LocalAccountId() {
    std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
    return g_store.LocalAccountId();
}

std::string ToLowerA(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool IsReadablePtr(uint64_t addr, size_t min_bytes = 1) {
    if (addr < 0x10000ULL || addr >= 0x00007FFFFFFFFFFFULL) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    size_t avail = static_cast<size_t>(
        (reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) - addr);
    return avail >= min_bytes;
}

bool IsWritablePtr(uint64_t addr, size_t min_bytes = 4) {
    if (addr < 0x10000ULL || addr >= 0x00007FFFFFFFFFFFULL) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    DWORD base_prot = mbi.Protect & 0xFFu;
    bool writable = (base_prot == PAGE_READWRITE ||
                     base_prot == PAGE_WRITECOPY ||
                     base_prot == PAGE_EXECUTE_READWRITE ||
                     base_prot == PAGE_EXECUTE_WRITECOPY);
    if (!writable) return false;
    size_t avail = static_cast<size_t>(
        (reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) - addr);
    return avail >= min_bytes;
}

bool IsExecutablePtr(uint64_t addr) {
    if (addr < 0x10000ULL || addr >= 0x00007FFFFFFFFFFFULL) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD base_prot = mbi.Protect & 0xFFu;
    return (base_prot == PAGE_EXECUTE ||
            base_prot == PAGE_EXECUTE_READ ||
            base_prot == PAGE_EXECUTE_READWRITE ||
            base_prot == PAGE_EXECUTE_WRITECOPY);
}

std::string SafeReadCStr(const char* ptr, size_t max_len = 256) {
    uint64_t addr = reinterpret_cast<uint64_t>(ptr);
    if (!IsReadablePtr(addr, 1)) return "<null>";
    std::string out;
    out.reserve(64);
    for (size_t i = 0; i < max_len; ++i) {
        if (!IsReadablePtr(addr + i, 1)) break;
        char c = ptr[i];
        if (c == '\0') break;
        out.push_back((c >= 32 && c <= 126) ? c : '?');
    }
    return out;
}

std::string SafeReadBytesAsString(const void* ptr, size_t len, size_t max_len = 4096) {
    if (!ptr || len == 0) return {};
    const uint64_t addr = reinterpret_cast<uint64_t>(ptr);
    const size_t limit = len < max_len ? len : max_len;
    std::string out;
    out.reserve(limit);
    const auto* bytes = static_cast<const char*>(ptr);
    for (size_t i = 0; i < limit; ++i) {
        if (!IsReadablePtr(addr + i, 1)) break;
        out.push_back(bytes[i]);
    }
    return out;
}

std::string MakeLogPreview(const std::string& s, size_t max_len = 256) {
    std::string out;
    size_t n = s.size() < max_len ? s.size() : max_len;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        out.push_back((c >= 32 && c <= 126) ? static_cast<char>(c) : '.');
    }
    return out;
}

bool ShouldEmitDiagnosticWebApiSignal(const std::string& method, const std::string& path) {
    if (ToLowerA(method) != "get") return true;
    std::string l = ToLowerA(path);
    return l.find("session") != std::string::npos ||
           l.find("invite") != std::string::npos ||
           l.find("join") != std::string::npos;
}

void DispatchPendingPushEvents() {
    std::vector<std::string> events;
    std::vector<PushEventCallbackEntry> callbacks;
    {
        std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
        if (g_pending_push_events.empty() || g_push_callbacks.empty()) {
            return;
        }
        events.swap(g_pending_push_events);
        callbacks = g_push_callbacks;
    }

    // Invoke game callbacks strictly outside g_psn_mutex to prevent re-entrancy deadlocks.
    alignas(16) uint8_t to_addr[64]{};
    alignas(16) uint8_t to_online_id[32]{};
    alignas(16) uint8_t from_addr[64]{};
    alignas(16) uint8_t from_online_id[32]{};
    const char empty_json[] = "{}";

    for (const std::string& data_type : events) {
        char data_type_buf[64]{};
        size_t dt_len = data_type.size() < (sizeof(data_type_buf) - 1)
                            ? data_type.size()
                            : (sizeof(data_type_buf) - 1);
        std::memcpy(data_type_buf, data_type.data(), dt_len);

        for (const auto& entry : callbacks) {
            if (!IsExecutablePtr(entry.cb_addr)) continue;
            try {
                auto cb = reinterpret_cast<FnWebApi2PushEventCb>(entry.cb_addr);
                GOT_LOG_INFO("psn-push", "Dispatched push event '%s' to cb=0x%p (userCtx=%d, cbId=%d)",
                             data_type_buf,
                             reinterpret_cast<void*>(entry.cb_addr),
                             entry.user_ctx_id,
                             entry.cb_id);
                cb(entry.user_ctx_id,
                   entry.cb_id,
                   "sessionManager",
                   0,
                   to_addr,
                   to_online_id,
                   from_addr,
                   from_online_id,
                   data_type_buf,
                   empty_json,
                   sizeof(empty_json) - 1,
                   nullptr,
                   0,
                   entry.userdata);
            } catch (...) {
                GOT_LOG_ERROR("psn-push", "Exception while dispatching push event '%s' to cb=0x%p",
                              data_type_buf, reinterpret_cast<void*>(entry.cb_addr));
            }
        }
    }
}

// ============================================================================
// Dedicated multi-arg handlers for WebApi2 functions taking > 4 arguments
// ============================================================================

int32_t __cdecl DirectWebApi2PushEventRegisterCallback(
    int32_t user_ctx_id,
    int32_t filter_id,
    void* cb,
    void* userdata) {
    try {
        int32_t cb_id = static_cast<int32_t>(g_next_handle.fetch_add(1));
        {
            std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
            g_push_callbacks.push_back(PushEventCallbackEntry{
                user_ctx_id,
                cb_id,
                reinterpret_cast<uintptr_t>(cb),
                userdata});
        }
        GOT_LOG_INFO("psn-push", "Registered PushEvent callback(userCtx=%d, filter=%d, cb=0x%p, ud=0x%p) -> cbId=%d",
                     user_ctx_id, filter_id, cb, userdata, cb_id);
        return cb_id;
    } catch (...) {
        GOT_LOG_ERROR("psn-push", "Exception caught in DirectWebApi2PushEventRegisterCallback");
        return -1;
    }
}

int32_t __cdecl DirectWebApi2CreateRequest(
    int32_t user_ctx_id,
    const char* api_group,
    const char* path,
    const char* method_ptr,
    const void* /*content_param*/,
    int64_t* out_req_id) {
    try {
        std::string grp = SafeReadCStr(api_group, 128);
        std::string pth = SafeReadCStr(path, 256);
        std::string mth = SafeReadCStr(method_ptr, 16);
        int64_t req_id = g_next_web_req_id.fetch_add(1);
        {
            std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
            g_web_reqs[req_id] = VirtualWebApiRequest{grp, pth, mth, "", 0};
        }
        if (IsWritablePtr(reinterpret_cast<uint64_t>(out_req_id), sizeof(int64_t))) {
            *out_req_id = req_id;
        }
        GOT_LOG_INFO("psn-web", "CreateRequest(userCtx=%d, grp='%s', path='%s', method='%s') -> reqId=%lld",
                     user_ctx_id, grp.c_str(), pth.c_str(), mth.c_str(), static_cast<long long>(req_id));
        return 0;
    } catch (...) {
        GOT_LOG_ERROR("psn-web", "Exception caught in DirectWebApi2CreateRequest");
        return -1;
    }
}

int32_t __cdecl DirectWebApi2SendRequest(
    int64_t req_id,
    const void* data,
    size_t data_size,
    void* resp_info) {
    try {
        std::string grp;
        std::string mth;
        std::string pth;
        std::string req_body = SafeReadBytesAsString(data, data_size, 4096);
        std::string body_resp;
        std::string signal_json;
        PsnSignalSendFn sender_copy;

        {
            std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
            auto it = g_web_reqs.find(req_id);
            if (it != g_web_reqs.end()) {
                grp = it->second.api_group;
                mth = it->second.method;
                pth = it->second.path;
                auto res = g_store.HandleRequest(mth, grp, pth, req_body);
                it->second.response_body = res.response_json;
                it->second.read_offset = 0;
                body_resp = it->second.response_body;
                if (!res.outbound_signal_json.empty()) {
                    signal_json = res.outbound_signal_json;
                } else if (ShouldEmitDiagnosticWebApiSignal(mth, pth)) {
                    signal_json = "{\"type\":\"webapi2\",\"grp\":\"" + PsnSessionStore::JsonEscape(grp) +
                                  "\",\"path\":\"" + PsnSessionStore::JsonEscape(pth) +
                                  "\",\"method\":\"" + PsnSessionStore::JsonEscape(mth) +
                                  "\",\"len\":" + std::to_string(data_size) + "}";
                }
                sender_copy = g_signal_sender;
            }
        }

        const uint64_t resp_addr = reinterpret_cast<uint64_t>(resp_info);
        if (IsWritablePtr(resp_addr, 32)) {
            // Zero first 32 bytes so responseHeaderSize / status strings (+0x18) are safely 0
            std::memset(resp_info, 0, 32);
            *static_cast<int32_t*>(resp_info) = 200;
        } else if (IsWritablePtr(resp_addr, sizeof(int32_t))) {
            *static_cast<int32_t*>(resp_info) = 200;
        }

        std::string req_preview = MakeLogPreview(req_body, 256);
        std::string resp_preview = MakeLogPreview(body_resp, 256);
        GOT_LOG_INFO("psn-web", "SendRequest(reqId=%lld, %s grp='%s' path='%s', req='%s') -> 200 (%zuB) resp='%s'",
                     static_cast<long long>(req_id), mth.c_str(), grp.c_str(), pth.c_str(),
                     req_preview.c_str(), body_resp.size(), resp_preview.c_str());

        if (sender_copy && !signal_json.empty()) {
            sender_copy(signal_json);
        }
        return 0;
    } catch (...) {
        GOT_LOG_ERROR("psn-web", "Exception caught in DirectWebApi2SendRequest");
        return -1;
    }
}

int32_t __cdecl DirectWebApi2ReadData(
    int64_t req_id,
    void* buf,
    size_t size) {
    try {
        std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
        auto it = g_web_reqs.find(req_id);
        if (it == g_web_reqs.end()) {
            return 0;
        }
        size_t avail = (it->second.read_offset < it->second.response_body.size())
                           ? (it->second.response_body.size() - it->second.read_offset)
                           : 0;
        size_t n = avail < size ? avail : size;
        if (n > 0 && IsWritablePtr(reinterpret_cast<uint64_t>(buf), n)) {
            std::memcpy(buf, it->second.response_body.data() + it->second.read_offset, n);
            it->second.read_offset += n;
        }
        return static_cast<int32_t>(n);
    } catch (...) {
        return 0;
    }
}

int32_t __cdecl DirectWebApi2DeleteRequest(int64_t req_id) {
    try {
        std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
        g_web_reqs.erase(req_id);
        return 0;
    } catch (...) {
        return 0;
    }
}

// ============================================================================
// 256-slot per-export thunk tracer + PSPC state machine dispatch
// ============================================================================

enum class HandlerKind : uint8_t {
    SilentZero = 0,
    ReturnOne,
    PsPcInit,
    PsPcInitInternal,
    PsPcTerminate,
    PsPcCollection,
    UserLoadLastSignIn,
    UserLoadDist,
    UserLoadByAccountId,
    NpGetUserIdByAccountId,
    NpRegisterStateCb,
    NpUnregisterStateCb,
    NpCheckCallback,
    NpGetState,
    NpGetAccountIdA,
    NpGetOnlineId,
    NpGetAccountCountryA,
    NpGetAccountAge,
    NpGetAccountLanguage2,
    UdsWriteOutHandle,
    SigninInit,
    SigninOpen,
    SigninStatus,
    SigninGetResult,
    SigninClose,
    SigninTerm,
    AllocPositiveHandle,
    AsyncPollOrWait,
    AuthGetCodeV3,
    PushCreateContext,
    LogOnlyZero,
};

struct ExportSlot {
    std::string name;
    HandlerKind kind = HandlerKind::SilentZero;
    std::atomic<int> call_count{0};
    int log_limit = 3;
};

ExportSlot g_slots[kMaxPsPcSlots];
std::unordered_map<std::string, size_t> g_slot_by_name;
std::atomic<size_t> g_slot_count{0};
std::mutex g_slot_mutex;

HandlerKind ClassifyExport(const char* name, int& out_log_limit) {
    out_log_limit = 3;
    if (std::strcmp(name, "scePsPcIsSupportedPlatform") == 0) return HandlerKind::ReturnOne;
    if (std::strcmp(name, "scePsPcInitialize") == 0) return HandlerKind::PsPcInit;
    if (std::strcmp(name, "scePsPcInitializeInternal") == 0) return HandlerKind::PsPcInitInternal;
    if (std::strcmp(name, "scePsPcTerminate") == 0) return HandlerKind::PsPcTerminate;
    if (std::strcmp(name, "scePsPcSetDeviceDataCollectionSetting") == 0) return HandlerKind::PsPcCollection;

    if (std::strcmp(name, "sceUserServiceLoadLastSignInUser") == 0) return HandlerKind::UserLoadLastSignIn;
    if (std::strcmp(name, "sceUserServiceLoadPsPcDistUser") == 0) return HandlerKind::UserLoadDist;
    if (std::strcmp(name, "sceUserServiceLoadUserByAccountId") == 0) return HandlerKind::UserLoadByAccountId;
    if (std::strcmp(name, "sceNpGetUserIdByAccountId") == 0) return HandlerKind::NpGetUserIdByAccountId;

    if (std::strcmp(name, "sceNpRegisterStateCallbackA") == 0) return HandlerKind::NpRegisterStateCb;
    if (std::strcmp(name, "sceNpUnregisterStateCallbackA") == 0) return HandlerKind::NpUnregisterStateCb;
    if (std::strcmp(name, "sceNpCheckCallback") == 0) { out_log_limit = 1; return HandlerKind::NpCheckCallback; }
    if (std::strcmp(name, "sceNpGetState") == 0) return HandlerKind::NpGetState;
    if (std::strcmp(name, "sceNpGetAccountIdA") == 0) return HandlerKind::NpGetAccountIdA;
    if (std::strcmp(name, "sceNpGetOnlineId") == 0) return HandlerKind::NpGetOnlineId;
    if (std::strcmp(name, "sceNpGetAccountCountryA") == 0) return HandlerKind::NpGetAccountCountryA;
    if (std::strcmp(name, "sceNpGetAccountAge") == 0) return HandlerKind::NpGetAccountAge;
    if (std::strcmp(name, "sceNpGetAccountLanguage2") == 0) return HandlerKind::NpGetAccountLanguage2;
    if (std::strcmp(name, "sceNpUniversalDataSystemCreateContext") == 0 ||
        std::strcmp(name, "sceNpUniversalDataSystemCreateHandle") == 0) {
        return HandlerKind::UdsWriteOutHandle;
    }

    if (std::strcmp(name, "sceSigninDialogInitialize") == 0) return HandlerKind::SigninInit;
    if (std::strcmp(name, "sceSigninDialogOpen") == 0) return HandlerKind::SigninOpen;
    if (std::strcmp(name, "sceSigninDialogUpdateStatus") == 0 ||
        std::strcmp(name, "sceSigninDialogGetStatus") == 0) {
        out_log_limit = 4;
        return HandlerKind::SigninStatus;
    }
    if (std::strcmp(name, "sceSigninDialogGetResult") == 0) return HandlerKind::SigninGetResult;
    if (std::strcmp(name, "sceSigninDialogClose") == 0) return HandlerKind::SigninClose;
    if (std::strcmp(name, "sceSigninDialogTerminate") == 0) return HandlerKind::SigninTerm;

    if (std::strcmp(name, "sceNpAuthCreateRequest") == 0 ||
        std::strcmp(name, "sceNpAuthCreateAsyncRequest") == 0 ||
        std::strcmp(name, "sceNpCreateRequest") == 0 ||
        std::strcmp(name, "sceNpCreateAsyncRequest") == 0 ||
        std::strcmp(name, "sceNpWebApi2Initialize") == 0 ||
        std::strcmp(name, "sceNpWebApi2CreateUserContext") == 0 ||
        std::strcmp(name, "sceNpWebApi2PushEventCreateHandle") == 0 ||
        std::strcmp(name, "sceNpWebApi2PushEventCreateFilter") == 0 ||
        std::strcmp(name, "sceNpWebApi2PushEventRegisterCallback") == 0 ||
        std::strcmp(name, "sceNpWebApi2PushEventRegisterPushContextCallback") == 0 ||
        std::strcmp(name, "sceNpSessionSignalingCrossplayCreateContext") == 0 ||
        std::strcmp(name, "sceRudpCreateContext") == 0 ||
        std::strcmp(name, "sceRudpPollCreate") == 0) {
        out_log_limit = 10;
        return HandlerKind::AllocPositiveHandle;
    }

    if (std::strcmp(name, "sceNpAuthPollAsync") == 0 ||
        std::strcmp(name, "sceNpAuthWaitAsync") == 0 ||
        std::strcmp(name, "sceNpPollAsync") == 0 ||
        std::strcmp(name, "sceNpWaitAsync") == 0) {
        out_log_limit = 6;
        return HandlerKind::AsyncPollOrWait;
    }

    if (std::strcmp(name, "sceNpAuthGetAuthorizationCodeV3") == 0) return HandlerKind::AuthGetCodeV3;
    if (std::strcmp(name, "sceNpWebApi2PushEventCreatePushContext") == 0) return HandlerKind::PushCreateContext;

    if (std::strncmp(name, "sceNpSessionSignaling", 21) == 0 ||
        std::strncmp(name, "sceRudp", 7) == 0) {
        out_log_limit = (std::strcmp(name, "sceRudpProcessEvents") == 0) ? 1 : 12;
        return HandlerKind::LogOnlyZero;
    }

    if (std::strcmp(name, "sceVoiceChatProcessEvent") == 0 ||
        std::strcmp(name, "sceSystemServiceReceiveEvent") == 0 ||
        std::strcmp(name, "sceCommonDialogIsUsed") == 0 ||
        std::strcmp(name, "sceMsgDialogGetStatus") == 0 ||
        std::strcmp(name, "sceNpCommerceDialogGetStatus") == 0) {
        out_log_limit = 1;
        return HandlerKind::SilentZero;
    }

    return HandlerKind::SilentZero;
}

int64_t DispatchPsPcCall(size_t slot_idx, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    try {
    ExportSlot& slot = g_slots[slot_idx];
    const int call_num = slot.call_count.fetch_add(1) + 1;
    int64_t ret = 0;

    switch (slot.kind) {
        case HandlerKind::ReturnOne:
            ret = 1;
            break;
        case HandlerKind::PsPcInit:
        case HandlerKind::PsPcInitInternal:
        case HandlerKind::PsPcTerminate:
        case HandlerKind::PsPcCollection:
        case HandlerKind::SilentZero:
        case HandlerKind::LogOnlyZero:
            ret = 0;
            break;
        case HandlerKind::UserLoadLastSignIn:
        case HandlerKind::UserLoadDist: {
            const int32_t uid = LocalUserId();
            if (IsWritablePtr(a1, sizeof(int32_t))) {
                *reinterpret_cast<int32_t*>(a1) = uid;
            } else if (IsWritablePtr(a2, sizeof(int32_t))) {
                *reinterpret_cast<int32_t*>(a2) = uid;
            }
            ret = 0;
            break;
        }
        case HandlerKind::UserLoadByAccountId:
        case HandlerKind::NpGetUserIdByAccountId: {
            if (IsWritablePtr(a2, sizeof(int32_t))) {
                *reinterpret_cast<int32_t*>(a2) = LocalUserId();
            }
            ret = 0;
            break;
        }
        case HandlerKind::NpRegisterStateCb: {
            g_state_cb_addr.store(a1);
            g_state_cb_userdata.store(a2);
            g_state_cb_fired.store(false);
            ret = 1;
            break;
        }
        case HandlerKind::NpUnregisterStateCb: {
            g_state_cb_addr.store(0);
            g_state_cb_userdata.store(0);
            g_state_cb_fired.store(false);
            ret = 0;
            break;
        }
        case HandlerKind::NpCheckCallback: {
            uintptr_t cb_addr = g_state_cb_addr.load();
            if (cb_addr != 0 && !g_state_cb_fired.exchange(true)) {
                if (IsExecutablePtr(cb_addr)) {
                    auto cb = reinterpret_cast<FnNpStateCallbackA>(cb_addr);
                    void* ud = reinterpret_cast<void*>(g_state_cb_userdata.load());
                    GOT_LOG_INFO("psn-sdk", "Firing SceNpStateCallbackA(userId=0x%X, state=SIGNED_IN(2), ud=0x%p)",
                                 static_cast<unsigned>(LocalUserId()), ud);
                    cb(LocalUserId(), 2 /* SCE_NP_STATE_SIGNED_IN */, ud);
                }
            }
            DispatchPendingPushEvents();
            ret = 0;
            break;
        }
        case HandlerKind::NpGetState: {
            if (IsWritablePtr(a2, sizeof(int32_t))) {
                *reinterpret_cast<int32_t*>(a2) = 2; // SCE_NP_STATE_SIGNED_IN
            }
            ret = 0;
            break;
        }
        case HandlerKind::NpGetAccountIdA: {
            if (IsWritablePtr(a2, sizeof(uint64_t))) {
                *reinterpret_cast<uint64_t*>(a2) = LocalAccountId();
            }
            ret = 0;
            break;
        }
        case HandlerKind::NpGetOnlineId: {
            if (IsWritablePtr(a2, 20)) {
                char* out = reinterpret_cast<char*>(a2);
                std::memset(out, 0, 20);
                std::string name;
                {
                    std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
                    name = g_cfg.local_player_name;
                }
                if (name.empty()) name = g_cfg.is_host ? "HostP1" : "GuestP2";
                size_t n = name.size() < 16 ? name.size() : 16;
                std::memcpy(out, name.data(), n);
            }
            ret = 0;
            break;
        }
        case HandlerKind::NpGetAccountCountryA: {
            if (IsWritablePtr(a2, 3)) {
                char* out = reinterpret_cast<char*>(a2);
                out[0] = 'u';
                out[1] = 's';
                out[2] = '\0';
            }
            ret = 0;
            break;
        }
        case HandlerKind::NpGetAccountAge: {
            if (IsWritablePtr(a2, sizeof(int32_t))) {
                *reinterpret_cast<int32_t*>(a2) = 25;
            }
            ret = 0;
            break;
        }
        case HandlerKind::NpGetAccountLanguage2: {
            if (IsWritablePtr(a3, 6)) {
                std::memcpy(reinterpret_cast<void*>(a3), "en-US", 6);
            }
            ret = 0;
            break;
        }
        case HandlerKind::UdsWriteOutHandle: {
            if (IsWritablePtr(a1, sizeof(int32_t))) {
                *reinterpret_cast<int32_t*>(a1) = static_cast<int32_t>(g_next_handle.fetch_add(1));
            }
            ret = 0;
            break;
        }
        case HandlerKind::SigninInit:
            g_signin_status.store(1); // INITIALIZED
            ret = 0;
            break;
        case HandlerKind::SigninOpen:
            g_signin_status.store(3); // FINISHED (checked at GhostOfTsushima.exe+0x54D090)
            ret = 0;
            break;
        case HandlerKind::SigninStatus:
            ret = g_signin_status.load();
            break;
        case HandlerKind::SigninGetResult:
            if (IsWritablePtr(a1, sizeof(int32_t))) {
                *reinterpret_cast<int32_t*>(a1) = 0; // SCE_COMMON_DIALOG_RESULT_OK
            }
            ret = 0;
            break;
        case HandlerKind::SigninClose:
            g_signin_status.store(1);
            ret = 0;
            break;
        case HandlerKind::SigninTerm:
            g_signin_status.store(0);
            ret = 0;
            break;
        case HandlerKind::AllocPositiveHandle:
            ret = g_next_handle.fetch_add(1);
            break;
        case HandlerKind::AsyncPollOrWait:
            if (IsWritablePtr(a2, sizeof(int32_t))) {
                *reinterpret_cast<int32_t*>(a2) = 0; // SCE_OK
            }
            ret = 0; // FINISHED
            break;
        case HandlerKind::AuthGetCodeV3:
            if (IsWritablePtr(a3, 24)) {
                const char* code = "GOTCOOP_AUTH_CODE_0001";
                std::memcpy(reinterpret_cast<void*>(a3), code, std::strlen(code) + 1);
            }
            if (IsWritablePtr(a4, sizeof(int32_t))) {
                *reinterpret_cast<int32_t*>(a4) = 8;
            }
            ret = 0;
            break;
        case HandlerKind::PushCreateContext:
            if (IsWritablePtr(a2, 37)) {
                const char* uuid = g_cfg.is_host
                                       ? "00000000-0000-4000-8000-000000000001"
                                       : "00000000-0000-4000-8000-000000000002";
                std::memcpy(reinterpret_cast<void*>(a2), uuid, 37);
            }
            ret = 0;
            break;
    }

    if (call_num <= slot.log_limit) {
        GOT_LOG_INFO("psn-call", "%s(0x%llX, 0x%llX, 0x%llX, 0x%llX) -> 0x%llX (#%d)",
                     slot.name.c_str(),
                     static_cast<unsigned long long>(a1),
                     static_cast<unsigned long long>(a2),
                     static_cast<unsigned long long>(a3),
                     static_cast<unsigned long long>(a4),
                     static_cast<unsigned long long>(ret),
                     call_num);
    }
    return ret;
    } catch (...) {
        return 0;
    }
}

using FnThunk = int64_t(__cdecl*)(uint64_t, uint64_t, uint64_t, uint64_t);

template <size_t I>
int64_t __cdecl PsPcThunk(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    return DispatchPsPcCall(I, a1, a2, a3, a4);
}

template <size_t... Is>
constexpr std::array<FnThunk, sizeof...(Is)> MakeThunkTable(std::index_sequence<Is...>) {
    return {&PsPcThunk<Is>...};
}

constexpr auto kThunks = MakeThunkTable(std::make_index_sequence<kMaxPsPcSlots>{});

int32_t __cdecl FallbackOverflowStub() {
    return 0;
}

FARPROC ResolveOrAllocatePsPcThunk(const char* proc_name) {
    // Dedicated exact-signature bindings for >4-arg WebApi2 functions
    if (std::strcmp(proc_name, "sceNpWebApi2CreateRequest") == 0) {
        return reinterpret_cast<FARPROC>(&DirectWebApi2CreateRequest);
    }
    if (std::strcmp(proc_name, "sceNpWebApi2SendRequest") == 0) {
        return reinterpret_cast<FARPROC>(&DirectWebApi2SendRequest);
    }
    if (std::strcmp(proc_name, "sceNpWebApi2ReadData") == 0) {
        return reinterpret_cast<FARPROC>(&DirectWebApi2ReadData);
    }
    if (std::strcmp(proc_name, "sceNpWebApi2DeleteRequest") == 0) {
        return reinterpret_cast<FARPROC>(&DirectWebApi2DeleteRequest);
    }
    if (std::strcmp(proc_name, "sceNpWebApi2PushEventRegisterCallback") == 0 ||
        std::strcmp(proc_name, "sceNpWebApi2PushEventRegisterPushContextCallback") == 0) {
        return reinterpret_cast<FARPROC>(&DirectWebApi2PushEventRegisterCallback);
    }

    std::lock_guard<std::mutex> lock(g_slot_mutex);
    auto it = g_slot_by_name.find(proc_name);
    if (it != g_slot_by_name.end()) {
        return reinterpret_cast<FARPROC>(kThunks[it->second]);
    }
    size_t idx = g_slot_count.load();
    if (idx >= kMaxPsPcSlots) {
        return reinterpret_cast<FARPROC>(&FallbackOverflowStub);
    }
    int limit = 3;
    g_slots[idx].name = proc_name;
    g_slots[idx].kind = ClassifyExport(proc_name, limit);
    g_slots[idx].log_limit = limit;
    g_slots[idx].call_count.store(0);
    g_slot_by_name[proc_name] = idx;
    g_slot_count.store(idx + 1);
    return reinterpret_cast<FARPROC>(kThunks[idx]);
}

// ============================================================================
// LoadLibrary / GetProcAddress / WINHTTP hooks
// ============================================================================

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

bool IsPublicStaticConfigRequest(const std::string& host, const std::string& path) {
    std::string lh = ToLowerA(host);
    std::string lp = ToLowerA(path);
    return lp.find("ghostconfig") != std::string::npos ||
           (lp.find(".data") != std::string::npos && lh.find("ghostoftsushima.com") != std::string::npos) ||
           lh.find("devconfig.ww2.nixxes.com") != std::string::npos;
}

bool IsLocalEmulatedHttp(const std::string& host, const std::string& path) {
    if (IsPublicStaticConfigRequest(host, path)) {
        return false;
    }
    if (IsPsnHost(host) || IsPsnPath(path)) {
        return true;
    }
    std::string lp = ToLowerA(path);
    return lp.find("/v1/authorize") != std::string::npos ||
           lp.find("/v1/session") != std::string::npos ||
           lp.find("/v1/sessions") != std::string::npos ||
           lp.find("/v1/join") != std::string::npos ||
           lp.find("/v1/invites") != std::string::npos ||
           lp.find("/events/invites") != std::string::npos;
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
        return ResolveOrAllocatePsPcThunk(proc_name);
    }
    return g_orig_GetProcAddress(mod, proc_name);
}

HINTERNET WINAPI HookWinHttpConnect(HINTERNET session, LPCWSTR server_name, INTERNET_PORT port, DWORD reserved) {
    HINTERNET h = g_orig_WinHttpConnect(session, server_name, port, reserved);
    if (h && server_name) {
        std::string host = WideToUtf8(server_name);
        bool psn = IsPsnHost(host);
        std::string key = ToLowerA(host) + ":" + std::to_string(port);
        bool should_log = false;
        {
            std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
            g_conns[h] = VirtualConnection{host, port, psn};
            should_log = g_logged_http_connects.insert(key).second;
        }
        if (should_log) {
            GOT_LOG_INFO("winhttp", "Connect: %s:%u (psn=%d)", host.c_str(), static_cast<unsigned>(port), psn ? 1 : 0);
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
        std::string host;
        bool emulated = false;
        {
            std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
            auto it = g_conns.find(connect);
            host = (it != g_conns.end()) ? it->second.host : "";
            emulated = IsLocalEmulatedHttp(host, path);
            g_reqs[h] = VirtualRequest{host, method, path, emulated, false, "", 0};
        }
        GOT_LOG_INFO("winhttp", "OpenRequest: %s https://%s%s (emulated=%d)",
                     method.c_str(), host.c_str(), path.c_str(), emulated ? 1 : 0);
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
    std::string method;
    std::string host;
    std::string path;
    std::string req_body = SafeReadBytesAsString(optional, optional_len, 4096);
    std::string resp_body;
    bool intercepted = false;
    {
        std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
        auto it = g_reqs.find(request);
        if (g_cfg.enabled && g_cfg.block_official_http && it != g_reqs.end() && it->second.is_psn) {
            intercepted = true;
            method = it->second.method;
            host = it->second.host;
            path = it->second.path;
            auto res = g_store.HandleRequest(method, "winhttp", path, req_body);
            it->second.response_body = res.response_json;
            it->second.read_offset = 0;
            it->second.response_ready = true;
            resp_body = it->second.response_body;
            if (!res.outbound_signal_json.empty()) {
                signal_json = res.outbound_signal_json;
            } else if (ShouldEmitDiagnosticWebApiSignal(method, path)) {
                signal_json = "{\"type\":\"psn_http\",\"method\":\"" + PsnSessionStore::JsonEscape(method) +
                              "\",\"path\":\"" + PsnSessionStore::JsonEscape(path) +
                              "\",\"bodyLen\":" + std::to_string(optional_len) + "}";
            }
            sender_copy = g_signal_sender;
        }
    }

    if (intercepted) {
        const bool is_auth = ToLowerA(path).find("/v1/authorize") != std::string::npos;
        const std::string req_log = is_auth
                                        ? ("<redacted auth body, " + std::to_string(req_body.size()) + "B>")
                                        : MakeLogPreview(req_body, 256);
        GOT_LOG_INFO("winhttp", "Emulated %s https://%s%s req='%s' -> 200 (%zuB) resp='%s'",
                     method.c_str(), host.c_str(), path.c_str(),
                     req_log.c_str(),
                     resp_body.size(),
                     MakeLogPreview(resp_body, 256).c_str());
        if (sender_copy && !signal_json.empty()) {
            sender_copy(signal_json);
        }
        return TRUE;
    }
    return g_orig_WinHttpSendRequest(request, headers, headers_len, optional, optional_len, total_len, context);
}

BOOL WINAPI HookWinHttpReceiveResponse(HINTERNET request, LPVOID reserved) {
    {
        std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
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
        std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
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
                std::wstring clen_str = std::to_wstring(clen);
                DWORD bytes = static_cast<DWORD>((clen_str.size() + 1) * sizeof(wchar_t));
                if (buffer && buffer_len && *buffer_len >= bytes) {
                    std::memcpy(buffer, clen_str.c_str(), bytes);
                    *buffer_len = bytes - sizeof(wchar_t);
                    return TRUE;
                }
                if (buffer_len) *buffer_len = bytes;
                SetLastError(ERROR_INSUFFICIENT_BUFFER);
                return FALSE;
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
        std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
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
        std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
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
    {
        std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
        g_store.Configure(cfg.is_host, cfg.local_player_name);
    }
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
    GOT_LOG_INFO("psn", "PSN-less bridge hooks installed (KERNEL32=%d/5, WINHTTP=%d/7, 256-slot tracer active, block_sony_http=%d)",
                 k32_hooks, http_hooks, g_cfg.block_official_http ? 1 : 0);
    return g_installed;
}

void SetPsnSignalSender(PsnSignalSendFn fn) {
    std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
    g_signal_sender = std::move(fn);
}

void SetPsnSessionIdentity(bool is_host, const std::string& local_name, const std::string& peer_name) {
    std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
    g_cfg.is_host = is_host;
    if (!local_name.empty()) g_cfg.local_player_name = local_name;
    g_store.Configure(is_host, local_name, peer_name);
}

std::string BuildLocalPsnIdentitySignal() {
    std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
    return g_store.BuildPeerIdentitySignal();
}

std::string BuildActiveHostInviteSignal() {
    std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
    return g_store.BuildActiveHostInviteSignal();
}

void OnRemotePsnSignalReceived(const std::string& json_signal) {
    size_t queued_count = 0;
    std::string resend_invite;
    PsnSignalSendFn sender_copy;
    {
        std::lock_guard<std::recursive_mutex> lock(g_psn_mutex);
        g_last_signals["last"] = json_signal;
        std::vector<std::string> push_events;
        g_store.ApplyRemoteSignal(json_signal, push_events);
        queued_count = push_events.size();
        for (auto& ev : push_events) {
            g_pending_push_events.push_back(std::move(ev));
        }
        if (g_store.IsHost() &&
            PsnSessionStore::ExtractJsonStringField(json_signal, "type") == "peer_identity") {
            resend_invite = g_store.BuildActiveHostInviteSignal();
            sender_copy = g_signal_sender;
        }
    }
    GOT_LOG_INFO("psn-relay", "Remote PSN signal received (queuedPush=%zu): %s",
                 queued_count, json_signal.c_str());
    if (sender_copy && !resend_invite.empty()) {
        GOT_LOG_INFO("psn-relay", "Re-sending active Host invite to newly connected Guest");
        sender_copy(resend_invite);
    }
}

} // namespace gotcoop
