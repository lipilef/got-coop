#include "combat_authority.h"

#include <algorithm>
#include <cmath>

namespace gotcoop {

namespace {

float Dist3D(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

} // namespace

void CombatAuthority::Configure(bool is_host, bool friendly_fire, float enemy_hp_scale) {
    is_host_ = is_host;
    friendly_fire_ = friendly_fire;
    enemy_hp_scale_ = std::clamp(enemy_hp_scale, 0.5f, 5.0f);
}

bool CombatAuthority::RecordAndCheckDuplicate(uint32_t event_id) {
    if (dedup_set_.find(event_id) != dedup_set_.end()) {
        ++dropped_duplicates_;
        return true;
    }
    dedup_set_.insert(event_id);
    dedup_order_.push_back(event_id);
    while (dedup_order_.size() > kDedupWindowSize) {
        dedup_set_.erase(dedup_order_.front());
        dedup_order_.pop_front();
    }
    return false;
}

void CombatAuthority::UpsertHostEnemy(const EnemySnapshot& base_enemy) {
    auto& st = enemies_[base_enemy.net_id];
    if (!st.hp_scaled) {
        st.base_max_hp = std::max(1.0f, base_enemy.max_hp);
        st.snapshot = base_enemy;
        st.snapshot.max_hp = st.base_max_hp * enemy_hp_scale_;
        st.snapshot.hp = std::clamp(base_enemy.hp * enemy_hp_scale_, 0.0f, st.snapshot.max_hp);
        st.hp_scaled = true;
    } else {
        st.snapshot.position = base_enemy.position;
        st.snapshot.yaw = base_enemy.yaw;
        st.snapshot.archetype_id = base_enemy.archetype_id;
        if (st.snapshot.hp > 0.0f) {
            st.snapshot.ai_state = base_enemy.ai_state;
        }
    }
}

bool CombatAuthority::ProcessCombatEvent(const CombatEventRpcPayload& rpc, const Vec3& /*host_pos*/, const Vec3& /*guest_pos*/) {
    if (rpc.is_friendly_target && !friendly_fire_) {
        ++blocked_friendly_fire_;
        return false;
    }
    if (RecordAndCheckDuplicate(rpc.event_id)) {
        return false;
    }
    if (!is_host_) {
        return false;
    }

    auto it = enemies_.find(rpc.enemy_net_id);
    if (it == enemies_.end()) return false;
    SyncedEnemyState& st = it->second;
    if (st.snapshot.ai_state == 4 /* Dead */ || st.snapshot.hp <= 0.0f) {
        return false;
    }

    const float dmg = rpc.is_assassination
        ? st.snapshot.hp
        : std::clamp(rpc.damage, 0.0f, kMaxHitDamageSanity);
    const float stag = std::clamp(rpc.stagger_damage, 0.0f, 100.0f);

    st.snapshot.hp = std::max(0.0f, st.snapshot.hp - dmg);
    st.snapshot.stagger = std::min(100.0f, st.snapshot.stagger + stag);

    const float threat_gain = dmg * 1.2f + stag * 0.8f + (rpc.parry_interrupt ? 40.0f : 0.0f);
    if (rpc.attacker_is_guest) {
        st.guest_threat += threat_gain;
    } else {
        st.host_threat += threat_gain;
    }

    if (rpc.parry_interrupt || st.snapshot.stagger >= 100.0f) {
        st.snapshot.ai_state = 3; // Staggered
    }
    if (st.snapshot.hp <= 0.0f) {
        st.snapshot.hp = 0.0f;
        st.snapshot.ai_state = 4; // Dead
    }
    return true;
}

void CombatAuthority::UpdateAggro(const Vec3& host_pos, const Vec3& guest_pos, float dt_sec) {
    if (!is_host_) return;
    const float decay = std::exp(-0.35f * std::max(0.0f, dt_sec));
    for (auto& kv : enemies_) {
        auto& st = kv.second;
        if (st.snapshot.ai_state == 4) continue;
        st.host_threat *= decay;
        st.guest_threat *= decay;
        const float d_host = Dist3D(st.snapshot.position, host_pos);
        const float d_guest = Dist3D(st.snapshot.position, guest_pos);
        const float host_score = st.host_threat + std::max(0.0f, 30.0f - d_host) * 2.0f;
        const float guest_score = st.guest_threat + std::max(0.0f, 30.0f - d_guest) * 2.0f;
        st.snapshot.target_peer = (guest_score > host_score + 10.0f) ? 1 : 0;
    }
}

void CombatAuthority::ApplyAuthoritativeBatch(const std::vector<EnemySnapshot>& batch) {
    for (const auto& e : batch) {
        auto& st = enemies_[e.net_id];
        st.snapshot = e;
        st.hp_scaled = true;
    }
}

std::vector<EnemySnapshot> CombatAuthority::GetSnapshots() const {
    std::vector<EnemySnapshot> out;
    out.reserve(enemies_.size());
    for (const auto& kv : enemies_) {
        out.push_back(kv.second.snapshot);
    }
    return out;
}

bool CombatAuthority::FindEnemy(uint32_t net_id, EnemySnapshot& out) const {
    auto it = enemies_.find(net_id);
    if (it == enemies_.end()) return false;
    out = it->second.snapshot;
    return true;
}

void CombatAuthority::Clear() {
    enemies_.clear();
    dedup_order_.clear();
    dedup_set_.clear();
}

} // namespace gotcoop
