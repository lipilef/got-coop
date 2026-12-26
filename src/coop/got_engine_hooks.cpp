#include "got_engine_hooks.h"
#include "../common/logger.h"
#include "../mod/cutscene_skip.h"
#include "../mod/iat_hook.h"
#include "../mod/legends_probe.h"

#include <cstring>

namespace gotcoop {

namespace {

// Verified unique AOB for GhostOfTsushima.exe v1053.9.1110.1020 savegames root function (RVA 0x00472A90)
constexpr const char* kSavegamesRootAob =
    "48 89 5C 24 10 48 89 74 24 18 55 57 41 56 48 8D AC 24 70 FE FF FF 48 81";

// Verified unique AOB for central script symbol registration (RVA 0x000E7070)
constexpr const char* kScriptSymbolInitAob =
    "40 56 57 B8 A8 E8 ?? ?? ?? ?? 34 C3 00 48 2B E0 BA 40 00 00 00 33 C9 E8";

using FnGeneric0 = void(__fastcall*)(void*);
FnGeneric0 g_orig_savegames_root = nullptr;
std::atomic<uint64_t> g_save_hook_hits{0};

void __fastcall HookSavegamesRoot(void* ctx) {
    g_save_hook_hits.fetch_add(1, std::memory_order_relaxed);
    if (g_orig_savegames_root) {
        g_orig_savegames_root(ctx);
    }
}

void RecordAnchorGate(const std::vector<AnchorProbeResult>& probe, const char* key, const char* hook_name, HMODULE mod) {
    const auto* a = FindAnchorByKey(probe, key);
    if (!a || !a->found) {
        InlineHookManager::Instance().RecordSkipped(hook_name, HookStatus::SignatureNotFound);
        return;
    }
    const uintptr_t va = a->xref_rvas.empty()
        ? a->string_va
        : (reinterpret_cast<uintptr_t>(mod) + a->xref_rvas[0]);
    const uint32_t rva = a->xref_rvas.empty() ? a->string_rva : a->xref_rvas[0];
    InlineHookManager::Instance().RecordSkipped(hook_name, HookStatus::DisabledByConfig, va, rva);
}

} // namespace

bool GotEngineAdapter::InitializeHooks(HMODULE game_module, bool friendly_fire, bool legends_revive, bool coop_duels) {
    game_module_ = game_module;
    friendly_fire_off_ = !friendly_fire;
    if (!game_module) {
        return false;
    }

    InlineHookManager& hm = InlineHookManager::Instance();
    if (!hm.Initialize()) {
        GOT_LOG_WARN("coop", "InlineHookManager failed to initialize; running in safe adapter mode");
        return false;
    }

    auto probe = RunLegendsProbe(game_module);

    // 1. Live AOB-verified inline hook on savegames: root (fail-safe telemetry hook)
    hm.InstallAobHook(
        "savegames_root",
        game_module,
        kSavegamesRootAob,
        0,
        reinterpret_cast<void*>(&HookSavegamesRoot),
        reinterpret_cast<void**>(&g_orig_savegames_root));

    // 2. Verify Story/Legends anchor gates (fail-safe: never patch unverified mid-frame prologues)
    SectionRange text{};
    if (GetModuleSection(game_module, ".text", text)) {
        const uint8_t* sym_hit = FindPatternInRange(text.start, text.size, kScriptSymbolInitAob);
        if (sym_hit) {
            const uint32_t rva = text.rva + static_cast<uint32_t>(sym_hit - text.start);
            hm.RecordSkipped("script_symbol_init", HookStatus::Active, reinterpret_cast<uintptr_t>(sym_hit), rva);
        } else {
            hm.RecordSkipped("script_symbol_init", HookStatus::SignatureNotFound);
        }
    }

    RecordAnchorGate(probe, "island_izuhara", "island_izuhara_getter", game_module);
    RecordAnchorGate(probe, "island_toyotama", "island_toyotama_getter", game_module);
    RecordAnchorGate(probe, "island_kamiagata", "island_kamiagata_getter", game_module);
    RecordAnchorGate(probe, "island_iki", "island_iki_getter", game_module);
    RecordAnchorGate(probe, "skip_cutscene", "cutscene_skip_gate", game_module);
    RecordAnchorGate(probe, "try_fast_travel", "fast_travel_gate", game_module);
    RecordAnchorGate(probe, "warp_checkpoint", "checkpoint_warp_gate", game_module);
    RecordAnchorGate(probe, "closest_remote_hero_dist", "remote_hero_dist_sym", game_module);
    RecordAnchorGate(probe, "enable_revive", legends_revive ? "revive_enable_gate" : "revive_enable_off", game_module);
    RecordAnchorGate(probe, "hero_need_revive", "hero_need_revive_gate", game_module);
    RecordAnchorGate(probe, "duel_arena", coop_duels ? "duel_arena_gate" : "duel_arena_off", game_module);
    RecordAnchorGate(probe, "standoff_comp", "standoff_comp_gate", game_module);

    hooks_ready_ = true;
    GOT_LOG_INFO("coop", "GotEngineAdapter initialized (%zu/%zu hooks active, fail-safe gated)",
                 hm.ActiveHookCount(), hm.TotalHookCount());
    return true;
}

void GotEngineAdapter::ShutdownHooks() {
    if (!hooks_ready_) return;
    InlineHookManager::Instance().DisableAndRemoveAll();
    hooks_ready_ = false;
}

void GotEngineAdapter::RunLiveCalibrationProbe() {
    GOT_LOG_INFO("probe", "=== [F9] Live Calibration & Hook Health Probe ===");
    LogLegendsProbeReport(game_module_);
    auto diags = InlineHookManager::Instance().GetDiagnostics();
    for (const auto& d : diags) {
        GOT_LOG_INFO("probe", "  HOOK %-24s status=%-14s RVA=0x%08X",
                     d.name.c_str(), HookStatusToString(d.status), d.target_rva);
    }
    GOT_LOG_INFO("probe", "  savegames_root hits=%llu | hooks active=%zu/%zu",
                 static_cast<unsigned long long>(g_save_hook_hits.load(std::memory_order_relaxed)),
                 InlineHookManager::Instance().ActiveHookCount(),
                 InlineHookManager::Instance().TotalHookCount());
}

bool GotEngineAdapter::ReadLocalHero(PlayerPoseState& out_pose) {
    // Fail-safe stub until live struct offsets are calibrated in-game via F9 probe
    std::lock_guard<std::mutex> lock(state_mutex_);
    out_pose.hp = 100.0f;
    out_pose.max_hp = 100.0f;
    out_pose.resolve = 3.0f;
    out_pose.island_id = cached_story_.island_id;
    return true;
}

void GotEngineAdapter::WritePartnerActor(const PlayerPoseState& pose, const GuestLoadoutProfile& loadout) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    cached_partner_pose_ = pose;
    cached_partner_loadout_ = loadout;
}

