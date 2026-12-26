#pragma once

#include "../mod/inline_hook.h"
#include "../net/adaptive_sync.h"
#include "../story/guest_loadout_sidecar.h"
#include "../story/story_progress_replicator.h"

#include <cstdint>
#include <vector>

namespace gotcoop {

enum class EncounterType : uint8_t {
    FreeRoam = 0,
    Combat = 1,
    Standoff = 2,
    BossDuel = 3,
    Cutscene = 4,
    FastTravel = 5,
};

inline const char* EncounterTypeToString(EncounterType t) {
    switch (t) {
        case EncounterType::FreeRoam:   return "Free Roam";
        case EncounterType::Combat:     return "Combat";
        case EncounterType::Standoff:   return "Standoff";
        case EncounterType::BossDuel:   return "2v1 Boss Duel";
        case EncounterType::Cutscene:   return "Cutscene";
        case EncounterType::FastTravel: return "Fast Travel";
        default:                        return "Story";
    }
}

class IGameEngineAdapter {
public:
    virtual ~IGameEngineAdapter() = default;

    virtual bool ReadLocalHero(PlayerPoseState& out_pose) = 0;
    virtual void WritePartnerActor(const PlayerPoseState& pose, const GuestLoadoutProfile& loadout) = 0;

    virtual bool ReadCameraViewProj(float out_mat4x4[16]) = 0;
    virtual bool ProjectWorldToScreen(
        const Vec3& world_pos,
        int screen_w,
        int screen_h,
        float& out_x,
        float& out_y,
        bool& out_on_screen);

    virtual bool ReadLocalEnemies(std::vector<EnemySnapshot>& out_enemies) = 0;
    virtual void ApplyEnemyAuthorityUpdate(const EnemySnapshot& snapshot) = 0;

    virtual void ApplyLocalDamageFilter(bool friendly_fire_off) = 0;
    virtual void ApplyEnemyHpScale(float scale) = 0;

    virtual void SetLocalDownedState(bool downed, float bleedout_sec) = 0;
    virtual void ReviveLocalHero(float hp_ratio) = 0;
    virtual void TeleportLocalHero(float x, float y, float z, float yaw) = 0;
    virtual void TriggerCheckpointReload() = 0;

    virtual void SetEncounterMode(EncounterType type, bool invulnerable_spectator) = 0;
    virtual void ApplyStoryDelta(const StoryWorldState& state) = 0;
    virtual void SetRemoteCutsceneFastForward(bool active, float scale) = 0;

    virtual std::vector<HookDiagnostic> GetHookDiagnostics() const = 0;
};

inline bool IGameEngineAdapter::ProjectWorldToScreen(
    const Vec3& w,
    int screen_w,
    int screen_h,
    float& out_x,
    float& out_y,
    bool& out_on_screen) {
    float m[16]{};
    if (!ReadCameraViewProj(m) || screen_w <= 0 || screen_h <= 0) {
        out_on_screen = false;
        return false;
    }
    const float cx = m[0] * w.x + m[4] * w.y + m[8] * w.z + m[12];
    const float cy = m[1] * w.x + m[5] * w.y + m[9] * w.z + m[13];
    const float cw = m[3] * w.x + m[7] * w.y + m[11] * w.z + m[15];
    if (cw < 0.05f) {
        out_on_screen = false;
        out_x = screen_w * 0.5f;
        out_y = static_cast<float>(screen_h - 48);
        return true;
    }
    const float ndc_x = cx / cw;
    const float ndc_y = cy / cw;
    out_x = (ndc_x * 0.5f + 0.5f) * static_cast<float>(screen_w);
    out_y = (-ndc_y * 0.5f + 0.5f) * static_cast<float>(screen_h);
    out_on_screen = (out_x >= 0.0f && out_x <= screen_w && out_y >= 0.0f && out_y <= screen_h);
    return true;
}

} // namespace gotcoop
