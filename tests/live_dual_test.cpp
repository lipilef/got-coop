#include "../src/common/config.h"
#include "../src/common/ipc.h"
#include "../src/launcher/injector.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace {

std::mutex g_print_mutex;

struct InstanceTelemetry {
    std::atomic<bool> ipc_connected{false};
    std::atomic<bool> probe_done{false};
    std::atomic<bool> udp_connected{false};
    std::atomic<bool> rules_synced{false};
    std::atomic<bool> psn_event_seen{false};
    std::atomic<bool> save_event_seen{false};
    std::atomic<bool> rtt_seen{false};
    std::string last_status;
    std::mutex status_mutex;
};

void PrintLine(const char* label, const std::string& msg) {
    std::lock_guard<std::mutex> lock(g_print_mutex);
    std::printf("[%s] %s\n", label, msg.c_str());
    std::fflush(stdout);
}

void HandleLine(const char* label, InstanceTelemetry& tel, const std::string& line) {
    if (line == "EVENT|ipc_connected") {
        tel.ipc_connected.store(true);
        PrintLine(label, "IPC connected!");
        return;
    }
    if (line == "EVENT|ipc_disconnected") {
        PrintLine(label, "IPC disconnected.");
        return;
    }
    if (line.rfind("STATUS|", 0) == 0) {
        std::string st = line.substr(7);
        {
            std::lock_guard<std::mutex> lock(tel.status_mutex);
            tel.last_status = st;
        }
        if (st.find("state=connected") != std::string::npos) {
            if (!tel.udp_connected.exchange(true)) {
                PrintLine(label, "LIVE STATUS CONNECTED: " + st);
            }
        }
        if (st.find("rtt=") != std::string::npos && st.find("rtt=0") == std::string::npos) {
            tel.rtt_seen.store(true);
        }
        return;
    }
    if (line.rfind("LOG|", 0) == 0) {
        std::string body = line.substr(4);
        if (body.find("Probe done:") != std::string::npos) {
            tel.probe_done.store(true);
        }
        if (body.find("Synced Host rules:") != std::string::npos) {
            tel.rules_synced.store(true);
        }
        if (body.find("[psn]") != std::string::npos || body.find("[psn-http]") != std::string::npos) {
            if (body.find("Intercepted") != std::string::npos || body.find("[stub]") != std::string::npos) {
                tel.psn_event_seen.store(true);
            }
        }
        if (body.find("[save] Redirected") != std::string::npos) {
            tel.save_event_seen.store(true);
        }
        // Print key log lines without flooding every single anchor line
        if (body.find("  [OK] ") == std::string::npos) {
            PrintLine(label, body);
        }
        return;
    }
    PrintLine(label, line);
}

bool IsProcessAlive(uint32_t pid) {
    if (pid == 0) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    DWORD exit_code = 0;
    BOOL ok = GetExitCodeProcess(h, &exit_code);
    CloseHandle(h);
    return ok && exit_code == STILL_ACTIVE;
}

void ForceTerminatePid(uint32_t pid, const char* label) {
    if (pid == 0) return;
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!h) return;
    if (TerminateProcess(h, 0)) {
        WaitForSingleObject(h, 5000);
        PrintLine(label, "Terminated test process PID=" + std::to_string(pid));
    }
    CloseHandle(h);
}

} // namespace

