#include "iat_hook.h"

#include <cstring>
#include <sstream>

namespace gotcoop {

namespace {

bool StrEqualInsensitive(const char* a, const char* b) {
    if (!a || !b) return false;
    return _stricmp(a, b) == 0;
}

bool ParsePattern(const char* pattern, std::vector<uint8_t>& bytes, std::vector<uint8_t>& mask) {
    bytes.clear();
    mask.clear();
    if (!pattern) return false;
    std::istringstream iss(pattern);
    std::string tok;
    while (iss >> tok) {
        if (tok == "?" || tok == "??") {
            bytes.push_back(0);
            mask.push_back(0);
        } else {
            char* endp = nullptr;
            unsigned long v = std::strtoul(tok.c_str(), &endp, 16);
            if (endp == tok.c_str() || v > 0xFFul) return false;
            bytes.push_back(static_cast<uint8_t>(v));
            mask.push_back(1);
        }
    }
    return !bytes.empty();
}

} // namespace

bool HookModuleImport(
    HMODULE module,
    const char* dll_name,
    const char* func_name,
    void* detour,
    void** original_out) {
    if (!module || !dll_name || !func_name || !detour) {
        return false;
    }

    auto* base = reinterpret_cast<uint8_t*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;

    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    const auto& imp_dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (imp_dir.VirtualAddress == 0 || imp_dir.Size == 0) return false;

    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + imp_dir.VirtualAddress);
    for (; desc->Name != 0; ++desc) {
        const char* cur_dll = reinterpret_cast<const char*>(base + desc->Name);
        if (!StrEqualInsensitive(cur_dll, dll_name)) {
            continue;
        }
        if (desc->OriginalFirstThunk == 0 || desc->FirstThunk == 0) {
            continue;
        }

        auto* orig_thunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + desc->OriginalFirstThunk);
        auto* iat_thunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + desc->FirstThunk);

        for (; orig_thunk->u1.AddressOfData != 0; ++orig_thunk, ++iat_thunk) {
            if (IMAGE_SNAP_BY_ORDINAL64(orig_thunk->u1.Ordinal)) {
                continue;
            }
            auto* by_name = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + orig_thunk->u1.AddressOfData);
            const char* cur_name = reinterpret_cast<const char*>(by_name->Name);
            if (std::strcmp(cur_name, func_name) != 0) {
                continue;
            }

            DWORD old_prot = 0;
            if (!VirtualProtect(&iat_thunk->u1.Function, sizeof(void*), PAGE_READWRITE, &old_prot)) {
                return false;
            }
            if (original_out != nullptr && *original_out == nullptr) {
                *original_out = reinterpret_cast<void*>(iat_thunk->u1.Function);
            }
            iat_thunk->u1.Function = reinterpret_cast<ULONGLONG>(detour);
            DWORD dummy = 0;
            VirtualProtect(&iat_thunk->u1.Function, sizeof(void*), old_prot, &dummy);
            return true;
        }
    }
    return false;
}

bool HookModuleImportByOrdinal(
    HMODULE module,
    const char* dll_name,
    uint16_t ordinal,
    void* detour,
    void** original_out) {
    if (!module || !dll_name || ordinal == 0 || !detour) {
        return false;
    }

    auto* base = reinterpret_cast<uint8_t*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;

    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    const auto& imp_dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (imp_dir.VirtualAddress == 0 || imp_dir.Size == 0) return false;

    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + imp_dir.VirtualAddress);
    for (; desc->Name != 0; ++desc) {
        const char* cur_dll = reinterpret_cast<const char*>(base + desc->Name);
        if (!StrEqualInsensitive(cur_dll, dll_name)) {
            continue;
        }
        if (desc->OriginalFirstThunk == 0 || desc->FirstThunk == 0) {
            continue;
        }

        auto* orig_thunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + desc->OriginalFirstThunk);
        auto* iat_thunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + desc->FirstThunk);

        for (; orig_thunk->u1.AddressOfData != 0; ++orig_thunk, ++iat_thunk) {
            if (!IMAGE_SNAP_BY_ORDINAL64(orig_thunk->u1.Ordinal)) {
                continue;
            }
            if (IMAGE_ORDINAL64(orig_thunk->u1.Ordinal) != ordinal) {
                continue;
            }

            DWORD old_prot = 0;
            if (!VirtualProtect(&iat_thunk->u1.Function, sizeof(void*), PAGE_READWRITE, &old_prot)) {
                return false;
            }
            if (original_out != nullptr && *original_out == nullptr) {
                *original_out = reinterpret_cast<void*>(iat_thunk->u1.Function);
            }
            iat_thunk->u1.Function = reinterpret_cast<ULONGLONG>(detour);
            DWORD dummy = 0;
            VirtualProtect(&iat_thunk->u1.Function, sizeof(void*), old_prot, &dummy);
            return true;
        }
    }
    return false;
}

