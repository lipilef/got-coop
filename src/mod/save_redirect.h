#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>

namespace gotcoop {

// Pure, unit-testable path rewriter for Ghost of Tsushima save isolation.
// Rewrites paths inside Documents\Ghost of Tsushima DIRECTOR'S CUT\...
// to Documents\Ghost of Tsushima DIRECTOR'S CUT\<subdir>\...
// Never touches the Steam install directory and never double-redirects.
std::wstring RewriteSavePath(const std::wstring& input, const std::wstring& subdir);

// Installs IAT hooks on target_module (GhostOfTsushima.exe) to isolate saves.
bool InstallSaveRedirectHooks(HMODULE target_module, const std::wstring& save_subdir);

} // namespace gotcoop
