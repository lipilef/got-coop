#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>

namespace gotcoop {

using PsnSignalSendFn = std::function<void(const std::string& json_signal)>;

struct PsnBridgeConfig {
    bool enabled = true;
    bool block_official_http = true;
    std::string local_player_name = "Samurai";
    bool is_host = true;
};

// Installs PSN-less local session emulation hooks:
// 1. Intercepts PsPcSdk.dll loading & scePsPc* exports (local stub returning SCE_OK).
// 2. Intercepts WINHTTP.dll calls targeting PlayStation/PSN endpoints, blocking outbound
//    traffic to Sony servers and synthesizing local JSON sessionManager responses.
bool InstallPsnBridgeHooks(HMODULE target_module, const PsnBridgeConfig& cfg);

void SetPsnSignalSender(PsnSignalSendFn fn);
void SetPsnSessionIdentity(bool is_host, const std::string& local_name, const std::string& peer_name);
std::string BuildLocalPsnIdentitySignal();
std::string BuildActiveHostInviteSignal();

// Called when a PsnSessionSignal packet arrives from the remote co-op peer.
void OnRemotePsnSignalReceived(const std::string& json_signal);

} // namespace gotcoop
