#pragma once

#include "rudp_reliability.h"
#include "transport.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace gotcoop {

class UdpTransport final : public ITransport {
public:
    UdpTransport() = default;
    ~UdpTransport() override;

    bool Host(uint16_t listen_port);
    bool Connect(const std::string& host_ip, uint16_t host_port);
    bool SendPing();

    bool Send(PacketType type, const void* payload, size_t size, bool reliable = true) override;
    bool SendLane(PacketType type, ChannelLane lane, const void* payload, size_t size) override;
    void Poll(const PacketCallback& on_packet) override;
    void Close() override;
    TransportStats GetStats() const override;

    ConnectionState State() const { return state_.load(); }
    uint16_t BoundPort() const { return bound_port_; }

private:
    bool InitSocket(uint16_t bind_port);
    bool SendRaw(const uint8_t* data, size_t size, const void* sockaddr_ptr, int addr_len);
    uint64_t NowMs() const;

    uintptr_t socket_ = ~static_cast<uintptr_t>(0); // INVALID_SOCKET
    bool wsa_initialized_ = false;
    bool is_host_ = false;
    bool has_peer_ = false;
    uint16_t bound_port_ = 0;

    uint8_t peer_addr_storage_[16]{}; // sockaddr_in
    int peer_addr_len_ = 0;
    std::string peer_label_;

    std::atomic<ConnectionState> state_{ConnectionState::Idle};
    std::atomic<uint32_t> next_seq_{1};
    std::atomic<uint32_t> rtt_ms_{0};
    std::atomic<uint64_t> packets_sent_{0};
    std::atomic<uint64_t> packets_recv_{0};
    std::atomic<uint64_t> bytes_sent_{0};
    std::atomic<uint64_t> bytes_recv_{0};

    uint64_t last_hello_ms_ = 0;
    uint64_t last_ping_ms_ = 0;
    uint64_t last_ack_ms_ = 0;
    RudpReliability rudp_;
    mutable std::mutex mutex_;
};

} // namespace gotcoop
