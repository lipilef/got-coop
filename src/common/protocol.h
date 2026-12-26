#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

namespace gotcoop {

constexpr uint32_t kProtocolMagic = 0x43544F47u; // "GOTC" little-endian
constexpr uint16_t kProtocolVersion = 2u;
constexpr size_t kMaxPayloadSize = 60000u;

enum class ChannelLane : uint8_t {
    UnreliableLatest = 0, // Latest-only player/mount poses (highest priority, no head-of-line blocking)
    UnreliableDelta  = 1, // Delta-compressed enemy/world snapshots (protected by XOR FEC on UDP)
    ReliableOrdered  = 2, // Combat RPCs, story deltas, encounters, cutscenes, warps, revives, PSN signals
    ReliableBulk     = 3, // Paced LZ4 save-snapshot chunks (lowest priority, capped bytes/tick)
};

enum class PacketType : uint16_t {
    // Control & Timing
    Hello = 1,
    HelloAck = 2,
    Ping = 3,
    Pong = 4,
    ClockSyncReq = 5,
    ClockSyncResp = 6,
    AckFrame = 7,
    FecParity = 8,

    // PSN-less Bridge & Legends Tunnel
    PsnSessionSignal = 10,
    LegendsNetTunnel = 11,

    // Adaptive Sync Gameplay Replication
    PlayerPoseDelta = 20,
    PlayerState = 20, // alias kept for backwards readability
    WorldEvent = 21,
    EnemyBatchDelta = 22,
    MountStateDelta = 23,
    CombatEventRpc = 24,
    StoryProgressDelta = 25,
    EncounterSync = 26,
    CutsceneSync = 27,
    WarpCommand = 28,
    ReviveEvent = 29,

    // Config, Loadout & Save Snapshot Sync
    GameplayConfigSync = 30,
    SaveProgressFlag = 31,
    GuestLoadoutSync = 32,
    SaveSnapshotMeta = 35,
    SaveSnapshotChunk = 36,
    SaveSnapshotAck = 37,

    Disconnect = 99,
};

inline ChannelLane LaneForPacketType(PacketType type) {
    switch (type) {
        case PacketType::PlayerPoseDelta:
        case PacketType::MountStateDelta:
        case PacketType::ClockSyncReq:
        case PacketType::ClockSyncResp:
        case PacketType::Ping:
        case PacketType::Pong:
            return ChannelLane::UnreliableLatest;
        case PacketType::EnemyBatchDelta:
        case PacketType::FecParity:
            return ChannelLane::UnreliableDelta;
        case PacketType::SaveSnapshotChunk:
            return ChannelLane::ReliableBulk;
        default:
            return ChannelLane::ReliableOrdered;
    }
}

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
    uint8_t mirror_story_progress = 1;
    uint8_t preserve_guest_loadout = 1;
    uint8_t sync_cutscene_ff = 1;
    float enemy_hp_scale = 1.5f;
    uint32_t reserved = 0;
};

struct ClockSyncPayload {
    uint64_t t1_client_send_us = 0;
    uint64_t t2_server_recv_us = 0;
    uint64_t t3_server_send_us = 0;
    uint32_t sequence = 0;
    uint32_t reserved = 0;
};
#pragma pack(pop)

static_assert(sizeof(PacketHeader) == 16, "PacketHeader must be 16 bytes");
static_assert(sizeof(GameplayRulesPayload) == 16, "GameplayRulesPayload must be 16 bytes");
static_assert(sizeof(ClockSyncPayload) == 32, "ClockSyncPayload must be 32 bytes");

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
