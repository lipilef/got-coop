#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace gotcoop {

constexpr size_t kOverlayRttHistorySize = 60;

// Lock-free seqlock shared memory layout (0% DX12/DLSS-G/FSR3 conflict).
// Writer increments seq to odd -> writes payload -> increments seq to even.
// Reader retries if seq is odd or changed during copy.
struct OverlayShmState {
    uint64_t seq = 0;
    uint32_t magic = 0x4F564347u; // "GCVO"
    uint32_t version = 1u;
    uint32_t game_pid = 0;
    uint8_t connected = 0;
    uint8_t is_host = 1;
    uint8_t telemetry_visible = 1;
    uint8_t partner_downed = 0;
    uint8_t partner_on_screen = 0;
    uint8_t story_sync_pct = 0;
    uint8_t act_index = 1;
    uint8_t island_id = 0;

    char backend[32]{};
    char partner_name[32]{};
    char encounter_label[32]{};

    float partner_hp = 100.0f;
    float partner_max_hp = 100.0f;
    float partner_resolve = 3.0f;
    float partner_bleedout_sec = 0.0f;
    float partner_distance_m = 0.0f;
    float partner_screen_x = 0.0f;
    float partner_screen_y = 0.0f;

    uint32_t rtt_ms = 0;
    float jitter_ms = 0.0f;
    float packet_loss_pct = 0.0f;
    float tick_hz = 30.0f;
    uint32_t interp_delay_ms = 50;
    int32_t clock_offset_ms = 0;
    float bandwidth_kbps = 0.0f;
    uint32_t active_hooks = 0;
    uint32_t total_hooks = 0;
    uint64_t fec_recovered = 0;

    uint16_t history_count = 0;
    uint16_t history_head = 0;
    float rtt_history[kOverlayRttHistorySize]{};
    float jitter_history[kOverlayRttHistorySize]{};
};

inline std::wstring OverlayShmNameForPid(uint32_t pid) {
    wchar_t buf[64]{};
    std::swprintf(buf, 64, L"Local\\GotCoopOverlayShm_%u", pid);
    return buf;
}

class OverlayShmWriter {
public:
    ~OverlayShmWriter() { Close(); }

    bool Open(uint32_t game_pid) {
        Close();
        const std::wstring name = OverlayShmNameForPid(game_pid);
        mapping_ = CreateFileMappingW(
            INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
            static_cast<DWORD>(sizeof(OverlayShmState)), name.c_str());
        if (!mapping_) return false;
        ptr_ = static_cast<OverlayShmState*>(
            MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(OverlayShmState)));
        if (!ptr_) {
            CloseHandle(mapping_);
            mapping_ = nullptr;
            return false;
        }
        std::memset(ptr_, 0, sizeof(OverlayShmState));
        ptr_->magic = 0x4F564347u;
        ptr_->version = 1u;
        ptr_->game_pid = game_pid;
        return true;
    }

    void Publish(const OverlayShmState& state) {
        if (!ptr_) return;
        std::atomic_ref<uint64_t> seq_ref(ptr_->seq);
        const uint64_t s = seq_ref.load(std::memory_order_relaxed);
        seq_ref.store(s + 1, std::memory_order_release); // odd = writing
        std::memcpy(reinterpret_cast<uint8_t*>(ptr_) + sizeof(uint64_t),
                    reinterpret_cast<const uint8_t*>(&state) + sizeof(uint64_t),
                    sizeof(OverlayShmState) - sizeof(uint64_t));
        seq_ref.store(s + 2, std::memory_order_release); // even = ready
    }

    void Close() {
        if (ptr_) {
            UnmapViewOfFile(ptr_);
            ptr_ = nullptr;
        }
        if (mapping_) {
            CloseHandle(mapping_);
            mapping_ = nullptr;
        }
    }

    bool IsOpen() const { return ptr_ != nullptr; }

private:
    HANDLE mapping_ = nullptr;
    OverlayShmState* ptr_ = nullptr;
};

class OverlayShmReader {
public:
    ~OverlayShmReader() { Close(); }

    bool Open(uint32_t game_pid) {
        if (mapping_ && opened_pid_ == game_pid) return true;
        Close();
        const std::wstring name = OverlayShmNameForPid(game_pid);
        mapping_ = OpenFileMappingW(FILE_MAP_READ, FALSE, name.c_str());
        if (!mapping_) return false;
        ptr_ = static_cast<const OverlayShmState*>(
            MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, sizeof(OverlayShmState)));
        if (!ptr_) {
            CloseHandle(mapping_);
            mapping_ = nullptr;
            return false;
        }
        opened_pid_ = game_pid;
        return true;
    }

    bool Read(OverlayShmState& out) const {
        if (!ptr_) return false;
        std::atomic_ref<const uint64_t> seq_ref(ptr_->seq);
        for (int attempt = 0; attempt < 8; ++attempt) {
            const uint64_t s1 = seq_ref.load(std::memory_order_acquire);
            if ((s1 & 1u) != 0) continue; // writer active
            std::memcpy(&out, ptr_, sizeof(OverlayShmState));
            std::atomic_thread_fence(std::memory_order_acquire);
            const uint64_t s2 = seq_ref.load(std::memory_order_relaxed);
            if (s1 == s2 && out.magic == 0x4F564347u && out.version == 1u) {
                return true;
            }
        }
        return false;
    }

    void Close() {
        if (ptr_) {
            UnmapViewOfFile(ptr_);
            ptr_ = nullptr;
        }
        if (mapping_) {
            CloseHandle(mapping_);
            mapping_ = nullptr;
        }
        opened_pid_ = 0;
    }

private:
    HANDLE mapping_ = nullptr;
    const OverlayShmState* ptr_ = nullptr;
    uint32_t opened_pid_ = 0;
};

} // namespace gotcoop
