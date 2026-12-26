#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace gotcoop {

struct AnchorProbeResult {
    std::string key;
    std::string text;
    bool found = false;
    uint32_t string_rva = 0;
    uintptr_t string_va = 0;
    std::vector<uint32_t> xref_rvas;
};

// Scans the live GhostOfTsushima.exe module in memory and returns diagnostic RVAs/xrefs
// for Legends netcode, PSN signaling, Steam interfaces, Story Mode hooks, and island getters.
std::vector<AnchorProbeResult> RunLegendsProbe(HMODULE game_module);

// Looks up a single anchor result by key; returns nullptr if absent.
const AnchorProbeResult* FindAnchorByKey(const std::vector<AnchorProbeResult>& results, const char* key);

// Logs probe summary cleanly via Logger (which forwards over IPC to Launcher).
void LogLegendsProbeReport(HMODULE game_module);

} // namespace gotcoop
