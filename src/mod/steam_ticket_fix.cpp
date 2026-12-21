#include "steam_ticket_fix.h"
#include "iat_hook.h"
#include "../common/logger.h"

#include <cstring>

namespace gotcoop {

namespace {

// Exact pattern starting at pos2 (RVA 0x00466256 in v1053.9.1110.1020), verified unique in .text.
// Includes epilogue at +0x3E (0x466294) and the two calls to std::_Xbad_function_call (+0x49, +0x4F).
constexpr const char* kPos2Pattern =
    "48 85 C9 74 44 "
    "48 8B 01 4C 8D 4C 24 30 4C 8D 44 24 38 48 8D 54 24 40 FF 50 10 "
    "48 8D 9F 00 02 00 00 48 8B 4B 38 48 85 C9 74 14 "
    "48 8B 01 48 3B CB 0F 95 C2 FF 50 20 48 C7 43 38 00 00 00 00 "
    "48 8B 5C 24 48 48 83 C4 20 5F C3 "
    "E8 ?? ?? ?? ?? CC E8 ?? ?? ?? ?? CC";

constexpr size_t kPos1BackOffset = 0x4A; // 0x466256 - 0x46620C
constexpr uint8_t kPos1Expected[9] = {0x48, 0x85, 0xC9, 0x0F, 0x84, 0x90, 0x00, 0x00, 0x00};

constexpr int32_t kPos1NewRel32 = 0x0000007F; // 0x466215 + 0x7F == 0x466294 (clean epilogue)
constexpr uint8_t kPos2NewRel8 = 0x39;        // 0x46625B + 0x39 == 0x466294 (clean epilogue)

} // namespace

bool PatchSteamTicketCrashBuffer(
    uint8_t* base,
    size_t size,
    size_t* out_pos1_off,
    size_t* out_pos2_off) {
    if (!base || size < 160) return false;

    const uint8_t* hit = FindPatternInRange(base, size, kPos2Pattern);
    if (!hit) return false;

    const size_t pos2_off = static_cast<size_t>(hit - base);
    if (pos2_off < kPos1BackOffset) return false;

    const size_t pos1_off = pos2_off - kPos1BackOffset;
    if (std::memcmp(base + pos1_off, kPos1Expected, sizeof(kPos1Expected)) != 0) {
        return false;
    }

    std::memcpy(base + pos1_off + 5, &kPos1NewRel32, sizeof(kPos1NewRel32));
    base[pos2_off + 4] = kPos2NewRel8;

    if (out_pos1_off) *out_pos1_off = pos1_off;
    if (out_pos2_off) *out_pos2_off = pos2_off;
    return true;
}

bool InstallSteamTicketCrashFix(HMODULE game_module) {
    if (!game_module) return false;

    SectionRange text{};
    if (!GetModuleSection(game_module, ".text", text) || !text.start || text.size < 160) {
        GOT_LOG_WARN("steam-fix", "Could not locate .text section in game module");
        return false;
    }

    const uint8_t* hit = FindPatternInRange(text.start, text.size, kPos2Pattern);
    if (!hit) {
        GOT_LOG_WARN("steam-fix", "Steam ticket callback pattern not found (skipping patch)");
        return false;
    }

    const size_t pos2_off = static_cast<size_t>(hit - text.start);
    if (pos2_off < kPos1BackOffset) {
        GOT_LOG_WARN("steam-fix", "Steam ticket callback offset invalid (skipping patch)");
        return false;
    }
    const size_t pos1_off = pos2_off - kPos1BackOffset;
    uint8_t* pos1_ptr = const_cast<uint8_t*>(text.start + pos1_off);
    uint8_t* pos2_ptr = const_cast<uint8_t*>(text.start + pos2_off);

    if (std::memcmp(pos1_ptr, kPos1Expected, sizeof(kPos1Expected)) != 0) {
        GOT_LOG_WARN("steam-fix", "pos1 guard bytes mismatch at RVA 0x%08X (skipping patch)",
                     text.rva + static_cast<uint32_t>(pos1_off));
        return false;
    }

    const size_t patch_span = (pos2_off + 5) - pos1_off;
    DWORD old_prot = 0;
    if (!VirtualProtect(pos1_ptr, patch_span, PAGE_EXECUTE_READWRITE, &old_prot)) {
        GOT_LOG_ERROR("steam-fix", "VirtualProtect failed: %lu", GetLastError());
        return false;
    }

    std::memcpy(pos1_ptr + 5, &kPos1NewRel32, sizeof(kPos1NewRel32));
    pos2_ptr[4] = kPos2NewRel8;

    DWORD dummy = 0;
    VirtualProtect(pos1_ptr, patch_span, old_prot, &dummy);
    FlushInstructionCache(GetCurrentProcess(), pos1_ptr, patch_span);

    GOT_LOG_INFO("steam-fix",
                 "Patched Steam ticket duplicate-callback crash guard at RVA 0x%08X / 0x%08X",
                 text.rva + static_cast<uint32_t>(pos1_off),
                 text.rva + static_cast<uint32_t>(pos2_off));
    return true;
}

} // namespace gotcoop
