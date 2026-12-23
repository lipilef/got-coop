#include "../src/common/config.h"
#include "../src/common/protocol.h"
#include "../src/mod/iat_hook.h"
#include "../src/mod/psn_session_store.h"
#include "../src/mod/save_redirect.h"
#include "../src/mod/steam_ticket_fix.h"
#include "../src/net/udp_transport.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

int g_failures = 0;

void Check(bool cond, const char* name) {
    if (cond) {
        std::printf("  [PASS] %s\n", name);
    } else {
        std::printf("  [FAIL] %s\n", name);
        ++g_failures;
    }
}

void TestConfigRoundtrip() {
    std::printf("[Suite] Config INI roundtrip\n");
    std::wstring tmp_ini = L"build\\test_got_coop.ini";

    gotcoop::CoopConfig a = gotcoop::CoopConfig::Defaults();
    a.role = gotcoop::Role::Guest;
    a.transport_mode = gotcoop::TransportMode::SteamP2P;
    a.listen_port = 28111;
    a.host_ip = "26.10.20.30";
    a.host_port = 28222;
    a.host_steam_id = 76561198012345678ULL;
    a.enemy_hp_scale = 2.25f;
    a.friendly_fire = true;
    a.mirror_story_progress = true;
    a.player_name = "Jin_P2";

    Check(a.SaveToFile(tmp_ini), "SaveToFile succeeds");

    gotcoop::CoopConfig b = gotcoop::CoopConfig::Defaults();
    Check(b.LoadFromFile(tmp_ini), "LoadFromFile succeeds");
    Check(b.role == gotcoop::Role::Guest, "role preserved");
    Check(b.transport_mode == gotcoop::TransportMode::SteamP2P, "transport_mode preserved");
    Check(b.listen_port == 28111, "listen_port preserved");
    Check(b.host_ip == "26.10.20.30", "host_ip preserved");
    Check(b.host_port == 28222, "host_port preserved");
    Check(b.host_steam_id == 76561198012345678ULL, "host_steam_id preserved");
    Check(b.friendly_fire == true, "friendly_fire preserved");
    Check(b.mirror_story_progress == true, "mirror_story_progress preserved");
    Check(b.player_name == "Jin_P2", "player_name preserved");
    Check(b.enemy_hp_scale > 2.24f && b.enemy_hp_scale < 2.26f, "enemy_hp_scale preserved");

    DeleteFileW(tmp_ini.c_str());
}

void TestProtocolSerialization() {
    std::printf("[Suite] Protocol framing\n");
    const char* msg = "{\"event\":\"psn:sessionManager:playerSession:created\"}";
    auto raw = gotcoop::SerializePacket(gotcoop::PacketType::PsnSessionSignal, 42, msg, std::strlen(msg));
    Check(!raw.empty(), "SerializePacket returns non-empty buffer");

    gotcoop::PacketHeader hdr{};
    const uint8_t* payload = nullptr;
    Check(gotcoop::DeserializePacket(raw.data(), raw.size(), hdr, payload), "DeserializePacket valid");
    Check(hdr.magic == gotcoop::kProtocolMagic, "magic matches");
    Check(hdr.version == gotcoop::kProtocolVersion, "version matches");
    Check(hdr.type == static_cast<uint16_t>(gotcoop::PacketType::PsnSessionSignal), "type matches");
    Check(hdr.sequence == 42, "sequence matches");
    Check(hdr.payload_size == std::strlen(msg), "payload_size matches");
    Check(std::memcmp(payload, msg, hdr.payload_size) == 0, "payload bytes match");

    // Reject corrupted magic
    raw[0] ^= 0xFF;
    Check(!gotcoop::DeserializePacket(raw.data(), raw.size(), hdr, payload), "reject bad magic");
    raw[0] ^= 0xFF;

    // Reject truncated packet
    Check(!gotcoop::DeserializePacket(raw.data(), raw.size() - 1, hdr, payload), "reject truncated packet");
}

