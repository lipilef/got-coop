#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "iat_hook.h"
#include "psn_bridge.h"
#include "save_redirect.h"
#include "session_manager.h"
#include "../common/config.h"
#include "../common/logger.h"

#include <atomic>
#include <string>

namespace {

HMODULE g_self_module = nullptr;
std::atomic<bool> g_bootstrapped{false};
gotcoop::SessionManager g_session;

using FnGetStartupInfoW = void(WINAPI*)(LPSTARTUPINFOW);
FnGetStartupInfoW g_orig_GetStartupInfoW = nullptr;

std::wstring GetModuleDirectory(HMODULE mod) {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(mod, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L".";
    std::wstring path(buf, n);
    size_t slash = path.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? path.substr(0, slash) : L".";
}

// Executed on the game's main thread OUTSIDE the Windows loader lock,
// right inside CRT startup before GhostOfTsushima.exe runs WinMain.
void RunSafeBootstrap() {
    if (g_bootstrapped.exchange(true)) {
        return;
    }

    HMODULE game_mod = GetModuleHandleW(nullptr);
    std::wstring mod_dir = GetModuleDirectory(g_self_module);
    std::wstring ini_path = mod_dir + L"\\got_coop.ini";
    std::wstring log_path = mod_dir + L"\\got_coop_mod.log";

    gotcoop::Logger::Instance().SetLogFile(log_path);
    GOT_LOG_INFO("init", "got_coop.dll bootstrap starting (PID=%lu, module_dir=%s)",
                 GetCurrentProcessId(), gotcoop::WideToUtf8(mod_dir).c_str());

    gotcoop::CoopConfig cfg = gotcoop::CoopConfig::Defaults();
    if (!cfg.LoadFromFile(ini_path)) {
        GOT_LOG_WARN("init", "got_coop.ini not found next to DLL; using defaults");
    }

    if (cfg.isolate_saves) {
        gotcoop::InstallSaveRedirectHooks(game_mod, cfg.save_subdir);
    } else {
        GOT_LOG_WARN("save", "Save isolation disabled by config!");
    }

    gotcoop::PsnBridgeConfig psn_cfg{};
    psn_cfg.enabled = cfg.psn_local_bridge;
    psn_cfg.block_official_http = cfg.block_official_psn_http;
    psn_cfg.local_player_name = cfg.player_name;
    psn_cfg.is_host = (cfg.role == gotcoop::Role::Host);
    gotcoop::InstallPsnBridgeHooks(game_mod, psn_cfg);

    g_session.Start(game_mod, ini_path, cfg);
}

void WINAPI HookGetStartupInfoW(LPSTARTUPINFOW info) {
    // Restore original IAT slot immediately, then run bootstrap before returning to CRT
    if (g_orig_GetStartupInfoW) {
        HMODULE game_mod = GetModuleHandleW(nullptr);
        gotcoop::HookModuleImport(
            game_mod, "KERNEL32.dll", "GetStartupInfoW",
            reinterpret_cast<void*>(g_orig_GetStartupInfoW), nullptr);
    }
    RunSafeBootstrap();
    if (g_orig_GetStartupInfoW) {
        g_orig_GetStartupInfoW(info);
    }
}

DWORD WINAPI FallbackBootstrapThread(LPVOID) {
    // Fallback in case the host process was already past GetStartupInfoW (e.g. late attach)
    Sleep(250);
    if (!g_bootstrapped.load()) {
        RunSafeBootstrap();
    }
    return 0;
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self_module = hModule;
        DisableThreadLibraryCalls(hModule);

        // Minimal, loader-lock-safe hook: patch KERNEL32!GetStartupInfoW in the main EXE IAT
        // so full initialization runs deterministically right before WinMain, outside loader lock.
        HMODULE game_mod = GetModuleHandleW(nullptr);
        bool hooked = gotcoop::HookModuleImport(
            game_mod, "KERNEL32.dll", "GetStartupInfoW",
            reinterpret_cast<void*>(&HookGetStartupInfoW),
            reinterpret_cast<void**>(&g_orig_GetStartupInfoW));

        if (!hooked) {
            // Safe deferred fallback thread (minimal work inside DllMain)
            HANDLE th = CreateThread(nullptr, 0, &FallbackBootstrapThread, nullptr, 0, nullptr);
            if (th) CloseHandle(th);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        g_session.Stop();
    }
    return TRUE;
}
