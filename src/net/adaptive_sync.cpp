#include "adaptive_sync.h"
#include "bit_packer.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace gotcoop {

// --- ClockSynchronizer ---

void ClockSynchronizer::RecordSample(uint64_t t1, uint64_t t2, uint64_t t3, uint64_t t4) {
    if (t4 < t1 || t3 < t2) return;
    const uint64_t total_span = t4 - t1;
    const uint64_t server_proc = t3 - t2;
    const uint64_t rtt_us = (total_span > server_proc) ? (total_span - server_proc) : 0;
    const int64_t offset_us = (static_cast<int64_t>(t2 - t1) + static_cast<int64_t>(t3 - t4)) / 2;

    samples_.push_back({offset_us, rtt_us});
    while (samples_.size() > 9) {
        samples_.pop_front();
    }
    last_rtt_us_ = rtt_us;

    std::vector<int64_t> offsets;
    offsets.reserve(samples_.size());
    for (const auto& s : samples_) offsets.push_back(s.offset_us);
    std::sort(offsets.begin(), offsets.end());
    const int64_t median = offsets[offsets.size() / 2];

    if (samples_.size() == 1 || std::llabs(median - smooth_offset_us_) > 250000LL) {
        smooth_offset_us_ = median; // initial snap or large clock jump (>250ms)
    } else {
        // Smooth slew limit (<= 10% per sample) to avoid timeline jerks
        const int64_t diff = median - smooth_offset_us_;
        smooth_offset_us_ += diff / 8;
    }
}

void ClockSynchronizer::Reset() {
    samples_.clear();
    smooth_offset_us_ = 0;
    last_rtt_us_ = 0;
}

// --- AdaptiveRateController ---

float AdaptiveRateController::UpdateAndGetTargetHz(
    float distance_meters,
    bool in_combat_or_duel,
    bool mounted,
    float packet_loss_pct,
    float jitter_ms,
    float dt_sec) {
    float desired_hz = 30.0f;
    if (in_combat_or_duel || distance_meters < 35.0f) {
        desired_hz = 60.0f;
    } else if (mounted || distance_meters <= 120.0f) {
        desired_hz = 30.0f;
    } else {
        desired_hz = 12.0f;
    }

    const bool bad_net = (packet_loss_pct > 2.0f) || (jitter_ms > 35.0f);
    if (bad_net) {
        congested_ = true;
        congestion_hold_sec_ = 2.0f;
    } else if (congestion_hold_sec_ > 0.0f) {
        congestion_hold_sec_ = std::max(0.0f, congestion_hold_sec_ - dt_sec);
        if (congestion_hold_sec_ <= 0.0f && packet_loss_pct < 1.0f && jitter_ms < 20.0f) {
            congested_ = false;
        }
    }

    if (congested_) {
        const float factor = (packet_loss_pct > 8.0f) ? 0.5f : 0.7f;
        desired_hz = std::max(10.0f, desired_hz * factor);
    }

    // Hysteresis smoothing so tick rate ramps gracefully
    const float alpha = std::clamp(dt_sec * 4.0f, 0.05f, 1.0f);
    current_hz_ += (desired_hz - current_hz_) * alpha;
    current_hz_ = std::clamp(current_hz_, 10.0f, 60.0f);
    return current_hz_;
}

void AdaptiveRateController::Reset() {
    current_hz_ = 30.0f;
    congestion_hold_sec_ = 0.0f;
    congested_ = false;
}

// --- PoseInterpolator ---

Vec3 PoseInterpolator::EvalHermite(const Vec3& p0, const Vec3& v0, const Vec3& p1, const Vec3& v1, float t, float dt_sec) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
    const float h10 = t3 - 2.0f * t2 + t;
    const float h01 = -2.0f * t3 + 3.0f * t2;
    const float h11 = t3 - t2;
    return {
        h00 * p0.x + h10 * (v0.x * dt_sec) + h01 * p1.x + h11 * (v1.x * dt_sec),
        h00 * p0.y + h10 * (v0.y * dt_sec) + h01 * p1.y + h11 * (v1.y * dt_sec),
        h00 * p0.z + h10 * (v0.z * dt_sec) + h01 * p1.z + h11 * (v1.z * dt_sec),
    };
}

