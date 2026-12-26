#pragma once

#include "engine_adapter.h"

#include <cstdint>

namespace gotcoop {

enum class EncounterEventKind : uint8_t {
    FreeRoam = 0,
    StandoffStart = 1,
    StandoffClash = 2,
    BossDuelStart = 3,
    BossDuelEnd = 4,
    TeamWipeReload = 5,
};

enum class ReviveEventKind : uint8_t {
    PlayerDowned = 1,
    PlayerRevived = 2,
};

#pragma pack(push, 1)
struct EncounterSyncPayload {
    uint8_t kind = 0; // EncounterEventKind
    uint8_t initiator_is_guest = 0;
    uint16_t reserved = 0;
    float anchor_x = 0.0f;
    float anchor_y = 0.0f;
    float anchor_z = 0.0f;
    float anchor_yaw = 0.0f;
    float hp_scale = 1.5f;
};

struct ReviveEventPayload {
    uint8_t kind = 0; // ReviveEventKind
    uint8_t target_is_guest = 0;
    uint16_t reserved = 0;
    float bleedout_sec = 30.0f;
    float hp_ratio = 0.5f;
};

struct CutsceneSyncPayload {
    uint8_t active = 0;
    uint8_t ff_active = 0;
    uint16_t reserved = 0;
    float ff_scale = 8.0f;
    float pull_x = 0.0f;
    float pull_y = 0.0f;
    float pull_z = 0.0f;
};

struct WarpCommandPayload {
    uint8_t reason = 0; // 0=manual_f5, 1=fast_travel, 2=mission_boundary, 3=duel_pull
    uint8_t target_is_guest = 1;
    uint16_t reserved = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float yaw = 0.0f;
};
#pragma pack(pop)

// Coordinates Seamless Story Mode Encounters:
// - Legends-style Downed/Revive (30s bleed-out, 3.0m partner revive, team-wipe checkpoint reload)
// - 2v1 Boss Duels (auto-pull partner inside arena + hp scale)
// - Initiator Standoffs (partner set to protected spectator; instant 2P unlock on clash)
// - Synced Cutscenes (auto-pull + synced F6/F7 fast-forward)
// - Fast-Travel auto-pull & F5 Manual Warp-to-Host
class EncounterDirector {
public:
    static constexpr float kReviveRadiusMeters = 3.0f;
    static constexpr float kDefaultBleedoutSec = 30.0f;

    void Configure(bool is_host, bool legends_revive, bool coop_duels,
                   bool auto_pull_cutscenes, bool auto_pull_fast_travel, bool sync_cutscene_ff);

    void Tick(float dt_sec, const Vec3& host_pos, const Vec3& guest_pos,
              IGameEngineAdapter& adapter, bool& out_team_wipe);

    // Local triggers
    ReviveEventPayload MarkLocalDowned(IGameEngineAdapter& adapter);
    bool TryRevivePartner(const Vec3& local_pos, const Vec3& partner_pos, ReviveEventPayload& out_evt);

    // Incoming network handlers
    void OnEncounterSync(const EncounterSyncPayload& pkt, IGameEngineAdapter& adapter);
    void OnReviveEvent(const ReviveEventPayload& pkt, IGameEngineAdapter& adapter);
    void OnCutsceneSync(const CutsceneSyncPayload& pkt, IGameEngineAdapter& adapter);
    void OnWarpCommand(const WarpCommandPayload& pkt, IGameEngineAdapter& adapter);

    // State queries
    EncounterType ActiveEncounter() const { return active_encounter_; }
    bool IsPartnerDowned() const { return partner_downed_; }
    float PartnerBleedoutSec() const { return partner_bleedout_sec_; }
    bool IsLocalDowned() const { return local_downed_; }
    float LocalBleedoutSec() const { return local_bleedout_sec_; }
    bool IsSpectatorProtected() const { return spectator_protected_; }

private:
    bool is_host_ = true;
    bool legends_revive_ = true;
    bool coop_duels_ = true;
    bool auto_pull_cutscenes_ = true;
    bool auto_pull_fast_travel_ = true;
    bool sync_cutscene_ff_ = true;

    EncounterType active_encounter_ = EncounterType::FreeRoam;
    bool local_downed_ = false;
    float local_bleedout_sec_ = 0.0f;
    bool partner_downed_ = false;
    float partner_bleedout_sec_ = 0.0f;
    bool spectator_protected_ = false;
};

} // namespace gotcoop
