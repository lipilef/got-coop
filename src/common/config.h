#pragma once

#include <cstdint>
#include <string>

namespace gotcoop {

enum class Role : uint8_t {
    Host = 0,
    Guest = 1,
};

enum class TransportMode : uint8_t {
    Hybrid = 0,
    DirectIP = 1,
    SteamP2P = 2,
};

struct CoopConfig {
    // [Game]
    std::wstring game_exe_path =
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Ghost of Tsushima DIRECTOR'S CUT\\GhostOfTsushima.exe";
    uint32_t steam_app_id = 2215430;
    bool isolate_saves = true;
    std::wstring save_subdir = L"got-coop-saves";

    // [Network]
    Role role = Role::Host;
    TransportMode transport_mode = TransportMode::Hybrid;
    uint16_t listen_port = 27060;
    std::string host_ip = "127.0.0.1";
    uint16_t host_port = 27060;
    uint64_t host_steam_id = 0;
    int steam_virtual_port = 77;
    std::string player_name = "Samurai";

    // [PSNEmulation]
    bool psn_local_bridge = true;
    bool block_official_psn_http = true;
    bool auto_run_re_probe = true;

    // [Gameplay]
    bool friendly_fire = false;
    bool legends_revive = true;
    bool coop_duels = true;
    bool auto_pull_cutscenes = true;
    bool auto_pull_fast_travel = true;
    float enemy_hp_scale = 1.5f;
    bool mirror_story_progress = true;
    bool preserve_guest_loadout = true;
    bool sync_cutscene_ff = true;
    bool skip_intro = true;
    bool cutscene_fast_forward = true;
    float cutscene_ff_scale = 8.0f;

    // [AdaptiveSync]
    bool adaptive_sync_enabled = true;
    bool enable_fec = true;
    float combat_tick_hz = 60.0f;

    // [Overlay]
    bool overlay_enabled = true;
    bool overlay_show_telemetry = true;

    static CoopConfig Defaults();
    bool LoadFromFile(const std::wstring& path);
    bool SaveToFile(const std::wstring& path) const;
};

const char* RoleToString(Role r);
Role ParseRole(const std::string& s);

const char* TransportModeToString(TransportMode m);
TransportMode ParseTransportMode(const std::string& s);

std::string WideToUtf8(const std::wstring& w);
std::wstring Utf8ToWide(const std::string& s);

} // namespace gotcoop
