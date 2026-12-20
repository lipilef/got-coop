#include "udp_transport.h"
#include "../common/logger.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

namespace gotcoop {

const char* ConnectionStateToString(ConnectionState s) {
    switch (s) {
        case ConnectionState::Idle:       return "idle";
        case ConnectionState::Listening:  return "listening";
        case ConnectionState::Connecting: return "connecting";
        case ConnectionState::Connected:  return "connected";
        case ConnectionState::Error:      return "error";
        default:                          return "unknown";
    }
}

UdpTransport::~UdpTransport() {
    Close();
}

uint64_t UdpTransport::NowMs() const {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

bool UdpTransport::InitSocket(uint16_t bind_port) {
    if (!wsa_initialized_) {
        WSADATA wsa{};
        int rc = WSAStartup(MAKEWORD(2, 2), &wsa);
        if (rc != 0) {
            GOT_LOG_ERROR("udp", "WSAStartup failed: %d", rc);
            state_.store(ConnectionState::Error);
            return false;
        }
        wsa_initialized_ = true;
    }

    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        GOT_LOG_ERROR("udp", "socket() failed: %d", WSAGetLastError());
        state_.store(ConnectionState::Error);
        return false;
    }

    u_long non_blocking = 1;
    ioctlsocket(s, FIONBIO, &non_blocking);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(bind_port);

    if (bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        GOT_LOG_ERROR("udp", "bind(%u) failed: %d", static_cast<unsigned>(bind_port), WSAGetLastError());
        closesocket(s);
        state_.store(ConnectionState::Error);
        return false;
    }

    sockaddr_in actual{};
    int actual_len = sizeof(actual);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&actual), &actual_len) == 0) {
        bound_port_ = ntohs(actual.sin_port);
    } else {
        bound_port_ = bind_port;
    }

    socket_ = static_cast<uintptr_t>(s);
    return true;
}

bool UdpTransport::Host(uint16_t listen_port) {
    Close();
    std::lock_guard<std::mutex> lock(mutex_);
    if (!InitSocket(listen_port)) {
        return false;
    }
    is_host_ = true;
    has_peer_ = false;
    peer_label_.clear();
    state_.store(ConnectionState::Listening);
    GOT_LOG_INFO("udp", "Hosting UDP on 0.0.0.0:%u", static_cast<unsigned>(bound_port_));
    return true;
}

bool UdpTransport::Connect(const std::string& host_ip, uint16_t host_port) {
    Close();
    std::lock_guard<std::mutex> lock(mutex_);
    if (!InitSocket(0)) {
        return false;
    }

    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(host_port);
    if (inet_pton(AF_INET, host_ip.c_str(), &dest.sin_addr) != 1) {
        // Fallback: resolve hostname via getaddrinfo
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* res = nullptr;
        char port_str[16];
        std::snprintf(port_str, sizeof(port_str), "%u", static_cast<unsigned>(host_port));
        if (getaddrinfo(host_ip.c_str(), port_str, &hints, &res) != 0 || res == nullptr) {
            GOT_LOG_ERROR("udp", "Invalid host IP/name: %s", host_ip.c_str());
            Close();
            state_.store(ConnectionState::Error);
            return false;
        }
        std::memcpy(&dest, res->ai_addr, sizeof(dest));
        freeaddrinfo(res);
    }

    std::memcpy(peer_addr_storage_, &dest, sizeof(dest));
    peer_addr_len_ = sizeof(dest);
    has_peer_ = true;
    is_host_ = false;

    char ip_buf[INET_ADDRSTRLEN]{};
    inet_ntop(AF_INET, &dest.sin_addr, ip_buf, sizeof(ip_buf));
    peer_label_ = std::string(ip_buf) + ":" + std::to_string(ntohs(dest.sin_port));

    state_.store(ConnectionState::Connecting);
    last_hello_ms_ = 0;

    auto pkt = SerializePacket(PacketType::Hello, next_seq_.fetch_add(1), "GOTC_HELLO", 10);
    SendRaw(pkt.data(), pkt.size(), peer_addr_storage_, peer_addr_len_);
    last_hello_ms_ = NowMs();

    GOT_LOG_INFO("udp", "Connecting UDP to %s (local port %u)", peer_label_.c_str(), static_cast<unsigned>(bound_port_));
    return true;
}

bool UdpTransport::SendRaw(const uint8_t* data, size_t size, const void* sockaddr_ptr, int addr_len) {
    SOCKET s = static_cast<SOCKET>(socket_);
    if (s == INVALID_SOCKET || data == nullptr || size == 0) {
        return false;
    }
    int sent = sendto(
        s,
        reinterpret_cast<const char*>(data),
        static_cast<int>(size),
        0,
        reinterpret_cast<const sockaddr*>(sockaddr_ptr),
        addr_len);
    if (sent == SOCKET_ERROR) {
        return false;
    }
    packets_sent_.fetch_add(1);
    bytes_sent_.fetch_add(static_cast<uint64_t>(sent));
    return true;
}

bool UdpTransport::SendPing() {
    uint64_t ts = NowMs();
    return Send(PacketType::Ping, &ts, sizeof(ts), false);
}

bool UdpTransport::Send(PacketType type, const void* payload, size_t size, bool /*reliable*/) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!has_peer_ || static_cast<SOCKET>(socket_) == INVALID_SOCKET) {
        return false;
    }
    auto pkt = SerializePacket(type, next_seq_.fetch_add(1), payload, size);
    if (pkt.empty()) {
        return false;
    }
    return SendRaw(pkt.data(), pkt.size(), peer_addr_storage_, peer_addr_len_);
}

