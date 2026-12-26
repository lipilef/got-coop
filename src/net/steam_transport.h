#pragma once

#include "transport.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace gotcoop {

// Zero-SDK dynamic transport backed by Ghost of Tsushima's own steam_api64.dll
// flat C exports (SteamNetworkingSockets012 / SteamNetworkingUtils004 / AppID 2215430).
class SteamTransport final : public ITransport {
public:
    SteamTransport() = default;
    ~SteamTransport() override;

    bool Initialize();
    bool IsAvailable() const { return initialized_.load(); }
    uint64_t GetLocalSteamId() const { return local_steam_id_; }
    std::string GetLocalPersonaName() const { return local_name_; }

    bool HostP2P(int virtual_port);
    bool ConnectP2P(uint64_t remote_steam_id, int virtual_port);
    bool SendPing();

    bool Send(PacketType type, const void* payload, size_t size, bool reliable = true) override;
    bool SendLane(PacketType type, ChannelLane lane, const void* payload, size_t size) override;
    void Poll(const PacketCallback& on_packet) override;
    void Close() override;
    TransportStats GetStats() const override;

    void OnConnectionStatusChanged(void* info_ptr);

private:
    uint64_t NowMs() const;
    bool SendRaw(const uint8_t* data, size_t size, int send_flags);

    std::atomic<bool> initialized_{false};
    std::atomic<ConnectionState> state_{ConnectionState::Idle};

    void* sockets_ = nullptr;
    void* utils_ = nullptr;
    void* steam_user_ = nullptr;
    void* steam_friends_ = nullptr;

    uint32_t listen_socket_ = 0; // HSteamListenSocket
    uint32_t conn_ = 0;          // HSteamNetConnection
    bool is_host_ = false;
    uint64_t local_steam_id_ = 0;
    std::string local_name_;
    std::string peer_label_;

    std::atomic<uint32_t> next_seq_{1};
    std::atomic<uint32_t> rtt_ms_{0};
    std::atomic<uint64_t> packets_sent_{0};
    std::atomic<uint64_t> packets_recv_{0};
    std::atomic<uint64_t> bytes_sent_{0};
    std::atomic<uint64_t> bytes_recv_{0};
    std::atomic<float> jitter_ms_{0.0f};
    std::atomic<float> packet_loss_pct_{0.0f};
    std::atomic<uint32_t> pending_reliable_bytes_{0};
    std::atomic<float> bandwidth_kbps_{0.0f};
    uint64_t last_ping_ms_ = 0;
    uint64_t last_rt_stats_ms_ = 0;

    mutable std::mutex mutex_;
};

} // namespace gotcoop