Quat PoseInterpolator::SlerpQuat(const Quat& a, const Quat& b_in, float t) {
    Quat b = b_in;
    float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dot < 0.0f) {
        dot = -dot;
        b.x = -b.x; b.y = -b.y; b.z = -b.z; b.w = -b.w;
    }
    Quat out{};
    if (dot > 0.9995f) {
        out = {
            a.x + t * (b.x - a.x),
            a.y + t * (b.y - a.y),
            a.z + t * (b.z - a.z),
            a.w + t * (b.w - a.w),
        };
    } else {
        const float theta_0 = std::acos(std::clamp(dot, -1.0f, 1.0f));
        const float theta = theta_0 * t;
        const float sin_t0 = std::sin(theta_0);
        const float s0 = std::cos(theta) - dot * std::sin(theta) / sin_t0;
        const float s1 = std::sin(theta) / sin_t0;
        out = {
            s0 * a.x + s1 * b.x,
            s0 * a.y + s1 * b.y,
            s0 * a.z + s1 * b.z,
            s0 * a.w + s1 * b.w,
        };
    }
    const float len = std::sqrt(out.x * out.x + out.y * out.y + out.z * out.z + out.w * out.w);
    if (len > 1e-6f) {
        out.x /= len; out.y /= len; out.z /= len; out.w /= len;
    }
    return out;
}

void PoseInterpolator::PushSnapshot(const PlayerPoseState& pose, uint64_t local_recv_us) {
    const uint64_t ts = (pose.timestamp_us != 0) ? pose.timestamp_us : local_recv_us;
    if (!buffer_.empty() && ts <= buffer_.back().time_us) {
        // Ignore stale out-of-order snapshot
        return;
    }
    buffer_.push_back({pose, ts});
    while (buffer_.size() > 32) {
        buffer_.pop_front();
    }
}

bool PoseInterpolator::SampleInterpolated(
    uint64_t render_now_us,
    uint32_t rtt_ms,
    float jitter_ms,
    float dt_sec,
    PlayerPoseState& out_pose) {
    if (buffer_.empty()) return false;

    const float target_delay_ms = std::clamp(rtt_ms * 0.5f + jitter_ms * 2.5f, 25.0f, 180.0f);
    const uint64_t target_delay_us = static_cast<uint64_t>(target_delay_ms * 1000.0f);
    interp_delay_us_ = static_cast<uint64_t>(interp_delay_us_ * 0.9 + target_delay_us * 0.1);

    const uint64_t target_time = (render_now_us > interp_delay_us_) ? (render_now_us - interp_delay_us_) : 0;
    Vec3 raw_pos{};
    if (buffer_.size() == 1 || target_time <= buffer_.front().time_us) {
        out_pose = buffer_.front().pose;
        raw_pos = out_pose.position;
    } else if (target_time >= buffer_.back().time_us) {
        // Capped 100ms velocity dead-reckoning on packet drop
        const auto& latest = buffer_.back();
        const float extrap_sec = std::min(0.100f, static_cast<float>(target_time - latest.time_us) * 1e-6f);
        out_pose = latest.pose;
        raw_pos = {
            latest.pose.position.x + latest.pose.velocity.x * extrap_sec,
            latest.pose.position.y + latest.pose.velocity.y * extrap_sec,
            latest.pose.position.z + latest.pose.velocity.z * extrap_sec,
        };
    } else {
        size_t i = 0;
        while (i + 1 < buffer_.size() && buffer_[i + 1].time_us < target_time) {
            ++i;
        }
        const auto& a = buffer_[i];
        const auto& b = buffer_[i + 1];
        const float span_sec = std::max(1e-5f, static_cast<float>(b.time_us - a.time_us) * 1e-6f);
        const float t = std::clamp(static_cast<float>(target_time - a.time_us) * 1e-6f / span_sec, 0.0f, 1.0f);
        out_pose = (t < 0.5f) ? a.pose : b.pose;
        raw_pos = EvalHermite(a.pose.position, a.pose.velocity, b.pose.position, b.pose.velocity, t, span_sec);
        out_pose.rotation = SlerpQuat(a.pose.rotation, b.pose.rotation, t);
        out_pose.velocity = {
            a.pose.velocity.x + (b.pose.velocity.x - a.pose.velocity.x) * t,
            a.pose.velocity.y + (b.pose.velocity.y - a.pose.velocity.y) * t,
            a.pose.velocity.z + (b.pose.velocity.z - a.pose.velocity.z) * t,
        };
        out_pose.hp = a.pose.hp + (b.pose.hp - a.pose.hp) * t;
    }

    // Exponential spring error-blending to absorb large corrections without snapping
    if (!has_last_output_) {
        has_last_output_ = true;
        blend_error_ = {};
        last_pos_ = raw_pos;
    } else {
        const float dx = raw_pos.x - last_pos_.x;
        const float dy = raw_pos.y - last_pos_.y;
        const float dz = raw_pos.z - last_pos_.z;
        const float jump_sq = dx * dx + dy * dy + dz * dz;
        if (jump_sq > 100.0f) {
            // Teleport (>10m): snap immediately
            blend_error_ = {};
        } else {
            const float decay = std::exp(-12.0f * std::clamp(dt_sec, 0.0f, 0.1f));
            blend_error_.x *= decay;
            blend_error_.y *= decay;
            blend_error_.z *= decay;
        }
        last_pos_ = {raw_pos.x + blend_error_.x, raw_pos.y + blend_error_.y, raw_pos.z + blend_error_.z};
    }
    out_pose.position = last_pos_;
    return true;
}