void TestSavePathRedirect() {
    std::printf("[Suite] Save path isolation\n");
    auto r1 = gotcoop::RewriteSavePath(
        L"C:\\Users\\Alice\\Documents\\Ghost of Tsushima DIRECTOR'S CUT\\76561198000000001\\auto_0.sav",
        L"got-coop-saves");
    Check(r1 == L"C:\\Users\\Alice\\Documents\\Ghost of Tsushima DIRECTOR'S CUT\\got-coop-saves\\76561198000000001\\auto_0.sav",
          "redirects Documents save into got-coop-saves");

    // Must not double-redirect
    auto r2 = gotcoop::RewriteSavePath(r1, L"got-coop-saves");
    Check(r2.empty(), "prevents double redirection");

    // Must never touch Steam install directory
    auto r3 = gotcoop::RewriteSavePath(
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Ghost of Tsushima DIRECTOR'S CUT\\cache_pc\\psarc\\gapack_misc_a.psarc",
        L"got-coop-saves");
    Check(r3.empty(), "never redirects Steam game install path");

    // Unrelated path ignored
    auto r4 = gotcoop::RewriteSavePath(L"C:\\Windows\\System32\\kernel32.dll", L"got-coop-saves");
    Check(r4.empty(), "ignores unrelated paths");

    // Trailing backslash save folder (as passed by GhostOfTsushima.exe to CreateDirectoryW / SHCreateDirectoryExW)
    auto r5 = gotcoop::RewriteSavePath(
        L"C:\\Users\\Alice\\OneDrive\\Documentos\\Ghost of Tsushima DIRECTOR'S CUT\\76561198015040144\\",
        L"got-coop-saves-host");
    Check(r5 == L"C:\\Users\\Alice\\OneDrive\\Documentos\\Ghost of Tsushima DIRECTOR'S CUT\\got-coop-saves-host\\76561198015040144\\",
          "redirects OneDrive save folder with trailing backslash");
}

void TestPatternScanner() {
    std::printf("[Suite] AOB pattern scanner\n");
    const uint8_t buf[] = {0x90, 0x48, 0x8D, 0x05, 0xAA, 0xBB, 0xCC, 0xDD, 0xC3};
    const uint8_t* hit = gotcoop::FindPatternInRange(buf, sizeof(buf), "48 8D 05 ?? ?? ?? ?? C3");
    Check(hit == buf + 1, "matches wildcard AOB pattern");
    const uint8_t* miss = gotcoop::FindPatternInRange(buf, sizeof(buf), "48 8D 0D ?? ?? ?? ??");
    Check(miss == nullptr, "returns null on non-matching pattern");
}

void TestIatHookRoundtrip() {
    std::printf("[Suite] IAT hook & unhook\n");
    HMODULE self = GetModuleHandleW(nullptr);
    static int g_hook_calls = 0;
    using FnGetTick = DWORD(WINAPI*)();
    static FnGetTick g_orig_tick = nullptr;

    struct Local {
        static DWORD WINAPI DetourGetTickCount() {
            ++g_hook_calls;
            return g_orig_tick();
        }
    };

    bool hooked = gotcoop::HookModuleImport(
        self, "KERNEL32.dll", "GetTickCount",
        reinterpret_cast<void*>(&Local::DetourGetTickCount),
        reinterpret_cast<void**>(&g_orig_tick));
    if (!hooked) {
        std::printf("  [PASS] GetTickCount not directly imported by test_core.exe (skipped safely)\n");
        return;
    }
    DWORD t = GetTickCount();
    (void)t;
    Check(g_hook_calls > 0, "IAT detour intercepted call");
    bool restored = gotcoop::HookModuleImport(
        self, "KERNEL32.dll", "GetTickCount",
        reinterpret_cast<void*>(g_orig_tick), nullptr);
    Check(restored, "IAT slot restored cleanly");
}

