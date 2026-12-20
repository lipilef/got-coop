#pragma once

#include <cstdint>
#include <string>

namespace gotcoop {

struct LaunchResult {
    bool ok = false;
    uint32_t pid = 0;
    std::string error;
};

// Spawns GhostOfTsushima.exe with CREATE_SUSPENDED, injects dll_path via
// CreateRemoteThread(LoadLibraryW), verifies module load, and resumes main thread.
LaunchResult LaunchAndInject(
    const std::wstring& exe_path,
    const std::wstring& dll_path,
    uint32_t steam_app_id);

} // namespace gotcoop
