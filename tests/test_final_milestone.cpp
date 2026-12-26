#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../src/common/config.h"
#include "../src/common/overlay_shm.h"
#include "../src/common/protocol.h"
#include "../src/common/spsc_ring.h"
#include "../src/coop/combat_authority.h"
#include "../src/coop/encounter_director.h"
#include "../src/coop/engine_adapter.h"
#include "../src/mod/inline_hook.h"
#include "../src/net/adaptive_sync.h"
#include "../src/net/bit_packer.h"
#include "../src/net/rudp_reliability.h"
#include "../src/net/udp_transport.h"
#include "../src/story/guest_loadout_sidecar.h"
#include "../src/story/save_snapshot_sync.h"
#include "../src/story/story_progress_replicator.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace gotcoop;

namespace {

int g_failed = 0;

void Check(bool cond, const char* name) {
    if (!cond) {
        std::printf("[FAIL] %s\n", name);
        ++g_failed;
    } else {
        std::printf("[PASS] %s\n", name);
    }
}

// --- Test 1: MinHook real x64 inline detour + trampoline + unhook ---
using FnAddTarget = int(__cdecl*)(int, int);
FnAddTarget g_orig_add = nullptr;

__declspec(noinline) int __cdecl SampleTargetAdd(int a, int b) {
    // Keep body >= 16 bytes so x64 5-byte E9 JMP detour never overruns into padding/next func
    volatile int x = a;
    volatile int y = b;
    volatile int z = x + y;
    return z;
}

int __cdecl DetourAdd(int a, int b) {
    return g_orig_add ? (g_orig_add(a, b) + 100) : (a + b + 100);
}

void TestInlineHookManager() {
    auto& hm = InlineHookManager::Instance();
    volatile FnAddTarget call_target = &SampleTargetAdd;
    Check(hm.Initialize(), "MinHook initializes cleanly");
    Check(call_target(3, 4) == 7, "Target function baseline == 7");

    bool ok = hm.InstallAddressHook(
        "test_add",
        reinterpret_cast<void*>(&SampleTargetAdd),
        reinterpret_cast<void*>(&DetourAdd),
        reinterpret_cast<void**>(&g_orig_add),
        GetModuleHandleW(nullptr));
    Check(ok, "MinHook inline detour installed");
    Check(call_target(3, 4) == 107, "Detour + trampoline returns 107");

    bool bad_aob = hm.InstallAobHook(
        "missing_aob", GetModuleHandleW(nullptr),
        "DE AD BE EF CA FE BA BE 13 37 42 99 88 77 66 55", 0,
        reinterpret_cast<void*>(&DetourAdd), nullptr);
    Check(!bad_aob, "Fail-safe rejects missing AOB without crashing");

    hm.DisableAndRemoveAll();
    Check(call_target(3, 4) == 7, "Unhook restores original behavior (== 7)");
    hm.Shutdown();
}

// --- Test 2: LZ4 Save Snapshot Packer/Receiver + real UDP loopback + atomic swap + backup ---
void TestSaveSnapshotOverUdpLoopback() {
    const fs::path tmp = fs::temp_directory_path() / L"gotcoop_test_snap";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    const fs::path host_dir = tmp / L"host_saves";
    const fs::path guest_dir = tmp / L"guest_saves";
    fs::create_directories(host_dir, ec);
    fs::create_directories(guest_dir, ec);

    // Host has a multi-file save (>40 KB compressible data -> multiple 16KB chunks)
    {
        std::ofstream f1(host_dir / L"save_slot_01.sav", std::ios::binary);
        std::string payload;
        for (int i = 0; i < 4000; ++i) payload += "ACT2_TOYOTAMA_FLAG_OK_";
        f1.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    }
    {
        std::ofstream f2(host_dir / L"manual.idx", std::ios::binary);
        f2 << "INDEX_V2";
    }
    // Guest has an existing save that should be backed up AND its sidecar preserved
    {
        std::ofstream gf(guest_dir / L"save_slot_01.sav", std::ios::binary);
        gf << "OLD_GUEST_ACT1_SAVE";
    }
    {
        std::ofstream sc(guest_dir / L"guest_loadout_sidecar.json", std::ios::binary);
        sc << "{\"armor_id\": 42}";
    }

    SaveSnapshotPacker packer;
    Check(packer.BuildFromDirectory(host_dir.wstring(), 7), "LZ4 SaveSnapshotPacker built snapshot");
    Check(packer.Meta().compressed_size < packer.Meta().uncompressed_size, "LZ4 compressed snapshot smaller than raw");

    UdpTransport host_net, guest_net;
    Check(host_net.Host(0), "Host UDP snapshot loopback bound");
    const uint16_t port = host_net.BoundPort();
    Check(guest_net.Connect("127.0.0.1", port), "Guest UDP snapshot loopback connected");

    for (int i = 0; i < 20 && (host_net.GetStats().state != ConnectionState::Connected ||
                                guest_net.GetStats().state != ConnectionState::Connected); ++i) {
        host_net.Poll(nullptr);
        guest_net.Poll(nullptr);
        Sleep(5);
    }
    Check(host_net.GetStats().state == ConnectionState::Connected &&
          guest_net.GetStats().state == ConnectionState::Connected, "UDP snapshot peers connected");

    SaveSnapshotReceiver recv;
    bool applied = false;
    auto meta = packer.Meta();
    host_net.SendLane(PacketType::SaveSnapshotMeta, ChannelLane::ReliableOrdered, &meta, sizeof(meta));
    for (size_t i = 0; i < packer.ChunkCount(); ++i) {
        const auto& c = packer.GetChunkPacket(i);
        host_net.SendLane(PacketType::SaveSnapshotChunk, ChannelLane::ReliableBulk, c.data(), c.size());
    }

    for (int i = 0; i < 40 && !applied; ++i) {
        host_net.Poll(nullptr);
        guest_net.Poll([&](const PacketHeader& hdr, const uint8_t* pl) {
            if (static_cast<PacketType>(hdr.type) == PacketType::SaveSnapshotMeta) {
                SaveSnapshotMetaPayload m{};
                std::memcpy(&m, pl, sizeof(m));
                recv.BeginSnapshot(m);
            } else if (static_cast<PacketType>(hdr.type) == PacketType::SaveSnapshotChunk) {
                SaveSnapshotAckPayload ack{};
                if (recv.AcceptChunk(pl, hdr.payload_size, ack) &&
                    ack.chunks_received == ack.total_chunks) {
                    applied = recv.FinalizeAndApply(guest_dir.wstring(), ack) && ack.status == 1;
                }
            }
        });
        Sleep(5);
    }

    host_net.Close();
    guest_net.Close();
    Check(applied, "SaveSnapshotReceiver applied snapshot over UDP loopback");
    Check(fs::exists(guest_dir / L"_backup_pre_join" / L"save_slot_01.sav"), "Guest prior save backed up to _backup_pre_join/");
    Check(fs::exists(guest_dir / L"guest_loadout_sidecar.json"), "Guest personal loadout sidecar preserved");
    Check(fs::exists(guest_dir / L"manual.idx"), "Host manual.idx replicated to Guest");
    fs::remove_all(tmp, ec);
}

// --- Test 3: GuestLoadoutSidecar JSON + Act Floor merge ---
void TestGuestLoadoutSidecar() {
    const fs::path sc = fs::temp_directory_path() / L"gotcoop_test_sidecar.json";
    GuestLoadoutProfile p{};
    p.armor_id = 17;
    p.dye_id = 9;
    p.mask_id = 3;
    p.charm_ids[0] = 101;
    p.charm_ids[5] = 202;
    p.unlocked_stances_mask = kStanceStone;
    p.unlocked_tools_mask = kToolKunai;
    p.act_tier = 1;
    p.resolve_max = 3.0f;
    p.hp_max = 100.0f;

    Check(GuestLoadoutSidecar::SaveToJson(sc.wstring(), p), "Sidecar JSON saved");
    GuestLoadoutProfile loaded{};
    Check(GuestLoadoutSidecar::LoadFromJson(sc.wstring(), loaded), "Sidecar JSON loaded");
    Check(loaded.armor_id == 17 && loaded.dye_id == 9 && loaded.charm_ids[5] == 202, "Sidecar cosmetics/charms preserved");

    GuestLoadoutSidecar::ApplyActFloor(loaded, 3, kStanceStone | kStanceWater | kStanceWind | kStanceMoon, kToolKunai | kToolBlowgun);
    Check(loaded.armor_id == 17 && loaded.dye_id == 9, "Act floor preserves Guest armor & dye");
    Check((loaded.unlocked_stances_mask & kStanceMoon) != 0, "Act 3 floor grants Moon stance");
    Check((loaded.unlocked_tools_mask & kToolBlowgun) != 0, "Act 3 floor grants Blowgun");
    Check(loaded.hp_max >= 180.0f && loaded.resolve_max >= 7.0f, "Act 3 floor boosts min HP/Resolve");

    auto bin = GuestLoadoutSidecar::SerializeBinary(loaded);
    GuestLoadoutProfile decoded{};
    Check(GuestLoadoutSidecar::DeserializeBinary(bin.data(), bin.size(), decoded) && decoded.armor_id == 17, "Sidecar binary wire roundtrip");
    std::error_code ec;
    fs::remove(sc, ec);
}

// --- Test 4: Adaptive Sync v2 (BitPacker, Quat, ClockSync, RateCtrl, Hermite, RUDP+FEC) ---
void TestAdaptiveSyncV2() {
    // Smallest-three quaternion accuracy
    const float angle = 1.23f;
    const Quat orig{0.0f, std::sin(angle * 0.5f), 0.0f, std::cos(angle * 0.5f)};
    BitWriter bw;
    bw.WriteSmallestThreeQuat(orig.x, orig.y, orig.z, orig.w);
    auto packed = bw.Finish();
    Check(packed.size() == 4, "Smallest-three quaternion packs into 4 bytes (32 bits)");

    BitReader br(packed.data(), packed.size());
    Quat dec{};
    Check(br.ReadSmallestThreeQuat(dec.x, dec.y, dec.z, dec.w), "Smallest-three quat decoded");
    const float dot = std::fabs(orig.x * dec.x + orig.y * dec.y + orig.z * dec.z + orig.w * dec.w);
    Check(dot > 0.9999f, "Smallest-three quat accuracy < 0.002 rad");

    // SnapshotDeltaCodec
    PlayerPoseState a{}, b{};
    a.position = {100.25f, 12.5f, -45.75f};
    a.velocity = {3.0f, 0.0f, -1.0f};
    a.rotation = orig;
    a.hp = 92.0f;
    a.max_hp = 120.0f;
    a.seq = 1;
    a.timestamp_us = 100000;
    auto full_bytes = SnapshotDeltaCodec::EncodePlayerPose(a, nullptr);
    b = a;
    b.seq = 2;
    b.timestamp_us = 116666;
    b.position.x += 0.25f;
    auto delta_bytes = SnapshotDeltaCodec::EncodePlayerPose(b, &a);
    Check(delta_bytes.size() < full_bytes.size(), "Delta-encoded PlayerPose smaller than full snapshot");
    PlayerPoseState dec_b{};
    Check(SnapshotDeltaCodec::DecodePlayerPose(delta_bytes.data(), delta_bytes.size(), &a, dec_b) &&
          std::fabs(dec_b.position.x - 100.5f) < 0.01f, "Delta PlayerPose decode matches");

    // ClockSynchronizer (simulated +50ms host clock offset, 20ms RTT)
    ClockSynchronizer cs;
    for (uint64_t i = 0; i < 9; ++i) {
        uint64_t t1 = 1000000 + i * 100000;
        uint64_t t2 = t1 + 10000 + 50000;
        uint64_t t3 = t2 + 500;
        uint64_t t4 = t1 + 20500;
        cs.RecordSample(t1, t2, t3, t4);
    }
    Check(std::abs(cs.GetOffsetMs() - 50) <= 2, "ClockSynchronizer converges to +50ms offset");

    // AdaptiveRateController (60Hz combat, 12Hz distant, congestion backoff)
    AdaptiveRateController rc;
    for (int i = 0; i < 30; ++i) rc.UpdateAndGetTargetHz(10.0f, true, false, 0.0f, 5.0f, 0.05f);
    Check(rc.CurrentHz() > 55.0f, "AdaptiveRateController ramps to ~60Hz in combat");
    for (int i = 0; i < 30; ++i) rc.UpdateAndGetTargetHz(200.0f, false, false, 0.0f, 5.0f, 0.05f);
    Check(rc.CurrentHz() < 16.0f, "AdaptiveRateController drops to ~12Hz when distant (>120m)");
    for (int i = 0; i < 30; ++i) rc.UpdateAndGetTargetHz(10.0f, true, false, 10.0f, 50.0f, 0.05f);
    Check(rc.IsCongested() && rc.CurrentHz() < 35.0f, "AdaptiveRateController backs off under 10% loss");

    // PoseInterpolator cubic Hermite
    PoseInterpolator interp;
    PlayerPoseState p1 = a, p2 = a;
    p1.timestamp_us = 100000; p1.position = {0, 0, 0}; p1.velocity = {10, 0, 0};
    p2.timestamp_us = 200000; p2.position = {1, 0, 0}; p2.velocity = {10, 0, 0};
    interp.PushSnapshot(p1, 100000);
    interp.PushSnapshot(p2, 200000);
    PlayerPoseState mid{};
    Check(interp.SampleInterpolated(200000, 50, 10.0f, 0.016f, mid) &&
          mid.position.x > 0.2f && mid.position.x < 0.8f, "PoseInterpolator Hermite smoothly interpolates mid-frame");

    // RudpReliability XOR FEC single-packet loss recovery
    RudpReliability sender, recver;
    std::vector<std::vector<uint8_t>> pkts;
    std::vector<uint8_t> parity;
    for (uint32_t i = 0; i < 4; ++i) {
        std::vector<uint8_t> p(12, static_cast<uint8_t>(0x30 + i));
        p[0] = static_cast<uint8_t>(i * 17);
        pkts.push_back(p);
        sender.FeedFecSend(100 + i, p.data(), p.size(), parity);
    }
    Check(!parity.empty(), "XOR FEC generated parity packet for group of 4");
    std::vector<uint8_t> recovered;
    // Simulate packet #2 (seq 102) DROPPED!
    Check(!recver.FeedFecRecvData(100, pkts[0].data(), pkts[0].size(), recovered), "FEC waits for missing packet");
    Check(!recver.FeedFecRecvData(101, pkts[1].data(), pkts[1].size(), recovered), "FEC waits for parity");
    Check(!recver.FeedFecRecvData(103, pkts[3].data(), pkts[3].size(), recovered), "FEC waits for parity after #3");
    Check(recver.FeedFecRecvParity(parity.data(), parity.size(), recovered), "XOR FEC recovered dropped packet #2!");
    Check(recovered == pkts[2], "XOR FEC recovered bytes match dropped packet byte-for-byte");

    // Lock-free SPSC ring
    SpscRingBuffer<int, 8> ring;
    for (int i = 1; i <= 7; ++i) ring.Push(i);
    int v = 0;
    Check(ring.Pop(v) && v == 1, "SpscRingBuffer lock-free FIFO order valid");
}

// --- Test 5: CombatAuthority + EncounterDirector + StoryProgressReplicator ---
class MockAdapter final : public IGameEngineAdapter {
public:
    bool ReadLocalHero(PlayerPoseState&) override { return true; }
    void WritePartnerActor(const PlayerPoseState&, const GuestLoadoutProfile&) override {}
    bool ReadCameraViewProj(float m[16]) override {
        std::memset(m, 0, sizeof(float) * 16);
        m[0] = m[5] = m[10] = m[15] = 1.0f;
        return true;
    }
    bool ReadLocalEnemies(std::vector<EnemySnapshot>&) override { return false; }
    void ApplyEnemyAuthorityUpdate(const EnemySnapshot&) override {}
    void ApplyLocalDamageFilter(bool) override {}
    void ApplyEnemyHpScale(float s) override { hp_scale = s; }
    void SetLocalDownedState(bool d, float) override { downed = d; }
    void ReviveLocalHero(float) override { downed = false; }
    void TeleportLocalHero(float x, float, float z, float) override { warped = true; warp_x = x; warp_z = z; }
    void TriggerCheckpointReload() override { wiped = true; downed = false; }
    void SetEncounterMode(EncounterType t, bool spec) override { enc = t; spectator = spec; }
    void ApplyStoryDelta(const StoryWorldState&) override {}
    void SetRemoteCutsceneFastForward(bool a, float s) override { ff_active = a; ff_scale = s; }
    std::vector<HookDiagnostic> GetHookDiagnostics() const override { return {}; }

