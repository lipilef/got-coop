#pragma once

#include "../common/config.h"
#include "../common/ipc.h"
#include "../coop/coop_coordinator.h"
#include "../coop/got_engine_hooks.h"
#include "../net/hybrid_transport.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace gotcoop {

class SessionManager {
public:
    SessionManager() = default;
    ~SessionManager();

    void Start(
        HMODULE game_module,
        const std::wstring& ini_path,
        const std::wstring& ipc_pipe_name,
        const CoopConfig& cfg);
    void Stop();

    void HandleIpcCommand(const std::string& line);
    void SendPsnSignal(const std::string& json_signal);

private:
    void ServiceLoop();
    void ApplyAutoStart();
    void HandleIncomingPacket(const PacketHeader& hdr, const uint8_t* payload);
    void SendGameplayRules();
    void PushStatusToIpc();

    HMODULE game_module_ = nullptr;
    std::wstring ini_path_;
    CoopConfig cfg_;
    HybridTransport transport_;
    IpcClient ipc_;
    GotEngineAdapter engine_adapter_;
    CoopCoordinator coordinator_;

    std::atomic<bool> running_{false};
    std::atomic<bool> rules_synced_{false};
    std::thread worker_;
    std::recursive_mutex cmd_mutex_;
    uint64_t last_status_ms_ = 0;
    uint64_t last_tick_us_ = 0;
    uint64_t last_steam_retry_ms_ = 0;
    uint64_t last_guest_reconnect_ms_ = 0;
    bool steam_ready_logged_ = false;
};

} // namespace gotcoop
