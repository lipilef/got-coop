#include "injector.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <cstdio>
#include <string>
#include <vector>

namespace gotcoop {

namespace {

std::wstring GetDirectoryOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? path.substr(0, slash) : L".";
}

std::wstring GetFileNameOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? path.substr(slash + 1) : path;
}

std::string FormatWin32Error(const char* stage, DWORD err) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s failed (Win32 error %lu)", stage, err);
    return buf;
}

struct ScopedEnvVar {
    std::wstring name;
    std::wstring previous;
    bool had_previous = false;

    ScopedEnvVar(const wchar_t* n, const std::wstring& value) : name(n) {
        DWORD needed = GetEnvironmentVariableW(n, nullptr, 0);
        if (needed > 0) {
            previous.resize(needed);
            DWORD got = GetEnvironmentVariableW(n, previous.data(), needed);
            if (got > 0) {
                previous.resize(got);
                had_previous = true;
            }
        }
        if (value.empty()) {
            SetEnvironmentVariableW(n, nullptr);
        } else {
            SetEnvironmentVariableW(n, value.c_str());
        }
    }

    ~ScopedEnvVar() {
        if (had_previous) {
            SetEnvironmentVariableW(name.c_str(), previous.c_str());
        } else {
            SetEnvironmentVariableW(name.c_str(), nullptr);
        }
    }
};

bool IsModuleLoadedInProcess(DWORD pid, const std::wstring& module_name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) {
        return false;
    }
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    bool found = false;
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, module_name.c_str()) == 0) {
                found = true;
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

} // namespace

LaunchResult LaunchAndInject(const LaunchOptions& opts) {
    LaunchResult result{};

    if (GetFileAttributesW(opts.exe_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        result.error = "GhostOfTsushima.exe not found at configured path.";
        return result;
    }
    if (GetFileAttributesW(opts.dll_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        result.error = "got_coop.dll not found at configured path.";
        return result;
    }

    std::wstring app_id_str = opts.steam_app_id != 0 ? std::to_wstring(opts.steam_app_id) : L"";

    std::wstring work_dir = GetDirectoryOf(opts.exe_path);
    std::wstring cmd_line = L"\"" + opts.exe_path + L"\"";
    if (!opts.extra_args.empty()) {
        cmd_line += L" " + opts.extra_args;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    BOOL created = FALSE;
    DWORD create_err = 0;

    {
        // Scope env vars strictly around CreateProcessW so multiple launches do not bleed into each other
        ScopedEnvVar env_app_id(L"SteamAppId", app_id_str);
        ScopedEnvVar env_game_id(L"SteamGameId", app_id_str);
        ScopedEnvVar env_ini(L"GOT_COOP_INI", opts.ini_path);
        ScopedEnvVar env_log(L"GOT_COOP_LOG", opts.log_path);
        ScopedEnvVar env_pipe(L"GOT_COOP_IPC_PIPE", opts.ipc_pipe_name);

        created = CreateProcessW(
            opts.exe_path.c_str(),
            cmd_line.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_SUSPENDED,
            nullptr,
            work_dir.c_str(),
            &si,
            &pi);
        if (!created) {
            create_err = GetLastError();
        }
    }

    if (!created) {
        result.error = FormatWin32Error("CreateProcessW(CREATE_SUSPENDED)", create_err);
        return result;
    }

    const size_t byte_len = (opts.dll_path.size() + 1) * sizeof(wchar_t);
    LPVOID remote_buf = VirtualAllocEx(
        pi.hProcess, nullptr, byte_len, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote_buf) {
        result.error = FormatWin32Error("VirtualAllocEx", GetLastError());
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return result;
    }

    SIZE_T written = 0;
    if (!WriteProcessMemory(pi.hProcess, remote_buf, opts.dll_path.c_str(), byte_len, &written) ||
        written != byte_len) {
        result.error = FormatWin32Error("WriteProcessMemory", GetLastError());
        VirtualFreeEx(pi.hProcess, remote_buf, 0, MEM_RELEASE);
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return result;
    }

    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    auto load_lib = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(k32, "LoadLibraryW"));
    if (!load_lib) {
        result.error = "Failed to locate kernel32!LoadLibraryW";
        VirtualFreeEx(pi.hProcess, remote_buf, 0, MEM_RELEASE);
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return result;
    }

    HANDLE remote_thread = CreateRemoteThread(pi.hProcess, nullptr, 0, load_lib, remote_buf, 0, nullptr);
    if (!remote_thread) {
        result.error = FormatWin32Error("CreateRemoteThread(LoadLibraryW)", GetLastError());
        VirtualFreeEx(pi.hProcess, remote_buf, 0, MEM_RELEASE);
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return result;
    }

    DWORD wait_res = WaitForSingleObject(remote_thread, 15000);
    DWORD exit_code = 0;
    GetExitCodeThread(remote_thread, &exit_code);
    CloseHandle(remote_thread);
    VirtualFreeEx(pi.hProcess, remote_buf, 0, MEM_RELEASE);

    bool loaded = (wait_res == WAIT_OBJECT_0) &&
                  (exit_code != 0 || IsModuleLoadedInProcess(pi.dwProcessId, GetFileNameOf(opts.dll_path)));
    if (!loaded) {
        result.error = "Remote LoadLibraryW timed out or failed to load got_coop.dll.";
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return result;
    }

    ResumeThread(pi.hThread);
    result.ok = true;
    result.pid = pi.dwProcessId;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return result;
}

LaunchResult LaunchAndInject(
    const std::wstring& exe_path,
    const std::wstring& dll_path,
    uint32_t steam_app_id) {
    LaunchOptions opts{};
    opts.exe_path = exe_path;
    opts.dll_path = dll_path;
    opts.steam_app_id = steam_app_id;
    return LaunchAndInject(opts);
}

} // namespace gotcoop
