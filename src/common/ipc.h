#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace gotcoop {

constexpr const wchar_t* kIpcPipeName = L"\\\\.\\pipe\\got_coop_ipc_v1";

using IpcMessageHandler = std::function<void(const std::string& line)>;

class IpcServer {
public:
    IpcServer() = default;
    ~IpcServer();

    bool Start(IpcMessageHandler on_message);
    void Stop();
    bool SendLine(const std::string& line);
    bool IsClientConnected() const { return client_connected_.load(); }

private:
    void ServerLoop();

    std::atomic<bool> running_{false};
    std::atomic<bool> client_connected_{false};
    std::thread worker_;
    std::mutex write_mutex_;
    void* pipe_ = nullptr;
    IpcMessageHandler on_message_;
};

class IpcClient {
public:
    IpcClient() = default;
    ~IpcClient();

    bool Start(IpcMessageHandler on_command);
    void Stop();
    bool SendLine(const std::string& line);
    bool IsConnected() const { return connected_.load(); }

private:
    void ClientLoop();

    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};
    std::thread worker_;
    std::mutex write_mutex_;
    void* pipe_ = nullptr;
    IpcMessageHandler on_command_;
};

} // namespace gotcoop
