#pragma once

#include "../net/adaptive_sync.h"

#include <cstdint>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gotcoop {

#pragma pack(push, 1)
struct CombatEventRpcPayload {
    uint32_t event_id = 0;
    uint32_t enemy_net_id = 0;
    float damage = 0.0f;
    float stagger_damage = 0.0f;
    uint8_t parry_interrupt = 0;
    uint8_t is_assassination = 0;
    uint8_t attacker_is_guest = 0;
    uint8_t is_friendly_target = 0;
};
#pragma pack(pop)

struct SyncedEnemyState {
    EnemySnapshot snapshot{};
    float base_max_hp = 100.0f;
    float host_threat = 0.0f;
    float guest_threat = 0.0f;
    bool hp_scaled = false;
};

// Hybrid Favor-the-Player Combat Authority:
// - Host owns AI, aggro target selection, true HP/death, and enemy_hp_scale.
// - Guest executes local 0ms parry/dodge/hit detection and sends deduplicated CombatEventRpc.
// - Friendly fire is strictly suppressed when friendly_fire == false.
class CombatAuthority {
public:
    static constexpr size_t kDedupWindowSize = 128;
    static constexpr float kMaxHitDamageSanity = 2500.0f;

    void Configure(bool is_host, bool friendly_fire, float enemy_hp_scale);

    // Host registers or refreshes an authoritative enemy snapshot (auto-applies enemy_hp_scale once).
    void UpsertHostEnemy(const EnemySnapshot& base_enemy);

    // Validates and applies a local or remote CombatEventRpc.
    // Returns true if accepted & mutated authoritative state (should broadcast delta).
    bool ProcessCombatEvent(const CombatEventRpcPayload& rpc, const Vec3& host_pos, const Vec3& guest_pos);

    // Computes dynamic aggro target between Host (0) and Guest (1) for every living enemy.
    void UpdateAggro(const Vec3& host_pos, const Vec3& guest_pos, float dt_sec);

    // Guest applies authoritative Host batch updates.
    void ApplyAuthoritativeBatch(const std::vector<EnemySnapshot>& batch);

    std::vector<EnemySnapshot> GetSnapshots() const;
    bool FindEnemy(uint32_t net_id, EnemySnapshot& out) const;
    uint32_t NextLocalEventId() { return ++next_event_id_; }
    uint64_t DroppedDuplicates() const { return dropped_duplicates_; }
    uint64_t BlockedFriendlyFire() const { return blocked_friendly_fire_; }
    void Clear();

private:
    bool RecordAndCheckDuplicate(uint32_t event_id);

    bool is_host_ = true;
    bool friendly_fire_ = false;
    float enemy_hp_scale_ = 1.5f;

    std::unordered_map<uint32_t, SyncedEnemyState> enemies_;
    std::deque<uint32_t> dedup_order_;
    std::unordered_set<uint32_t> dedup_set_;
    uint32_t next_event_id_ = 0;
    uint64_t dropped_duplicates_ = 0;
    uint64_t blocked_friendly_fire_ = 0;
};

} // namespace gotcoop
