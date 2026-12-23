#include "hybrid_transport.h"
#include "../common/logger.h"

namespace gotcoop {

bool HybridTransport::Host(TransportMode mode, uint16_t udp_port, int steam_vport) {
    Close();
    mode_ = mode;
    bool ok_udp = false;
    bool ok_steam = false;

    if (mode == TransportMode::DirectIP || mode == TransportMode::Hybrid) {
        ok_udp = udp_.Host(udp_port);
    }
    if (mode == TransportMode::SteamP2P || mode == TransportMode::Hybrid) {
        ok_steam = steam_.HostP2P(steam_vport);
        if (!ok_steam && mode == TransportMode::Hybrid) {
            GOT_LOG_WARN("net", "Steam P2P host unavailable in hybrid mode; continuing with Direct IP UDP only");
        }
    }
    return ok_udp || ok_steam;
}

bool HybridTransport::ConnectByIP(const std::string& ip, uint16_t port) {
    Close();
    mode_ = TransportMode::DirectIP;
    return udp_.Connect(ip, port);
}

bool HybridTransport::ConnectBySteam(uint64_t steam_id, int steam_vport) {
    Close();
    mode_ = TransportMode::SteamP2P;
    return steam_.ConnectP2P(steam_id, steam_vport);
}

bool HybridTransport::TryStartSteam(bool is_host, uint64_t host_steam_id, int steam_vport) {
    const auto st = steam_.GetStats().state;
    if (steam_.GetLocalSteamId() != 0 &&
        st != ConnectionState::Idle &&
        st != ConnectionState::Error) {
        return true;
    }
    bool started = false;
    if (is_host) {
        started = steam_.HostP2P(steam_vport);
    } else if (host_steam_id != 0) {
        started = steam_.ConnectP2P(host_steam_id, steam_vport);
    }
    if (started && mode_ == TransportMode::DirectIP) {
        mode_ = TransportMode::Hybrid;
    }
    return started;
}

bool HybridTransport::SendPing() {
    auto st_stats = steam_.GetStats();
    if (st_stats.state == ConnectionState::Connected) {
        return steam_.SendPing();
    }
    return udp_.SendPing();
}

bool HybridTransport::Send(PacketType type, const void* payload, size_t size, bool reliable) {
    if (steam_.GetStats().state == ConnectionState::Connected) {
        return steam_.Send(type, payload, size, reliable);
    }
    if (udp_.GetStats().state == ConnectionState::Connected) {
        return udp_.Send(type, payload, size, reliable);
    }
    return false;
}

void HybridTransport::Poll(const PacketCallback& on_packet) {
    if (mode_ == TransportMode::DirectIP || mode_ == TransportMode::Hybrid) {
        udp_.Poll(on_packet);
    }
    if (mode_ == TransportMode::SteamP2P || mode_ == TransportMode::Hybrid) {
        steam_.Poll(on_packet);
    }
}

void HybridTransport::Close() {
    udp_.Close();
    steam_.Close();
}

TransportStats HybridTransport::GetStats() const {
    auto ss = steam_.GetStats();
    auto us = udp_.GetStats();

    if (ss.state == ConnectionState::Connected) {
        return ss;
    }
    if (us.state == ConnectionState::Connected) {
        return us;
    }
    if (mode_ == TransportMode::SteamP2P) {
        return ss;
    }
    if (mode_ == TransportMode::DirectIP) {
        return us;
    }
    // Hybrid idle/listening summary
    TransportStats combined = us;
    if (ss.state == ConnectionState::Listening && us.state == ConnectionState::Listening) {
        combined.active_backend = "hybrid(udp+steam)";
    } else if (ss.state == ConnectionState::Listening) {
        combined.active_backend = "steam_p2p";
        combined.state = ConnectionState::Listening;
    } else if (us.state == ConnectionState::Listening) {
        combined.active_backend = "udp";
    } else {
        combined.active_backend = "hybrid";
    }
    return combined;
}

} // namespace gotcoop
