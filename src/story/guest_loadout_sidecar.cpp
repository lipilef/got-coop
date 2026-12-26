#include "guest_loadout_sidecar.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace gotcoop {

namespace {

int ExtractIntField(const std::string& json, const char* key, int fallback) {
    const std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return fallback;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return fallback;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    return std::atoi(json.c_str() + pos);
}

uint32_t ExtractU32Field(const std::string& json, const char* key, uint32_t fallback) {
    const std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return fallback;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return fallback;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    return static_cast<uint32_t>(std::strtoul(json.c_str() + pos, nullptr, 10));
}

float ExtractFloatField(const std::string& json, const char* key, float fallback) {
    const std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return fallback;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return fallback;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    return static_cast<float>(std::strtod(json.c_str() + pos, nullptr));
}

void ExtractCharmArray(const std::string& json, uint32_t out_charms[6]) {
    size_t pos = json.find("\"charm_ids\"");
    if (pos == std::string::npos) return;
    size_t open = json.find('[', pos);
    size_t close = json.find(']', open);
    if (open == std::string::npos || close == std::string::npos) return;
    std::string slice = json.substr(open + 1, close - open - 1);
    std::stringstream ss(slice);
    std::string item;
    int idx = 0;
    while (std::getline(ss, item, ',') && idx < 6) {
        out_charms[idx++] = static_cast<uint32_t>(std::strtoul(item.c_str(), nullptr, 10));
    }
}

#pragma pack(push, 1)
struct GuestLoadoutWire {
    uint32_t armor_id;
    uint32_t dye_id;
    uint32_t mask_id;
    uint32_t helmet_id;
    uint32_t sword_kit_id;
    uint32_t bow_kit_id;
    uint32_t charm_ids[6];
    uint8_t unlocked_stances_mask;
    uint8_t unlocked_tools_mask;
    uint8_t act_tier;
    uint8_t reserved;
    uint32_t technique_points;
    uint32_t supplies;
    uint32_t flowers;
    float resolve_max;
    float hp_max;
};
#pragma pack(pop)

} // namespace

std::wstring GuestLoadoutSidecar::SidecarPath(const std::wstring& save_root) {
    return (fs::path(save_root) / L"guest_loadout_sidecar.json").wstring();
}

