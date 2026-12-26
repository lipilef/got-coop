#include "rudp_reliability.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace gotcoop {

void RudpReliability::Reset() {
    unacked_.clear();
    bulk_queue_.clear();
    has_remote_seq_ = false;
    remote_max_seq_ = 0;
    remote_ack_bits_ = 0;
    has_rtt_ = false;
    srtt_ms_ = 40.0;
    rttvar_ms_ = 10.0;
    window_acked_ = 0;
    window_lost_ = 0;
    loss_pct_ = 0.0f;
    fec_next_group_id_ = 1;
    fec_send_count_ = 0;
    fec_send_hdr_ = {};
    fec_send_xor_.clear();
    fec_recent_data_.clear();
    fec_recent_order_.clear();
    fec_groups_.clear();
    fec_recovered_count_ = 0;
}

void RudpReliability::TrackReliableSent(uint32_t seq, PacketType type, const void* payload, size_t size, uint64_t now_ms) {
    PendingReliable p{};
    p.seq = seq;
    p.type = type;
    if (payload && size > 0) {
        p.payload.assign(static_cast<const uint8_t*>(payload), static_cast<const uint8_t*>(payload) + size);
    }
    p.last_send_ms = now_ms;
    p.retries = 0;
    unacked_[seq] = std::move(p);
}

void RudpReliability::EnqueueBulk(PacketType type, const void* payload, size_t size) {
    QueuedBulk b{};
    b.type = type;
    if (payload && size > 0) {
        b.payload.assign(static_cast<const uint8_t*>(payload), static_cast<const uint8_t*>(payload) + size);
    }
    bulk_queue_.push_back(std::move(b));
}

std::vector<RudpReliability::QueuedBulk> RudpReliability::DrainBulkForTick(size_t max_bytes) {
    std::vector<QueuedBulk> out;
    size_t used = 0;
    while (!bulk_queue_.empty()) {
        const size_t next_sz = bulk_queue_.front().payload.size();
        if (!out.empty() && used + next_sz > max_bytes) {
            break;
        }
        used += next_sz;
        out.push_back(std::move(bulk_queue_.front()));
        bulk_queue_.pop_front();
    }
    return out;
}

void RudpReliability::OnRemotePacketReceived(uint32_t seq) {
    if (!has_remote_seq_) {
        has_remote_seq_ = true;
        remote_max_seq_ = seq;
        remote_ack_bits_ = 0;
        return;
    }
    if (seq == remote_max_seq_) return;
    if (SeqGreater(seq, remote_max_seq_)) {
        const uint32_t shift = seq - remote_max_seq_;
        if (shift >= 32) {
            remote_ack_bits_ = 0;
        } else {
            remote_ack_bits_ <<= shift;
            remote_ack_bits_ |= (1u << (shift - 1));
        }
        remote_max_seq_ = seq;
    } else {
        const uint32_t diff = remote_max_seq_ - seq;
        if (diff >= 1 && diff <= 32) {
            remote_ack_bits_ |= (1u << (diff - 1));
        }
    }
}

AckFramePayload RudpReliability::BuildAckFrame() const {
    AckFramePayload f{};
    f.ack_seq = remote_max_seq_;
    f.ack_bits = remote_ack_bits_;
    return f;
}

void RudpReliability::UpdateRttSample(double sample_ms) {
    if (sample_ms < 0.0 || sample_ms > 10000.0) return;
    if (!has_rtt_) {
        has_rtt_ = true;
        srtt_ms_ = sample_ms;
        rttvar_ms_ = sample_ms * 0.5;
    } else {
        constexpr double kAlpha = 0.125;
        constexpr double kBeta = 0.25;
        rttvar_ms_ = (1.0 - kBeta) * rttvar_ms_ + kBeta * std::fabs(srtt_ms_ - sample_ms);
        srtt_ms_ = (1.0 - kAlpha) * srtt_ms_ + kAlpha * sample_ms;
    }
}