void PoseInterpolator::Reset() {
    buffer_.clear();
    interp_delay_us_ = 50000;
    has_last_output_ = false;
    last_pos_ = {};
    blend_error_ = {};
}

// --- SnapshotDeltaCodec ---

std::vector<uint8_t> SnapshotDeltaCodec::EncodePlayerPose(const PlayerPoseState& cur, const PlayerPoseState* base) {
    BitWriter bw(96);
    uint8_t dirty = 0xFFu;
    if (base) {
        dirty = 0;
        if (std::fabs(cur.position.x - base->position.x) > 0.001f ||
            std::fabs(cur.position.y - base->position.y) > 0.001f ||
            std::fabs(cur.position.z - base->position.z) > 0.001f) dirty |= 1u << 0;
        if (std::fabs(cur.velocity.x - base->velocity.x) > 0.02f ||
            std::fabs(cur.velocity.y - base->velocity.y) > 0.02f ||
            std::fabs(cur.velocity.z - base->velocity.z) > 0.02f) dirty |= 1u << 1;
        if (std::fabs(cur.rotation.x - base->rotation.x) > 0.001f ||
            std::fabs(cur.rotation.y - base->rotation.y) > 0.001f ||
            std::fabs(cur.rotation.z - base->rotation.z) > 0.001f ||
            std::fabs(cur.rotation.w - base->rotation.w) > 0.001f) dirty |= 1u << 2;
        if (std::fabs(cur.hp - base->hp) > 0.1f || std::fabs(cur.max_hp - base->max_hp) > 0.1f ||
            std::fabs(cur.resolve - base->resolve) > 0.05f) dirty |= 1u << 3;
        if (cur.anim_state_id != base->anim_state_id || cur.stance != base->stance) dirty |= 1u << 4;
        if (cur.flags != base->flags || cur.island_id != base->island_id) dirty |= 1u << 5;
    }

    bw.WriteU8(dirty);
    bw.WriteU32(cur.seq);
    bw.WriteU32(static_cast<uint32_t>(cur.timestamp_us & 0xFFFFFFFFULL));
    bw.WriteU32(static_cast<uint32_t>((cur.timestamp_us >> 32) & 0xFFFFFFFFULL));
    if (dirty & (1u << 0)) {
        bw.WriteQuantizedPosMm(cur.position.x, 24);
        bw.WriteQuantizedPosMm(cur.position.y, 24);
        bw.WriteQuantizedPosMm(cur.position.z, 24);
    }
    if (dirty & (1u << 1)) {
        bw.WriteQuantizedFloat(cur.velocity.x, -40.0f, 40.0f, 12);
        bw.WriteQuantizedFloat(cur.velocity.y, -40.0f, 40.0f, 12);
        bw.WriteQuantizedFloat(cur.velocity.z, -40.0f, 40.0f, 12);
    }
    if (dirty & (1u << 2)) {
        bw.WriteSmallestThreeQuat(cur.rotation.x, cur.rotation.y, cur.rotation.z, cur.rotation.w);
    }
    if (dirty & (1u << 3)) {
        bw.WriteQuantizedFloat(cur.hp, 0.0f, 1000.0f, 12);
        bw.WriteQuantizedFloat(cur.max_hp, 1.0f, 1000.0f, 12);
        bw.WriteQuantizedFloat(cur.resolve, 0.0f, 12.0f, 8);
    }
    if (dirty & (1u << 4)) {
        bw.WriteU16(cur.anim_state_id);
        bw.WriteBits(cur.stance, 4);
    }
    if (dirty & (1u << 5)) {
        bw.WriteU16(cur.flags);
        bw.WriteBits(cur.island_id, 4);
    }
    return bw.Finish();
}