bool GuestLoadoutSidecar::SaveToJson(const std::wstring& path, const GuestLoadoutProfile& p) {
    std::error_code ec;
    fs::path fp(path);
    if (fp.has_parent_path()) {
        fs::create_directories(fp.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    std::ostringstream ss;
    ss << "{\n"
       << "  \"armor_id\": " << p.armor_id << ",\n"
       << "  \"dye_id\": " << p.dye_id << ",\n"
       << "  \"mask_id\": " << p.mask_id << ",\n"
       << "  \"helmet_id\": " << p.helmet_id << ",\n"
       << "  \"sword_kit_id\": " << p.sword_kit_id << ",\n"
       << "  \"bow_kit_id\": " << p.bow_kit_id << ",\n"
       << "  \"charm_ids\": ["
       << p.charm_ids[0] << ", " << p.charm_ids[1] << ", " << p.charm_ids[2] << ", "
       << p.charm_ids[3] << ", " << p.charm_ids[4] << ", " << p.charm_ids[5] << "],\n"
       << "  \"unlocked_stances_mask\": " << static_cast<int>(p.unlocked_stances_mask) << ",\n"
       << "  \"unlocked_tools_mask\": " << static_cast<int>(p.unlocked_tools_mask) << ",\n"
       << "  \"act_tier\": " << static_cast<int>(p.act_tier) << ",\n"
       << "  \"technique_points\": " << p.technique_points << ",\n"
       << "  \"supplies\": " << p.supplies << ",\n"
       << "  \"flowers\": " << p.flowers << ",\n"
       << "  \"resolve_max\": " << p.resolve_max << ",\n"
       << "  \"hp_max\": " << p.hp_max << "\n"
       << "}\n";
    const std::string text = ss.str();
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

bool GuestLoadoutSidecar::LoadFromJson(const std::wstring& path, GuestLoadoutProfile& out_p) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;
    std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (json.empty()) return false;

    out_p = GuestLoadoutProfile{};
    out_p.armor_id = ExtractU32Field(json, "armor_id", out_p.armor_id);
    out_p.dye_id = ExtractU32Field(json, "dye_id", out_p.dye_id);
    out_p.mask_id = ExtractU32Field(json, "mask_id", out_p.mask_id);
    out_p.helmet_id = ExtractU32Field(json, "helmet_id", out_p.helmet_id);
    out_p.sword_kit_id = ExtractU32Field(json, "sword_kit_id", out_p.sword_kit_id);
    out_p.bow_kit_id = ExtractU32Field(json, "bow_kit_id", out_p.bow_kit_id);
    ExtractCharmArray(json, out_p.charm_ids);
    out_p.unlocked_stances_mask = static_cast<uint8_t>(ExtractIntField(json, "unlocked_stances_mask", out_p.unlocked_stances_mask));
    out_p.unlocked_tools_mask = static_cast<uint8_t>(ExtractIntField(json, "unlocked_tools_mask", out_p.unlocked_tools_mask));
    out_p.act_tier = static_cast<uint8_t>(ExtractIntField(json, "act_tier", out_p.act_tier));
    out_p.technique_points = ExtractU32Field(json, "technique_points", out_p.technique_points);
    out_p.supplies = ExtractU32Field(json, "supplies", out_p.supplies);
    out_p.flowers = ExtractU32Field(json, "flowers", out_p.flowers);
    out_p.resolve_max = ExtractFloatField(json, "resolve_max", out_p.resolve_max);
    out_p.hp_max = ExtractFloatField(json, "hp_max", out_p.hp_max);
    return true;
}

void GuestLoadoutSidecar::ApplyActFloor(
    GuestLoadoutProfile& guest,
    uint8_t host_act_level,
    uint8_t host_stances_mask,
    uint8_t host_tools_mask) {
    // Union ensures Guest never loses higher-tier personal unlocks while meeting Host's Act floor
    guest.unlocked_stances_mask |= host_stances_mask;
    guest.unlocked_tools_mask |= host_tools_mask;
    if (host_act_level >= 2) {
        guest.unlocked_stances_mask |= (kStanceStone | kStanceWater);
        guest.unlocked_tools_mask |= (kToolKunai | kToolSmokeBomb);
        guest.resolve_max = std::max(guest.resolve_max, 5.0f);
        guest.hp_max = std::max(guest.hp_max, 140.0f);
    }
    if (host_act_level >= 3) {
        guest.unlocked_stances_mask |= (kStanceStone | kStanceWater | kStanceWind | kStanceMoon);
        guest.unlocked_tools_mask |= (kToolKunai | kToolSmokeBomb | kToolStickyBomb | kToolBlowgun);
        guest.resolve_max = std::max(guest.resolve_max, 7.0f);
        guest.hp_max = std::max(guest.hp_max, 180.0f);
    }
    guest.act_tier = std::max(guest.act_tier, host_act_level);
}

std::vector<uint8_t> GuestLoadoutSidecar::SerializeBinary(const GuestLoadoutProfile& p) {
    GuestLoadoutWire w{};
    w.armor_id = p.armor_id;
    w.dye_id = p.dye_id;
    w.mask_id = p.mask_id;
    w.helmet_id = p.helmet_id;
    w.sword_kit_id = p.sword_kit_id;
    w.bow_kit_id = p.bow_kit_id;
    std::memcpy(w.charm_ids, p.charm_ids, sizeof(w.charm_ids));
    w.unlocked_stances_mask = p.unlocked_stances_mask;
    w.unlocked_tools_mask = p.unlocked_tools_mask;
    w.act_tier = p.act_tier;
    w.technique_points = p.technique_points;
    w.supplies = p.supplies;
    w.flowers = p.flowers;
    w.resolve_max = p.resolve_max;
    w.hp_max = p.hp_max;
    std::vector<uint8_t> out(sizeof(w));
    std::memcpy(out.data(), &w, sizeof(w));
    return out;
}

bool GuestLoadoutSidecar::DeserializeBinary(const uint8_t* data, size_t size, GuestLoadoutProfile& out_p) {
    if (!data || size != sizeof(GuestLoadoutWire)) return false;
    GuestLoadoutWire w{};
    std::memcpy(&w, data, sizeof(w));
    out_p = GuestLoadoutProfile{};
    out_p.armor_id = w.armor_id;
    out_p.dye_id = w.dye_id;
    out_p.mask_id = w.mask_id;
    out_p.helmet_id = w.helmet_id;
    out_p.sword_kit_id = w.sword_kit_id;
    out_p.bow_kit_id = w.bow_kit_id;
    std::memcpy(out_p.charm_ids, w.charm_ids, sizeof(w.charm_ids));
    out_p.unlocked_stances_mask = w.unlocked_stances_mask;
    out_p.unlocked_tools_mask = w.unlocked_tools_mask;
    out_p.act_tier = w.act_tier;
    out_p.technique_points = w.technique_points;
    out_p.supplies = w.supplies;
    out_p.flowers = w.flowers;
    out_p.resolve_max = w.resolve_max;
    out_p.hp_max = w.hp_max;
    return true;
}

} // namespace gotcoop
