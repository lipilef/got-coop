#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gotcoop {

// Patches an imported function pointer in a module's Import Address Table (IAT).
// If original_out is non-null, receives the previous slot value.
bool HookModuleImport(
    HMODULE module,
    const char* dll_name,
    const char* func_name,
    void* detour,
    void** original_out);

// Patches an imported function pointer imported by ordinal (e.g. SHELL32 ORD#165 = SHCreateDirectory).
bool HookModuleImportByOrdinal(
    HMODULE module,
    const char* dll_name,
    uint16_t ordinal,
    void* detour,
    void** original_out);

struct SectionRange {
    const uint8_t* start = nullptr;
    size_t size = 0;
    uint32_t rva = 0;
};

bool GetModuleSection(HMODULE module, const char* section_name, SectionRange& out);

// Finds the first null-terminated ASCII string in a PE section (defaults to .rdata).
const uint8_t* FindAsciiStringInModule(
    HMODULE module,
    const char* text,
    uint32_t* out_rva = nullptr,
    bool exact_match = true);

// Scans a memory range for an IDA-style byte pattern (e.g. "48 8D 05 ?? ?? ?? ??").
const uint8_t* FindPatternInRange(
    const uint8_t* base,
    size_t size,
    const char* pattern);

// Scans .text for RIP-relative LEA instructions referencing target_addr.
std::vector<uint32_t> FindRipRelativeLeaXrefs(
    HMODULE module,
    const uint8_t* target_addr,
    size_t max_results = 8);

} // namespace gotcoop
