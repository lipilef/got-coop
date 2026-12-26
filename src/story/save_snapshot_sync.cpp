#include "save_snapshot_sync.h"
#include "../common/config.h"
#include "../common/logger.h"
#include "../../third_party/lz4/lz4.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace gotcoop {

namespace {

constexpr uint32_t kArchiveMagic = 0x5653474Fu; // "OGSV"

bool ShouldSkipRelativePath(const fs::path& rel) {
    if (rel.empty()) return true;
    const auto first = rel.begin()->wstring();
    if (first == L"_backup_pre_join" || first == L"_staging_sync") return true;
    const auto fname = rel.filename().wstring();
    if (fname == L"guest_loadout_sidecar.json") return true;
    return false;
}

void AppendU32(std::vector<uint8_t>& buf, uint32_t v) {
    const size_t off = buf.size();
    buf.resize(off + 4);
    std::memcpy(buf.data() + off, &v, 4);
}

bool ReadU32(const uint8_t* data, size_t size, size_t& pos, uint32_t& out) {
    if (pos + 4 > size) return false;
    std::memcpy(&out, data + pos, 4);
    pos += 4;
    return true;
}

} // namespace

uint32_t ComputeCrc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            const uint32_t mask = static_cast<uint32_t>(-(static_cast<int32_t>(crc & 1u)));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

bool SaveSnapshotPacker::BuildFromDirectory(const std::wstring& save_root, uint32_t snapshot_id) {
    ready_ = false;
    meta_ = {};
    chunks_.clear();

    std::error_code ec;
    const fs::path root(save_root);
    if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) {
        return false;
    }

    std::vector<std::pair<std::string, std::vector<uint8_t>>> files;
    for (const auto& entry : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        fs::path rel = fs::relative(entry.path(), root, ec);
        if (ec || ShouldSkipRelativePath(rel)) {
            ec.clear();
            continue;
        }
        std::ifstream in(entry.path(), std::ios::binary);
        if (!in.is_open()) continue;
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string rel_utf8 = WideToUtf8(rel.generic_wstring());
        files.emplace_back(std::move(rel_utf8), std::move(bytes));
    }

    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    std::vector<uint8_t> raw;
    raw.reserve(1024);
    AppendU32(raw, kArchiveMagic);
    AppendU32(raw, static_cast<uint32_t>(files.size()));
    for (const auto& [path_u8, bytes] : files) {
        AppendU32(raw, static_cast<uint32_t>(path_u8.size()));
        raw.insert(raw.end(), path_u8.begin(), path_u8.end());
        AppendU32(raw, static_cast<uint32_t>(bytes.size()));
        raw.insert(raw.end(), bytes.begin(), bytes.end());
    }

    const int max_dst = LZ4_compressBound(static_cast<int>(raw.size()));
    if (max_dst <= 0) return false;
    std::vector<uint8_t> compressed(static_cast<size_t>(max_dst));
    const int comp_sz = LZ4_compress_default(
        reinterpret_cast<const char*>(raw.data()),
        reinterpret_cast<char*>(compressed.data()),
        static_cast<int>(raw.size()),
        max_dst);
    if (comp_sz <= 0) return false;
    compressed.resize(static_cast<size_t>(comp_sz));

    const uint32_t total_chunks = static_cast<uint32_t>(
        (compressed.size() + kSnapshotChunkDataSize - 1) / kSnapshotChunkDataSize);
    meta_.snapshot_id = snapshot_id;
    meta_.uncompressed_size = static_cast<uint32_t>(raw.size());
    meta_.compressed_size = static_cast<uint32_t>(compressed.size());
    meta_.crc32 = ComputeCrc32(compressed.data(), compressed.size());
    meta_.total_chunks = std::max<uint32_t>(1u, total_chunks);
    meta_.file_count = static_cast<uint32_t>(files.size());

    chunks_.reserve(meta_.total_chunks);
    for (uint32_t i = 0; i < meta_.total_chunks; ++i) {
        const size_t offset = static_cast<size_t>(i) * kSnapshotChunkDataSize;
        const size_t remaining = (offset < compressed.size()) ? (compressed.size() - offset) : 0;
        const size_t nbytes = std::min(kSnapshotChunkDataSize, remaining);
        SaveSnapshotChunkHeader hdr{};
        hdr.snapshot_id = snapshot_id;
        hdr.chunk_index = i;
        hdr.total_chunks = meta_.total_chunks;
        hdr.chunk_bytes = static_cast<uint32_t>(nbytes);

        std::vector<uint8_t> pkt(sizeof(hdr) + nbytes);
        std::memcpy(pkt.data(), &hdr, sizeof(hdr));
        if (nbytes > 0) {
            std::memcpy(pkt.data() + sizeof(hdr), compressed.data() + offset, nbytes);
        }
        chunks_.push_back(std::move(pkt));
    }

    ready_ = true;
    GOT_LOG_INFO("story", "Packed save snapshot #%u (%u files, %u -> %u bytes LZ4, %u chunks)",
                 snapshot_id, meta_.file_count, meta_.uncompressed_size, meta_.compressed_size, meta_.total_chunks);
    return true;
}

void SaveSnapshotReceiver::BeginSnapshot(const SaveSnapshotMetaPayload& meta) {
    meta_ = meta;
    active_ = (meta.total_chunks > 0 && meta.compressed_size > 0 && meta.uncompressed_size > 0);
    complete_ = false;
    received_count_ = 0;
    received_chunks_.assign(meta.total_chunks, {});
    chunk_present_.assign(meta.total_chunks, false);
}

uint8_t SaveSnapshotReceiver::ProgressPercent() const {
    if (!active_ && !complete_) return 0;
    if (complete_) return 100;
    if (meta_.total_chunks == 0) return 0;
    return static_cast<uint8_t>(std::min<uint32_t>(99u, (received_count_ * 100u) / meta_.total_chunks));
}

