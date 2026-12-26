#include "story_progress_replicator.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace gotcoop {

namespace {

void WriteU32(std::vector<uint8_t>& buf, uint32_t v) {
    const size_t off = buf.size();
    buf.resize(off + 4);
    std::memcpy(buf.data() + off, &v, 4);
}

void WriteU16(std::vector<uint8_t>& buf, uint16_t v) {
    const size_t off = buf.size();
    buf.resize(off + 2);
    std::memcpy(buf.data() + off, &v, 2);
}

void WriteU8(std::vector<uint8_t>& buf, uint8_t v) {
    buf.push_back(v);
}

void WriteFloat(std::vector<uint8_t>& buf, float v) {
    const size_t off = buf.size();
    buf.resize(off + 4);
    std::memcpy(buf.data() + off, &v, 4);
}

bool ReadU32(const uint8_t* d, size_t sz, size_t& pos, uint32_t& out) {
    if (pos + 4 > sz) return false;
    std::memcpy(&out, d + pos, 4);
    pos += 4;
    return true;
}

bool ReadU16(const uint8_t* d, size_t sz, size_t& pos, uint16_t& out) {
    if (pos + 2 > sz) return false;
    std::memcpy(&out, d + pos, 2);
    pos += 2;
    return true;
}

bool ReadU8(const uint8_t* d, size_t sz, size_t& pos, uint8_t& out) {
    if (pos + 1 > sz) return false;
    out = d[pos++];
    return true;
}

bool ReadFloat(const uint8_t* d, size_t sz, size_t& pos, float& out) {
    if (pos + 4 > sz) return false;
    std::memcpy(&out, d + pos, 4);
    pos += 4;
    return true;
}

std::vector<uint32_t> DiffNewItems(const std::vector<uint32_t>& cur, const std::vector<uint32_t>& prev) {
    std::vector<uint32_t> out;
    for (uint32_t v : cur) {
        if (!std::binary_search(prev.begin(), prev.end(), v)) {
            out.push_back(v);
        }
    }
    return out;
}

} // namespace

const char* IslandIdToName(uint8_t island_id) {
    switch (island_id) {
        case 0:  return "Izuhara";
        case 1:  return "Toyotama";
        case 2:  return "Kamiagata";
        case 3:  return "Iki Island";
        default: return "Tsushima";
    }
}

bool StoryProgressReplicator::InsertSortedUnique(std::vector<uint32_t>& vec, uint32_t val) {
    auto it = std::lower_bound(vec.begin(), vec.end(), val);
    if (it != vec.end() && *it == val) return false;
    vec.insert(it, val);
    return true;
}

void StoryProgressReplicator::SetState(const StoryWorldState& s) {
    state_ = s;
    std::sort(state_.liberated_camps.begin(), state_.liberated_camps.end());
    state_.liberated_camps.erase(std::unique(state_.liberated_camps.begin(), state_.liberated_camps.end()), state_.liberated_camps.end());
    std::sort(state_.discovered_pois.begin(), state_.discovered_pois.end());
    state_.discovered_pois.erase(std::unique(state_.discovered_pois.begin(), state_.discovered_pois.end()), state_.discovered_pois.end());
    std::sort(state_.completed_tales.begin(), state_.completed_tales.end());
    state_.completed_tales.erase(std::unique(state_.completed_tales.begin(), state_.completed_tales.end()), state_.completed_tales.end());
    ++revision_;
}

bool StoryProgressReplicator::SetActiveTale(uint32_t tale_hash, uint16_t stage_index) {
    if (state_.active_tale_hash == tale_hash && state_.active_stage_index == stage_index) return false;
    state_.active_tale_hash = tale_hash;
    state_.active_stage_index = stage_index;
    ++revision_;
    return true;
}

bool StoryProgressReplicator::SetActAndIsland(uint8_t act_index, uint8_t island_id) {
    if (state_.act_index == act_index && state_.island_id == island_id) return false;
    state_.act_index = act_index;
    state_.island_id = island_id;
    ++revision_;
    return true;
}

bool StoryProgressReplicator::MarkCampLiberated(uint32_t camp_hash) {
    if (!InsertSortedUnique(state_.liberated_camps, camp_hash)) return false;
    ++revision_;
    return true;
}

bool StoryProgressReplicator::MarkPoiDiscovered(uint32_t poi_hash) {
    if (!InsertSortedUnique(state_.discovered_pois, poi_hash)) return false;
    ++revision_;
    return true;
}

