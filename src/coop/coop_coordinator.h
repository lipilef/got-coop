#pragma once

#include "combat_authority.h"
#include "encounter_director.h"
#include "engine_adapter.h"
#include "../common/config.h"
#include "../common/overlay_shm.h"
#include "../common/spsc_ring.h"
#include "../net/adaptive_sync.h"
#include "../net/transport.h"
#include "../story/guest_loadout_sidecar.h"
#include "../story/save_snapshot_sync.h"
#include "../story/story_progress_replicator.h"

#include <cstdint>
#include <string>

namespace gotcoop {

struct OutboundNetMsg {
    PacketType type = PacketType::PlayerPoseDelta;
    ChannelLane lane = ChannelLane::UnreliableLatest;
    std::vector<uint8_t> payload;
};

// Coordinates final-milestone Story Mode co-op:
// - Adaptive Sync v2 (clock sync, dynamic 60/30/12 Hz, Hermite interpolation, delta snapshots)
// - Host Save-Snapshot on join + Live StoryProgressDelta + Guest Personal Loadout Sidecar
// - Hybrid Favor-the-Player Combat Authority & Seamless Encounter Director
// - Lock-free SPSC queues + Shared Memory Overlay publisher (0% DLSS-G/FSR3 conflict)
class CoopCoordinator {
public:
    CoopCoordinator() = default;

    void Initialize(const CoopConfig& cfg, IGameEngineAdapter* adapter, const std::wstring& save_root, uint32_t game_pid);
    void ApplyConfig(const CoopConfig& cfg);
    void Shutdown();

    // Called from SessionManager loop every frame/tick with delta time and live transport stats.
    void Tick(float dt_sec, uint64_t now_us, const TransportStats& stats, bool is_connected, ITransport& transport);

    // Dispatches incoming gameplay/story/sync packets.
    bool HandlePacket(const PacketHeader& hdr, const uint8_t* payload, uint64_t now_us, ITransport& transport);

    // Triggered on peer connect, manual "Sync Story Now", or F5 Warp-to-Host.
    void TriggerSaveSnapshotSend(ITransport& transport);
    void RequestWarpToHost(ITransport& transport);
    void ToggleTelemetryHud();

    // Exposes core subsystems for diagnostics and testing.
    const StoryProgressReplicator& Story() const { return story_; }
    const GuestLoadoutProfile& GuestLoadout() const { return guest_loadout_; }
    const CombatAuthority& Combat() const { return combat_; }
    const EncounterDirector& Encounters() const { return encounters_; }
    const ClockSynchronizer& Clock() const { return clock_; }
    const AdaptiveRateController& RateCtrl() const { return rate_ctrl_; }
    uint8_t SnapshotSyncPercent() const { return snapshot_recv_.ProgressPercent(); }

private:
    void PublishOverlayState(const TransportStats& stats, bool is_connected, float dist_m);
    void PollHotkeys(ITransport& transport);

    CoopConfig cfg_{};
    IGameEngineAdapter* adapter_ = nullptr;
    std::wstring save_root_;
    bool is_host_ = true;
    bool initialized_ = false;
    bool telemetry_visible_ = true;

    ClockSynchronizer clock_;
    AdaptiveRateController rate_ctrl_;
    PoseInterpolator partner_interp_;
    SaveSnapshotPacker snapshot_packer_;
    SaveSnapshotReceiver snapshot_recv_;
    GuestLoadoutProfile guest_loadout_{};
    StoryProgressReplicator story_;
    CombatAuthority combat_;
    EncounterDirector encounters_;
    OverlayShmWriter overlay_writer_;

    PlayerPoseState local_pose_{};
    PlayerPoseState partner_pose_{};
    PlayerPoseState last_sent_pose_{};
    bool has_last_sent_pose_ = false;
    bool has_partner_pose_ = false;

    uint32_t next_snapshot_id_ = 1;
    uint32_t pose_seq_ = 1;
    uint64_t last_pose_send_us_ = 0;
    uint64_t last_clock_sync_us_ = 0;
    uint64_t last_overlay_pub_us_ = 0;
    uint64_t last_enemy_send_us_ = 0;
    uint8_t last_story_sync_pct_ = 0;

    bool prev_f5_ = false;
    bool prev_f8_ = false;
    bool prev_f9_ = false;
    bool prev_ff_active_ = false;

    float rtt_history_[kOverlayRttHistorySize]{};
    float jitter_history_[kOverlayRttHistorySize]{};
    uint16_t history_count_ = 0;
    uint16_t history_head_ = 0;
    uint64_t last_hist_sample_us_ = 0;

    SpscRingBuffer<OutboundNetMsg, 64> outbound_queue_;
};

} // namespace gotcoop