bool SaveSnapshotReceiver::AcceptChunk(const uint8_t* payload, size_t size, SaveSnapshotAckPayload& out_ack) {
    out_ack = {};
    if (!active_ || !payload || size < sizeof(SaveSnapshotChunkHeader)) return false;

    SaveSnapshotChunkHeader hdr{};
    std::memcpy(&hdr, payload, sizeof(hdr));
    if (hdr.snapshot_id != meta_.snapshot_id || hdr.chunk_index >= meta_.total_chunks) return false;
    if (sizeof(hdr) + hdr.chunk_bytes != size) return false;

    if (!chunk_present_[hdr.chunk_index]) {
        received_chunks_[hdr.chunk_index].assign(payload + sizeof(hdr), payload + size);
        chunk_present_[hdr.chunk_index] = true;
        ++received_count_;
    }

    out_ack.snapshot_id = meta_.snapshot_id;
    out_ack.chunks_received = received_count_;
    out_ack.total_chunks = meta_.total_chunks;
    out_ack.status = 0;
    out_ack.percent = (received_count_ >= meta_.total_chunks) ? 99 : ProgressPercent();
    return true;
}

bool SaveSnapshotReceiver::FinalizeAndApply(const std::wstring& save_root, SaveSnapshotAckPayload& out_ack) {
    out_ack = {};
    out_ack.snapshot_id = meta_.snapshot_id;
    out_ack.chunks_received = received_count_;
    out_ack.total_chunks = meta_.total_chunks;

    if (!active_ || received_count_ != meta_.total_chunks) {
        out_ack.status = 3;
        return false;
    }

    std::vector<uint8_t> compressed;
    compressed.reserve(meta_.compressed_size);
    for (const auto& c : received_chunks_) {
        compressed.insert(compressed.end(), c.begin(), c.end());
    }
    if (compressed.size() != meta_.compressed_size ||
        ComputeCrc32(compressed.data(), compressed.size()) != meta_.crc32) {
        out_ack.status = 2;
        active_ = false;
        GOT_LOG_ERROR("story", "Save snapshot #%u CRC32 mismatch!", meta_.snapshot_id);
        return false;
    }

    std::vector<uint8_t> raw(meta_.uncompressed_size);
    const int decomp = LZ4_decompress_safe(
        reinterpret_cast<const char*>(compressed.data()),
        reinterpret_cast<char*>(raw.data()),
        static_cast<int>(compressed.size()),
        static_cast<int>(raw.size()));
    if (decomp != static_cast<int>(meta_.uncompressed_size)) {
        out_ack.status = 2;
        active_ = false;
        return false;
    }

    size_t pos = 0;
    uint32_t magic = 0, file_count = 0;
    if (!ReadU32(raw.data(), raw.size(), pos, magic) || magic != kArchiveMagic ||
        !ReadU32(raw.data(), raw.size(), pos, file_count)) {
        out_ack.status = 2;
        active_ = false;
        return false;
    }

    std::error_code ec;
    const fs::path root(save_root);
    const fs::path staging = root / L"_staging_sync";
    const fs::path backup = root / L"_backup_pre_join";
    fs::remove_all(staging, ec);
    ec.clear();
    fs::create_directories(staging, ec);

    std::vector<fs::path> staged_rels;
    for (uint32_t i = 0; i < file_count; ++i) {
        uint32_t path_len = 0, data_len = 0;
        if (!ReadU32(raw.data(), raw.size(), pos, path_len) || pos + path_len > raw.size()) {
            out_ack.status = 3;
            return false;
        }
        std::string rel_u8(reinterpret_cast<const char*>(raw.data() + pos), path_len);
        pos += path_len;
        if (!ReadU32(raw.data(), raw.size(), pos, data_len) || pos + data_len > raw.size()) {
            out_ack.status = 3;
            return false;
        }
        const fs::path rel(Utf8ToWide(rel_u8));
        if (rel.is_absolute() || rel_u8.find("..") != std::string::npos) {
            out_ack.status = 3;
            return false;
        }
        const fs::path out_file = staging / rel;
        fs::create_directories(out_file.parent_path(), ec);
        std::ofstream out(out_file, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            out_ack.status = 3;
            return false;
        }
        if (data_len > 0) {
            out.write(reinterpret_cast<const char*>(raw.data() + pos), data_len);
        }
        pos += data_len;
        staged_rels.push_back(rel);
    }

    // Back up existing isolated save files before swap
    fs::remove_all(backup, ec);
    ec.clear();
    fs::create_directories(backup, ec);
    if (fs::exists(root, ec)) {
        for (const auto& entry : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            fs::path rel = fs::relative(entry.path(), root, ec);
            if (ec || ShouldSkipRelativePath(rel)) {
                ec.clear();
                continue;
            }
            const fs::path dst = backup / rel;
            fs::create_directories(dst.parent_path(), ec);
            fs::copy_file(entry.path(), dst, fs::copy_options::overwrite_existing, ec);
            ec.clear();
        }
    }

    // Atomic-style move from staging into save_root
    for (const auto& rel : staged_rels) {
        const fs::path src = staging / rel;
        const fs::path dst = root / rel;
        fs::create_directories(dst.parent_path(), ec);
        fs::rename(src, dst, ec);
        if (ec) {
            ec.clear();
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
        }
    }
    fs::remove_all(staging, ec);

    active_ = false;
    complete_ = true;
    out_ack.status = 1;
    out_ack.percent = 100;
    GOT_LOG_INFO("story", "Applied save snapshot #%u (%u files) -> backup saved in _backup_pre_join/",
                 meta_.snapshot_id, file_count);
    return true;
}

} // namespace gotcoop
