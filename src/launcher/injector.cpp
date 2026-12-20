#include "injector.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <string>

namespace gotcoop {

namespace {

std::wstring GetDirectoryOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? path.substr(0, slash) : L".";
}

std::string FormatWin32Error(const char* stage, DWORD err) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s failed (Win32 error %lu)", stage, err);
    return buf;
}

} // namespace

LaunchResult LaunchAndInject(
    const std::wstring& exe_path,
    const std::wstring& dll_path,
    uint32_t steam_app_id) {
    LaunchResult result{};

    if (GetFileAttributesW(exe_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        result.error = "GhostOfTsushima.exe not found at configured path.";
        return result;
    }
    if (GetFileAttributesW(dll_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        result.error = "got_coop.dll not found next to launcher.";
        return result;
    }

    // Ensure Steam recognizes the legitimate AppID 2215430 when started outside Steam client
    if (steam_app_id != 0) {
        wchar_t id_buf[32];
        std::swprintf(id_buf, 32, L"%u", steam_app_id);
        SetEnvironmentVariableW(L"SteamAppId", id_buf);
        SetEnvironmentVariableW(L"SteamGameId", id_buf);
    }

    std::wstring work_dir = GetDirectoryOf(exe_path);
    std::wstring cmd_line = L"\"" + exe_path + L"\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    BOOL created = CreateProcessW(
        exe_path.c_str(),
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
        result.error = FormatWin32Error("CreateProcessW(CREATE_SUSPENDED)", GetLastError());
        return result;
    }

    const size_t byte_len = (dll_path.size() + 1) * sizeof(wchar_t);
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
    if (!WriteProcessMemory(pi.hProcess, remote_buf, dll_path.c_str(), byte_len, &written) ||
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

    if (wait_res != WAIT_OBJECT_0 || exit_code == 0) {
        result.error = "Remote LoadLibraryW timed out or returned NULL (got_coop.dll failed to load).";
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

} // namespace gotcoop
