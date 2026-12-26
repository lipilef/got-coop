#include "legends_probe.h"
#include "iat_hook.h"
#include "../common/logger.h"

#include <cstdio>

namespace gotcoop {

namespace {

struct ProbeAnchorSpec {
    const char* key;
    const char* text;
    bool exact;
};

constexpr ProbeAnchorSpec kProbeSpecs[] = {
    {"pspc_sdk_dll", "PsPcSdk.dll", true},
    {"sce_pspc_init", "scePsPcInitialize", false},
    {"sce_pspc_init_internal", "scePsPcInitializeInternal", true},
    {"npweb_spage", "CNpwebRequest::SPage", true},
    {"psn_session_created", "psn:sessionManager:playerSession:created", true},
    {"psn_non_psn_leader", "psn:sessionManager:ps:nonPsnLeader:updated", true},
    {"psn_session_message", "psn:sessionManager:ps:sessionMessage:created", true},
    {"usermgr_cpp", "d:\\g1\\code\\ne\\usermgr.cpp", false},
    {"network_manager", "NetworkManager", true},
    {"network_snapshots", "NetworkSnapshots", true},
    {"prediction_manager", "PredictionManager", true},
    {"np_signaling", "NpSignaling", true},
    {"legends_manager", "LEGENDS_MANAGER", true},
    {"legends_arena", "LEGENDS_ARENA", true},
    {"coop_boundary_volume", "COOP_BOUNDARY_VOLUME", true},
    {"island_izuhara", "IzuharaIsland", true},
    {"island_toyotama", "ToyotamaIsland", true},
    {"island_kamiagata", "KamiagataIsland", true},
    {"island_iki", "IkiIsland", true},
    {"steam_net_sockets_012", "SteamNetworkingSockets012", true},
    {"steam_net_utils_004", "SteamNetworkingUtils004", true},
    {"steam_user_023", "SteamUser023", true},
    {"steam_friends_017", "SteamFriends017", true},
    // Story Mode & Seamless Co-op anchors (Milestones 3 & 4)
    {"savegames_root", "savegames:", true},
    {"skip_cutscene", "SkipCutscene", true},
    {"warp_checkpoint", "WARP_TO_CHECKPOINT", true},
    {"try_fast_travel", "TRY_FAST_TRAVEL", true},
    {"enable_revive", "EnableRevive", true},
    {"hero_need_revive", "HeroNeedRevive", true},
    {"is_being_revived", "IS_BEING_REVIVED", true},
    {"max_revive_time", "MAX_REVIVE_TIME", true},
    {"closest_remote_hero_dist", "CLOSEST_REMOTE_HERO_DISTANCE", true},
    {"duel_arena", "CDuelArena", true},
    {"duel_npc_comp", "CDuelNpcComponent", true},
    {"complete_duel", "CompleteDuel", true},
    {"standoff_comp", "CStandoffComponent", true},
    {"standoff_helper", "CStandoffHelper", true},
};

} // namespace

std::vector<AnchorProbeResult> RunLegendsProbe(HMODULE game_module) {
    std::vector<AnchorProbeResult> results;
    if (!game_module) return results;

    const uintptr_t base = reinterpret_cast<uintptr_t>(game_module);
    results.reserve(sizeof(kProbeSpecs) / sizeof(kProbeSpecs[0]));

    for (const auto& spec : kProbeSpecs) {
        AnchorProbeResult item{};
        item.key = spec.key;
        item.text = spec.text;

        uint32_t rva = 0;
        const uint8_t* ptr = FindAsciiStringInModule(game_module, spec.text, &rva, spec.exact);
        if (ptr) {
            item.found = true;
            item.string_rva = rva;
            item.string_va = base + rva;
            item.xref_rvas = FindRipRelativeLeaXrefs(game_module, ptr, 4);
        }
        results.push_back(std::move(item));
    }
    return results;
}

const AnchorProbeResult* FindAnchorByKey(const std::vector<AnchorProbeResult>& results, const char* key) {
    if (!key) return nullptr;
    for (const auto& item : results) {
        if (item.key == key) return &item;
    }
    return nullptr;
}

void LogLegendsProbeReport(HMODULE game_module) {
    if (!game_module) {
        GOT_LOG_WARN("probe", "Cannot run Legends probe: null game module");
        return;
    }

    uintptr_t base = reinterpret_cast<uintptr_t>(game_module);
    GOT_LOG_INFO("probe", "=== Runtime RE Probe | GhostOfTsushima.exe base=0x%016llX ===",
                 static_cast<unsigned long long>(base));

    auto results = RunLegendsProbe(game_module);
    size_t found = 0;
    size_t total_xrefs = 0;
    for (const auto& r : results) {
        if (r.found) {
            ++found;
            total_xrefs += r.xref_rvas.size();
            if (!r.xref_rvas.empty()) {
                GOT_LOG_INFO("probe", "  [OK] %-22s strRVA=0x%08X firstXref=0x%08X (n=%zu)",
                             r.key.c_str(), r.string_rva, r.xref_rvas[0], r.xref_rvas.size());
            } else {
                GOT_LOG_INFO("probe", "  [OK] %-22s strRVA=0x%08X (no LEA xref)",
                             r.key.c_str(), r.string_rva);
            }
        } else {
            GOT_LOG_WARN("probe", "  [--] %-22s NOT FOUND", r.key.c_str());
        }
    }
    GOT_LOG_INFO("probe", "=== Probe done: %zu/%zu anchors found, %zu .text LEA xrefs ===",
                 found, results.size(), total_xrefs);
}

} // namespace gotcoop