void UdpTransport::Poll(const PacketCallback& on_packet) {
    std::vector<uint8_t> buf(65536);
    uint64_t now = NowMs();

    // Retransmit Hello while connecting
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_.load() == ConnectionState::Connecting && has_peer_ && now - last_hello_ms_ >= 1000) {
            auto pkt = SerializePacket(PacketType::Hello, next_seq_.fetch_add(1), "GOTC_HELLO", 10);
            SendRaw(pkt.data(), pkt.size(), peer_addr_storage_, peer_addr_len_);
            last_hello_ms_ = now;
        }
        if (state_.load() == ConnectionState::Connected && has_peer_ && now - last_ping_ms_ >= 2000) {
            uint64_t ts = now;
            auto pkt = SerializePacket(PacketType::Ping, next_seq_.fetch_add(1), &ts, sizeof(ts));
            SendRaw(pkt.data(), pkt.size(), peer_addr_storage_, peer_addr_len_);
            last_ping_ms_ = now;
        }
    }

    for (int iter = 0; iter < 64; ++iter) {
        sockaddr_in from{};
        int from_len = sizeof(from);
        int recv_len = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            SOCKET s = static_cast<SOCKET>(socket_);
            if (s == INVALID_SOCKET) {
                return;
            }
            recv_len = recvfrom(
                s,
                reinterpret_cast<char*>(buf.data()),
                static_cast<int>(buf.size()),
                0,
                reinterpret_cast<sockaddr*>(&from),
                &from_len);
        }
        if (recv_len <= 0) {
            break;
        }

        packets_recv_.fetch_add(1);
        bytes_recv_.fetch_add(static_cast<uint64_t>(recv_len));

        PacketHeader hdr{};
        const uint8_t* payload = nullptr;
        if (!DeserializePacket(buf.data(), static_cast<size_t>(recv_len), hdr, payload)) {
            continue;
        }

        auto ptype = static_cast<PacketType>(hdr.type);
        if (ptype == PacketType::Hello) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (is_host_) {
                std::memcpy(peer_addr_storage_, &from, sizeof(from));
                peer_addr_len_ = from_len;
                has_peer_ = true;
                char ip_buf[INET_ADDRSTRLEN]{};
                inet_ntop(AF_INET, &from.sin_addr, ip_buf, sizeof(ip_buf));
                peer_label_ = std::string(ip_buf) + ":" + std::to_string(ntohs(from.sin_port));
                state_.store(ConnectionState::Connected);
                last_ping_ms_ = NowMs();

                auto ack = SerializePacket(PacketType::HelloAck, next_seq_.fetch_add(1), "GOTC_ACK", 8);
                SendRaw(ack.data(), ack.size(), peer_addr_storage_, peer_addr_len_);
                GOT_LOG_INFO("udp", "Peer connected via UDP: %s", peer_label_.c_str());
            }
        } else if (ptype == PacketType::HelloAck) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!is_host_) {
                state_.store(ConnectionState::Connected);
                last_ping_ms_ = NowMs();
                GOT_LOG_INFO("udp", "UDP handshake complete with %s", peer_label_.c_str());
            }
        } else if (ptype == PacketType::Ping && hdr.payload_size == sizeof(uint64_t)) {
            uint64_t echoed = 0;
            std::memcpy(&echoed, payload, sizeof(echoed));
            std::lock_guard<std::mutex> lock(mutex_);
            auto pong = SerializePacket(PacketType::Pong, next_seq_.fetch_add(1), &echoed, sizeof(echoed));
            SendRaw(pong.data(), pong.size(), &from, from_len);
        } else if (ptype == PacketType::Pong && hdr.payload_size == sizeof(uint64_t)) {
            uint64_t sent_ts = 0;
            std::memcpy(&sent_ts, payload, sizeof(sent_ts));
            uint64_t cur = NowMs();
            if (cur >= sent_ts) {
                rtt_ms_.store(static_cast<uint32_t>(cur - sent_ts));
            }
        } else if (ptype == PacketType::Disconnect) {
            std::lock_guard<std::mutex> lock(mutex_);
            GOT_LOG_INFO("udp", "Peer disconnected: %s", peer_label_.c_str());
            has_peer_ = false;
            peer_label_.clear();
            state_.store(is_host_ ? ConnectionState::Listening : ConnectionState::Idle);
        }

        if (on_packet) {
            on_packet(hdr, payload);
        }
    }
}

void UdpTransport::Close() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (has_peer_ && state_.load() == ConnectionState::Connected) {
        auto bye = SerializePacket(PacketType::Disconnect, next_seq_.fetch_add(1));
        SendRaw(bye.data(), bye.size(), peer_addr_storage_, peer_addr_len_);
    }
    SOCKET s = static_cast<SOCKET>(socket_);
    if (s != INVALID_SOCKET) {
        closesocket(s);
        socket_ = static_cast<uintptr_t>(INVALID_SOCKET);
    }
    if (wsa_initialized_) {
        WSACleanup();
        wsa_initialized_ = false;
    }
    has_peer_ = false;
    is_host_ = false;
    bound_port_ = 0;
    peer_label_.clear();
    rtt_ms_.store(0);
    state_.store(ConnectionState::Idle);
}

TransportStats UdpTransport::GetStats() const {
    TransportStats st{};
    st.state = state_.load();
    st.active_backend = "udp";
    {
        std::lock_guard<std::mutex> lock(mutex_);
        st.peer_label = peer_label_;
    }
    st.rtt_ms = rtt_ms_.load();
    st.packets_sent = packets_sent_.load();
    st.packets_recv = packets_recv_.load();
    st.bytes_sent = bytes_sent_.load();
    st.bytes_recv = bytes_recv_.load();
    return st;
}

} // namespace gotcoop
