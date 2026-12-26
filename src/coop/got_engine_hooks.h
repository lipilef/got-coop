#pragma once

#include "engine_adapter.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <mutex>

namespace gotcoop {

// Production GhostOfTsushima.exe (v1053.9.1110.1020) adapter.
// Installs fail-safe AOB-gated inline hooks via InlineHookManager (MinHook)
// using anchors resolved by RunLegendsProbe(). Never crashes on uncalibrated offsets.
class GotEngineAdapter final : public IGameEngineAdapter {
public:
    GotEngineAdapter() = default;

    bool InitializeHooks(HMODULE game_module, bool friendly_fire, bool legends_revive, bool coop_duels);
    void ShutdownHooks();

    // Logs full anchor + hook status diagnostic report (triggered by F9 or Launcher button).
    void RunLiveCalibrationProbe();

    bool ReadLocalHero(PlayerPoseState& out_pose) override;
    void WritePartnerActor(const PlayerPoseState& pose, const GuestLoadoutProfile& loadout) override;
    bool ReadCameraViewProj(float out_mat4x4[16]) override;
    bool ReadLocalEnemies(std::vector<EnemySnapshot>& out_enemies) override;
    void ApplyEnemyAuthorityUpdate(const EnemySnapshot& snapshot) override;
    void ApplyLocalDamageFilter(bool friendly_fire_off) override;
    void ApplyEnemyHpScale(float scale) override;
    void SetLocalDownedState(bool downed, float bleedout_sec) override;
    void ReviveLocalHero(float hp_ratio) override;
    void TeleportLocalHero(float x, float y, float z, float yaw) override;
    void TriggerCheckpointReload() override;
    void SetEncounterMode(EncounterType type, bool invulnerable_spectator) override;
    void ApplyStoryDelta(const StoryWorldState& state) override;
    void SetRemoteCutsceneFastForward(bool active, float scale) override;
    std::vector<HookDiagnostic> GetHookDiagnostics() const override;

private:
    HMODULE game_module_ = nullptr;
    mutable std::mutex state_mutex_;
    PlayerPoseState cached_partner_pose_{};
    GuestLoadoutProfile cached_partner_loadout_{};
    StoryWorldState cached_story_{};
    float enemy_hp_scale_ = 1.5f;
    bool friendly_fire_off_ = true;
    bool local_downed_ = false;
    bool spectator_protected_ = false;
    EncounterType encounter_ = EncounterType::FreeRoam;
    bool hooks_ready_ = false;
};

} // namespace gotcoop