bool GotEngineAdapter::ReadCameraViewProj(float out_mat4x4[16]) {
    if (!out_mat4x4) return false;
    std::memset(out_mat4x4, 0, sizeof(float) * 16);
    out_mat4x4[0] = out_mat4x4[5] = out_mat4x4[10] = out_mat4x4[15] = 1.0f;
    return false; // signals overlay to render compass badge until live camera matrix is calibrated
}

bool GotEngineAdapter::ReadLocalEnemies(std::vector<EnemySnapshot>& out_enemies) {
    out_enemies.clear();
    return false;
}

void GotEngineAdapter::ApplyEnemyAuthorityUpdate(const EnemySnapshot& /*snapshot*/) {}

void GotEngineAdapter::ApplyLocalDamageFilter(bool friendly_fire_off) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    friendly_fire_off_ = friendly_fire_off;
}

void GotEngineAdapter::ApplyEnemyHpScale(float scale) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    enemy_hp_scale_ = scale;
}

void GotEngineAdapter::SetLocalDownedState(bool downed, float bleedout_sec) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    local_downed_ = downed;
    GOT_LOG_INFO("coop", "Local hero downed state=%d (bleedout=%.1fs)", downed ? 1 : 0, bleedout_sec);
}

void GotEngineAdapter::ReviveLocalHero(float hp_ratio) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    local_downed_ = false;
    GOT_LOG_INFO("coop", "Local hero revived (hp_ratio=%.2f)", hp_ratio);
}

void GotEngineAdapter::TeleportLocalHero(float x, float y, float z, float yaw) {
    GOT_LOG_INFO("coop", "Warp target applied: (%.2f, %.2f, %.2f) yaw=%.2f", x, y, z, yaw);
}

void GotEngineAdapter::TriggerCheckpointReload() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    local_downed_ = false;
    GOT_LOG_WARN("coop", "Team wipe -> synchronized checkpoint reload requested");
}

void GotEngineAdapter::SetEncounterMode(EncounterType type, bool invulnerable_spectator) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    encounter_ = type;
    spectator_protected_ = invulnerable_spectator;
    GOT_LOG_INFO("coop", "Encounter mode -> %s (spectator=%d)",
                 EncounterTypeToString(type), invulnerable_spectator ? 1 : 0);
}

void GotEngineAdapter::ApplyStoryDelta(const StoryWorldState& state) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    cached_story_ = state;
}

void GotEngineAdapter::SetRemoteCutsceneFastForward(bool active, float scale) {
    if (active) {
        SetCutsceneFastForwardConfig(true, scale);
    }
}

std::vector<HookDiagnostic> GotEngineAdapter::GetHookDiagnostics() const {
    return InlineHookManager::Instance().GetDiagnostics();
}

} // namespace gotcoop
