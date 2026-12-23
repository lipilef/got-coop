#include "session_manager.h"
#include "cutscene_skip.h"
#include "legends_probe.h"
#include "psn_bridge.h"
#include "../common/logger.h"
#include "../common/protocol.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace gotcoop {

namespace {

uint64_t SteadyNowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

} // namespace

SessionManager::~SessionManager() {
    Stop();
}

void SessionManager::Start(
    HMODULE game_module,
    const std::wstring& ini_path,
    const std::wstring& ipc_pipe_name,
    const CoopConfig& cfg) {
    if (running_.load()) return;
    game_module_ = game_module;
    ini_path_ = ini_path;
    cfg_ = cfg;

    // Stream logs directly to the Launcher IPC console
    Logger::Instance().SetSink([this](const std::string& formatted_line) {
        if (ipc_.IsConnected()) {
            ipc_.SendLine("LOG|" + formatted_line);
        }
    });

    ipc_.Start([this](const std::string& cmd) {
        HandleIpcCommand(cmd);
    }, ipc_pipe_name);

    SetPsnSignalSender([this](const std::string& json) {
        SendPsnSignal(json);
    });

    running_.store(true);
    worker_ = std::thread(&SessionManager::ServiceLoop, this);
}

void SessionManager::Stop() {
    if (!running_.exchange(false)) return;
    SetPsnSignalSender(nullptr);
    transport_.Close();
    ipc_.Stop();
    Logger::Instance().SetSink(nullptr);
    if (worker_.joinable()) {
        worker_.join();
    }
}

void SessionManager::ApplyAutoStart() {
    if (cfg_.auto_run_re_probe) {
        LogLegendsProbeReport(game_module_);
    }

    if (cfg_.role == Role::Host) {
        transport_.Host(cfg_.transport_mode, cfg_.listen_port, cfg_.steam_virtual_port);
        SetPsnSessionIdentity(true, cfg_.player_name, "");
    } else {
        SetPsnSessionIdentity(false, cfg_.player_name, "");
        if (cfg_.transport_mode == TransportMode::SteamP2P && cfg_.host_steam_id != 0) {
            transport_.ConnectBySteam(cfg_.host_steam_id, cfg_.steam_virtual_port);
        } else if (cfg_.transport_mode == TransportMode::DirectIP || cfg_.host_steam_id == 0) {
            transport_.ConnectByIP(cfg_.host_ip, cfg_.host_port);
        } else {
            // Hybrid guest: prefer Steam P2P if host_steam_id provided, otherwise Direct IP
            if (!transport_.ConnectBySteam(cfg_.host_steam_id, cfg_.steam_virtual_port)) {
                transport_.ConnectByIP(cfg_.host_ip, cfg_.host_port);
            }
        }
    }
}

void SessionManager::ServiceLoop() {
    // Allow SteamAPI / initial game subsystems a brief moment to settle
    Sleep(1500);
    GOT_LOG_INFO("core", "SessionManager online | role=%s mode=%s psn_bridge=%d save_isolated=%d",
                 RoleToString(cfg_.role),
                 TransportModeToString(cfg_.transport_mode),
                 cfg_.psn_local_bridge ? 1 : 0,
                 cfg_.isolate_saves ? 1 : 0);

    ApplyAutoStart();

    while (running_.load()) {
        {
            std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
            transport_.Poll([this](const PacketHeader& hdr, const uint8_t* payload) {
                HandleIncomingPacket(hdr, payload);
            });
        }

        uint64_t now = SteadyNowMs();
        if ((cfg_.transport_mode == TransportMode::SteamP2P || cfg_.transport_mode == TransportMode::Hybrid) &&
            !steam_ready_logged_) {
            if (transport_.GetLocalSteamId() != 0) {
                steam_ready_logged_ = true;
                PushStatusToIpc();
            } else if (now - last_steam_retry_ms_ >= 2000) {
                last_steam_retry_ms_ = now;
                bool started = false;
                {
                    std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
                    started = transport_.TryStartSteam(
                        cfg_.role == Role::Host, cfg_.host_steam_id, cfg_.steam_virtual_port);
                }
                if (started) {
                    steam_ready_logged_ = true;
                    PushStatusToIpc();
                }
            }
        }
        if (cfg_.role == Role::Guest &&
            (cfg_.transport_mode == TransportMode::SteamP2P || cfg_.transport_mode == TransportMode::Hybrid) &&
            cfg_.host_steam_id != 0 &&
            steam_ready_logged_) {
            const auto st = transport_.GetStats().state;
            if ((st == ConnectionState::Idle || st == ConnectionState::Error) &&
                now - last_guest_reconnect_ms_ >= 5000) {
                last_guest_reconnect_ms_ = now;
                GOT_LOG_INFO("steam", "Retrying Steam P2P connection to Host %llu...",
                             static_cast<unsigned long long>(cfg_.host_steam_id));
                std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
                transport_.TryStartSteam(false, cfg_.host_steam_id, cfg_.steam_virtual_port);
            }
        }
        if (now - last_status_ms_ >= 1000) {
            PushStatusToIpc();
            last_status_ms_ = now;
        }
        Sleep(16);
    }
}