int main() {
    namespace fs = std::filesystem;
    const fs::path root = fs::current_path();
    const fs::path test_dir = root / "build" / "dual_test";
    const fs::path dll_path = root / "dist" / "got_coop.dll";
    fs::create_directories(test_dir);

    const std::wstring host_ini = (test_dir / "host.ini").wstring();
    const std::wstring guest_ini = (test_dir / "guest.ini").wstring();
    const std::wstring host_log = (test_dir / "host.log").wstring();
    const std::wstring guest_log = (test_dir / "guest.log").wstring();
    const std::wstring host_pipe = L"\\\\.\\pipe\\got_coop_dual_host";
    const std::wstring guest_pipe = L"\\\\.\\pipe\\got_coop_dual_guest";

    // Clean old logs for this run
    DeleteFileW(host_log.c_str());
    DeleteFileW(guest_log.c_str());

    gotcoop::CoopConfig host_cfg = gotcoop::CoopConfig::Defaults();
    host_cfg.role = gotcoop::Role::Host;
    host_cfg.transport_mode = gotcoop::TransportMode::DirectIP;
    host_cfg.listen_port = 27060;
    host_cfg.save_subdir = L"got-coop-saves-host";
    host_cfg.player_name = "HostP1";
    host_cfg.psn_local_bridge = true;
    host_cfg.block_official_psn_http = true;
    host_cfg.auto_run_re_probe = true;
    host_cfg.SaveToFile(host_ini);

    gotcoop::CoopConfig guest_cfg = gotcoop::CoopConfig::Defaults();
    guest_cfg.role = gotcoop::Role::Guest;
    guest_cfg.transport_mode = gotcoop::TransportMode::DirectIP;
    guest_cfg.host_ip = "127.0.0.1";
    guest_cfg.host_port = 27060;
    guest_cfg.save_subdir = L"got-coop-saves-guest";
    guest_cfg.player_name = "GuestP2";
    guest_cfg.psn_local_bridge = true;
    guest_cfg.block_official_psn_http = true;
    guest_cfg.auto_run_re_probe = true;
    guest_cfg.SaveToFile(guest_ini);

    InstanceTelemetry host_tel;
    InstanceTelemetry guest_tel;
    gotcoop::IpcServer host_ipc;
    gotcoop::IpcServer guest_ipc;

    host_ipc.Start([&](const std::string& l) { HandleLine("HOST", host_tel, l); }, host_pipe);
    guest_ipc.Start([&](const std::string& l) { HandleLine("GUEST", guest_tel, l); }, guest_pipe);

    std::printf("=== LIVE DUAL-INSTANCE TEST: GhostOfTsushima.exe (Host + Guest on 127.0.0.1:27060) ===\n");
    std::fflush(stdout);

    uint32_t host_pid = 0;
    uint32_t guest_pid = 0;

    gotcoop::LaunchOptions h_opts{};
    h_opts.exe_path = host_cfg.game_exe_path;
    h_opts.dll_path = dll_path.wstring();
    h_opts.steam_app_id = host_cfg.steam_app_id;
    h_opts.ini_path = host_ini;
    h_opts.log_path = host_log;
    h_opts.ipc_pipe_name = host_pipe;

    auto h_res = gotcoop::LaunchAndInject(h_opts);
    if (!h_res.ok) {
        std::printf("[FAIL] Host launch failed: %s\n", h_res.error.c_str());
        host_ipc.Stop();
        guest_ipc.Stop();
        return 1;
    }
    host_pid = h_res.pid;
    PrintLine("TEST", "Host launched & injected! PID=" + std::to_string(host_pid));

    Sleep(3000);
    if (!IsProcessAlive(host_pid)) {
        std::printf("[FAIL] Host exited prematurely before Guest launch!\n");
        host_ipc.Stop();
        guest_ipc.Stop();
        return 2;
    }

    gotcoop::LaunchOptions g_opts{};
    g_opts.exe_path = guest_cfg.game_exe_path;
    g_opts.dll_path = dll_path.wstring();
    g_opts.steam_app_id = guest_cfg.steam_app_id;
    g_opts.ini_path = guest_ini;
    g_opts.log_path = guest_log;
    g_opts.ipc_pipe_name = guest_pipe;

    auto g_res = gotcoop::LaunchAndInject(g_opts);
    if (!g_res.ok) {
        std::printf("[FAIL] Guest launch failed: %s\n", g_res.error.c_str());
        ForceTerminatePid(host_pid, "HOST");
        host_ipc.Stop();
        guest_ipc.Stop();
        return 3;
    }
    guest_pid = g_res.pid;
    PrintLine("TEST", "Guest launched & injected! PID=" + std::to_string(guest_pid));

    bool sent_pings = false;
    bool both_alive_together = false;
    auto start = std::chrono::steady_clock::now();

    while (true) {
        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::steady_clock::now() - start)
                           .count();
        bool h_alive = IsProcessAlive(host_pid);
        bool g_alive = IsProcessAlive(guest_pid);
        if (h_alive && g_alive) {
            both_alive_together = true;
        }
        if (!h_alive || !g_alive) {
            PrintLine("TEST", std::string("Process exited early: host_alive=") +
                                  (h_alive ? "1" : "0") + " guest_alive=" + (g_alive ? "1" : "0"));
            break;
        }

        if (host_tel.udp_connected.load() && guest_tel.udp_connected.load() &&
            host_tel.probe_done.load() && guest_tel.probe_done.load() && !sent_pings) {
            sent_pings = true;
            PrintLine("TEST", "Both instances CONNECTED + PROBED! Sending ping + observing PSPC calls (up to 8s)...");
            host_ipc.SendLine("CMD|ping");
            guest_ipc.SendLine("CMD|ping");
            for (int w = 0; w < 32; ++w) {
                Sleep(250);
                if (!IsProcessAlive(host_pid) || !IsProcessAlive(guest_pid)) break;
                if (host_tel.psn_event_seen.load() && guest_tel.psn_event_seen.load() && w >= 12) break;
            }
            break;
        }

        if (elapsed >= 30) {
            PrintLine("TEST", "Timeout (30s) reached waiting for full handshake/probe.");
            break;
        }
        Sleep(250);
    }

    // Read final statuses before cleanup
    std::string h_status, g_status;
    {
        std::lock_guard<std::mutex> lock(host_tel.status_mutex);
        h_status = host_tel.last_status;
    }
    {
        std::lock_guard<std::mutex> lock(guest_tel.status_mutex);
        g_status = guest_tel.last_status;
    }

    bool final_h_alive = IsProcessAlive(host_pid);
    bool final_g_alive = IsProcessAlive(guest_pid);

    // Always clean up both test game instances so RAM/GPU is freed
    ForceTerminatePid(guest_pid, "GUEST");
    ForceTerminatePid(host_pid, "HOST");
    host_ipc.Stop();
    guest_ipc.Stop();

    std::printf("\n=== LIVE DUAL-INSTANCE SUMMARY ===\n");
    std::printf("  Both alive simultaneously : %s (end: host=%d guest=%d)\n",
                both_alive_together ? "YES" : "NO", final_h_alive ? 1 : 0, final_g_alive ? 1 : 0);
    std::printf("  Host IPC connected        : %s\n", host_tel.ipc_connected.load() ? "YES" : "NO");
    std::printf("  Guest IPC connected       : %s\n", guest_tel.ipc_connected.load() ? "YES" : "NO");
    std::printf("  Host RE probe done        : %s\n", host_tel.probe_done.load() ? "YES" : "NO");
    std::printf("  Guest RE probe done       : %s\n", guest_tel.probe_done.load() ? "YES" : "NO");
    std::printf("  Host UDP connected        : %s\n", host_tel.udp_connected.load() ? "YES" : "NO");
    std::printf("  Guest UDP connected       : %s\n", guest_tel.udp_connected.load() ? "YES" : "NO");
    std::printf("  Guest rules synced        : %s\n", guest_tel.rules_synced.load() ? "YES" : "NO");
    std::printf("  PSN/PsPcSdk intercepted   : host=%s guest=%s\n",
                host_tel.psn_event_seen.load() ? "YES" : "NO",
                guest_tel.psn_event_seen.load() ? "YES" : "NO");
    std::printf("  Save redirect triggered   : host=%s guest=%s\n",
                host_tel.save_event_seen.load() ? "YES" : "NO",
                guest_tel.save_event_seen.load() ? "YES" : "NO");
    std::printf("  Host final status         : %s\n", h_status.c_str());
    std::printf("  Guest final status        : %s\n", g_status.c_str());

    bool pass = both_alive_together &&
                host_tel.ipc_connected.load() &&
                guest_tel.ipc_connected.load() &&
                host_tel.probe_done.load() &&
                guest_tel.probe_done.load() &&
                host_tel.udp_connected.load() &&
                guest_tel.udp_connected.load() &&
                guest_tel.rules_synced.load();

    std::printf("\nRESULT: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
