#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

namespace gotcoop {

constexpr uint32_t kProtocolMagic = 0x43544F47u; // "GOTC" little-endian
constexpr uint16_t kProtocolVersion = 1u;
constexpr size_t kMaxPayloadSize = 60000u;

enum class PacketType : uint16_t {
    Hello = 1,
    HelloAck = 2,
    Ping = 3,
    Pong = 4,
    PsnSessionSignal = 10,
    LegendsNetTunnel = 11,
    PlayerState = 20,
    WorldEvent = 21,
    GameplayConfigSync = 30,
    SaveProgressFlag = 31,
    Disconnect = 99,
};

#pragma pack(push, 1)
struct PacketHeader {
    uint32_t magic = kProtocolMagic;
    uint16_t version = kProtocolVersion;
    uint16_t type = 0;
    uint32_t sequence = 0;
    uint32_t payload_size = 0;
};

struct GameplayRulesPayload {
    uint8_t friendly_fire = 0;
    uint8_t legends_revive = 1;
    uint8_t coop_duels = 1;
    uint8_t auto_pull_cutscenes = 1;
    uint8_t auto_pull_fast_travel = 1;
    uint8_t mirror_story_progress = 0;
    uint16_t reserved = 0;
    float enemy_hp_scale = 1.5f;
};
#pragma pack(pop)

static_assert(sizeof(PacketHeader) == 16, "PacketHeader must be 16 bytes");
static_assert(sizeof(GameplayRulesPayload) == 12, "GameplayRulesPayload must be 12 bytes");

inline std::vector<uint8_t> SerializePacket(
    PacketType type,
    uint32_t sequence,
    const void* payload = nullptr,
    size_t payload_size = 0) {
    if (payload_size > kMaxPayloadSize) {
        return {};
    }
    PacketHeader hdr{};
    hdr.magic = kProtocolMagic;
    hdr.version = kProtocolVersion;
    hdr.type = static_cast<uint16_t>(type);
    hdr.sequence = sequence;
    hdr.payload_size = static_cast<uint32_t>(payload_size);

    std::vector<uint8_t> buf(sizeof(PacketHeader) + payload_size);
    std::memcpy(buf.data(), &hdr, sizeof(PacketHeader));
    if (payload != nullptr && payload_size > 0) {
        std::memcpy(buf.data() + sizeof(PacketHeader), payload, payload_size);
    }
    return buf;
}

inline bool DeserializePacket(
    const uint8_t* data,
    size_t size,
    PacketHeader& out_header,
    const uint8_t*& out_payload) {
    if (data == nullptr || size < sizeof(PacketHeader)) {
        return false;
    }
    std::memcpy(&out_header, data, sizeof(PacketHeader));
    if (out_header.magic != kProtocolMagic) {
        return false;
    }
    if (out_header.version != kProtocolVersion) {
        return false;
    }
    if (out_header.payload_size > kMaxPayloadSize) {
        return false;
    }
    if (sizeof(PacketHeader) + out_header.payload_size != size) {
        return false;
    }
    out_payload = data + sizeof(PacketHeader);
    return true;
}

} // namespace gotcoop