bool GetModuleSection(HMODULE module, const char* section_name, SectionRange& out) {
    if (!module || !section_name) return false;
    auto* base = reinterpret_cast<const uint8_t*>(module);
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        char name_buf[9]{};
        std::memcpy(name_buf, sec->Name, 8);
        if (std::strcmp(name_buf, section_name) == 0) {
            out.start = base + sec->VirtualAddress;
            out.size = sec->Misc.VirtualSize;
            out.rva = sec->VirtualAddress;
            return true;
        }
    }
    return false;
}

const uint8_t* FindAsciiStringInModule(
    HMODULE module,
    const char* text,
    uint32_t* out_rva,
    bool exact_match) {
    if (!module || !text) return nullptr;
    SectionRange rdata{};
    if (!GetModuleSection(module, ".rdata", rdata)) {
        return nullptr;
    }

    const size_t len = std::strlen(text);
    if (len == 0 || len >= rdata.size) return nullptr;

    for (size_t i = 0; i + len <= rdata.size; ++i) {
        if (rdata.start[i] != static_cast<uint8_t>(text[0])) continue;
        if (std::memcmp(rdata.start + i, text, len) != 0) continue;
        if (exact_match) {
            bool prev_ok = (i == 0 || rdata.start[i - 1] == 0);
            bool next_ok = (i + len >= rdata.size || rdata.start[i + len] == 0);
            if (!prev_ok || !next_ok) continue;
        }
        if (out_rva) {
            *out_rva = rdata.rva + static_cast<uint32_t>(i);
        }
        return rdata.start + i;
    }
    return nullptr;
}

const uint8_t* FindPatternInRange(
    const uint8_t* base,
    size_t size,
    const char* pattern) {
    if (!base || size == 0 || !pattern) return nullptr;
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> mask;
    if (!ParsePattern(pattern, bytes, mask)) return nullptr;
    const size_t plen = bytes.size();
    if (plen > size) return nullptr;

    for (size_t i = 0; i + plen <= size; ++i) {
        bool matched = true;
        for (size_t j = 0; j < plen; ++j) {
            if (mask[j] && base[i + j] != bytes[j]) {
                matched = false;
                break;
            }
        }
        if (matched) return base + i;
    }
    return nullptr;
}

std::vector<uint32_t> FindRipRelativeLeaXrefs(
    HMODULE module,
    const uint8_t* target_addr,
    size_t max_results) {
    std::vector<uint32_t> out;
    if (!module || !target_addr) return out;

    SectionRange text{};
    if (!GetModuleSection(module, ".text", text)) {
        return out;
    }

    const intptr_t target = reinterpret_cast<intptr_t>(target_addr);
    for (size_t i = 0; i + 7 <= text.size; ++i) {
        uint8_t rex = text.start[i];
        if (rex != 0x48 && rex != 0x4C) continue;
        if (text.start[i + 1] != 0x8D) continue;
        uint8_t modrm = text.start[i + 2];
        // mod == 00 and rm == 101 => RIP-relative displacement
        if ((modrm & 0xC7) != 0x05) continue;

        int32_t disp = 0;
        std::memcpy(&disp, text.start + i + 3, sizeof(disp));
        intptr_t next_ip = reinterpret_cast<intptr_t>(text.start + i + 7);
        if (next_ip + disp == target) {
            out.push_back(text.rva + static_cast<uint32_t>(i));
            if (out.size() >= max_results) break;
        }
    }
    return out;
}

} // namespace gotcoop
