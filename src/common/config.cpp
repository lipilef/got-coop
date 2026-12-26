#include "config.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace gotcoop {

namespace {

std::string Trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string ToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool ParseBool(const std::string& s, bool fallback) {
    std::string l = ToLower(Trim(s));
    if (l == "1" || l == "true" || l == "yes" || l == "on") return true;
    if (l == "0" || l == "false" || l == "no" || l == "off") return false;
    return fallback;
}

} // namespace

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

const char* RoleToString(Role r) {
    return r == Role::Host ? "host" : "guest";
}

Role ParseRole(const std::string& s) {
    std::string l = ToLower(Trim(s));
    return (l == "guest" || l == "client" || l == "join" || l == "1") ? Role::Guest : Role::Host;
}

const char* TransportModeToString(TransportMode m) {
    switch (m) {
        case TransportMode::DirectIP: return "ip";
        case TransportMode::SteamP2P: return "steam";
        case TransportMode::Hybrid:
        default: return "hybrid";
    }
}

TransportMode ParseTransportMode(const std::string& s) {
    std::string l = ToLower(Trim(s));
    if (l == "ip" || l == "udp" || l == "directip" || l == "1") return TransportMode::DirectIP;
    if (l == "steam" || l == "steamp2p" || l == "p2p" || l == "2") return TransportMode::SteamP2P;
    return TransportMode::Hybrid;
}

CoopConfig CoopConfig::Defaults() {
    return CoopConfig{};
}

bool CoopConfig::LoadFromFile(const std::wstring& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }

    std::string section;
    std::string line;
    bool first_line = true;
    while (std::getline(in, line)) {
        if (first_line) {
            first_line = false;
            if (line.size() >= 3 &&
                static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') {
            continue;
        }
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            section = ToLower(Trim(trimmed.substr(1, trimmed.size() - 2)));
            continue;
        }
        size_t eq = trimmed.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string key = ToLower(Trim(trimmed.substr(0, eq)));
        std::string val = Trim(trimmed.substr(eq + 1));

        if (section == "game") {
            if (key == "game_exe_path") game_exe_path = Utf8ToWide(val);
            else if (key == "steam_app_id") steam_app_id = static_cast<uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
            else if (key == "isolate_saves") isolate_saves = ParseBool(val, isolate_saves);
            else if (key == "save_subdir" && !val.empty()) save_subdir = Utf8ToWide(val);
        } else if (section == "network") {
            if (key == "role") role = ParseRole(val);
            else if (key == "transport_mode") transport_mode = ParseTransportMode(val);
            else if (key == "listen_port") listen_port = static_cast<uint16_t>(std::strtoul(val.c_str(), nullptr, 10));
            else if (key == "host_ip") host_ip = val;
            else if (key == "host_port") host_port = static_cast<uint16_t>(std::strtoul(val.c_str(), nullptr, 10));
            else if (key == "host_steam_id") host_steam_id = std::strtoull(val.c_str(), nullptr, 10);
            else if (key == "steam_virtual_port") steam_virtual_port = std::atoi(val.c_str());
            else if (key == "player_name" && !val.empty()) player_name = val;
        } else if (section == "psnemulation") {
            if (key == "psn_local_bridge") psn_local_bridge = ParseBool(val, psn_local_bridge);
            else if (key == "block_official_psn_http") block_official_psn_http = ParseBool(val, block_official_psn_http);
            else if (key == "auto_run_re_probe") auto_run_re_probe = ParseBool(val, auto_run_re_probe);
        } else if (section == "gameplay") {
            if (key == "friendly_fire") friendly_fire = ParseBool(val, friendly_fire);
            else if (key == "legends_revive") legends_revive = ParseBool(val, legends_revive);
            else if (key == "coop_duels") coop_duels = ParseBool(val, coop_duels);
            else if (key == "auto_pull_cutscenes") auto_pull_cutscenes = ParseBool(val, auto_pull_cutscenes);
            else if (key == "auto_pull_fast_travel") auto_pull_fast_travel = ParseBool(val, auto_pull_fast_travel);
            else if (key == "enemy_hp_scale") {
                float parsed = static_cast<float>(std::strtod(val.c_str(), nullptr));
                if (parsed >= 0.5f && parsed <= 5.0f) enemy_hp_scale = parsed;
            } else if (key == "mirror_story_progress") {
                mirror_story_progress = ParseBool(val, mirror_story_progress);
            } else if (key == "preserve_guest_loadout") {
                preserve_guest_loadout = ParseBool(val, preserve_guest_loadout);
            } else if (key == "sync_cutscene_ff") {
                sync_cutscene_ff = ParseBool(val, sync_cutscene_ff);
            } else if (key == "skip_intro") {
                skip_intro = ParseBool(val, skip_intro);
            } else if (key == "cutscene_fast_forward") {
                cutscene_fast_forward = ParseBool(val, cutscene_fast_forward);
            } else if (key == "cutscene_ff_scale") {
                float parsed = static_cast<float>(std::strtod(val.c_str(), nullptr));
                if (parsed >= 2.0f && parsed <= 20.0f) cutscene_ff_scale = parsed;
            }
        } else if (section == "adaptivesync") {
            if (key == "enabled") adaptive_sync_enabled = ParseBool(val, adaptive_sync_enabled);
            else if (key == "enable_fec") enable_fec = ParseBool(val, enable_fec);
            else if (key == "combat_tick_hz") {
                float parsed = static_cast<float>(std::strtod(val.c_str(), nullptr));
                if (parsed >= 15.0f && parsed <= 120.0f) combat_tick_hz = parsed;
            }
        } else if (section == "overlay") {
            if (key == "enabled") overlay_enabled = ParseBool(val, overlay_enabled);
            else if (key == "show_telemetry") overlay_show_telemetry = ParseBool(val, overlay_show_telemetry);
        }
    }
    return true;
}

