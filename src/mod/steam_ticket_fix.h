#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstddef>
#include <cstdint>

namespace gotcoop {

// Pure, unit-testable helper: locates and patches the duplicate Steam ticket callback
// null-function jumps inside a writable byte range so they return cleanly via the
// function epilogue instead of calling std::_Xbad_function_call.
bool PatchSteamTicketCrashBuffer(uint8_t* base, size_t size, size_t* out_pos1_off = nullptr, size_t* out_pos2_off = nullptr);

// Installs the surgical Steam ticket duplicate-callback crash guard on GhostOfTsushima.exe.
bool InstallSteamTicketCrashFix(HMODULE game_module);

} // namespace gotcoop