void SessionManager::HandleIncomingPacket(const PacketHeader& hdr, const uint8_t* payload) {
    auto ptype = static_cast<PacketType>(hdr.type);
    if (ptype == PacketType::Hello && cfg_.role == Role::Host) {
        SendGameplayRules();
        // cmd_mutex_ is already held by ServiceLoop(); send directly to avoid recursive lock.
        std::string id_sig = BuildLocalPsnIdentitySignal();
        if (!id_sig.empty()) {
            transport_.Send(PacketType::PsnSessionSignal, id_sig.data(), id_sig.size(), true);
        }
        rules_synced_.store(true);
    } else if (ptype == PacketType::HelloAck && cfg_.role == Role::Guest) {
        GOT_LOG_INFO("session", "Joined Host session — awaiting gameplay rules sync");
        std::string id_sig = BuildLocalPsnIdentitySignal();
        if (!id_sig.empty()) {
            transport_.Send(PacketType::PsnSessionSignal, id_sig.data(), id_sig.size(), true);
        }
    } else if (ptype == PacketType::GameplayConfigSync && hdr.payload_size == sizeof(GameplayRulesPayload)) {
        GameplayRulesPayload rules{};
        std::memcpy(&rules, payload, sizeof(rules));
        cfg_.friendly_fire = rules.friendly_fire != 0;
        cfg_.legends_revive = rules.legends_revive != 0;
        cfg_.coop_duels = rules.coop_duels != 0;
        cfg_.auto_pull_cutscenes = rules.auto_pull_cutscenes != 0;
        cfg_.auto_pull_fast_travel = rules.auto_pull_fast_travel != 0;
        cfg_.mirror_story_progress = rules.mirror_story_progress != 0;
        cfg_.enemy_hp_scale = rules.enemy_hp_scale;
        rules_synced_.store(true);
        GOT_LOG_INFO("session", "Synced Host rules: ff=%d revive=%d duels=%d cutscenes=%d ft=%d hpScale=%.2f",
                     rules.friendly_fire, rules.legends_revive, rules.coop_duels,
                     rules.auto_pull_cutscenes, rules.auto_pull_fast_travel, rules.enemy_hp_scale);
    } else if (ptype == PacketType::PsnSessionSignal && payload && hdr.payload_size > 0) {
        std::string json(reinterpret_cast<const char*>(payload), hdr.payload_size);
        OnRemotePsnSignalReceived(json);
    }
}

void SessionManager::SendGameplayRules() {
    GameplayRulesPayload rules{};
    rules.friendly_fire = cfg_.friendly_fire ? 1 : 0;
    rules.legends_revive = cfg_.legends_revive ? 1 : 0;
    rules.coop_duels = cfg_.coop_duels ? 1 : 0;
    rules.auto_pull_cutscenes = cfg_.auto_pull_cutscenes ? 1 : 0;
    rules.auto_pull_fast_travel = cfg_.auto_pull_fast_travel ? 1 : 0;
    rules.mirror_story_progress = cfg_.mirror_story_progress ? 1 : 0;
    rules.enemy_hp_scale = cfg_.enemy_hp_scale;
    transport_.Send(PacketType::GameplayConfigSync, &rules, sizeof(rules), true);
}

void SessionManager::SendPsnSignal(const std::string& json_signal) {
    std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
    if (!json_signal.empty()) {
        transport_.Send(PacketType::PsnSessionSignal, json_signal.data(), json_signal.size(), true);
    }
}