bool CoopConfig::SaveToFile(const std::wstring& path) const {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }

    std::ostringstream ss;
    ss << "; Ghost of Tsushima DIRECTOR'S CUT - Co-op Config (got-coop)\n\n";
    ss << "[Game]\n";
    ss << "game_exe_path=" << WideToUtf8(game_exe_path) << "\n";
    ss << "steam_app_id=" << steam_app_id << "\n";
    ss << "isolate_saves=" << (isolate_saves ? 1 : 0) << "\n";
    ss << "save_subdir=" << WideToUtf8(save_subdir) << "\n\n";

    ss << "[Network]\n";
    ss << "role=" << RoleToString(role) << "\n";
    ss << "transport_mode=" << TransportModeToString(transport_mode) << "\n";
    ss << "listen_port=" << listen_port << "\n";
    ss << "host_ip=" << host_ip << "\n";
    ss << "host_port=" << host_port << "\n";
    ss << "host_steam_id=" << host_steam_id << "\n";
    ss << "steam_virtual_port=" << steam_virtual_port << "\n";
    ss << "player_name=" << player_name << "\n\n";

    ss << "[PSNEmulation]\n";
    ss << "psn_local_bridge=" << (psn_local_bridge ? 1 : 0) << "\n";
    ss << "block_official_psn_http=" << (block_official_psn_http ? 1 : 0) << "\n";
    ss << "auto_run_re_probe=" << (auto_run_re_probe ? 1 : 0) << "\n\n";

    ss << "[Gameplay]\n";
    ss << "friendly_fire=" << (friendly_fire ? 1 : 0) << "\n";
    ss << "legends_revive=" << (legends_revive ? 1 : 0) << "\n";
    ss << "coop_duels=" << (coop_duels ? 1 : 0) << "\n";
    ss << "auto_pull_cutscenes=" << (auto_pull_cutscenes ? 1 : 0) << "\n";
    ss << "auto_pull_fast_travel=" << (auto_pull_fast_travel ? 1 : 0) << "\n";
    ss << "enemy_hp_scale=" << enemy_hp_scale << "\n";
    ss << "mirror_story_progress=" << (mirror_story_progress ? 1 : 0) << "\n";
    ss << "preserve_guest_loadout=" << (preserve_guest_loadout ? 1 : 0) << "\n";
    ss << "sync_cutscene_ff=" << (sync_cutscene_ff ? 1 : 0) << "\n";
    ss << "skip_intro=" << (skip_intro ? 1 : 0) << "\n";
    ss << "cutscene_fast_forward=" << (cutscene_fast_forward ? 1 : 0) << "\n";
    ss << "cutscene_ff_scale=" << cutscene_ff_scale << "\n\n";

    ss << "[AdaptiveSync]\n";
    ss << "enabled=" << (adaptive_sync_enabled ? 1 : 0) << "\n";
    ss << "enable_fec=" << (enable_fec ? 1 : 0) << "\n";
    ss << "combat_tick_hz=" << combat_tick_hz << "\n\n";

    ss << "[Overlay]\n";
    ss << "enabled=" << (overlay_enabled ? 1 : 0) << "\n";
    ss << "show_telemetry=" << (overlay_show_telemetry ? 1 : 0) << "\n";

    std::string content = ss.str();
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return out.good();
}

} // namespace gotcoop
