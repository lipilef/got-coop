#include "encounter_director.h"

#include <algorithm>
#include <cmath>

namespace gotcoop {

namespace {

float DistMeters(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

} // namespace

void EncounterDirector::Configure(
    bool is_host,
    bool legends_revive,
    bool coop_duels,
    bool auto_pull_cutscenes,
    bool auto_pull_fast_travel,
    bool sync_cutscene_ff) {
    is_host_ = is_host;
    legends_revive_ = legends_revive;
    coop_duels_ = coop_duels;
    auto_pull_cutscenes_ = auto_pull_cutscenes;
    auto_pull_fast_travel_ = auto_pull_fast_travel;
    sync_cutscene_ff_ = sync_cutscene_ff;
}

void EncounterDirector::Tick(
    float dt_sec,
    const Vec3& /*host_pos*/,
    const Vec3& /*guest_pos*/,
    IGameEngineAdapter& adapter,
    bool& out_team_wipe) {
    out_team_wipe = false;
    if (local_downed_) {
        local_bleedout_sec_ = std::max(0.0f, local_bleedout_sec_ - dt_sec);
    }
    if (partner_downed_) {
        partner_bleedout_sec_ = std::max(0.0f, partner_bleedout_sec_ - dt_sec);
    }
    if (!legends_revive_) return;

    const bool both_down = local_downed_ && partner_downed_;
    const bool bleedout_expired = (local_downed_ && local_bleedout_sec_ <= 0.0f) ||
                                  (partner_downed_ && partner_bleedout_sec_ <= 0.0f);
    if (is_host_ && (both_down || bleedout_expired)) {
        out_team_wipe = true;
        local_downed_ = false;
        partner_downed_ = false;
        local_bleedout_sec_ = 0.0f;
        partner_bleedout_sec_ = 0.0f;
        adapter.TriggerCheckpointReload();
    }
}

ReviveEventPayload EncounterDirector::MarkLocalDowned(IGameEngineAdapter& adapter) {
    local_downed_ = true;
    local_bleedout_sec_ = kDefaultBleedoutSec;
    if (legends_revive_) {
        adapter.SetLocalDownedState(true, kDefaultBleedoutSec);
    }
    ReviveEventPayload evt{};
    evt.kind = static_cast<uint8_t>(ReviveEventKind::PlayerDowned);
    evt.target_is_guest = is_host_ ? 0 : 1;
    evt.bleedout_sec = kDefaultBleedoutSec;
    return evt;
}

bool EncounterDirector::TryRevivePartner(const Vec3& local_pos, const Vec3& partner_pos, ReviveEventPayload& out_evt) {
    if (!legends_revive_ || !partner_downed_) return false;
    if (DistMeters(local_pos, partner_pos) > kReviveRadiusMeters) return false;
    partner_downed_ = false;
    partner_bleedout_sec_ = 0.0f;
    out_evt = {};
    out_evt.kind = static_cast<uint8_t>(ReviveEventKind::PlayerRevived);
    out_evt.target_is_guest = is_host_ ? 1 : 0;
    out_evt.hp_ratio = 0.5f;
    return true;
}

void EncounterDirector::OnEncounterSync(const EncounterSyncPayload& pkt, IGameEngineAdapter& adapter) {
    const auto kind = static_cast<EncounterEventKind>(pkt.kind);
    const bool i_am_initiator = (pkt.initiator_is_guest != 0) == (!is_host_);
    switch (kind) {
        case EncounterEventKind::StandoffStart:
            active_encounter_ = EncounterType::Standoff;
            spectator_protected_ = !i_am_initiator;
            adapter.SetEncounterMode(EncounterType::Standoff, spectator_protected_);
            break;
        case EncounterEventKind::StandoffClash:
            active_encounter_ = EncounterType::Combat;
            spectator_protected_ = false;
            adapter.SetEncounterMode(EncounterType::Combat, false);
            break;
        case EncounterEventKind::BossDuelStart:
            active_encounter_ = EncounterType::BossDuel;
            spectator_protected_ = false;
            if (coop_duels_) {
                adapter.ApplyEnemyHpScale(pkt.hp_scale);
                if (!is_host_) {
                    adapter.TeleportLocalHero(pkt.anchor_x, pkt.anchor_y, pkt.anchor_z, pkt.anchor_yaw);
                }
            }
            adapter.SetEncounterMode(EncounterType::BossDuel, false);
            break;
        case EncounterEventKind::BossDuelEnd:
        case EncounterEventKind::FreeRoam:
            active_encounter_ = EncounterType::FreeRoam;
            spectator_protected_ = false;
            adapter.SetEncounterMode(EncounterType::FreeRoam, false);
            break;
        case EncounterEventKind::TeamWipeReload:
            local_downed_ = false;
            partner_downed_ = false;
            local_bleedout_sec_ = 0.0f;
            partner_bleedout_sec_ = 0.0f;
            spectator_protected_ = false;
            adapter.TriggerCheckpointReload();
            break;
    }
}

void EncounterDirector::OnReviveEvent(const ReviveEventPayload& pkt, IGameEngineAdapter& adapter) {
    const bool target_is_local = (pkt.target_is_guest != 0) == (!is_host_);
    const auto kind = static_cast<ReviveEventKind>(pkt.kind);
    if (kind == ReviveEventKind::PlayerDowned) {
        if (target_is_local) {
            local_downed_ = true;
            local_bleedout_sec_ = pkt.bleedout_sec;
            adapter.SetLocalDownedState(true, pkt.bleedout_sec);
        } else {
            partner_downed_ = true;
            partner_bleedout_sec_ = pkt.bleedout_sec;
        }
    } else if (kind == ReviveEventKind::PlayerRevived) {
        if (target_is_local) {
            local_downed_ = false;
            local_bleedout_sec_ = 0.0f;
            adapter.ReviveLocalHero(pkt.hp_ratio);
        } else {
            partner_downed_ = false;
            partner_bleedout_sec_ = 0.0f;
        }
    }
}

void EncounterDirector::OnCutsceneSync(const CutsceneSyncPayload& pkt, IGameEngineAdapter& adapter) {
    if (pkt.active) {
        active_encounter_ = EncounterType::Cutscene;
        if (!is_host_ && auto_pull_cutscenes_) {
            adapter.TeleportLocalHero(pkt.pull_x, pkt.pull_y, pkt.pull_z, 0.0f);
        }
        adapter.SetEncounterMode(EncounterType::Cutscene, true);
    } else {
        active_encounter_ = EncounterType::FreeRoam;
        adapter.SetEncounterMode(EncounterType::FreeRoam, false);
    }
    if (sync_cutscene_ff_) {
        adapter.SetRemoteCutsceneFastForward(pkt.ff_active != 0, pkt.ff_scale);
    }
}

void EncounterDirector::OnWarpCommand(const WarpCommandPayload& pkt, IGameEngineAdapter& adapter) {
    const bool target_is_local = (pkt.target_is_guest != 0) == (!is_host_);
    if (!target_is_local) return;
    if (pkt.reason == 1 /* fast_travel */ && !auto_pull_fast_travel_) return;
    adapter.TeleportLocalHero(pkt.x, pkt.y, pkt.z, pkt.yaw);
}

} // namespace gotcoop