void SessionManager::PushStatusToIpc() {
    if (!ipc_.IsConnected()) return;
    auto st = transport_.GetStats();
    char line[512];
    std::snprintf(
        line, sizeof(line),
        "STATUS|role=%s|state=%s|backend=%s|peer=%s|rtt=%u|tx=%llu|rx=%llu|steam=%llu",
        RoleToString(cfg_.role),
        ConnectionStateToString(st.state),
        st.active_backend.c_str(),
        st.peer_label.empty() ? "-" : st.peer_label.c_str(),
        st.rtt_ms,
        static_cast<unsigned long long>(st.packets_sent),
        static_cast<unsigned long long>(st.packets_recv),
        static_cast<unsigned long long>(transport_.GetLocalSteamId()));
    ipc_.SendLine(line);
}

void SessionManager::HandleIpcCommand(const std::string& line) {
    if (line.rfind("CMD|", 0) != 0) return;
    std::string body = line.substr(4);
    std::istringstream iss(body);
    std::string cmd;
    iss >> cmd;

    GOT_LOG_INFO("ipc", "Command received: %s", body.c_str());

    if (cmd == "scan") {
        LogLegendsProbeReport(game_module_);
    } else if (cmd == "ping") {
        std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
        if (transport_.SendPing()) {
            GOT_LOG_INFO("net", "Ping sent to peer");
        } else {
            GOT_LOG_WARN("net", "Ping failed (no active peer connection)");
        }
    } else if (cmd == "invite") {
        std::string inv_sig = BuildActiveHostInviteSignal();
        if (!inv_sig.empty()) {
            std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
            transport_.Send(PacketType::PsnSessionSignal, inv_sig.data(), inv_sig.size(), true);
            GOT_LOG_INFO("psn-relay", "Manual IPC invite sent to peer");
        } else {
            GOT_LOG_WARN("psn-relay", "No active Host Legends session to invite from");
        }
    } else if (cmd == "status") {
        PushStatusToIpc();
    } else if (cmd == "reconnect") {
        std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
        CoopConfig updated = cfg_;
        if (updated.LoadFromFile(ini_path_)) {
            cfg_ = updated;
        }
        SetCutsceneFastForwardConfig(cfg_.cutscene_fast_forward, cfg_.cutscene_ff_scale);
        const bool saved_probe = cfg_.auto_run_re_probe;
        cfg_.auto_run_re_probe = false;
        steam_ready_logged_ = false;
        last_guest_reconnect_ms_ = SteadyNowMs();
        ApplyAutoStart();
        cfg_.auto_run_re_probe = saved_probe;
        PushStatusToIpc();
        GOT_LOG_INFO("net", "Reconnecting using updated config (role=%s mode=%s)",
                     RoleToString(cfg_.role), TransportModeToString(cfg_.transport_mode));
    } else if (cmd == "host") {
        std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
        cfg_.role = Role::Host;
        transport_.Host(cfg_.transport_mode, cfg_.listen_port, cfg_.steam_virtual_port);
        SetPsnSessionIdentity(true, cfg_.player_name, "");
        PushStatusToIpc();
    } else if (cmd == "join_ip") {
        std::string ip;
        uint16_t port = cfg_.host_port;
        iss >> ip >> port;
        if (!ip.empty()) {
            std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
            cfg_.role = Role::Guest;
            cfg_.host_ip = ip;
            cfg_.host_port = port;
            transport_.ConnectByIP(ip, port);
            PushStatusToIpc();
        }
    } else if (cmd == "join_steam") {
        uint64_t sid = 0;
        iss >> sid;
        if (sid != 0) {
            std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
            cfg_.role = Role::Guest;
            cfg_.host_steam_id = sid;
            transport_.ConnectBySteam(sid, cfg_.steam_virtual_port);
            PushStatusToIpc();
        }
    } else if (cmd == "disconnect") {
        std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
        transport_.Close();
        PushStatusToIpc();
    } else if (cmd == "reload_cfg") {
        std::lock_guard<std::recursive_mutex> lock(cmd_mutex_);
        CoopConfig updated = cfg_;
        if (updated.LoadFromFile(ini_path_)) {
            cfg_ = updated;
            SetCutsceneFastForwardConfig(cfg_.cutscene_fast_forward, cfg_.cutscene_ff_scale);
            GOT_LOG_INFO("core", "Reloaded config from %s", WideToUtf8(ini_path_).c_str());
            if (cfg_.role == Role::Host && transport_.GetStats().state == ConnectionState::Connected) {
                SendGameplayRules();
            }
        }
    } else {
        GOT_LOG_WARN("ipc", "Unknown command: %s", cmd.c_str());
    }
}

} // namespace gotcoop
