#pragma once

#include <cstdint>
#include <deque>
#include <vector>

namespace gotcoop {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Quat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

enum PlayerPoseFlags : uint16_t {
    kPoseFlagInCombat   = 1u << 0,
    kPoseFlagMounted    = 1u << 1,
    kPoseFlagDowned     = 1u << 2,
    kPoseFlagInDuel     = 1u << 3,
    kPoseFlagInStandoff = 1u << 4,
    kPoseFlagInCutscene = 1u << 5,
    kPoseFlagCrouching  = 1u << 6,
    kPoseFlagBlocking   = 1u << 7,
};

struct PlayerPoseState {
    uint32_t seq = 0;
    uint64_t timestamp_us = 0;
    Vec3 position{};
    Vec3 velocity{};
    Quat rotation{};
    float hp = 100.0f;
    float max_hp = 100.0f;
    float resolve = 3.0f;
    uint16_t anim_state_id = 0;
    uint8_t stance = 0;       // 0=Stone, 1=Water, 2=Wind, 3=Moon
    uint8_t island_id = 0;    // 0=Izuhara, 1=Toyotama, 2=Kamiagata, 3=Iki
    uint16_t flags = 0;
};

struct EnemySnapshot {
    uint32_t net_id = 0;
    uint16_t archetype_id = 0;
    Vec3 position{};
    float yaw = 0.0f;
    float hp = 100.0f;
    float max_hp = 100.0f;
    float stagger = 0.0f;
    uint8_t ai_state = 0;     // 0=Idle, 1=Alert, 2=Combat, 3=Staggered, 4=Dead
    uint8_t target_peer = 0;  // 0=Host, 1=Guest
};

// NTP-style 4-timestamp clock synchronizer with median-of-9 filter & smooth slew limiting.
class ClockSynchronizer {
public:
    void RecordSample(uint64_t t1_client_send_us, uint64_t t2_host_recv_us, uint64_t t3_host_send_us, uint64_t t4_client_recv_us);
    int64_t GetOffsetUs() const { return smooth_offset_us_; }
    int32_t GetOffsetMs() const { return static_cast<int32_t>(smooth_offset_us_ / 1000); }
    uint32_t GetLastRttMs() const { return static_cast<uint32_t>(last_rtt_us_ / 1000); }
    bool HasSync() const { return !samples_.empty(); }
    void Reset();

private:
    struct Sample {
        int64_t offset_us = 0;
        uint64_t rtt_us = 0;
    };
    std::deque<Sample> samples_;
    int64_t smooth_offset_us_ = 0;
    uint64_t last_rtt_us_ = 0;
};

// Dynamic tick-rate controller (60 Hz combat/duel, 30 Hz roam/mount, 12 Hz idle/distant)
// with congestion backoff under packet loss > 2% or high jitter.
class AdaptiveRateController {
public:
    float UpdateAndGetTargetHz(
        float distance_meters,
        bool in_combat_or_duel,
        bool mounted,
        float packet_loss_pct,
        float jitter_ms,
        float dt_sec);

    float CurrentHz() const { return current_hz_; }
    float CurrentIntervalMs() const { return 1000.0f / (current_hz_ > 1.0f ? current_hz_ : 1.0f); }
    bool IsCongested() const { return congested_; }
    void Reset();

private:
    float current_hz_ = 30.0f;
    float congestion_hold_sec_ = 0.0f;
    bool congested_ = false;
};

// Adaptive jitter-buffered pose interpolator with cubic Hermite spline evaluation,
// capped 100ms velocity dead-reckoning on packet drop, and exponential spring error-blending.
class PoseInterpolator {
public:
    void PushSnapshot(const PlayerPoseState& pose, uint64_t local_recv_us);
    bool SampleInterpolated(
        uint64_t render_now_us,
        uint32_t rtt_ms,
        float jitter_ms,
        float dt_sec,
        PlayerPoseState& out_pose);

    uint32_t GetCurrentInterpDelayMs() const { return static_cast<uint32_t>(interp_delay_us_ / 1000); }
    void Reset();

private:
    struct Entry {
        PlayerPoseState pose;
        uint64_t time_us = 0;
    };
    static Vec3 EvalHermite(const Vec3& p0, const Vec3& v0, const Vec3& p1, const Vec3& v1, float t, float dt_sec);
    static Quat SlerpQuat(const Quat& a, const Quat& b, float t);

    std::deque<Entry> buffer_;
    uint64_t interp_delay_us_ = 50000;
    bool has_last_output_ = false;
    Vec3 last_pos_{};
    Vec3 blend_error_{};
};

// Bit-packed delta codec for PlayerPoseState and EnemySnapshot batches.
class SnapshotDeltaCodec {
public:
    static std::vector<uint8_t> EncodePlayerPose(const PlayerPoseState& cur, const PlayerPoseState* baseline);
    static bool DecodePlayerPose(const uint8_t* data, size_t size, const PlayerPoseState* baseline, PlayerPoseState& out);

    static std::vector<uint8_t> EncodeEnemyBatch(const std::vector<EnemySnapshot>& enemies);
    static bool DecodeEnemyBatch(const uint8_t* data, size_t size, std::vector<EnemySnapshot>& out);
};

} // namespace gotcoop
