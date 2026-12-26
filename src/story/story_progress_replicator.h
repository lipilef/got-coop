#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace gotcoop {

struct StoryWorldState {
    uint8_t act_index = 1;       // 1..3 = Tsushima Acts, 4 = Iki Island
    uint8_t island_id = 0;       // 0=Izuhara, 1=Toyotama, 2=Kamiagata, 3=Iki
    uint16_t active_stage_index = 0;
    uint32_t active_tale_hash = 0;
    float time_of_day_hours = 12.0f;
    uint8_t weather_id = 0;
    uint8_t host_stances_mask = 0x01;
    uint8_t host_tools_mask = 0x01;
    uint8_t reserved = 0;
    std::vector<uint32_t> liberated_camps;
    std::vector<uint32_t> discovered_pois;
    std::vector<uint32_t> completed_tales;
};

const char* IslandIdToName(uint8_t island_id);

class StoryProgressReplicator {
public:
    const StoryWorldState& State() const { return state_; }
    void SetState(const StoryWorldState& s);

    // Host mutators (return true if state changed and a delta should be sent)
    bool SetActiveTale(uint32_t tale_hash, uint16_t stage_index);
    bool SetActAndIsland(uint8_t act_index, uint8_t island_id);
    bool MarkCampLiberated(uint32_t camp_hash);
    bool MarkPoiDiscovered(uint32_t poi_hash);
    bool MarkTaleCompleted(uint32_t tale_hash);

    // Serializes full state or incremental delta packet for StoryProgressDelta
    std::vector<uint8_t> SerializeFullState() const;
    std::vector<uint8_t> SerializeDeltaFrom(const StoryWorldState& prev) const;

    // Idempotently merges an incoming StoryProgressDelta into local state
    bool ApplyDelta(const uint8_t* data, size_t size);

    // Mirrors summary flag state to disk when mirror_story_progress=1
    bool SaveMirrorFile(const std::wstring& save_root) const;
    bool LoadMirrorFile(const std::wstring& save_root);

    uint32_t Revision() const { return revision_; }

private:
    static bool InsertSortedUnique(std::vector<uint32_t>& vec, uint32_t val);

    StoryWorldState state_{};
    uint32_t revision_ = 0;
};

} // namespace gotcoop