bool SnapshotDeltaCodec::DecodePlayerPose(const uint8_t* data, size_t size, const PlayerPoseState* base, PlayerPoseState& out) {
    if (!data || size < 9) return false;
    out = base ? *base : PlayerPoseState{};
    BitReader br(data, size);
    uint8_t dirty = 0;
    uint32_t ts_lo = 0, ts_hi = 0;
    if (!br.ReadU8(dirty) || !br.ReadU32(out.seq) || !br.ReadU32(ts_lo) || !br.ReadU32(ts_hi)) return false;
    out.timestamp_us = (static_cast<uint64_t>(ts_hi) << 32) | ts_lo;

    if (dirty & (1u << 0)) {
        if (!br.ReadQuantizedPosMm(24, out.position.x) ||
            !br.ReadQuantizedPosMm(24, out.position.y) ||
            !br.ReadQuantizedPosMm(24, out.position.z)) return false;
    }
    if (dirty & (1u << 1)) {
        if (!br.ReadQuantizedFloat(-40.0f, 40.0f, 12, out.velocity.x) ||
            !br.ReadQuantizedFloat(-40.0f, 40.0f, 12, out.velocity.y) ||
            !br.ReadQuantizedFloat(-40.0f, 40.0f, 12, out.velocity.z)) return false;
    }
    if (dirty & (1u << 2)) {
        if (!br.ReadSmallestThreeQuat(out.rotation.x, out.rotation.y, out.rotation.z, out.rotation.w)) return false;
    }
    if (dirty & (1u << 3)) {
        if (!br.ReadQuantizedFloat(0.0f, 1000.0f, 12, out.hp) ||
            !br.ReadQuantizedFloat(1.0f, 1000.0f, 12, out.max_hp) ||
            !br.ReadQuantizedFloat(0.0f, 12.0f, 8, out.resolve)) return false;
    }
    if (dirty & (1u << 4)) {
        uint32_t stance = 0;
        if (!br.ReadU16(out.anim_state_id) || !br.ReadBits(4, stance)) return false;
        out.stance = static_cast<uint8_t>(stance);
    }
    if (dirty & (1u << 5)) {
        uint32_t island = 0;
        if (!br.ReadU16(out.flags) || !br.ReadBits(4, island)) return false;
        out.island_id = static_cast<uint8_t>(island);
    }
    return true;
}

std::vector<uint8_t> SnapshotDeltaCodec::EncodeEnemyBatch(const std::vector<EnemySnapshot>& enemies) {
    const uint16_t count = static_cast<uint16_t>(std::min<size_t>(enemies.size(), 64));
    BitWriter bw(16 + count * 20);
    bw.WriteU16(count);
    for (uint16_t i = 0; i < count; ++i) {
        const auto& e = enemies[i];
        bw.WriteU32(e.net_id);
        bw.WriteU16(e.archetype_id);
        bw.WriteQuantizedPosMm(e.position.x, 24);
        bw.WriteQuantizedPosMm(e.position.y, 24);
        bw.WriteQuantizedPosMm(e.position.z, 24);
        bw.WriteQuantizedFloat(e.yaw, -3.1415927f, 3.1415927f, 12);
        bw.WriteQuantizedFloat(e.hp, 0.0f, 5000.0f, 14);
        bw.WriteQuantizedFloat(e.max_hp, 1.0f, 5000.0f, 14);
        bw.WriteQuantizedFloat(e.stagger, 0.0f, 100.0f, 8);
        bw.WriteBits(e.ai_state, 4);
        bw.WriteBits(e.target_peer, 2);
    }
    return bw.Finish();
}

bool SnapshotDeltaCodec::DecodeEnemyBatch(const uint8_t* data, size_t size, std::vector<EnemySnapshot>& out) {
    out.clear();
    if (!data || size < 2) return false;
    BitReader br(data, size);
    uint16_t count = 0;
    if (!br.ReadU16(count) || count > 64) return false;
    out.reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        EnemySnapshot e{};
        uint32_t ai = 0, tgt = 0;
        if (!br.ReadU32(e.net_id) || !br.ReadU16(e.archetype_id) ||
            !br.ReadQuantizedPosMm(24, e.position.x) ||
            !br.ReadQuantizedPosMm(24, e.position.y) ||
            !br.ReadQuantizedPosMm(24, e.position.z) ||
            !br.ReadQuantizedFloat(-3.1415927f, 3.1415927f, 12, e.yaw) ||
            !br.ReadQuantizedFloat(0.0f, 5000.0f, 14, e.hp) ||
            !br.ReadQuantizedFloat(1.0f, 5000.0f, 14, e.max_hp) ||
            !br.ReadQuantizedFloat(0.0f, 100.0f, 8, e.stagger) ||
            !br.ReadBits(4, ai) || !br.ReadBits(2, tgt)) {
            return false;
        }
        e.ai_state = static_cast<uint8_t>(ai);
        e.target_peer = static_cast<uint8_t>(tgt);
        out.push_back(e);
    }
    return true;
}

} // namespace gotcoop
