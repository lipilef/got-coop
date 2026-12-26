#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gotcoop {

#pragma pack(push, 1)
struct SaveSnapshotMetaPayload {
    uint32_t snapshot_id = 0;
    uint32_t uncompressed_size = 0;
    uint32_t compressed_size = 0;
    uint32_t crc32 = 0;
    uint32_t total_chunks = 0;
    uint32_t file_count = 0;
};

struct SaveSnapshotChunkHeader {
    uint32_t snapshot_id = 0;
    uint32_t chunk_index = 0;
    uint32_t total_chunks = 0;
    uint32_t chunk_bytes = 0;
};

struct SaveSnapshotAckPayload {
    uint32_t snapshot_id = 0;
    uint32_t chunks_received = 0;
    uint32_t total_chunks = 0;
    uint8_t status = 0; // 0=in_progress, 1=complete_applied, 2=crc_error, 3=io_error
    uint8_t percent = 0;
    uint16_t reserved = 0;
};
#pragma pack(pop)

constexpr size_t kSnapshotChunkDataSize = 16384; // 16 KB payload per chunk

uint32_t ComputeCrc32(const uint8_t* data, size_t size);

class SaveSnapshotPacker {
public:
    // Walks save_root (skipping _backup_pre_join, _staging_sync, and guest_loadout_sidecar.json),
    // packs into a binary archive, compresses with LZ4, and slices into chunk packets.
    bool BuildFromDirectory(const std::wstring& save_root, uint32_t snapshot_id);

    const SaveSnapshotMetaPayload& Meta() const { return meta_; }
    size_t ChunkCount() const { return chunks_.size(); }
    const std::vector<uint8_t>& GetChunkPacket(size_t index) const { return chunks_[index]; }
    bool IsReady() const { return ready_; }

private:
    bool ready_ = false;
    SaveSnapshotMetaPayload meta_{};
    std::vector<std::vector<uint8_t>> chunks_;
};

class SaveSnapshotReceiver {
public:
    void BeginSnapshot(const SaveSnapshotMetaPayload& meta);
    bool AcceptChunk(const uint8_t* payload, size_t size, SaveSnapshotAckPayload& out_ack);

    // Verifies CRC32, decompresses LZ4, backs up existing save_root files to _backup_pre_join/,
    // writes into _staging_sync/, and atomically moves into save_root.
    bool FinalizeAndApply(const std::wstring& save_root, SaveSnapshotAckPayload& out_ack);

    bool IsActive() const { return active_; }
    bool IsComplete() const { return complete_; }
    uint8_t ProgressPercent() const;

private:
    bool active_ = false;
    bool complete_ = false;
    SaveSnapshotMetaPayload meta_{};
    std::vector<std::vector<uint8_t>> received_chunks_;
    std::vector<bool> chunk_present_;
    uint32_t received_count_ = 0;
};

} // namespace gotcoop
