#include "steam_transport.h"
#include "../common/logger.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <chrono>
#include <cstddef>
#include <cstring>

namespace gotcoop {

namespace {

// Exact ABI-compatible opaque containers for Steamworks flat C API (v1.58 / v012 x64).
// Always manipulated via steam_api64.dll's own exported helper functions.
struct alignas(1) SteamNetIdentityRaw {
    uint8_t bytes[136]{};
};

struct alignas(1) SteamNetIPAddrRaw {
    uint8_t bytes[18]{};
};

// Subset prefix of SteamNetConnectionInfo_t (starts with identity, user data, listen socket, pop, ...)
// We only read m_eState safely by checking known layout offset or using connection status callback.
struct SteamNetConnectionInfoPartial {
    SteamNetIdentityRaw identity_remote; // offset 0, size 136
    int64_t user_data;                   // offset 136
    uint32_t listen_socket;              // offset 144
    SteamNetIPAddrRaw addr_remote;       // offset 148, size 18
    uint16_t pad1;                       // offset 166
    uint32_t pop_remote;                 // offset 168
    uint32_t pop_relay;                  // offset 172
    int e_state;                         // offset 176
};

struct SteamNetConnectionStatusChangedPartial {
    uint32_t h_conn;
    SteamNetConnectionInfoPartial info;
    int e_old_state;
};

static_assert(offsetof(SteamNetConnectionInfoPartial, e_state) == 176, "SteamNetConnectionInfo_t::m_eState offset");
static_assert(offsetof(SteamNetConnectionStatusChangedPartial, info) == 8, "SteamNetConnectionStatusChangedCallback_t::m_info offset");

struct SteamNetworkingMessagePartial {
    void* m_pData;
    int m_cbSize;
    uint32_t m_conn;
    SteamNetIdentityRaw m_identityPeer;
};

constexpr int kSteamConnState_None = 0;
constexpr int kSteamConnState_Connecting = 1;
constexpr int kSteamConnState_FindingRoute = 2;
constexpr int kSteamConnState_Connected = 3;
constexpr int kSteamConnState_ClosedByPeer = 4;
constexpr int kSteamConnState_ProblemDetectedLocally = 5;

constexpr int kSteamNetSend_Unreliable = 0;
constexpr int kSteamNetSend_Reliable = 8;

using FnGetSocketsV012 = void* (*)();
using FnGetUtilsV004 = void* (*)();
using FnGetUserV023 = void* (*)();
using FnGetFriendsV017 = void* (*)();
using FnGetSteamID = uint64_t (*)(void*);
using FnGetPersonaName = const char* (*)(void*);
using FnInitRelayNetworkAccess = void (*)(void*);
using FnSetStatusCb = void (*)(void*, void (*)(void*));
using FnCreateListenSocketP2P = uint32_t (*)(void*, int, int, const void*);
using FnConnectP2P = uint32_t (*)(void*, const SteamNetIdentityRaw*, int, int, const void*);
using FnAcceptConnection = int (*)(void*, uint32_t);
using FnCloseConnection = bool (*)(void*, uint32_t, int, const char*, bool);
using FnCloseListenSocket = bool (*)(void*, uint32_t);
using FnSendMessageToConnection = int (*)(void*, uint32_t, const void*, uint32_t, int, int64_t*);
using FnReceiveMessagesOnConnection = int (*)(void*, uint32_t, SteamNetworkingMessagePartial**, int);
using FnSocketsRunCallbacks = void (*)(void*);
using FnIdentityClear = void (*)(SteamNetIdentityRaw*);
using FnIdentitySetSteamID64 = void (*)(SteamNetIdentityRaw*, uint64_t);
using FnIdentityToString = void (*)(const SteamNetIdentityRaw*, char*, size_t);
using FnMessageRelease = void (*)(SteamNetworkingMessagePartial*);

struct SteamExports {
    FnGetSocketsV012 get_sockets = nullptr;
    FnGetUtilsV004 get_utils = nullptr;
    FnGetUserV023 get_user = nullptr;
    FnGetFriendsV017 get_friends = nullptr;
    FnGetSteamID get_steam_id = nullptr;
    FnGetPersonaName get_persona_name = nullptr;
    FnInitRelayNetworkAccess init_relay = nullptr;
    FnSetStatusCb set_status_cb = nullptr;
    FnCreateListenSocketP2P create_listen_p2p = nullptr;
    FnConnectP2P connect_p2p = nullptr;
    FnAcceptConnection accept_conn = nullptr;
    FnCloseConnection close_conn = nullptr;
    FnCloseListenSocket close_listen = nullptr;
    FnSendMessageToConnection send_msg = nullptr;
    FnReceiveMessagesOnConnection recv_msgs = nullptr;
    FnSocketsRunCallbacks run_callbacks = nullptr;
    FnIdentityClear id_clear = nullptr;
    FnIdentitySetSteamID64 id_set_steam64 = nullptr;
    FnIdentityToString id_to_string = nullptr;
    FnMessageRelease msg_release = nullptr;
    bool resolved = false;
};

SteamExports g_steam;
SteamTransport* g_active_instance = nullptr;

template <typename T>
bool ResolveSym(HMODULE mod, const char* name, T& out) {
    out = reinterpret_cast<T>(GetProcAddress(mod, name));
    return out != nullptr;
}

bool LoadSteamExports() {
    if (g_steam.resolved) return true;
    HMODULE mod = GetModuleHandleW(L"steam_api64.dll");
    if (!mod) {
        return false;
    }

    bool ok = true;
    ok &= ResolveSym(mod, "SteamAPI_SteamNetworkingSockets_SteamAPI_v012", g_steam.get_sockets);
    ok &= ResolveSym(mod, "SteamAPI_SteamNetworkingUtils_SteamAPI_v004", g_steam.get_utils);
    ok &= ResolveSym(mod, "SteamAPI_SteamUser_v023", g_steam.get_user);
    ok &= ResolveSym(mod, "SteamAPI_SteamFriends_v017", g_steam.get_friends);
    ok &= ResolveSym(mod, "SteamAPI_ISteamUser_GetSteamID", g_steam.get_steam_id);
    ok &= ResolveSym(mod, "SteamAPI_ISteamFriends_GetPersonaName", g_steam.get_persona_name);
    ok &= ResolveSym(mod, "SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess", g_steam.init_relay);
    ok &= ResolveSym(mod, "SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_SteamNetConnectionStatusChanged", g_steam.set_status_cb);
    ok &= ResolveSym(mod, "SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P", g_steam.create_listen_p2p);
    ok &= ResolveSym(mod, "SteamAPI_ISteamNetworkingSockets_ConnectP2P", g_steam.connect_p2p);
    ok &= ResolveSym(mod, "SteamAPI_ISteamNetworkingSockets_AcceptConnection", g_steam.accept_conn);
    ok &= ResolveSym(mod, "SteamAPI_ISteamNetworkingSockets_CloseConnection", g_steam.close_conn);
    ok &= ResolveSym(mod, "SteamAPI_ISteamNetworkingSockets_CloseListenSocket", g_steam.close_listen);
    ok &= ResolveSym(mod, "SteamAPI_ISteamNetworkingSockets_SendMessageToConnection", g_steam.send_msg);
    ok &= ResolveSym(mod, "SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnConnection", g_steam.recv_msgs);
    ok &= ResolveSym(mod, "SteamAPI_ISteamNetworkingSockets_RunCallbacks", g_steam.run_callbacks);
    ok &= ResolveSym(mod, "SteamAPI_SteamNetworkingIdentity_Clear", g_steam.id_clear);
    ok &= ResolveSym(mod, "SteamAPI_SteamNetworkingIdentity_SetSteamID64", g_steam.id_set_steam64);
    ok &= ResolveSym(mod, "SteamAPI_SteamNetworkingIdentity_ToString", g_steam.id_to_string);
    ok &= ResolveSym(mod, "SteamAPI_SteamNetworkingMessage_t_Release", g_steam.msg_release);

    g_steam.resolved = ok;
    return ok;
}

void SteamConnStatusThunk(void* info_ptr) {
    if (g_active_instance != nullptr) {
        g_active_instance->OnConnectionStatusChanged(info_ptr);
    }
}

} // namespace

SteamTransport::~SteamTransport() {
    Close();
    if (g_active_instance == this) {
        g_active_instance = nullptr;
    }
}

uint64_t SteamTransport::NowMs() const {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

bool SteamTransport::Initialize() {
    if (initialized_.load()) return true;
    if (!LoadSteamExports()) {
        GOT_LOG_WARN("steam", "steam_api64.dll exports unavailable (Steam not yet initialized or outside game)");
        return false;
    }

    sockets_ = g_steam.get_sockets();
    utils_ = g_steam.get_utils();
    steam_user_ = g_steam.get_user();
    steam_friends_ = g_steam.get_friends();
    if (!sockets_ || !utils_) {
        GOT_LOG_WARN("steam", "SteamNetworkingSockets012 / Utils004 interface returned null");
        return false;
    }

    if (steam_user_) {
        local_steam_id_ = g_steam.get_steam_id(steam_user_);
    }
    if (steam_friends_) {
        const char* name = g_steam.get_persona_name(steam_friends_);
        if (name) local_name_ = name;
    }

    g_active_instance = this;
    g_steam.init_relay(utils_);
    g_steam.set_status_cb(utils_, &SteamConnStatusThunk);

    initialized_.store(true);
    GOT_LOG_INFO("steam", "SteamNetworkingSockets012 ready | Local SteamID64=%llu (%s)",
                 static_cast<unsigned long long>(local_steam_id_), local_name_.c_str());
    return true;
}

void SteamTransport::OnConnectionStatusChanged(void* info_ptr) {
    if (!info_ptr || !sockets_) return;
    auto* ev = static_cast<SteamNetConnectionStatusChangedPartial*>(info_ptr);
    int st = ev->info.e_state;

    char id_str[128]{};
    if (g_steam.id_to_string) {
        g_steam.id_to_string(&ev->info.identity_remote, id_str, sizeof(id_str));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (st == kSteamConnState_Connecting) {
        if (is_host_ && conn_ == 0) {
            int res = g_steam.accept_conn(sockets_, ev->h_conn);
            if (res == 1 /* k_EResultOK */) {
                conn_ = ev->h_conn;
                peer_label_ = id_str;
                GOT_LOG_INFO("steam", "Accepted incoming Steam P2P connection from %s", id_str);
            } else {
                GOT_LOG_WARN("steam", "AcceptConnection failed (%d) for %s", res, id_str);
                g_steam.close_conn(sockets_, ev->h_conn, 0, "accept failed", false);
            }
        }
    } else if (st == kSteamConnState_Connected) {
        if (ev->h_conn == conn_) {
            peer_label_ = id_str;
            state_.store(ConnectionState::Connected);
            last_ping_ms_ = NowMs();
            if (!is_host_) {
                auto pkt = SerializePacket(PacketType::Hello, next_seq_.fetch_add(1));
                SendRaw(pkt.data(), pkt.size(), kSteamNetSend_Reliable);
                GOT_LOG_INFO("steam", "Steam P2P connected to %s (sent Hello)", peer_label_.c_str());
            } else {
                GOT_LOG_INFO("steam", "Steam P2P connected to %s", peer_label_.c_str());
            }
        }
    } else if (st == kSteamConnState_ClosedByPeer || st == kSteamConnState_ProblemDetectedLocally) {
        if (ev->h_conn == conn_) {
            GOT_LOG_WARN("steam", "Steam P2P connection closed (state=%d) with %s", st, peer_label_.c_str());
            g_steam.close_conn(sockets_, conn_, 0, nullptr, false);
            conn_ = 0;
            peer_label_.clear();
            state_.store(is_host_ ? ConnectionState::Listening : ConnectionState::Idle);
        }
    } else if (st == kSteamConnState_FindingRoute) {
        GOT_LOG_DEBUG("steam", "Steam P2P finding SDR route to %s...", id_str);
    }
}

bool SteamTransport::HostP2P(int virtual_port) {
    if (!Initialize()) return false;
    Close();
    if (!Initialize()) return false;

    std::lock_guard<std::mutex> lock(mutex_);
    listen_socket_ = g_steam.create_listen_p2p(sockets_, virtual_port, 0, nullptr);
    if (listen_socket_ == 0) {
        GOT_LOG_ERROR("steam", "CreateListenSocketP2P(%d) failed", virtual_port);
        state_.store(ConnectionState::Error);
        return false;
    }
    is_host_ = true;
    state_.store(ConnectionState::Listening);
    GOT_LOG_INFO("steam", "Hosting Steam P2P on virtual port %d (SteamID64=%llu)",
                 virtual_port, static_cast<unsigned long long>(local_steam_id_));
    return true;
}

bool SteamTransport::ConnectP2P(uint64_t remote_steam_id, int virtual_port) {
    if (remote_steam_id == 0) return false;
    if (!Initialize()) return false;
    Close();
    if (!Initialize()) return false;

    std::lock_guard<std::mutex> lock(mutex_);
    SteamNetIdentityRaw target{};
    g_steam.id_clear(&target);
    g_steam.id_set_steam64(&target, remote_steam_id);

    conn_ = g_steam.connect_p2p(sockets_, &target, virtual_port, 0, nullptr);
    if (conn_ == 0) {
        GOT_LOG_ERROR("steam", "ConnectP2P(%llu, %d) failed",
                      static_cast<unsigned long long>(remote_steam_id), virtual_port);
        state_.store(ConnectionState::Error);
        return false;
    }
    is_host_ = false;
    peer_label_ = "steam:" + std::to_string(remote_steam_id);
    state_.store(ConnectionState::Connecting);
    GOT_LOG_INFO("steam", "Connecting via Steam P2P to %llu (vport %d)...",
                 static_cast<unsigned long long>(remote_steam_id), virtual_port);
    return true;
}

bool SteamTransport::SendRaw(const uint8_t* data, size_t size, int send_flags) {
    if (!sockets_ || conn_ == 0 || !data || size == 0) return false;
    int64_t msg_num = 0;
    int res = g_steam.send_msg(sockets_, conn_, data, static_cast<uint32_t>(size), send_flags, &msg_num);
    if (res == 1 /* k_EResultOK */) {
        packets_sent_.fetch_add(1);
        bytes_sent_.fetch_add(size);
        return true;
    }
    return false;
}

bool SteamTransport::SendPing() {
    uint64_t ts = NowMs();
    return Send(PacketType::Ping, &ts, sizeof(ts), false);
}

bool SteamTransport::Send(PacketType type, const void* payload, size_t size, bool reliable) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!sockets_ || conn_ == 0 || state_.load() != ConnectionState::Connected) {
        return false;
    }
    auto pkt = SerializePacket(type, next_seq_.fetch_add(1), payload, size);
    if (pkt.empty()) return false;
    return SendRaw(pkt.data(), pkt.size(), reliable ? kSteamNetSend_Reliable : kSteamNetSend_Unreliable);
}

void SteamTransport::Poll(const PacketCallback& on_packet) {
    if (!initialized_.load() || !sockets_) return;

    g_steam.run_callbacks(sockets_);

    uint64_t now = NowMs();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_.load() == ConnectionState::Connected && conn_ != 0 && now - last_ping_ms_ >= 2000) {
            uint64_t ts = now;
            auto pkt = SerializePacket(PacketType::Ping, next_seq_.fetch_add(1), &ts, sizeof(ts));
            SendRaw(pkt.data(), pkt.size(), kSteamNetSend_Unreliable);
            last_ping_ms_ = now;
        }
    }

    uint32_t active_conn = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        active_conn = conn_;
    }
    if (active_conn == 0) return;

    SteamNetworkingMessagePartial* msgs[32]{};
    int count = g_steam.recv_msgs(sockets_, active_conn, msgs, 32);
    for (int i = 0; i < count; ++i) {
        auto* m = msgs[i];
        if (!m) continue;

        packets_recv_.fetch_add(1);
        bytes_recv_.fetch_add(static_cast<uint64_t>(m->m_cbSize > 0 ? m->m_cbSize : 0));

        PacketHeader hdr{};
        const uint8_t* payload = nullptr;
        if (DeserializePacket(static_cast<const uint8_t*>(m->m_pData), static_cast<size_t>(m->m_cbSize), hdr, payload)) {
            auto ptype = static_cast<PacketType>(hdr.type);
            if (ptype == PacketType::Ping && hdr.payload_size == sizeof(uint64_t)) {
                uint64_t echoed = 0;
                std::memcpy(&echoed, payload, sizeof(echoed));
                std::lock_guard<std::mutex> lock(mutex_);
                auto pong = SerializePacket(PacketType::Pong, next_seq_.fetch_add(1), &echoed, sizeof(echoed));
                SendRaw(pong.data(), pong.size(), kSteamNetSend_Unreliable);
            } else if (ptype == PacketType::Pong && hdr.payload_size == sizeof(uint64_t)) {
                uint64_t sent_ts = 0;
                std::memcpy(&sent_ts, payload, sizeof(sent_ts));
                uint64_t cur = NowMs();
                if (cur >= sent_ts) {
                    rtt_ms_.store(static_cast<uint32_t>(cur - sent_ts));
                }
            } else if (ptype == PacketType::Hello) {
                std::lock_guard<std::mutex> lock(mutex_);
                if (is_host_ && conn_ != 0) {
                    auto ack = SerializePacket(PacketType::HelloAck, next_seq_.fetch_add(1));
                    SendRaw(ack.data(), ack.size(), kSteamNetSend_Reliable);
                    GOT_LOG_INFO("steam", "Steam P2P received Hello -> sent HelloAck");
                }
            }
            if (on_packet) {
                on_packet(hdr, payload);
            }
        }
        g_steam.msg_release(m);
    }
}

void SteamTransport::Close() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (sockets_) {
        if (conn_ != 0) {
            g_steam.close_conn(sockets_, conn_, 0, "got-coop disconnect", false);
            conn_ = 0;
        }
        if (listen_socket_ != 0) {
            g_steam.close_listen(sockets_, listen_socket_);
            listen_socket_ = 0;
        }
    }
    peer_label_.clear();
    is_host_ = false;
    rtt_ms_.store(0);
    state_.store(ConnectionState::Idle);
}

TransportStats SteamTransport::GetStats() const {
    TransportStats st{};
    st.state = state_.load();
    st.active_backend = "steam_p2p";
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