void RudpReliability::OnAckFrameReceived(const AckFramePayload& ack, uint64_t now_ms) {
    auto ack_one = [&](uint32_t s) {
        auto it = unacked_.find(s);
        if (it != unacked_.end()) {
            if (it->second.retries == 0 && now_ms >= it->second.last_send_ms) {
                UpdateRttSample(static_cast<double>(now_ms - it->second.last_send_ms));
            }
            unacked_.erase(it);
            ++window_acked_;
        }
    };

    ack_one(ack.ack_seq);
    for (uint32_t i = 0; i < 32; ++i) {
        if (ack.ack_bits & (1u << i)) {
            ack_one(ack.ack_seq - 1u - i);
        }
    }

    const uint32_t total = window_acked_ + window_lost_;
    if (total >= 8) {
        loss_pct_ = 100.0f * (static_cast<float>(window_lost_) / static_cast<float>(total));
        if (total >= 64) {
            window_acked_ /= 2;
            window_lost_ /= 2;
        }
    }
}

uint32_t RudpReliability::GetRtoMs() const {
    const double rto = srtt_ms_ + std::max(15.0, 4.0 * rttvar_ms_);
    return static_cast<uint32_t>(std::clamp(rto, 40.0, 1500.0));
}

std::vector<RudpReliability::PendingReliable> RudpReliability::CollectRetransmits(uint64_t now_ms) {
    std::vector<PendingReliable> resend;
    const uint32_t rto = GetRtoMs();
    for (auto it = unacked_.begin(); it != unacked_.end();) {
        const uint32_t backoff_rto = rto * std::min<uint32_t>(4u, 1u << std::min<uint32_t>(it->second.retries, 2u));
        if (now_ms >= it->second.last_send_ms && (now_ms - it->second.last_send_ms) >= backoff_rto) {
            if (it->second.retries >= kMaxRetransmits) {
                it = unacked_.erase(it);
                ++window_lost_;
                continue;
            }
            it->second.last_send_ms = now_ms;
            it->second.retries++;
            ++window_lost_;
            resend.push_back(it->second);
        }
        ++it;
    }
    const uint32_t total = window_acked_ + window_lost_;
    if (total >= 8) {
        loss_pct_ = 100.0f * (static_cast<float>(window_lost_) / static_cast<float>(total));
    }
    return resend;
}

uint32_t RudpReliability::GetPendingReliableBytes() const {
    size_t total = 0;
    for (const auto& kv : unacked_) {
        total += kv.second.payload.size() + sizeof(PacketHeader);
    }
    for (const auto& b : bulk_queue_) {
        total += b.payload.size() + sizeof(PacketHeader);
    }
    return static_cast<uint32_t>(total);
}

bool RudpReliability::FeedFecSend(uint32_t seq, const uint8_t* packet_bytes, size_t len, std::vector<uint8_t>& out_parity_payload) {
    if (!packet_bytes || len == 0 || len > 1450) return false;
    if (fec_send_count_ == 0) {
        fec_send_hdr_ = {};
        fec_send_hdr_.group_id = fec_next_group_id_++;
        fec_send_hdr_.group_size = static_cast<uint8_t>(kFecGroupSize);
        fec_send_xor_.clear();
    }

    const size_t idx = fec_send_count_;
    fec_send_hdr_.member_seqs[idx] = seq;
    fec_send_hdr_.member_lens[idx] = static_cast<uint16_t>(len);
    if (len > fec_send_xor_.size()) {
        fec_send_xor_.resize(len, 0);
    }
    fec_send_hdr_.max_len = static_cast<uint16_t>(fec_send_xor_.size());
    for (size_t i = 0; i < len; ++i) {
        fec_send_xor_[i] ^= packet_bytes[i];
    }

    ++fec_send_count_;
    if (fec_send_count_ < kFecGroupSize) {
        return false;
    }

    out_parity_payload.resize(sizeof(FecParityHeader) + fec_send_xor_.size());
    std::memcpy(out_parity_payload.data(), &fec_send_hdr_, sizeof(FecParityHeader));
    std::memcpy(out_parity_payload.data() + sizeof(FecParityHeader), fec_send_xor_.data(), fec_send_xor_.size());

    fec_send_count_ = 0;
    fec_send_xor_.clear();
    return true;
}

