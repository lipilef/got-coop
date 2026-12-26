#include "coop_coordinator.h"
#include "got_engine_hooks.h"
#include "../common/logger.h"
#include "../mod/cutscene_skip.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gotcoop {

namespace {

float Distance3D(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void CopyCString(char* dst, size_t dst_sz, const std::string& src) {
    if (!dst || dst_sz == 0) return;
    const size_t n = std::min(dst_sz - 1, src.size());
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

} // namespace

void CoopCoordinator::Initialize(
    const CoopConfig& cfg,
    IGameEngineAdapter* adapter,
    const std::wstring& save_root,
    uint32_t game_pid) {
    cfg_ = cfg;
    adapter_ = adapter;
    save_root_ = save_root;
    is_host_ = (cfg.role == Role::Host);
    telemetry_visible_ = cfg.overlay_show_telemetry;

    ApplyConfig(cfg);

    if (!save_root_.empty()) {
        GuestLoadoutSidecar::LoadFromJson(GuestLoadoutSidecar::SidecarPath(save_root_), guest_loadout_);
        if (cfg_.mirror_story_progress) {
            story_.LoadMirrorFile(save_root_);
        }
    }

    if (cfg_.overlay_enabled && game_pid != 0) {
        if (overlay_writer_.Open(game_pid)) {
            GOT_LOG_INFO("overlay", "Shared-memory overlay channel ready (PID=%u)", game_pid);
        }
    }
    initialized_ = true;
}

void CoopCoordinator::ApplyConfig(const CoopConfig& cfg) {
    cfg_ = cfg;
    is_host_ = (cfg.role == Role::Host);
    telemetry_visible_ = cfg.overlay_show_telemetry;
    combat_.Configure(is_host_, cfg_.friendly_fire, cfg_.enemy_hp_scale);
    encounters_.Configure(
        is_host_, cfg_.legends_revive, cfg_.coop_duels,
        cfg_.auto_pull_cutscenes, cfg_.auto_pull_fast_travel, cfg_.sync_cutscene_ff);
    if (adapter_) {
        adapter_->ApplyLocalDamageFilter(!cfg_.friendly_fire);
        adapter_->ApplyEnemyHpScale(cfg_.enemy_hp_scale);
    }
}

void CoopCoordinator::Shutdown() {
    if (!save_root_.empty() && cfg_.preserve_guest_loadout && !is_host_) {
        GuestLoadoutSidecar::SaveToJson(GuestLoadoutSidecar::SidecarPath(save_root_), guest_loadout_);
    }
    if (!save_root_.empty() && cfg_.mirror_story_progress) {
        story_.SaveMirrorFile(save_root_);
    }
    overlay_writer_.Close();
    initialized_ = false;
}

void CoopCoordinator::ToggleTelemetryHud() {
    telemetry_visible_ = !telemetry_visible_;
    GOT_LOG_INFO("overlay", "Telemetry HUD %s (F8)", telemetry_visible_ ? "ON" : "OFF");
}

void CoopCoordinator::RequestWarpToHost(ITransport& transport) {
    if (is_host_) return;
    WarpCommandPayload wp{};
    wp.reason = 0; // manual F5
    wp.target_is_guest = 1;
    if (has_partner_pose_) {
        wp.x = partner_pose_.position.x;
        wp.y = partner_pose_.position.y;
        wp.z = partner_pose_.position.z;
        if (adapter_) {
            adapter_->TeleportLocalHero(wp.x, wp.y, wp.z, 0.0f);
        }
    }
    transport.SendLane(PacketType::WarpCommand, ChannelLane::ReliableOrdered, &wp, sizeof(wp));
    GOT_LOG_INFO("coop", "[F5] Warp-to-Host triggered");
}

void CoopCoordinator::TriggerSaveSnapshotSend(ITransport& transport) {
    if (!is_host_ || save_root_.empty()) return;
    if (!snapshot_packer_.BuildFromDirectory(save_root_, next_snapshot_id_++)) {
        return;
    }
    const auto& meta = snapshot_packer_.Meta();
    transport.SendLane(PacketType::SaveSnapshotMeta, ChannelLane::ReliableOrdered, &meta, sizeof(meta));
    for (size_t i = 0; i < snapshot_packer_.ChunkCount(); ++i) {
        const auto& chunk = snapshot_packer_.GetChunkPacket(i);
        transport.SendLane(PacketType::SaveSnapshotChunk, ChannelLane::ReliableBulk, chunk.data(), chunk.size());
    }
    auto story_pkt = story_.SerializeFullState();
    transport.SendLane(PacketType::StoryProgressDelta, ChannelLane::ReliableOrdered, story_pkt.data(), story_pkt.size());
}

void CoopCoordinator::PollHotkeys(ITransport& transport) {
    const bool f5 = (GetAsyncKeyState(VK_F5) & 0x8000) != 0;
    if (f5 && !prev_f5_) RequestWarpToHost(transport);
    prev_f5_ = f5;

    const bool f8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
    if (f8 && !prev_f8_) ToggleTelemetryHud();
    prev_f8_ = f8;

    const bool f9 = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    if (f9 && !prev_f9_ && adapter_) {
        auto* got = dynamic_cast<GotEngineAdapter*>(adapter_);
        if (got) got->RunLiveCalibrationProbe();
    }
    prev_f9_ = f9;

    if (cfg_.sync_cutscene_ff) {
        const bool ff_now = IsCutsceneFastForwardActive();
        if (ff_now != prev_ff_active_) {
            prev_ff_active_ = ff_now;
            CutsceneSyncPayload cs{};
            cs.active = 1;
            cs.ff_active = ff_now ? 1 : 0;
            cs.ff_scale = cfg_.cutscene_ff_scale;
            cs.pull_x = local_pose_.position.x;
            cs.pull_y = local_pose_.position.y;
            cs.pull_z = local_pose_.position.z;
            transport.SendLane(PacketType::CutsceneSync, ChannelLane::ReliableOrdered, &cs, sizeof(cs));
        }
    }
}

void CoopCoordinator::Tick(float dt_sec, uint64_t now_us, const TransportStats& stats, bool is_connected, ITransport& transport) {
    if (!initialized_) return;

    PollHotkeys(transport);

    if (adapter_) {
        adapter_->ReadLocalHero(local_pose_);
        local_pose_.timestamp_us = now_us;
        local_pose_.seq = pose_seq_;
    }

    float dist_m = 0.0f;
    if (has_partner_pose_) {
        PlayerPoseState smooth_partner{};
        if (partner_interp_.SampleInterpolated(now_us, stats.rtt_ms, stats.jitter_ms, dt_sec, smooth_partner)) {
            partner_pose_ = smooth_partner;
            if (adapter_) adapter_->WritePartnerActor(partner_pose_, guest_loadout_);
        }
        dist_m = Distance3D(local_pose_.position, partner_pose_.position);
    }

    const bool in_combat = (local_pose_.flags & (kPoseFlagInCombat | kPoseFlagInDuel)) != 0 ||
                           encounters_.ActiveEncounter() == EncounterType::BossDuel;
    const bool mounted = (local_pose_.flags & kPoseFlagMounted) != 0;
    const float target_hz = cfg_.adaptive_sync_enabled
        ? rate_ctrl_.UpdateAndGetTargetHz(dist_m, in_combat, mounted, stats.packet_loss_pct, stats.jitter_ms, dt_sec)
        : 30.0f;

    // Drain any queued outbound SPSC messages
    OutboundNetMsg msg{};
    while (outbound_queue_.Pop(msg)) {
        transport.SendLane(msg.type, msg.lane, msg.payload.data(), msg.payload.size());
    }

    if (is_connected) {
        // 1. Dynamic-rate PlayerPoseDelta
        const uint64_t pose_interval_us = static_cast<uint64_t>(1000000.0f / std::max(5.0f, target_hz));
        if (now_us - last_pose_send_us_ >= pose_interval_us) {
            last_pose_send_us_ = now_us;
            local_pose_.seq = pose_seq_++;
            auto delta = SnapshotDeltaCodec::EncodePlayerPose(local_pose_, has_last_sent_pose_ ? &last_sent_pose_ : nullptr);
            transport.SendLane(PacketType::PlayerPoseDelta, ChannelLane::UnreliableLatest, delta.data(), delta.size());
            last_sent_pose_ = local_pose_;
            has_last_sent_pose_ = true;
        }

        // 2. Host authoritative enemy batch (protected by XOR FEC on UDP delta lane)
        if (is_host_ && adapter_ && now_us - last_enemy_send_us_ >= 50000) {
            last_enemy_send_us_ = now_us;
            std::vector<EnemySnapshot> local_enemies;
            if (adapter_->ReadLocalEnemies(local_enemies)) {
                for (const auto& e : local_enemies) combat_.UpsertHostEnemy(e);
            }
            combat_.UpdateAggro(local_pose_.position, partner_pose_.position, 0.05f);
            auto snaps = combat_.GetSnapshots();
            if (!snaps.empty()) {
                auto batch = SnapshotDeltaCodec::EncodeEnemyBatch(snaps);
                transport.SendLane(PacketType::EnemyBatchDelta, ChannelLane::UnreliableDelta, batch.data(), batch.size());
            }
        }

        // 3. NTP-style ClockSyncReq (Guest -> Host every 1s)
        if (!is_host_ && now_us - last_clock_sync_us_ >= 1000000) {
            last_clock_sync_us_ = now_us;
            ClockSyncPayload cs{};
            cs.t1_client_send_us = now_us;
            cs.sequence = pose_seq_;
            transport.SendLane(PacketType::ClockSyncReq, ChannelLane::UnreliableLatest, &cs, sizeof(cs));
        }

        // 4. EncounterDirector tick (downed bleed-out / team-wipe reload)
        if (adapter_) {
            bool team_wipe = false;
            encounters_.Tick(dt_sec, local_pose_.position, partner_pose_.position, *adapter_, team_wipe);
            if (team_wipe) {
                EncounterSyncPayload es{};
                es.kind = static_cast<uint8_t>(EncounterEventKind::TeamWipeReload);
                transport.SendLane(PacketType::EncounterSync, ChannelLane::ReliableOrdered, &es, sizeof(es));
            }
        }
    }

    // 5. Record RTT/jitter history every 250ms & publish Overlay Shared Memory @ ~30Hz
    if (now_us - last_hist_sample_us_ >= 250000) {
        last_hist_sample_us_ = now_us;
        rtt_history_[history_head_] = static_cast<float>(stats.rtt_ms);
        jitter_history_[history_head_] = stats.jitter_ms;
        history_head_ = static_cast<uint16_t>((history_head_ + 1) % kOverlayRttHistorySize);
        if (history_count_ < kOverlayRttHistorySize) ++history_count_;
    }

    if (overlay_writer_.IsOpen() && now_us - last_overlay_pub_us_ >= 33333) {
        last_overlay_pub_us_ = now_us;
        PublishOverlayState(stats, is_connected, dist_m);
    }
}

bool CoopCoordinator::HandlePacket(const PacketHeader& hdr, const uint8_t* payload, uint64_t now_us, ITransport& transport) {
    const auto type = static_cast<PacketType>(hdr.type);
    switch (type) {
        case PacketType::ClockSyncReq:
            if (is_host_ && hdr.payload_size == sizeof(ClockSyncPayload)) {
                ClockSyncPayload cs{};
                std::memcpy(&cs, payload, sizeof(cs));
                cs.t2_server_recv_us = now_us;
                cs.t3_server_send_us = now_us;
                transport.SendLane(PacketType::ClockSyncResp, ChannelLane::UnreliableLatest, &cs, sizeof(cs));
                return true;
            }
            break;
        case PacketType::ClockSyncResp:
            if (!is_host_ && hdr.payload_size == sizeof(ClockSyncPayload)) {
                ClockSyncPayload cs{};
                std::memcpy(&cs, payload, sizeof(cs));
                clock_.RecordSample(cs.t1_client_send_us, cs.t2_server_recv_us, cs.t3_server_send_us, now_us);
                return true;
            }
            break;
        case PacketType::PlayerPoseDelta: {
            PlayerPoseState decoded{};
            if (SnapshotDeltaCodec::DecodePlayerPose(payload, hdr.payload_size, has_partner_pose_ ? &partner_pose_ : nullptr, decoded)) {
                partner_interp_.PushSnapshot(decoded, now_us);
                if (!has_partner_pose_) {
                    partner_pose_ = decoded;
                    has_partner_pose_ = true;
                }
                return true;
            }
            break;
        }
        case PacketType::EnemyBatchDelta: {
            std::vector<EnemySnapshot> batch;
            if (!is_host_ && SnapshotDeltaCodec::DecodeEnemyBatch(payload, hdr.payload_size, batch)) {
                combat_.ApplyAuthoritativeBatch(batch);
                if (adapter_) {
                    for (const auto& e : batch) adapter_->ApplyEnemyAuthorityUpdate(e);
                }
                return true;
            }
            break;
        }
        case PacketType::CombatEventRpc:
            if (hdr.payload_size == sizeof(CombatEventRpcPayload)) {
                CombatEventRpcPayload rpc{};
                std::memcpy(&rpc, payload, sizeof(rpc));
                combat_.ProcessCombatEvent(rpc, local_pose_.position, partner_pose_.position);
                return true;
            }
            break;
        case PacketType::StoryProgressDelta:
            if (story_.ApplyDelta(payload, hdr.payload_size)) {
                if (cfg_.preserve_guest_loadout && !is_host_) {
                    GuestLoadoutSidecar::ApplyActFloor(
                        guest_loadout_, story_.State().act_index,
                        story_.State().host_stances_mask, story_.State().host_tools_mask);
                }
                if (adapter_) adapter_->ApplyStoryDelta(story_.State());
                if (cfg_.mirror_story_progress && !save_root_.empty()) story_.SaveMirrorFile(save_root_);
                last_story_sync_pct_ = 100;
                return true;
            }
            break;
        case PacketType::GuestLoadoutSync:
            GuestLoadoutSidecar::DeserializeBinary(payload, hdr.payload_size, guest_loadout_);
            return true;
        case PacketType::SaveSnapshotMeta:
            if (!is_host_ && hdr.payload_size == sizeof(SaveSnapshotMetaPayload)) {
                SaveSnapshotMetaPayload meta{};
                std::memcpy(&meta, payload, sizeof(meta));
                snapshot_recv_.BeginSnapshot(meta);
                last_story_sync_pct_ = 1;
                return true;
            }
            break;
        case PacketType::SaveSnapshotChunk:
            if (!is_host_) {
                SaveSnapshotAckPayload ack{};
                if (snapshot_recv_.AcceptChunk(payload, hdr.payload_size, ack)) {
                    last_story_sync_pct_ = ack.percent;
                    if (ack.chunks_received == ack.total_chunks && !save_root_.empty()) {
                        snapshot_recv_.FinalizeAndApply(save_root_, ack);
                        last_story_sync_pct_ = ack.percent;
                    }
                    transport.SendLane(PacketType::SaveSnapshotAck, ChannelLane::ReliableOrdered, &ack, sizeof(ack));
                }
                return true;
            }
            break;
        case PacketType::SaveSnapshotAck:
            if (is_host_ && hdr.payload_size == sizeof(SaveSnapshotAckPayload)) {
                SaveSnapshotAckPayload ack{};
                std::memcpy(&ack, payload, sizeof(ack));
                last_story_sync_pct_ = ack.percent;
                return true;
            }
            break;
        case PacketType::EncounterSync:
            if (adapter_ && hdr.payload_size == sizeof(EncounterSyncPayload)) {
                EncounterSyncPayload es{};
                std::memcpy(&es, payload, sizeof(es));
                encounters_.OnEncounterSync(es, *adapter_);
                return true;
            }
            break;
        case PacketType::ReviveEvent:
            if (adapter_ && hdr.payload_size == sizeof(ReviveEventPayload)) {
                ReviveEventPayload re{};
                std::memcpy(&re, payload, sizeof(re));
                encounters_.OnReviveEvent(re, *adapter_);
                return true;
            }
            break;
        case PacketType::CutsceneSync:
            if (adapter_ && hdr.payload_size == sizeof(CutsceneSyncPayload)) {
                CutsceneSyncPayload cs{};
                std::memcpy(&cs, payload, sizeof(cs));
                encounters_.OnCutsceneSync(cs, *adapter_);
                return true;
            }
            break;
        case PacketType::WarpCommand:
            if (adapter_ && hdr.payload_size == sizeof(WarpCommandPayload)) {
                WarpCommandPayload wp{};
                std::memcpy(&wp, payload, sizeof(wp));
                encounters_.OnWarpCommand(wp, *adapter_);
                return true;
            }
            break;
        default:
            break;
    }
    return false;
}

void CoopCoordinator::PublishOverlayState(const TransportStats& stats, bool is_connected, float dist_m) {
    OverlayShmState shm{};
    shm.game_pid = GetCurrentProcessId();
    shm.connected = is_connected ? 1 : 0;
    shm.is_host = is_host_ ? 1 : 0;
    shm.telemetry_visible = telemetry_visible_ ? 1 : 0;
    shm.partner_downed = encounters_.IsPartnerDowned() ? 1 : 0;
    shm.story_sync_pct = last_story_sync_pct_;
    shm.act_index = story_.State().act_index;
    shm.island_id = story_.State().island_id;
    CopyCString(shm.backend, sizeof(shm.backend), stats.active_backend);
    CopyCString(shm.partner_name, sizeof(shm.partner_name), is_host_ ? "Guest" : "Host");
    CopyCString(shm.encounter_label, sizeof(shm.encounter_label), EncounterTypeToString(encounters_.ActiveEncounter()));

    shm.partner_hp = partner_pose_.hp;
    shm.partner_max_hp = std::max(1.0f, partner_pose_.max_hp);
    shm.partner_resolve = partner_pose_.resolve;
    shm.partner_bleedout_sec = encounters_.PartnerBleedoutSec();
    shm.partner_distance_m = dist_m;

    if (adapter_ && has_partner_pose_) {
        bool on_screen = false;
        adapter_->ProjectWorldToScreen(
            partner_pose_.position, 1920, 1080,
            shm.partner_screen_x, shm.partner_screen_y, on_screen);
        shm.partner_on_screen = on_screen ? 1 : 0;
    }

    shm.rtt_ms = stats.rtt_ms;
    shm.jitter_ms = stats.jitter_ms;
    shm.packet_loss_pct = stats.packet_loss_pct;
    shm.tick_hz = rate_ctrl_.CurrentHz();
    shm.interp_delay_ms = partner_interp_.GetCurrentInterpDelayMs();
    shm.clock_offset_ms = clock_.GetOffsetMs();
    shm.bandwidth_kbps = stats.bandwidth_kbps;
    shm.fec_recovered = stats.fec_recovered;
    shm.active_hooks = static_cast<uint32_t>(InlineHookManager::Instance().ActiveHookCount());
    shm.total_hooks = static_cast<uint32_t>(InlineHookManager::Instance().TotalHookCount());
    shm.history_count = history_count_;
    shm.history_head = history_head_;
    std::memcpy(shm.rtt_history, rtt_history_, sizeof(rtt_history_));
    std::memcpy(shm.jitter_history, jitter_history_, sizeof(jitter_history_));
    overlay_writer_.Publish(shm);
}

} // namespace gotcoop
