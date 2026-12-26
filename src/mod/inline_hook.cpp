#include "inline_hook.h"
#include "iat_hook.h"
#include "../common/logger.h"

#include "../../third_party/minhook/include/MinHook.h"

#include <algorithm>

namespace gotcoop {

const char* HookStatusToString(HookStatus status) {
    switch (status) {
        case HookStatus::Uninitialized:     return "uninitialized";
        case HookStatus::Active:            return "active";
        case HookStatus::SignatureNotFound: return "sig_not_found";
        case HookStatus::PatternAmbiguous:  return "sig_ambiguous";
        case HookStatus::MinHookFailed:     return "minhook_failed";
        case HookStatus::DisabledByConfig:  return "disabled";
        default:                            return "unknown";
    }
}

InlineHookManager& InlineHookManager::Instance() {
    static InlineHookManager instance;
    return instance;
}

InlineHookManager::~InlineHookManager() {
    Shutdown();
}

bool InlineHookManager::Initialize() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (initialized_) return true;
    const MH_STATUS st = MH_Initialize();
    if (st == MH_OK || st == MH_ERROR_ALREADY_INITIALIZED) {
        initialized_ = true;
        return true;
    }
    GOT_LOG_ERROR("hook", "MH_Initialize failed: %d (%s)", static_cast<int>(st), MH_StatusToString(st));
    return false;
}

void InlineHookManager::Shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!initialized_) return;
    MH_DisableHook(MH_ALL_HOOKS);
    for (void* target : installed_targets_) {
        MH_RemoveHook(target);
    }
    installed_targets_.clear();
    diagnostics_.clear();
    MH_Uninitialize();
    initialized_ = false;
}

void InlineHookManager::RecordDiagnosticLocked(
    const std::string& name,
    HookStatus status,
    uintptr_t target_va,
    uint32_t target_rva,
    int mh_status) {
    for (auto& d : diagnostics_) {
        if (d.name == name) {
            d.status = status;
            d.target_va = target_va;
            d.target_rva = target_rva;
            d.mh_status = mh_status;
            return;
        }
    }
    HookDiagnostic entry{};
    entry.name = name;
    entry.status = status;
    entry.target_va = target_va;
    entry.target_rva = target_rva;
    entry.mh_status = mh_status;
    diagnostics_.push_back(std::move(entry));
}

