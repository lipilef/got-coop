#include "cutscene_skip.h"
#include "iat_hook.h"
#include "../common/logger.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace gotcoop {

namespace {

// Exact unique pattern at RVA 0x005A22D5 in GhostOfTsushima.exe v1053.9.1110.1020:
//   83 F8 02              cmp eax, 2
//   74 12                 je  +0x12   (skips splash_pc.webm, patched to EB 12)
//   48 8D 4B 38           lea rcx, [rbx+0x38]
//   48 8D 15 ?? ?? ?? ??  lea rdx, [rip+disp32] ("splash_pc")
//   E8 ?? ?? ?? ??        call ...
//   EB 6F                 jmp +0x6F
constexpr const char* kIntroSkipPattern =
    "83 F8 02 74 12 48 8D 4B 38 48 8D 15 ?? ?? ?? ?? E8 ?? ?? ?? ?? EB 6F";
constexpr size_t kIntroJumpOffset = 3;
constexpr uint8_t kExpectedJe = 0x74;
constexpr uint8_t kPatchedJmp = 0xEB;

std::mutex g_clock_mutex;
ScaledClock g_qpc_clock;
ScaledClock g_tick64_clock;

std::atomic<bool> g_ff_enabled{false};
std::atomic<float> g_ff_scale{8.0f};
std::atomic<bool> g_ff_toggled{false};
std::atomic<bool> g_ff_last_logged_active{false};
std::atomic<bool> g_f7_prev_down{false};
std::atomic<bool> g_ff_hooks_installed{false};

using FnQueryPerformanceCounter = BOOL(WINAPI*)(LARGE_INTEGER*);
using FnGetTickCount64 = ULONGLONG(WINAPI*)();

FnQueryPerformanceCounter g_orig_QPC = nullptr;
FnGetTickCount64 g_orig_GetTickCount64 = nullptr;

double ComputeActiveScale() {
    if (!g_ff_enabled.load()) {
        if (g_ff_last_logged_active.exchange(false)) {
            GOT_LOG_INFO("cutscene", "Fast-forward OFF (disabled in config)");
        }
        return 1.0;
    }

    const bool f7_down = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
    const bool f7_was_down = g_f7_prev_down.exchange(f7_down);
    if (f7_down && !f7_was_down) {
        const bool next = !g_ff_toggled.load();
        g_ff_toggled.store(next);
    }

    const bool f6_held = (GetAsyncKeyState(VK_F6) & 0x8000) != 0;
    const bool active = f6_held || g_ff_toggled.load();
    float scale = g_ff_scale.load();
    if (scale < 2.0f) scale = 2.0f;
    if (scale > 20.0f) scale = 20.0f;

    const bool prev_active = g_ff_last_logged_active.exchange(active);
    if (active != prev_active) {
        GOT_LOG_INFO("cutscene", "Fast-forward %s (%.1fx) [%s]",
                     active ? "ON" : "OFF",
                     active ? scale : 1.0f,
                     f6_held ? "F6 hold" : "F7 toggle");
    }
    return active ? static_cast<double>(scale) : 1.0;
}

BOOL WINAPI HookQueryPerformanceCounter(LARGE_INTEGER* out_counter) {
    if (!g_orig_QPC) return FALSE;
    LARGE_INTEGER raw{};
    if (!g_orig_QPC(&raw)) return FALSE;
    if (out_counter) {
        const double scale = ComputeActiveScale();
        std::lock_guard<std::mutex> lock(g_clock_mutex);
        out_counter->QuadPart = g_qpc_clock.Advance(raw.QuadPart, scale);
    }
    return TRUE;
}

ULONGLONG WINAPI HookGetTickCount64() {
    if (!g_orig_GetTickCount64) return 0;
    const ULONGLONG raw = g_orig_GetTickCount64();
    const double scale = ComputeActiveScale();
    std::lock_guard<std::mutex> lock(g_clock_mutex);
    return static_cast<ULONGLONG>(g_tick64_clock.Advance(static_cast<int64_t>(raw), scale));
}

} // namespace

int64_t ScaledClock::Advance(int64_t raw_now, double scale) {
    if (!initialized_) {
        initialized_ = true;
        last_raw_ = raw_now;
        virtual_val_ = raw_now;
        return virtual_val_;
    }

    const double clamped = std::clamp(scale, 1.0, 20.0);
    const int64_t delta = (raw_now > last_raw_) ? (raw_now - last_raw_) : 0;
    last_raw_ = raw_now;
    virtual_val_ += static_cast<int64_t>(std::llround(static_cast<double>(delta) * clamped));
    return virtual_val_;
}

void ScaledClock::Reset() {
    initialized_ = false;
    last_raw_ = 0;
    virtual_val_ = 0;
}