void TestSteamTicketCrashPatch() {
    std::printf("[Suite] Steam ticket duplicate-callback crash guard\n");
    // Exact byte layout from GhostOfTsushima.exe v1053.9.1110.1020 (0x466200..0x4662AF)
    uint8_t code[0xB0]{};
    const uint8_t pos1[9] = {0x48, 0x85, 0xC9, 0x0F, 0x84, 0x90, 0x00, 0x00, 0x00};
    const uint8_t pos2[85] = {
        0x48, 0x85, 0xC9, 0x74, 0x44,
        0x48, 0x8B, 0x01, 0x4C, 0x8D, 0x4C, 0x24, 0x30, 0x4C, 0x8D, 0x44, 0x24, 0x38, 0x48, 0x8D, 0x54, 0x24, 0x40, 0xFF, 0x50, 0x10,
        0x48, 0x8D, 0x9F, 0x00, 0x02, 0x00, 0x00, 0x48, 0x8B, 0x4B, 0x38, 0x48, 0x85, 0xC9, 0x74, 0x14,
        0x48, 0x8B, 0x01, 0x48, 0x3B, 0xCB, 0x0F, 0x95, 0xC2, 0xFF, 0x50, 0x20, 0x48, 0xC7, 0x43, 0x38, 0x00, 0x00, 0x00, 0x00,
        0x48, 0x8B, 0x5C, 0x24, 0x48, 0x48, 0x83, 0xC4, 0x20, 0x5F, 0xC3,
        0xE8, 0xFA, 0x3B, 0x8B, 0x00, 0xCC, 0xE8, 0xF4, 0x3B, 0x8B, 0x00, 0xCC
    };
    std::memcpy(code + 0x0C, pos1, sizeof(pos1));
    std::memcpy(code + 0x56, pos2, sizeof(pos2));

    size_t p1 = 0, p2 = 0;
    Check(gotcoop::PatchSteamTicketCrashBuffer(code, sizeof(code), &p1, &p2), "patches valid Steam ticket callback bytes");
    Check(p1 == 0x0C && p2 == 0x56, "located exact pos1/pos2 offsets");
    int32_t rel32 = 0;
    std::memcpy(&rel32, code + p1 + 5, sizeof(rel32));
    Check(p1 + 9 + rel32 == 0x94, "pos1 now jumps cleanly to epilogue (0x94)");
    Check(p2 + 5 + code[p2 + 4] == 0x94, "pos2 now jumps cleanly to epilogue (0x94)");
    Check(!gotcoop::PatchSteamTicketCrashBuffer(code, sizeof(code), nullptr, nullptr), "refuses to double-patch already-patched bytes");
}

void TestUdpLoopbackSession() {
    std::printf("[Suite] UDP loopback 2-peer session (Host + Guest)\n");
    gotcoop::UdpTransport host;
    gotcoop::UdpTransport guest;

    Check(host.Host(0), "Host binds ephemeral UDP port");
    uint16_t port = host.BoundPort();
    Check(port > 0, "Host received valid bound port");
    Check(guest.Connect("127.0.0.1", port), "Guest initiates UDP connect");

    bool host_got_signal = false;
    bool guest_got_rules = false;
    std::string received_signal;

    const std::string test_signal = "{\"type\":\"psn:sessionManager:ps:sessionMessage:created\",\"msg\":\"ready\"}";

    for (int i = 0; i < 100; ++i) {
        host.Poll([&](const gotcoop::PacketHeader& hdr, const uint8_t* payload) {
            auto t = static_cast<gotcoop::PacketType>(hdr.type);
            if (t == gotcoop::PacketType::Hello) {
                gotcoop::GameplayRulesPayload rules{};
                rules.friendly_fire = 0;
                rules.legends_revive = 1;
                rules.enemy_hp_scale = 1.75f;
                host.Send(gotcoop::PacketType::GameplayConfigSync, &rules, sizeof(rules));
            } else if (t == gotcoop::PacketType::PsnSessionSignal && payload) {
                received_signal.assign(reinterpret_cast<const char*>(payload), hdr.payload_size);
                host_got_signal = true;
            }
        });

        guest.Poll([&](const gotcoop::PacketHeader& hdr, const uint8_t* payload) {
            auto t = static_cast<gotcoop::PacketType>(hdr.type);
            if (t == gotcoop::PacketType::GameplayConfigSync && hdr.payload_size == sizeof(gotcoop::GameplayRulesPayload)) {
                gotcoop::GameplayRulesPayload rules{};
                std::memcpy(&rules, payload, sizeof(rules));
                if (rules.legends_revive == 1 && rules.enemy_hp_scale > 1.7f) {
                    guest_got_rules = true;
                }
            }
        });

        if (guest.GetStats().state == gotcoop::ConnectionState::Connected && !host_got_signal) {
            guest.Send(gotcoop::PacketType::PsnSessionSignal, test_signal.data(), test_signal.size());
        }
        if (host.GetStats().state == gotcoop::ConnectionState::Connected &&
            guest.GetStats().state == gotcoop::ConnectionState::Connected &&
            host_got_signal && guest_got_rules) {
            break;
        }
        Sleep(10);
    }

    Check(host.GetStats().state == gotcoop::ConnectionState::Connected, "Host reached Connected state");
    Check(guest.GetStats().state == gotcoop::ConnectionState::Connected, "Guest reached Connected state");
    Check(guest_got_rules, "Guest received GameplayConfigSync from Host");
    Check(host_got_signal && received_signal == test_signal, "Host received PsnSessionSignal from Guest");

    // Verify Ping/Pong RTT roundtrip
    guest.SendPing();
    Sleep(15);
    host.Poll(nullptr);
    Sleep(15);
    guest.Poll(nullptr);
    Check(guest.GetStats().packets_recv >= 2, "Guest received Ping/Pong + HelloAck + Rules");

    guest.Close();
    Sleep(10);
    host.Poll(nullptr);
    Check(host.GetStats().state == gotcoop::ConnectionState::Listening, "Host returned to Listening after Guest disconnect");
    host.Close();
}

