#include "psn_session_store.h"

#include <algorithm>
#include <cctype>
#include <ctime>

namespace gotcoop {

namespace {

std::string ToLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string ToUpperAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    return s;
}

std::string ReplaceAll(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::string TrimAscii(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

std::string Base64UrlEncode(const std::string& input) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve(((input.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 2 < input.size()) {
        uint32_t n = (static_cast<uint32_t>(static_cast<unsigned char>(input[i])) << 16) |
                     (static_cast<uint32_t>(static_cast<unsigned char>(input[i + 1])) << 8) |
                     static_cast<uint32_t>(static_cast<unsigned char>(input[i + 2]));
        out.push_back(kAlphabet[(n >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(n >> 12) & 0x3Fu]);
        out.push_back(kAlphabet[(n >> 6) & 0x3Fu]);
        out.push_back(kAlphabet[n & 0x3Fu]);
        i += 3;
    }
    if (i < input.size()) {
        uint32_t n = static_cast<uint32_t>(static_cast<unsigned char>(input[i])) << 16;
        if (i + 1 < input.size()) {
            n |= static_cast<uint32_t>(static_cast<unsigned char>(input[i + 1])) << 8;
        }
        out.push_back(kAlphabet[(n >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(n >> 12) & 0x3Fu]);
        if (i + 1 < input.size()) {
            out.push_back(kAlphabet[(n >> 6) & 0x3Fu]);
        }
    }
    return out;
}

std::string JsonUnescapeBasic(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            char next = raw[++i];
            switch (next) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(next); break;
            }
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

std::string ExtractQueryParam(const std::string& path, const std::string& key_lower) {
    std::string lp = ToLowerAscii(path);
    std::string needle = key_lower + "=";
    size_t pos = lp.find(needle);
    if (pos == std::string::npos) return {};
    size_t start = pos + needle.size();
    size_t end = path.find('&', start);
    return (end == std::string::npos) ? path.substr(start) : path.substr(start, end - start);
}

} // namespace

std::string PsnSessionStore::JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    static const char kHex[] = "0123456789ABCDEF";
                    out += "\\u00";
                    out.push_back(kHex[(c >> 4) & 0xF]);
                    out.push_back(kHex[c & 0xF]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

std::string PsnSessionStore::ExtractJsonStringField(const std::string& json, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string::npos) {
        size_t p = pos + needle.size();
        while (p < json.size() && std::isspace(static_cast<unsigned char>(json[p]))) ++p;
        if (p >= json.size() || json[p] != ':') {
            pos += needle.size();
            continue;
        }
        ++p;
        while (p < json.size() && std::isspace(static_cast<unsigned char>(json[p]))) ++p;
        if (p >= json.size() || json[p] != '"') {
            pos += needle.size();
            continue;
        }
        ++p;
        std::string raw;
        bool escaped = false;
        while (p < json.size()) {
            char c = json[p++];
            if (escaped) {
                raw.push_back('\\');
                raw.push_back(c);
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                return JsonUnescapeBasic(raw);
            } else {
                raw.push_back(c);
            }
        }
        break;
    }
    return {};
}

void PsnSessionStore::Configure(bool is_host, const std::string& local_name, const std::string& peer_name) {
    is_host_ = is_host;
    if (!local_name.empty()) {
        local_name_ = local_name;
    } else {
        local_name_ = is_host_ ? "HostP1" : "GuestP2";
    }
    if (!peer_name.empty()) {
        peer_name_ = peer_name;
    } else {
        peer_name_ = is_host_ ? "GuestP2" : "HostP1";
    }
    if (leader_account_id_.empty()) {
        leader_account_id_ = std::to_string(kHostAccountId);
    }
}

std::string PsnSessionStore::BuildPeerIdentitySignal() const {
    return std::string("{\"type\":\"peer_identity\",\"isHost\":") +
           (is_host_ ? "true" : "false") +
           ",\"accountId\":\"" + std::to_string(LocalAccountId()) +
           "\",\"onlineId\":\"" + JsonEscape(local_name_) + "\"}";
}

std::string PsnSessionStore::BuildActiveHostInviteSignal() const {
    if (!is_host_ || !host_session_active_) {
        return {};
    }
    return "{\"type\":\"host_session_invite\",\"sessionId\":\"" +
           JsonEscape(host_session_id_) +
           "\",\"customData1\":\"" + JsonEscape(host_custom_data1_) +
           "\",\"fromAccountId\":\"" + std::to_string(kHostAccountId) +
           "\",\"fromOnlineId\":\"" + JsonEscape(local_name_) + "\"}";
}

void PsnSessionStore::UpsertPendingInvite(
    const std::string& session_id,
    const std::string& from_account_id,
    const std::string& from_online_id) {
    for (auto& inv : pending_invites_) {
        if (inv.session_id == session_id && inv.from_account_id == from_account_id) {
            inv.from_online_id = from_online_id;
            return;
        }
    }
    pending_invites_.push_back(PendingInvite{session_id, from_account_id, from_online_id});
}

std::vector<std::string> PsnSessionStore::ParseAccountIdsQuery(const std::string& path) const {
    std::string raw = ExtractQueryParam(path, "accountids");
    if (raw.empty()) {
        return {};
    }
    raw = ReplaceAll(raw, "%2C", ",");
    raw = ReplaceAll(raw, "%2c", ",");

    std::vector<std::string> ids;
    size_t start = 0;
    while (start <= raw.size()) {
        size_t comma = raw.find(',', start);
        std::string item = (comma == std::string::npos)
                               ? raw.substr(start)
                               : raw.substr(start, comma - start);
        item = TrimAscii(item);
        if (!item.empty()) {
            ids.push_back(item);
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return ids;
}

std::string PsnSessionStore::BuildProfilesJson(const std::string& path) const {
    auto ids = ParseAccountIdsQuery(path);
    const std::string local_id_str = std::to_string(LocalAccountId());

    std::string out = "{\"profiles\":[";
    if (ids.empty()) {
        out += "{\"onlineId\":\"" + JsonEscape(peer_name_) + "\"}";
    } else {
        for (size_t i = 0; i < ids.size(); ++i) {
            if (i > 0) out.push_back(',');
            const std::string& name = (ids[i] == local_id_str) ? local_name_ : peer_name_;
            out += "{\"onlineId\":\"" + JsonEscape(name) + "\"}";
        }
    }
    out += "]}";
    return out;
}

std::string PsnSessionStore::BuildBasicPresencesJson(const std::string& path) const {
    auto ids = ParseAccountIdsQuery(path);
    size_t count = ids.empty() ? 1 : ids.size();

    std::string out = "{\"basicPresences\":[";
    for (size_t i = 0; i < count; ++i) {
        if (i > 0) out.push_back(',');
        out += "{\"onlineStatus\":\"online\",\"inContext\":true}";
    }
    out += "]}";
    return out;
}

std::string PsnSessionStore::BuildSessionObjectJson(bool for_host_session) const {
    const std::string host_id = std::to_string(kHostAccountId);
    const std::string guest_id = std::to_string(kGuestAccountId);
    const std::string host_name = is_host_ ? local_name_ : peer_name_;
    const std::string guest_name = is_host_ ? peer_name_ : local_name_;

    if (!for_host_session) {
        const std::string players =
            "[{\"accountId\":\"" + guest_id + "\",\"onlineId\":\"" + JsonEscape(guest_name) + "\"}]";
        const std::string non_psn_players =
            "[{\"playerId\":\"" + guest_id + "\",\"onlineId\":\"" + JsonEscape(guest_name) + "\"}]";
        return "{\"sessionId\":\"" + JsonEscape(guest_solo_session_id_) +
               "\",\"customData1\":\"" + JsonEscape(guest_solo_custom_data1_) +
               "\",\"leader\":{\"accountId\":\"" + guest_id +
               "\"},\"nonPsnLeader\":{\"playerId\":\"" + guest_id +
               "\"},\"players\":" + players +
               ",\"nonPsnPlayers\":" + non_psn_players + "}";
    }

    const std::string leader_id = leader_account_id_.empty() ? host_id : leader_account_id_;
    std::string players =
        "[{\"accountId\":\"" + host_id + "\",\"onlineId\":\"" + JsonEscape(host_name) + "\"}";
    std::string non_psn_players =
        "[{\"playerId\":\"" + host_id + "\",\"onlineId\":\"" + JsonEscape(host_name) + "\"}";
    if (guest_joined_host_ || !is_host_) {
        players += ",{\"accountId\":\"" + guest_id + "\",\"onlineId\":\"" + JsonEscape(guest_name) + "\"}";
        non_psn_players += ",{\"playerId\":\"" + guest_id + "\",\"onlineId\":\"" + JsonEscape(guest_name) + "\"}";
    }
    players += "]";
    non_psn_players += "]";

    return "{\"sessionId\":\"" + JsonEscape(host_session_id_) +
           "\",\"customData1\":\"" + JsonEscape(host_custom_data1_) +
           "\",\"leader\":{\"accountId\":\"" + JsonEscape(leader_id) +
           "\"},\"nonPsnLeader\":{\"playerId\":\"" + JsonEscape(leader_id) +
           "\"},\"players\":" + players +
           ",\"nonPsnPlayers\":" + non_psn_players + "}";
}

std::string PsnSessionStore::BuildPlayerSessionsJson(bool for_host_session) const {
    const std::string& sid = for_host_session ? host_session_id_ : guest_solo_session_id_;
    return "{\"playerSessions\":[" + BuildSessionObjectJson(for_host_session) +
           "],\"sessionId\":\"" + JsonEscape(sid) + "\"}";
}

// Verified exact flat schema from GhostOfTsushima.exe+0x7CCF3C..0x7CD080:
// {"invites":[{"sessionid":"<len<=36>","from":"<decimal_accountId>","online_id":"<sender_name>"}]}
std::string PsnSessionStore::BuildInvitesJson() const {
    std::string out = "{\"invites\":[";
    for (size_t i = 0; i < pending_invites_.size(); ++i) {
        if (i > 0) out.push_back(',');
        out += "{\"sessionid\":\"" + JsonEscape(pending_invites_[i].session_id) +
               "\",\"from\":\"" + JsonEscape(pending_invites_[i].from_account_id) +
               "\",\"online_id\":\"" + JsonEscape(pending_invites_[i].from_online_id) + "\"}";
    }
    out += "]}";
    return out;
}

PsnSessionStore::HttpResult PsnSessionStore::HandleRequest(
    const std::string& method,
    const std::string& api_group,
    const std::string& path,
    const std::string& req_body) {
    HttpResult res;
    const std::string m = ToUpperAscii(method);
    const std::string lp = ToLowerAscii(path);
    const std::string lg = ToLowerAscii(api_group);

    // 1. Communication restriction check
    if (lp.find("communication/restriction") != std::string::npos ||
        lp.find("communicationrestriction") != std::string::npos ||
        lg.find("communicationrestriction") != std::string::npos) {
        res.response_json = "{\"restricted\":false,\"restriction\":false,\"status\":\"allowed\"}";
        return res;
    }

    // 2. Blocks list
    if (lp.find("/blocks") != std::string::npos) {
        res.response_json = "{\"blocks\":[],\"totalItemCount\":0}";
        return res;
    }

    // 3. Friends list
    if (lp.find("/friends") != std::string::npos) {
        res.response_json = "{\"friends\":[\"" + std::to_string(PeerAccountId()) + "\"],\"totalItemCount\":1}";
        return res;
    }

    // 4. Profiles
    if (lp.find("/profiles") != std::string::npos) {
        res.response_json = BuildProfilesJson(path);
        return res;
    }

    // 5. Basic presences
    if (lp.find("/basicpresences") != std::string::npos) {
        res.response_json = BuildBasicPresencesJson(path);
        return res;
    }

    // 6. Activities
    if (lp.find("/activities") != std::string::npos) {
        res.response_json = "{\"users\":[{\"accountId\":\"" + std::to_string(PeerAccountId()) +
                            "\",\"activities\":[]}]}";
        return res;
    }

    // 7. Crossplay web manager /v1/authorize
    if (lp.find("/v1/authorize") != std::string::npos) {
        const int32_t now_sec = static_cast<int32_t>(std::time(nullptr));
        const int32_t exp_sec = now_sec + 86400;
        const std::string header_json = "{\"alg\":\"HS256\",\"typ\":\"JWT\"}"; // 27 bytes -> zero padding
        std::string payload_json = "{\"iat\":" + std::to_string(now_sec) +
                                   ",\"exp\":" + std::to_string(exp_sec) + "}";
        while ((payload_json.size() % 3) != 0) {
            payload_json.push_back(' ');
        }
        // Exactly 2 dots (3 parts): GhostOfTsushima.exe+0x7CCB73 splits into a fixed 3-element stack array.
        const std::string jwt = Base64UrlEncode(header_json) + "." +
                                Base64UrlEncode(payload_json) + ".gotcoopsig";
        res.response_json = "{\"token\":\"" + jwt + "\",\"iat\":" +
                            std::to_string(now_sec) + ",\"exp\":" +
                            std::to_string(exp_sec) + "}";
        return res;
    }

    // 8. Invites / invitations
    if (lp.find("/v1/invites") != std::string::npos || lp.find("invitations") != std::string::npos) {
        if (m == "POST") {
            std::string body_sid = ExtractJsonStringField(req_body, "sessionid");
            if (body_sid.empty()) body_sid = ExtractJsonStringField(req_body, "sessionId");
            if (is_host_ && !body_sid.empty() && body_sid.size() <= 36) {
                host_session_id_ = body_sid;
            }
            if (is_host_) {
                host_session_active_ = true;
            }
            const std::string& target_sid = is_host_ ? host_session_id_ : guest_solo_session_id_;
            res.outbound_signal_json = "{\"type\":\"invite\",\"sessionId\":\"" +
                                       JsonEscape(target_sid) +
                                       "\",\"fromAccountId\":\"" + std::to_string(LocalAccountId()) +
                                       "\",\"fromOnlineId\":\"" + JsonEscape(local_name_) + "\"}";
            res.response_json = "{\"status\":\"ok\",\"invites\":[]}";
        } else if (m == "DELETE") {
            pending_invites_.clear();
            res.response_json = "{\"status\":\"ok\"}";
        } else {
            res.response_json = BuildInvitesJson();
        }
        return res;
    }

    // 9. Explicit Join (/v1/join)
    // Verified parser GhostOfTsushima.exe+0x7D02D0..0x7D0333 checks top-level 1-element nonPsnPlayers[0].playerId!
    if (lp.find("/v1/join") != std::string::npos) {
        std::string sid = ExtractJsonStringField(req_body, "sessionid");
        if (sid.empty()) sid = ExtractJsonStringField(req_body, "sessionId");
        if (sid.empty()) sid = ExtractQueryParam(path, "sessionid");
        if (!sid.empty() && sid.size() <= 36 && sid != guest_solo_session_id_) {
            host_session_id_ = sid;
        }
        guest_joined_host_ = true;
        pending_invites_.erase(
            std::remove_if(pending_invites_.begin(), pending_invites_.end(),
                           [this](const PendingInvite& inv) {
                               return inv.session_id == host_session_id_;
                           }),
            pending_invites_.end());

        res.outbound_signal_json = "{\"type\":\"member_joined\",\"accountId\":\"" +
                                   std::to_string(LocalAccountId()) +
                                   "\",\"onlineId\":\"" + JsonEscape(local_name_) +
                                   "\",\"sessionId\":\"" + JsonEscape(host_session_id_) + "\"}";
        res.response_json = "{\"nonPsnPlayers\":[{\"playerId\":\"" +
                            std::to_string(LocalAccountId()) +
                            "\"}],\"playerSessions\":[" + BuildSessionObjectJson(true) +
                            "],\"sessionId\":\"" + JsonEscape(host_session_id_) + "\"}";
        return res;
    }

    // 10. Session manager / playerSessions / cpwebmgr /v1/session(s)
    if (lg.find("sessionmanager") != std::string::npos ||
        lp.find("playersessions") != std::string::npos ||
        lp.find("/v1/session") != std::string::npos ||
        lp.find("/v1/sessions") != std::string::npos) {
        std::string req_sid = ExtractJsonStringField(req_body, "sessionid");
        if (req_sid.empty()) req_sid = ExtractJsonStringField(req_body, "sessionId");
        if (req_sid.empty()) req_sid = ExtractQueryParam(path, "sessionid");
        std::string custom = ExtractJsonStringField(req_body, "customData1");

        const bool targets_host_sid = (!req_sid.empty() && req_sid == host_session_id_);
        const bool targets_guest_solo = (!req_sid.empty() && req_sid == guest_solo_session_id_);

        if (m == "DELETE") {
            if (!is_host_ && targets_guest_solo) {
                // Keep host_session_active_ intact
            } else if (!is_host_ && targets_host_sid) {
                guest_joined_host_ = false;
            } else if (is_host_) {
                host_session_active_ = false;
            }
            res.response_json = "{\"status\":\"ok\"}";
            return res;
        }

        if (m == "GET") {
            if (targets_guest_solo) {
                res.response_json = BuildPlayerSessionsJson(false);
            } else {
                res.response_json = BuildPlayerSessionsJson(true);
            }
            return res;
        }

        // POST / PUT / PATCH
        if (is_host_) {
            if (!req_sid.empty() && req_sid.size() <= 36 && req_sid != guest_solo_session_id_) {
                host_session_id_ = req_sid;
            }
            if (!custom.empty()) {
                host_custom_data1_ = custom;
            }
            host_session_active_ = true;
            leader_account_id_ = std::to_string(kHostAccountId);
            res.outbound_signal_json = BuildActiveHostInviteSignal();
            res.response_json = BuildPlayerSessionsJson(true);
        } else {
            if (targets_host_sid) {
                res.response_json = BuildPlayerSessionsJson(true);
            } else {
                // Guest's own solo lobby: keep strictly separate from Host's session state.
                if (!custom.empty()) {
                    guest_solo_custom_data1_ = custom;
                }
                res.response_json = BuildPlayerSessionsJson(false);
            }
        }
        return res;
    }

    // 11. Matches
    if (lp.find("/v1/matches") != std::string::npos) {
        res.response_json = "{\"matchId\":\"gotcoop-match-0001\",\"status\":\"PLAYING\"}";
        return res;
    }

    // 12. Entitlements
    if (lp.find("entitlement") != std::string::npos || lg.find("entitlement") != std::string::npos) {
        res.response_json = "{\"entitlements\":[],\"gotCoopEmulated\":true}";
        return res;
    }

    // 13. Fallback
    res.response_json = "{\"status\":\"ok\",\"gotCoopEmulated\":true}";
    return res;
}

void PsnSessionStore::ApplyRemoteSignal(
    const std::string& json_signal,
    std::vector<std::string>& out_push_events) {
    const std::string type = ExtractJsonStringField(json_signal, "type");
    if (type == "peer_identity") {
        std::string online_id = ExtractJsonStringField(json_signal, "onlineId");
        if (!online_id.empty()) {
            peer_name_ = online_id;
        }
        peer_connected_ = true;
        out_push_events.emplace_back("np:service:friendlist:friend");
        out_push_events.emplace_back("np:service:presence2:onlineStatus");
        return;
    }

    if (type == "host_session_invite") {
        if (!is_host_) {
            std::string sid = ExtractJsonStringField(json_signal, "sessionId");
            if (!sid.empty() && sid.size() <= 36) {
                host_session_id_ = sid;
            }
            std::string custom = ExtractJsonStringField(json_signal, "customData1");
            if (!custom.empty()) {
                host_custom_data1_ = custom;
            }
            host_session_active_ = true;
            leader_account_id_ = std::to_string(kHostAccountId);

            std::string from_account = ExtractJsonStringField(json_signal, "fromAccountId");
            if (from_account.empty()) from_account = std::to_string(kHostAccountId);
            std::string from_online = ExtractJsonStringField(json_signal, "fromOnlineId");
            if (from_online.empty()) from_online = peer_name_;
            UpsertPendingInvite(host_session_id_, from_account, from_online);

            out_push_events.emplace_back("psn:sessionManager:ps:invitations:created");
            out_push_events.emplace_back("psn:sessionManager:playerSession:created");
        }
        return;
    }

    if (type == "member_joined") {
        guest_joined_host_ = true;
        std::string online_id = ExtractJsonStringField(json_signal, "onlineId");
        if (!online_id.empty()) {
            peer_name_ = online_id;
        }
        out_push_events.emplace_back("psn:sessionManager:ps:m:players:created");
        return;
    }

    if (type == "session_sync") {
        if (!is_host_) {
            std::string sid = ExtractJsonStringField(json_signal, "sessionId");
            if (!sid.empty() && sid.size() <= 36) {
                host_session_id_ = sid;
            }
            std::string custom = ExtractJsonStringField(json_signal, "customData1");
            if (!custom.empty()) {
                host_custom_data1_ = custom;
            }
            std::string leader = ExtractJsonStringField(json_signal, "leaderAccountId");
            if (!leader.empty()) {
                leader_account_id_ = leader;
            }
            host_session_active_ = true;
            out_push_events.emplace_back("psn:sessionManager:playerSession:created");
            out_push_events.emplace_back("psn:sessionManager:ps:customData1:updated");
        }
        return;
    }

    if (type == "invite") {
        std::string sid = ExtractJsonStringField(json_signal, "sessionId");
        if (sid.empty() || sid.size() > 36) {
            sid = host_session_id_;
        } else if (!is_host_) {
            host_session_id_ = sid;
        }
        std::string from_account = ExtractJsonStringField(json_signal, "fromAccountId");
        if (from_account.empty()) from_account = std::to_string(PeerAccountId());
        std::string from_online = ExtractJsonStringField(json_signal, "fromOnlineId");
        if (from_online.empty()) from_online = peer_name_;

        UpsertPendingInvite(sid, from_account, from_online);
        host_session_active_ = true;
        out_push_events.emplace_back("psn:sessionManager:ps:invitations:created");
        return;
    }
}

} // namespace gotcoop
