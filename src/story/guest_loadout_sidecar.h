#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace gotcoop {

enum StanceBits : uint8_t {
    kStanceStone = 1u << 0,
    kStanceWater = 1u << 1,
    kStanceWind  = 1u << 2,
    kStanceMoon  = 1u << 3,
};

enum GhostToolBits : uint8_t {
    kToolKunai       = 1u << 0,
    kToolSmokeBomb   = 1u << 1,
    kToolStickyBomb  = 1u << 2,
    kToolWindChime   = 1u << 3,
    kToolFirecracker = 1u << 4,
    kToolBlowgun     = 1u << 5,
};

struct GuestLoadoutProfile {
    uint32_t armor_id = 1;
    uint32_t dye_id = 0;
    uint32_t mask_id = 0;
    uint32_t helmet_id = 0;
    uint32_t sword_kit_id = 1;
    uint32_t bow_kit_id = 1;
    uint32_t charm_ids[6]{};
    uint8_t unlocked_stances_mask = kStanceStone;
    uint8_t unlocked_tools_mask = kToolKunai;
    uint8_t act_tier = 1;
    uint8_t reserved = 0;
    uint32_t technique_points = 0;
    uint32_t supplies = 0;
    uint32_t flowers = 0;
    float resolve_max = 3.0f;
    float hp_max = 100.0f;
};

class GuestLoadoutSidecar {
public:
    static std::wstring SidecarPath(const std::wstring& save_root);
    static bool SaveToJson(const std::wstring& path, const GuestLoadoutProfile& profile);
    static bool LoadFromJson(const std::wstring& path, GuestLoadoutProfile& out_profile);

    // Elevates Guest's minimum stances, ghost tools, HP/resolve floor to match Host's Act,
    // while preserving 100% of Guest's cosmetics, charms, and higher-tier personal unlocks.
    static void ApplyActFloor(
        GuestLoadoutProfile& guest,
        uint8_t host_act_level,
        uint8_t host_stances_mask,
        uint8_t host_tools_mask);

    static std::vector<uint8_t> SerializeBinary(const GuestLoadoutProfile& profile);
    static bool DeserializeBinary(const uint8_t* data, size_t size, GuestLoadoutProfile& out_profile);
};

} // namespace gotcoop
