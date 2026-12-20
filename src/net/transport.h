#pragma once

#include "../common/protocol.h"

#include <cstdint>
#include <functional>
#include <string>

namespace gotcoop {

enum class ConnectionState : uint8_t {
    Idle = 0,
    Listening = 1,
    Connecting = 2,
    Connected = 3,
    Error = 4,
};

struct TransportStats {
    ConnectionState state = ConnectionState::Idle;
    std::string active_backend = "none";
    std::string peer_label;
    uint32_t rtt_ms = 0;
    uint64_t packets_sent = 0;
    uint64_t packets_recv = 0;
    uint64_t bytes_sent = 0;
    uint64_t bytes_recv = 0;
};

using PacketCallback = std::function<void(const PacketHeader& header, const uint8_t* payload)>;

const char* ConnectionStateToString(ConnectionState s);

class ITransport {
public:
    virtual ~ITransport() = default;

    virtual bool Send(PacketType type, const void* payload, size_t size, bool reliable = true) = 0;
    virtual void Poll(const PacketCallback& on_packet) = 0;
    virtual void Close() = 0;
    virtual TransportStats GetStats() const = 0;
};

} // namespace gotcoop