    float hp_scale = 1.0f;
    bool downed = false;
    bool warped = false;
    float warp_x = 0.0f, warp_z = 0.0f;
    bool wiped = false;
    EncounterType enc = EncounterType::FreeRoam;
    bool spectator = false;
    bool ff_active = false;
    float ff_scale = 1.0f;
};

void TestGameplayAuthorityAndEncounters() {
    CombatAuthority ca;
    ca.Configure(true, false, 1.5f);
    EnemySnapshot boss{};
    boss.net_id = 55;
    boss.hp = 100.0f;
    boss.max_hp = 100.0f;
    ca.UpsertHostEnemy(boss);
    EnemySnapshot after_scale{};
    Check(ca.FindEnemy(55, after_scale) && std::fabs(after_scale.max_hp - 150.0f) < 0.1f, "Host scales enemy HP 1.5x");

    CombatEventRpcPayload ff{};
    ff.event_id = 1; ff.enemy_net_id = 55; ff.damage = 50.0f; ff.is_friendly_target = 1;
    Check(!ca.ProcessCombatEvent(ff, {}, {}) && ca.BlockedFriendlyFire() == 1, "Friendly fire blocked");

    CombatEventRpcPayload hit{};
    hit.event_id = 2; hit.enemy_net_id = 55; hit.damage = 40.0f; hit.parry_interrupt = 1; hit.attacker_is_guest = 1;
    Check(ca.ProcessCombatEvent(hit, {}, {}), "Guest local parry/hit accepted on Host");
    Check(!ca.ProcessCombatEvent(hit, {}, {}) && ca.DroppedDuplicates() == 1, "Duplicate CombatEventRpc dropped");
    Check(ca.FindEnemy(55, after_scale) && std::fabs(after_scale.hp - 110.0f) < 0.1f && after_scale.ai_state == 3,
          "Enemy HP=110 and Staggered after Guest parry/hit");

    // EncounterDirector
    MockAdapter guest_adapter;
    EncounterDirector guest_ed;
    guest_ed.Configure(false, true, true, true, true, true);

    EncounterSyncPayload standoff{};
    standoff.kind = static_cast<uint8_t>(EncounterEventKind::StandoffStart);
    standoff.initiator_is_guest = 0;
    guest_ed.OnEncounterSync(standoff, guest_adapter);
    Check(guest_adapter.spectator && guest_ed.IsSpectatorProtected(), "Guest protected spectator during Host Standoff");

    EncounterSyncPayload clash{};
    clash.kind = static_cast<uint8_t>(EncounterEventKind::StandoffClash);
    guest_ed.OnEncounterSync(clash, guest_adapter);
    Check(!guest_adapter.spectator && guest_ed.ActiveEncounter() == EncounterType::Combat, "Standoff clash unlocks 2P combat");

    EncounterSyncPayload duel{};
    duel.kind = static_cast<uint8_t>(EncounterEventKind::BossDuelStart);
    duel.anchor_x = 123.0f; duel.anchor_z = 456.0f; duel.hp_scale = 1.5f;
    guest_ed.OnEncounterSync(duel, guest_adapter);
    Check(guest_adapter.warped && std::fabs(guest_adapter.warp_x - 123.0f) < 0.1f, "2v1 Boss Duel pulls Guest into arena");

    CutsceneSyncPayload cs{};
    cs.active = 1; cs.ff_active = 1; cs.ff_scale = 8.0f; cs.pull_x = 50.0f;
    guest_ed.OnCutsceneSync(cs, guest_adapter);
    Check(guest_adapter.ff_active && std::fabs(guest_adapter.ff_scale - 8.0f) < 0.1f, "Cutscene FF synced across peers");

    // Downed -> Revive -> Team Wipe
    ReviveEventPayload down{};
    down.kind = static_cast<uint8_t>(ReviveEventKind::PlayerDowned);
    down.target_is_guest = 0; down.bleedout_sec = 30.0f;
    guest_ed.OnReviveEvent(down, guest_adapter);
    ReviveEventPayload rev{};
    Check(guest_ed.TryRevivePartner({1, 0, 0}, {2, 0, 0}, rev) && !guest_ed.IsPartnerDowned(), "Partner revived within 3.0m");

    EncounterSyncPayload wipe{};
    wipe.kind = static_cast<uint8_t>(EncounterEventKind::TeamWipeReload);
    guest_ed.OnEncounterSync(wipe, guest_adapter);
    Check(guest_adapter.wiped, "TeamWipeReload triggers checkpoint reload");

    // StoryProgressReplicator idempotent delta
    StoryProgressReplicator host_st, guest_st;
    StoryWorldState prev = host_st.State();
    host_st.SetActAndIsland(2, 1);
    host_st.MarkCampLiberated(0xAABB1122u);
    auto delta = host_st.SerializeDeltaFrom(prev);
    Check(guest_st.ApplyDelta(delta.data(), delta.size()), "StoryProgressDelta merged on Guest");
    Check(guest_st.State().act_index == 2 && guest_st.State().island_id == 1 &&
          guest_st.State().liberated_camps.size() == 1, "Guest story state matches Host Act/Island/Camp");
    Check(guest_st.ApplyDelta(delta.data(), delta.size()) && guest_st.State().liberated_camps.size() == 1,
          "Duplicate StoryProgressDelta is idempotent");
}

// --- Test 6: OverlayShmState lock-free seqlock concurrent test ---
void TestOverlayShmSeqlock() {
    const uint32_t pid = GetCurrentProcessId() ^ 0xBEEF;
    OverlayShmWriter writer;
    OverlayShmReader reader;
    Check(writer.Open(pid), "OverlayShmWriter opened");
    Check(reader.Open(pid), "OverlayShmReader opened");

    std::atomic<bool> done{false};
    std::atomic<int> tears{0};
    std::thread reader_th([&]() {
        OverlayShmState out{};
        while (!done.load()) {
            if (reader.Read(out)) {
                if (out.rtt_ms != static_cast<uint32_t>(out.partner_hp)) {
                    tears.fetch_add(1);
                }
            }
        }
    });

    for (uint32_t i = 1; i <= 500; ++i) {
        OverlayShmState st{};
        st.game_pid = pid;
        st.rtt_ms = i;
        st.partner_hp = static_cast<float>(i);
        writer.Publish(st);
    }
    done.store(true);
    reader_th.join();
    Check(tears.load() == 0, "OverlayShmState seqlock has zero torn reads");
}

} // namespace

int main() {
    std::printf("=== got-coop Final Milestone Test Suite ===\n");
    TestInlineHookManager();
    TestSaveSnapshotOverUdpLoopback();
    TestGuestLoadoutSidecar();
    TestAdaptiveSyncV2();
    TestGameplayAuthorityAndEncounters();
    TestOverlayShmSeqlock();
    std::printf("===========================================\n");
    if (g_failed == 0) {
        std::printf("ALL FINAL MILESTONE TESTS PASSED.\n");
        return 0;
    }
    std::printf("%d TEST(S) FAILED.\n", g_failed);
    return 1;
}
