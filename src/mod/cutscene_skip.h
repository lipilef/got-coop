#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstddef>
#include <cstdint>

namespace gotcoop {

// Monotonic time-scaling clock so toggling fast-forward ON/OFF never jumps time backwards.
class ScaledClock {
public:
    int64_t Advance(int64_t raw_now, double scale);
    void Reset();

private:
    bool initialized_ = false;
    int64_t last_raw_ = 0;
    int64_t virtual_val_ = 0;
};

// Pure buffer patcher for unit tests. Matches the unique splash_pc.webm branch
// at RVA 0x005A22D5 in GhostOfTsushima.exe v1053.9.1110.1020 (74 12 -> EB 12).
// Refuses to double-patch once already patched.
bool PatchIntroSkipBuffer(uint8_t* base, size_t size, size_t* out_patch_off = nullptr);

// Patches the startup splash/intro video check in GhostOfTsushima.exe .text.
bool InstallIntroSkipPatch(HMODULE game_module);

// Hooks KERNEL32!QueryPerformanceCounter and KERNEL32!GetTickCount64 in game_module's IAT
// to allow cutscene fast-forward (hold F6 or toggle F7) without affecting got_coop.dll timers.
bool InstallCutsceneFastForwardHooks(HMODULE game_module, bool enabled, float scale);

void SetCutsceneFastForwardConfig(bool enabled, float scale);
bool IsCutsceneFastForwardActive();
void UninstallCutsceneFastForwardHooks(HMODULE game_module);

} // namespace gotcoop