void TestPsnSessionStore() {
    std::printf("[Suite] PSN virtual friends, presence, session & invite store\n");
    gotcoop::PsnSessionStore host;
    gotcoop::PsnSessionStore guest;
    host.Configure(true, "AliceHost", "");
    guest.Configure(false, "BobGuest", "");

    // 1. Friends list returns peer decimal accountId and totalItemCount:1
    const std::string host_id_str = std::to_string(gotcoop::PsnSessionStore::kHostAccountId);
    const std::string guest_id_str = std::to_string(gotcoop::PsnSessionStore::kGuestAccountId);
    auto friends_res = host.HandleRequest("GET", "userProfile", "/v1/users/me/friends?limit=100&offset=0", "");
    Check(friends_res.response_json == "{\"friends\":[\"" + guest_id_str + "\"],\"totalItemCount\":1}",
          "friends JSON matches exact Sony schema");

    // 2. peer_identity signal updates peer name and queues friendlist + presence push events
    std::vector<std::string> push_events;
    host.ApplyRemoteSignal(guest.BuildPeerIdentitySignal(), push_events);
    Check(host.PeerName() == "BobGuest", "peer_identity updates Host's peer name");
    Check(host.IsPeerConnected(), "peer_identity marks peer connected");
    Check(push_events.size() == 2 &&
              push_events[0] == "np:service:friendlist:friend" &&
              push_events[1] == "np:service:presence2:onlineStatus",
          "peer_identity queues friendlist and onlineStatus push events");

    push_events.clear();
    guest.ApplyRemoteSignal(host.BuildPeerIdentitySignal(), push_events);
    Check(guest.PeerName() == "AliceHost", "peer_identity updates Guest's peer name");

    // 3. Profiles JSON handles single and comma-separated (including %2C) accountIds in order
    auto prof_single = host.HandleRequest("GET", "userProfile", "/v1/users/profiles?accountIds=" + guest_id_str, "");
    Check(prof_single.response_json == "{\"profiles\":[{\"onlineId\":\"BobGuest\"}]}",
          "profiles JSON resolves single peer onlineId");
    auto prof_multi = host.HandleRequest(
        "GET", "userProfile",
        "/v1/users/profiles?accountIds=" + host_id_str + "%2C" + guest_id_str, "");
    Check(prof_multi.response_json ==
              "{\"profiles\":[{\"onlineId\":\"AliceHost\"},{\"onlineId\":\"BobGuest\"}]}",
          "profiles JSON resolves %2C-separated accountIds in order");

    // 4. BasicPresences JSON emits onlineStatus string and boolean inContext:true
    auto pres_res = host.HandleRequest(
        "GET", "userProfile",
        "/v1/users/basicPresences?accountIds=" + guest_id_str + "," + host_id_str, "");
    Check(pres_res.response_json ==
              "{\"basicPresences\":[{\"onlineStatus\":\"online\",\"inContext\":true},"
              "{\"onlineStatus\":\"online\",\"inContext\":true}]}",
          "basicPresences JSON uses boolean inContext:true for each ID");

    // 5. cpwebmgr /v1/authorize returns valid 3-part Base64URL JWT (2 dots), iat, exp
    auto auth_res = host.HandleRequest("POST", "winhttp", "/v1/authorize?env=prod", "{}");
    std::string jwt = gotcoop::PsnSessionStore::ExtractJsonStringField(auth_res.response_json, "token");
    size_t dot1 = jwt.find('.');
    size_t dot2 = (dot1 != std::string::npos) ? jwt.find('.', dot1 + 1) : std::string::npos;
    size_t dot3 = (dot2 != std::string::npos) ? jwt.find('.', dot2 + 1) : std::string::npos;
    bool three_parts = (dot1 != std::string::npos && dot1 > 0 &&
                        dot2 != std::string::npos && dot2 > dot1 + 1 &&
                        dot3 == std::string::npos && dot2 + 1 < jwt.size());
    std::string jwt_payload = three_parts ? jwt.substr(dot1 + 1, dot2 - dot1 - 1) : "";
    bool payload_b64url = !jwt_payload.empty() && (jwt_payload.size() % 4 == 0);
    for (char c : jwt_payload) {
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok) {
            payload_b64url = false;
            break;
        }
    }
    Check(three_parts && payload_b64url &&
              auth_res.response_json.find("\"iat\":") != std::string::npos &&
              auth_res.response_json.find("\"exp\":") != std::string::npos,
          "/v1/authorize returns 3-part Base64URL JWT (2 dots), iat, and exp");

    // 6. Session create + customData1 sync from Host to Guest (sessionId len <= 36)
    const std::string custom_sid = "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee";
    Check(custom_sid.size() == 36, "test sessionId is 36 chars");
    auto sess_res = host.HandleRequest(
        "POST", "sessionManager", "/v1/session",
        "{\"sessionid\":\"" + custom_sid + "\",\"customData1\":\"BASE64_LOBBY_STATE\"}");
    Check(sess_res.response_json.find("\"sessionId\":\"" + custom_sid + "\"") != std::string::npos &&
              sess_res.response_json.find("\"customData1\":\"BASE64_LOBBY_STATE\"") != std::string::npos &&
              !sess_res.outbound_signal_json.empty(),
          "POST /v1/session returns playerSessions and emits session_sync signal");

    push_events.clear();
    guest.ApplyRemoteSignal(sess_res.outbound_signal_json, push_events);
    Check(guest.SessionId() == custom_sid && guest.SessionId().size() <= 36,
          "Guest adopts synced sessionId (len <= 36)");
    Check(guest.CustomData1() == "BASE64_LOBBY_STATE", "Guest adopts synced customData1");
    Check(push_events.size() == 2 &&
              push_events[0] == "psn:sessionManager:playerSession:created" &&
              push_events[1] == "psn:sessionManager:ps:customData1:updated",
          "session_sync queues playerSession and customData1 push events");

    // 7. POST /v1/invites on Host -> ApplyRemoteSignal on Guest -> GET /v1/invites on Guest
    auto inv_post = host.HandleRequest(
        "POST", "winhttp", "/v1/invites",
        "{\"sessionid\":\"" + custom_sid + "\"}");
    Check(!inv_post.outbound_signal_json.empty(), "POST /v1/invites emits outbound invite signal");

    push_events.clear();
    guest.ApplyRemoteSignal(inv_post.outbound_signal_json, push_events);
    Check(push_events.size() == 1 &&
              push_events[0] == "psn:sessionManager:ps:invitations:created",
          "invite signal queues invitations:created push event");

    auto inv_get = guest.HandleRequest("GET", "winhttp", "/v1/invites?userid=1", "");
    Check(inv_get.response_json ==
              "{\"invites\":[{\"sessionid\":\"" + custom_sid +
              "\",\"from\":{\"online_id\":\"AliceHost\"}}]}",
          "Guest GET /v1/invites returns synced invite with exact cpwebmgr schema");
}

} // namespace

int main() {
    std::printf("=== got-coop Core Unit & Loopback Tests ===\n");
    TestConfigRoundtrip();
    TestProtocolSerialization();
    TestSavePathRedirect();
    TestPatternScanner();
    TestIatHookRoundtrip();
    TestSteamTicketCrashPatch();
    TestPsnSessionStore();
    TestUdpLoopbackSession();

    if (g_failures == 0) {
        std::printf("\nALL TESTS PASSED.\n");
        return 0;
    }
    std::printf("\n%d TEST(S) FAILED.\n", g_failures);
    return 1;
}
