#pragma once

#include <cstdint>
#include <string>

namespace gotcoop {

struct LaunchOptions {
    std::wstring exe_path;
    std::wstring dll_path;
    uint32_t steam_app_id = 2215430;
    std::wstring ini_path;
    std::wstring log_path;
    std::wstring ipc_pipe_name;
    std::wstring extra_args;
};

struct LaunchResult {
    bool ok = false;
    uint32_t pid = 0;
    std::string error;
};

// Spawns GhostOfTsushima.exe with CREATE_SUSPENDED, injects dll_path via
// CreateRemoteThread(LoadLibraryW), verifies module load (64-bit safe), and resumes main thread.
LaunchResult LaunchAndInject(const LaunchOptions& opts);

// Convenience overload preserving backwards compatibility.
LaunchResult LaunchAndInject(
    const std::wstring& exe_path,
    const std::wstring& dll_path,
    uint32_t steam_app_id);

} // namespace gotcoop