bool InlineHookManager::InstallAddressHook(
    const std::string& name,
    void* target_addr,
    void* detour,
    void** original_out,
    HMODULE base_module) {
    if (!target_addr || !detour) {
        std::lock_guard<std::mutex> lock(mutex_);
        RecordDiagnosticLocked(name, HookStatus::MinHookFailed, 0, 0, static_cast<int>(MH_ERROR_NOT_EXECUTABLE));
        return false;
    }

    if (!Initialize()) {
        std::lock_guard<std::mutex> lock(mutex_);
        RecordDiagnosticLocked(name, HookStatus::Uninitialized, reinterpret_cast<uintptr_t>(target_addr), 0, -1);
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const uintptr_t va = reinterpret_cast<uintptr_t>(target_addr);
    const uint32_t rva = (base_module && va >= reinterpret_cast<uintptr_t>(base_module))
        ? static_cast<uint32_t>(va - reinterpret_cast<uintptr_t>(base_module))
        : 0u;

    MH_STATUS st = MH_CreateHook(target_addr, detour, original_out);
    if (st != MH_OK) {
        GOT_LOG_WARN("hook", "MH_CreateHook(%s @ 0x%llX) failed: %s",
                     name.c_str(), static_cast<unsigned long long>(va), MH_StatusToString(st));
        RecordDiagnosticLocked(name, HookStatus::MinHookFailed, va, rva, static_cast<int>(st));
        return false;
    }

    st = MH_EnableHook(target_addr);
    if (st != MH_OK) {
        GOT_LOG_WARN("hook", "MH_EnableHook(%s @ 0x%llX) failed: %s",
                     name.c_str(), static_cast<unsigned long long>(va), MH_StatusToString(st));
        MH_RemoveHook(target_addr);
        RecordDiagnosticLocked(name, HookStatus::MinHookFailed, va, rva, static_cast<int>(st));
        return false;
    }

    if (std::find(installed_targets_.begin(), installed_targets_.end(), target_addr) == installed_targets_.end()) {
        installed_targets_.push_back(target_addr);
    }
    RecordDiagnosticLocked(name, HookStatus::Active, va, rva, static_cast<int>(MH_OK));
    GOT_LOG_INFO("hook", "Inline hook ACTIVE: %s @ RVA 0x%08X (VA 0x%llX)",
                 name.c_str(), rva, static_cast<unsigned long long>(va));
    return true;
}

bool InlineHookManager::InstallAobHook(
    const std::string& name,
    HMODULE module,
    const char* pattern,
    size_t patch_offset,
    void* detour,
    void** original_out) {
    if (!module || !pattern || !detour) {
        std::lock_guard<std::mutex> lock(mutex_);
        RecordDiagnosticLocked(name, HookStatus::SignatureNotFound, 0, 0, -1);
        return false;
    }

    SectionRange text{};
    if (!GetModuleSection(module, ".text", text) || !text.start || text.size == 0) {
        std::lock_guard<std::mutex> lock(mutex_);
        RecordDiagnosticLocked(name, HookStatus::SignatureNotFound, 0, 0, -1);
        return false;
    }

    const uint8_t* first = FindPatternInRange(text.start, text.size, pattern);
    if (!first) {
        GOT_LOG_WARN("hook", "AOB not found for %s (fail-safe skip)", name.c_str());
        std::lock_guard<std::mutex> lock(mutex_);
        RecordDiagnosticLocked(name, HookStatus::SignatureNotFound, 0, 0, 0);
        return false;
    }

    const size_t consumed = static_cast<size_t>((first - text.start) + 1);
    if (consumed < text.size) {
        const uint8_t* second = FindPatternInRange(text.start + consumed, text.size - consumed, pattern);
        if (second != nullptr) {
            GOT_LOG_WARN("hook", "AOB ambiguous (>1 match) for %s (fail-safe skip)", name.c_str());
            std::lock_guard<std::mutex> lock(mutex_);
            RecordDiagnosticLocked(name, HookStatus::PatternAmbiguous, reinterpret_cast<uintptr_t>(first),
                                   text.rva + static_cast<uint32_t>(first - text.start), 0);
            return false;
        }
    }

    const uint8_t* target = first + patch_offset;
    if (target < text.start || target >= text.start + text.size) {
        std::lock_guard<std::mutex> lock(mutex_);
        RecordDiagnosticLocked(name, HookStatus::SignatureNotFound, 0, 0, -2);
        return false;
    }

    return InstallAddressHook(name, const_cast<uint8_t*>(target), detour, original_out, module);
}

void InlineHookManager::RecordSkipped(
    const std::string& name,
    HookStatus reason,
    uintptr_t target_va,
    uint32_t target_rva) {
    std::lock_guard<std::mutex> lock(mutex_);
    RecordDiagnosticLocked(name, reason, target_va, target_rva, 0);
}

bool InlineHookManager::EnableAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!initialized_) return false;
    return MH_EnableHook(MH_ALL_HOOKS) == MH_OK;
}

bool InlineHookManager::DisableAndRemoveAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!initialized_) return true;
    const MH_STATUS ds = MH_DisableHook(MH_ALL_HOOKS);
    for (void* target : installed_targets_) {
        MH_RemoveHook(target);
    }
    installed_targets_.clear();
    for (auto& d : diagnostics_) {
        if (d.status == HookStatus::Active) {
            d.status = HookStatus::Uninitialized;
        }
    }
    return ds == MH_OK;
}

std::vector<HookDiagnostic> InlineHookManager::GetDiagnostics() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return diagnostics_;
}

size_t InlineHookManager::ActiveHookCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    size_t count = 0;
    for (const auto& d : diagnostics_) {
        if (d.status == HookStatus::Active) ++count;
    }
    return count;
}

size_t InlineHookManager::TotalHookCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return diagnostics_.size();
}

} // namespace gotcoop