bool RudpReliability::TryRecoverFecGroup(uint32_t group_id, std::vector<uint8_t>& out_recovered) {
    auto git = fec_groups_.find(group_id);
    if (git == fec_groups_.end()) return false;
    FecRecvGroup& g = git->second;
    if (!g.has_parity || g.recovered_done) return false;

    const size_t n = std::min<size_t>(g.header.group_size, kFecGroupSize);
    size_t missing_count = 0;
    size_t missing_idx = 0;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t mseq = g.header.member_seqs[i];
        if (g.received_members.find(mseq) == g.received_members.end()) {
            auto rit = fec_recent_data_.find(mseq);
            if (rit != fec_recent_data_.end()) {
                g.received_members[mseq] = rit->second;
            } else {
                ++missing_count;
                missing_idx = i;
            }
        }
    }

    if (missing_count != 1) {
        if (missing_count == 0) g.recovered_done = true;
        return false;
    }

    const uint16_t rec_len = g.header.member_lens[missing_idx];
    if (rec_len == 0 || rec_len > g.parity_xor.size()) return false;

    std::vector<uint8_t> reconstructed = g.parity_xor;
    for (size_t i = 0; i < n; ++i) {
        if (i == missing_idx) continue;
        const auto& member = g.received_members[g.header.member_seqs[i]];
        const size_t lim = std::min(reconstructed.size(), member.size());
        for (size_t k = 0; k < lim; ++k) {
            reconstructed[k] ^= member[k];
        }
    }
    reconstructed.resize(rec_len);
    g.recovered_done = true;
    ++fec_recovered_count_;
    out_recovered = std::move(reconstructed);
    return true;
}

bool RudpReliability::FeedFecRecvData(uint32_t seq, const uint8_t* packet_bytes, size_t len, std::vector<uint8_t>& out_recovered) {
    if (!packet_bytes || len == 0 || len > 1450) return false;
    std::vector<uint8_t> copy(packet_bytes, packet_bytes + len);
    if (fec_recent_data_.find(seq) == fec_recent_data_.end()) {
        fec_recent_data_[seq] = copy;
        fec_recent_order_.push_back(seq);
        while (fec_recent_order_.size() > 64) {
            fec_recent_data_.erase(fec_recent_order_.front());
            fec_recent_order_.pop_front();
        }
    }
    for (auto& kv : fec_groups_) {
        if (!kv.second.has_parity || kv.second.recovered_done) continue;
        for (size_t i = 0; i < kv.second.header.group_size && i < kFecGroupSize; ++i) {
            if (kv.second.header.member_seqs[i] == seq) {
                kv.second.received_members[seq] = copy;
                if (TryRecoverFecGroup(kv.first, out_recovered)) {
                    return true;
                }
            }
        }
    }
    return false;
}

bool RudpReliability::FeedFecRecvParity(const uint8_t* parity_payload, size_t parity_len, std::vector<uint8_t>& out_recovered) {
    if (!parity_payload || parity_len < sizeof(FecParityHeader)) return false;
    FecParityHeader hdr{};
    std::memcpy(&hdr, parity_payload, sizeof(hdr));
    if (hdr.group_size == 0 || hdr.group_size > kFecGroupSize) return false;
    const size_t xor_len = parity_len - sizeof(FecParityHeader);
    if (xor_len != hdr.max_len) return false;

    while (fec_groups_.size() > 24) {
        fec_groups_.erase(fec_groups_.begin());
    }
    FecRecvGroup& g = fec_groups_[hdr.group_id];
    g.has_parity = true;
    g.header = hdr;
    g.parity_xor.assign(parity_payload + sizeof(FecParityHeader), parity_payload + parity_len);
    g.recovered_done = false;
    return TryRecoverFecGroup(hdr.group_id, out_recovered);
}

} // namespace gotcoop
