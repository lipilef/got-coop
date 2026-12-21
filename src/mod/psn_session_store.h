#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace gotcoop {

class PsnSessionStore {
public:
    static constexpr uint64_t kHostAccountId = 0x1000000000000001ULL;
    static constexpr uint64_t kGuestAccountId = 0x1000000000000002ULL;
    static constexpr int32_t kHostUserId = 0x10000001;
    static constexpr int32_t kGuestUserId = 0x10000002;
    static constexpr const char* kDefaultSessionId = "11111111-2222-4333-8444-555555555555";

    struct PendingInvite {
        std::string session_id;
        std::string from_account_id;
        std::string from_online_id;
    };

    struct HttpResult {
        std::string response_json;
        std::string outbound_signal_json;
    };

    PsnSessionStore() = default;

    void Configure(bool is_host, const std::string& local_name, const std::string& peer_name = "");

    bool IsHost() const { return is_host_; }
    uint64_t LocalAccountId() const { return is_host_ ? kHostAccountId : kGuestAccountId; }
    uint64_t PeerAccountId() const { return is_host_ ? kGuestAccountId : kHostAccountId; }
    int32_t LocalUserId() const { return is_host_ ? kHostUserId : kGuestUserId; }
    std::string LocalName() const { return local_name_; }
    std::string PeerName() const { return peer_name_; }
    bool IsPeerConnected() const { return peer_connected_; }
    std::string SessionId() const { return session_id_; }
    bool IsSessionActive() const { return session_active_; }
    std::string CustomData1() const { return custom_data1_; }

    std::string BuildPeerIdentitySignal() const;

    HttpResult HandleRequest(
        const std::string& method,
        const std::string& api_group,
        const std::string& path,
        const std::string& req_body);

    void ApplyRemoteSignal(
        const std::string& json_signal,
        std::vector<std::string>& out_push_events);

    static std::string JsonEscape(const std::string& s);
    static std::string ExtractJsonStringField(const std::string& json, const std::string& key);

private:
    std::string BuildPlayerSessionsJson() const;
    std::string BuildInvitesJson() const;
    std::string BuildProfilesJson(const std::string& path) const;
    std::string BuildBasicPresencesJson(const std::string& path) const;
    std::vector<std::string> ParseAccountIdsQuery(const std::string& path) const;

    bool is_host_ = true;
    std::string local_name_ = "HostP1";
    std::string peer_name_ = "GuestP2";
    bool peer_connected_ = false;
    std::string session_id_ = kDefaultSessionId;
    bool session_active_ = false;
    std::string custom_data1_;
    std::string leader_account_id_ = std::to_string(kHostAccountId);
    std::vector<PendingInvite> pending_invites_;
};

} // namespace gotcoop
