#pragma once

#include "../common/protocol.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <unordered_map>
#include <vector>

namespace gotcoop {

#pragma pack(push, 1)
struct AckFramePayload {
    uint32_t ack_seq = 0;
    uint32_t ack_bits = 0; // bit i = ack_seq - 1 - i received
};

struct FecParityHeader {
    uint32_t group_id = 0;
    uint8_t group_size = 4; // number of data packets XOR'd together
    uint8_t reserved = 0;
    uint16_t max_len = 0;
    uint32_t member_seqs[4]{};
    uint16_t member_lens[4]{};
};
#pragma pack(pop)

// Selective-ACK + Jacobson/Karels SRTT/RTTVAR/Loss estimator + reliable retransmit window
// + paced bulk queue + lightweight XOR FEC (N=4 data -> 1 parity, recovers single drop in 0 extra RTT).
class RudpReliability {
public:
    static constexpr size_t kFecGroupSize = 4;
    static constexpr size_t kMaxBulkBytesPerTick = 32768; // 32 KB/tick cap (~1.9 MB/s @ 60Hz)
    static constexpr uint32_t kMaxRetransmits = 12;

    struct PendingReliable {
        uint32_t seq = 0;
        PacketType type = PacketType::WorldEvent;
        std::vector<uint8_t> payload;
        uint64_t last_send_ms = 0;
        uint32_t retries = 0;
    };

    struct QueuedBulk {
        PacketType type = PacketType::SaveSnapshotChunk;
        std::vector<uint8_t> payload;
    };

    struct OutgoingPacket {
        uint32_t seq = 0;
        PacketType type = PacketType::AckFrame;
        std::vector<uint8_t> serialized;
    };

    // Tracks outgoing reliable packet awaiting selective ACK.
    void TrackReliableSent(uint32_t seq, PacketType type, const void* payload, size_t size, uint64_t now_ms);

    // Enqueues bulk data (save snapshot chunks) to be drained smoothly without starving combat traffic.
    void EnqueueBulk(PacketType type, const void* payload, size_t size);
    std::vector<QueuedBulk> DrainBulkForTick(size_t max_bytes = kMaxBulkBytesPerTick);

    // Records receipt of a remote packet sequence number for selective-ACK bitmask + loss tracking.
    void OnRemotePacketReceived(uint32_t seq);
    AckFramePayload BuildAckFrame() const;

    // Processes an incoming ACK frame from peer: removes acked reliable items, updates SRTT/jitter/loss.
    void OnAckFrameReceived(const AckFramePayload& ack, uint64_t now_ms);

    // Returns reliable packets whose adaptive RTO has expired and need retransmission.
    std::vector<PendingReliable> CollectRetransmits(uint64_t now_ms);

    // XOR FEC Sender: feeds an unreliable delta packet; returns serialized parity payload every N packets.
    bool FeedFecSend(uint32_t seq, const uint8_t* packet_bytes, size_t len, std::vector<uint8_t>& out_parity_payload);

    // XOR FEC Receiver: feeds received data packet bytes or parity payload.
    // Returns true and fills out_recovered_packet if a missing single packet was reconstructed.
    bool FeedFecRecvData(uint32_t seq, const uint8_t* packet_bytes, size_t len, std::vector<uint8_t>& out_recovered_packet);
    bool FeedFecRecvParity(const uint8_t* parity_payload, size_t parity_len, std::vector<uint8_t>& out_recovered_packet);

    void Reset();

    // Telemetry getters
    uint32_t GetSrttMs() const { return static_cast<uint32_t>(srtt_ms_ + 0.5); }
    float GetJitterMs() const { return static_cast<float>(rttvar_ms_); }
    uint32_t GetRtoMs() const;
    float GetPacketLossPct() const { return loss_pct_; }
    uint32_t GetPendingReliableBytes() const;
    uint64_t GetFecRecoveredCount() const { return fec_recovered_count_; }
    bool HasRemoteAck() const { return has_remote_seq_; }

private:
    static bool SeqGreater(uint32_t a, uint32_t b) {
        return static_cast<int32_t>(a - b) > 0;
    }

    void UpdateRttSample(double sample_ms);
    bool TryRecoverFecGroup(uint32_t group_id, std::vector<uint8_t>& out_recovered);

    struct FecRecvGroup {
        bool has_parity = false;
        FecParityHeader header{};
        std::vector<uint8_t> parity_xor;
        std::unordered_map<uint32_t, std::vector<uint8_t>> received_members;
        bool recovered_done = false;
    };

    // Outgoing reliable window
    std::unordered_map<uint32_t, PendingReliable> unacked_;
    std::deque<QueuedBulk> bulk_queue_;

    // Incoming sequence tracking (selective ACK)
    bool has_remote_seq_ = false;
    uint32_t remote_max_seq_ = 0;
    uint32_t remote_ack_bits_ = 0;

    // SRTT / RTTVAR (RFC 6298) & loss window
    bool has_rtt_ = false;
    double srtt_ms_ = 40.0;
    double rttvar_ms_ = 10.0;
    uint32_t window_acked_ = 0;
    uint32_t window_lost_ = 0;
    float loss_pct_ = 0.0f;

    // FEC sender state
    uint32_t fec_next_group_id_ = 1;
    size_t fec_send_count_ = 0;
    FecParityHeader fec_send_hdr_{};
    std::vector<uint8_t> fec_send_xor_;

    // FEC receiver cache (bounded sliding window)
    std::unordered_map<uint32_t, std::vector<uint8_t>> fec_recent_data_;
    std::deque<uint32_t> fec_recent_order_;
    std::unordered_map<uint32_t, FecRecvGroup> fec_groups_;
    uint64_t fec_recovered_count_ = 0;
};

} // namespace gotcoop
