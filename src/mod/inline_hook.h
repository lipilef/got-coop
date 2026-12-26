#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace gotcoop {

enum class HookStatus : uint8_t {
    Uninitialized = 0,
    Active = 1,
    SignatureNotFound = 2,
    PatternAmbiguous = 3,
    MinHookFailed = 4,
    DisabledByConfig = 5,
};

const char* HookStatusToString(HookStatus status);

struct HookDiagnostic {
    std::string name;
    HookStatus status = HookStatus::Uninitialized;
    uintptr_t target_va = 0;
    uint32_t target_rva = 0;
    int mh_status = 0;
};

// Thread-safe x64 inline detour manager backed by vendored MinHook v1.3.4.
// Never call Initialize() inside DllMain (loader lock); call from RunSafeBootstrap() or later.
class InlineHookManager {
public:
    static InlineHookManager& Instance();

    InlineHookManager() = default;
    ~InlineHookManager();

    bool Initialize();
    void Shutdown();
    bool IsInitialized() const { return initialized_; }

    // Installs a detour at an explicit runtime VA (creates & enables hook).
    bool InstallAddressHook(
        const std::string& name,
        void* target_addr,
        void* detour,
        void** original_out,
        HMODULE base_module = nullptr);

    // Scans the target module's .text section for an IDA-style wildcard pattern.
    // Fails safely (without crashing) if the signature is missing or ambiguous (matches > 1).
    bool InstallAobHook(
        const std::string& name,
        HMODULE module,
        const char* pattern,
        size_t patch_offset,
        void* detour,
        void** original_out);

    // Records a diagnostic entry for hooks intentionally gated off (e.g., disabled in INI).
    void RecordSkipped(const std::string& name, HookStatus reason, uintptr_t target_va = 0, uint32_t target_rva = 0);

    bool EnableAll();
    bool DisableAndRemoveAll();
    std::vector<HookDiagnostic> GetDiagnostics() const;
    size_t ActiveHookCount() const;
    size_t TotalHookCount() const;

private:
    void RecordDiagnosticLocked(
        const std::string& name,
        HookStatus status,
        uintptr_t target_va,
        uint32_t target_rva,
        int mh_status);

    mutable std::mutex mutex_;
    bool initialized_ = false;
    std::vector<void*> installed_targets_;
    std::vector<HookDiagnostic> diagnostics_;
};

} // namespace gotcoop
