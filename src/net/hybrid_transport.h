#pragma once

#include "steam_transport.h"
#include "udp_transport.h"
#include "../common/config.h"

namespace gotcoop {

class HybridTransport final : public ITransport {
public:
    HybridTransport() = default;
    ~HybridTransport() override { Close(); }

    bool Host(TransportMode mode, uint16_t udp_port, int steam_vport);
    bool ConnectByIP(const std::string& ip, uint16_t port);
    bool ConnectBySteam(uint64_t steam_id, int steam_vport);
    bool TryStartSteam(bool is_host, uint64_t host_steam_id, int steam_vport);
    bool SendPing();

    bool Send(PacketType type, const void* payload, size_t size, bool reliable = true) override;
    void Poll(const PacketCallback& on_packet) override;
    void Close() override;
    TransportStats GetStats() const override;

    uint64_t GetLocalSteamId() const { return steam_.GetLocalSteamId(); }
    bool IsSteamAvailable() { return steam_.Initialize(); }

private:
    UdpTransport udp_;
    SteamTransport steam_;
    TransportMode mode_ = TransportMode::Hybrid;
};

} // namespace gotcoop