bool StoryProgressReplicator::MarkTaleCompleted(uint32_t tale_hash) {
    if (!InsertSortedUnique(state_.completed_tales, tale_hash)) return false;
    ++revision_;
    return true;
}

std::vector<uint8_t> StoryProgressReplicator::SerializeFullState() const {
    StoryWorldState empty{};
    return SerializeDeltaFrom(empty);
}

std::vector<uint8_t> StoryProgressReplicator::SerializeDeltaFrom(const StoryWorldState& prev) const {
    const auto new_camps = DiffNewItems(state_.liberated_camps, prev.liberated_camps);
    const auto new_pois = DiffNewItems(state_.discovered_pois, prev.discovered_pois);
    const auto new_tales = DiffNewItems(state_.completed_tales, prev.completed_tales);

    std::vector<uint8_t> buf;
    buf.reserve(64 + (new_camps.size() + new_pois.size() + new_tales.size()) * 4);
    WriteU32(buf, revision_);
    WriteU8(buf, state_.act_index);
    WriteU8(buf, state_.island_id);
    WriteU16(buf, state_.active_stage_index);
    WriteU32(buf, state_.active_tale_hash);
    WriteFloat(buf, state_.time_of_day_hours);
    WriteU8(buf, state_.weather_id);
    WriteU8(buf, state_.host_stances_mask);
    WriteU8(buf, state_.host_tools_mask);
    WriteU8(buf, 0);

    WriteU16(buf, static_cast<uint16_t>(new_camps.size()));
    for (uint32_t h : new_camps) WriteU32(buf, h);
    WriteU16(buf, static_cast<uint16_t>(new_pois.size()));
    for (uint32_t h : new_pois) WriteU32(buf, h);
    WriteU16(buf, static_cast<uint16_t>(new_tales.size()));
    for (uint32_t h : new_tales) WriteU32(buf, h);
    return buf;
}

bool StoryProgressReplicator::ApplyDelta(const uint8_t* data, size_t size) {
    if (!data || size < 26) return false;
    size_t pos = 0;
    uint32_t rev = 0, tale = 0;
    uint16_t stage = 0;
    uint8_t act = 1, island = 0, weather = 0, stances = 1, tools = 1, pad = 0;
    float tod = 12.0f;

    if (!ReadU32(data, size, pos, rev) ||
        !ReadU8(data, size, pos, act) ||
        !ReadU8(data, size, pos, island) ||
        !ReadU16(data, size, pos, stage) ||
        !ReadU32(data, size, pos, tale) ||
        !ReadFloat(data, size, pos, tod) ||
        !ReadU8(data, size, pos, weather) ||
        !ReadU8(data, size, pos, stances) ||
        !ReadU8(data, size, pos, tools) ||
        !ReadU8(data, size, pos, pad)) {
        return false;
    }

    auto read_vec = [&](std::vector<uint32_t>& target) -> bool {
        uint16_t count = 0;
        if (!ReadU16(data, size, pos, count)) return false;
        for (uint16_t i = 0; i < count; ++i) {
            uint32_t h = 0;
            if (!ReadU32(data, size, pos, h)) return false;
            InsertSortedUnique(target, h);
        }
        return true;
    };

    if (!read_vec(state_.liberated_camps) ||
        !read_vec(state_.discovered_pois) ||
        !read_vec(state_.completed_tales)) {
        return false;
    }

    state_.act_index = std::max(state_.act_index, act);
    state_.island_id = island;
    state_.active_tale_hash = tale;
    state_.active_stage_index = stage;
    state_.time_of_day_hours = tod;
    state_.weather_id = weather;
    state_.host_stances_mask |= stances;
    state_.host_tools_mask |= tools;
    revision_ = std::max(revision_, rev);
    return true;
}

bool StoryProgressReplicator::SaveMirrorFile(const std::wstring& save_root) const {
    std::error_code ec;
    fs::create_directories(save_root, ec);
    const fs::path fp = fs::path(save_root) / L"story_progress_mirror.bin";
    auto bytes = SerializeFullState();
    std::ofstream out(fp, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

bool StoryProgressReplicator::LoadMirrorFile(const std::wstring& save_root) {
    const fs::path fp = fs::path(save_root) / L"story_progress_mirror.bin";
    std::ifstream in(fp, std::ios::binary);
    if (!in.is_open()) return false;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return ApplyDelta(bytes.data(), bytes.size());
}

} // namespace gotcoop