bool PatchIntroSkipBuffer(uint8_t* base, size_t size, size_t* out_patch_off) {
    if (!base || size < 24) return false;
    const uint8_t* hit = FindPatternInRange(base, size, kIntroSkipPattern);
    if (!hit) return false;

    const size_t patch_off = static_cast<size_t>(hit - base) + kIntroJumpOffset;
    if (patch_off >= size || base[patch_off] != kExpectedJe) {
        return false;
    }

    base[patch_off] = kPatchedJmp;
    if (out_patch_off) *out_patch_off = patch_off;
    return true;
}

bool InstallIntroSkipPatch(HMODULE game_module) {
    if (!game_module) return false;

    SectionRange text{};
    if (!GetModuleSection(game_module, ".text", text) || !text.start || text.size < 24) {
        GOT_LOG_WARN("cutscene", "Could not locate .text section for intro skip patch");
        return false;
    }

    const uint8_t* hit = FindPatternInRange(text.start, text.size, kIntroSkipPattern);
    if (!hit) {
        GOT_LOG_WARN("cutscene", "Intro skip pattern not found (skipping patch)");
        return false;
    }

    uint8_t* patch_ptr = const_cast<uint8_t*>(hit + kIntroJumpOffset);
    if (*patch_ptr != kExpectedJe) {
        GOT_LOG_WARN("cutscene", "Intro skip byte mismatch (expected 0x74, got 0x%02X)", *patch_ptr);
        return false;
    }

    DWORD old_prot = 0;
    if (!VirtualProtect(patch_ptr, 1, PAGE_EXECUTE_READWRITE, &old_prot)) {
        GOT_LOG_ERROR("cutscene", "VirtualProtect failed for intro skip patch: %lu", GetLastError());
        return false;
    }

    *patch_ptr = kPatchedJmp;

    DWORD dummy = 0;
    VirtualProtect(patch_ptr, 1, old_prot, &dummy);
    FlushInstructionCache(GetCurrentProcess(), patch_ptr, 1);

    const uint32_t patch_rva = text.rva + static_cast<uint32_t>(patch_ptr - text.start);
    GOT_LOG_INFO("cutscene", "Patched intro splash skip (74->EB) at RVA 0x%08X", patch_rva);
    return true;
}

bool InstallCutsceneFastForwardHooks(HMODULE game_module, bool enabled, float scale) {
    SetCutsceneFastForwardConfig(enabled, scale);
    if (g_ff_hooks_installed.load()) {
        return true;
    }
    if (!game_module) return false;

    {
        std::lock_guard<std::mutex> lock(g_clock_mutex);
        g_qpc_clock.Reset();
        g_tick64_clock.Reset();
    }

    bool qpc_ok = HookModuleImport(
        game_module, "KERNEL32.dll", "QueryPerformanceCounter",
        reinterpret_cast<void*>(&HookQueryPerformanceCounter),
        reinterpret_cast<void**>(&g_orig_QPC));
    bool t64_ok = HookModuleImport(
        game_module, "KERNEL32.dll", "GetTickCount64",
        reinterpret_cast<void*>(&HookGetTickCount64),
        reinterpret_cast<void**>(&g_orig_GetTickCount64));

    const bool ok = qpc_ok || t64_ok;
    if (ok) {
        g_ff_hooks_installed.store(true);
        GOT_LOG_INFO("cutscene",
                     "Cutscene fast-forward hooks installed (QPC=%d, Tick64=%d, enabled=%d, scale=%.1fx, hold F6 / toggle F7)",
                     qpc_ok ? 1 : 0, t64_ok ? 1 : 0, enabled ? 1 : 0, g_ff_scale.load());
    } else {
        GOT_LOG_WARN("cutscene", "Failed to hook QPC/GetTickCount64 for cutscene fast-forward");
    }
    return ok;
}

void SetCutsceneFastForwardConfig(bool enabled, float scale) {
    g_ff_enabled.store(enabled);
    if (scale >= 2.0f && scale <= 20.0f) {
        g_ff_scale.store(scale);
    }
    if (!enabled) {
        g_ff_toggled.store(false);
    }
}

bool IsCutsceneFastForwardActive() {
    if (!g_ff_enabled.load()) return false;
    return g_ff_toggled.load() || ((GetAsyncKeyState(VK_F6) & 0x8000) != 0);
}

void UninstallCutsceneFastForwardHooks(HMODULE game_module) {
    if (!g_ff_hooks_installed.exchange(false) || !game_module) return;
    if (g_orig_QPC) {
        HookModuleImport(
            game_module, "KERNEL32.dll", "QueryPerformanceCounter",
            reinterpret_cast<void*>(g_orig_QPC), nullptr);
    }
    if (g_orig_GetTickCount64) {
        HookModuleImport(
            game_module, "KERNEL32.dll", "GetTickCount64",
            reinterpret_cast<void*>(g_orig_GetTickCount64), nullptr);
    }
    g_ff_toggled.store(false);
    g_ff_enabled.store(false);
}

} // namespace gotcoop
