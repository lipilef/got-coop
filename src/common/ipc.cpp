#include "ipc.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <vector>

namespace gotcoop {

namespace {

bool WriteAll(HANDLE h, const std::string& data) {
    if (h == nullptr || h == INVALID_HANDLE_VALUE) {
        return false;
    }
    const char* ptr = data.data();
    size_t remaining = data.size();
    while (remaining > 0) {
        DWORD written = 0;
        DWORD chunk = static_cast<DWORD>(remaining > 65536 ? 65536 : remaining);
        if (!WriteFile(h, ptr, chunk, &written, nullptr) || written == 0) {
            return false;
        }
        ptr += written;
        remaining -= written;
    }
    return true;
}

} // namespace

IpcServer::~IpcServer() {
    Stop();
}

bool IpcServer::Start(IpcMessageHandler on_message, const std::wstring& pipe_name) {
    if (running_.load()) return true;
    on_message_ = std::move(on_message);
    pipe_name_ = pipe_name.empty() ? kIpcPipeName : pipe_name;
    running_.store(true);
    worker_ = std::thread(&IpcServer::ServerLoop, this);
    return true;
}

void IpcServer::Stop() {
    if (!running_.exchange(false)) return;
    {
        std::lock_guard<std::mutex> lock(write_mutex_);
        if (pipe_ != nullptr && pipe_ != INVALID_HANDLE_VALUE) {
            CancelIoEx(static_cast<HANDLE>(pipe_), nullptr);
            DisconnectNamedPipe(static_cast<HANDLE>(pipe_));
            CloseHandle(static_cast<HANDLE>(pipe_));
            pipe_ = nullptr;
        }
    }
    // Poke ConnectNamedPipe if blocked waiting for a client
    HANDLE wake = CreateFileW(pipe_name_.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (wake != INVALID_HANDLE_VALUE) {
        CloseHandle(wake);
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    client_connected_.store(false);
}

bool IpcServer::SendLine(const std::string& line) {
    if (!client_connected_.load()) return false;
    std::string payload = line;
    if (payload.empty() || payload.back() != '\n') {
        payload.push_back('\n');
    }
    std::lock_guard<std::mutex> lock(write_mutex_);
    if (!WriteAll(static_cast<HANDLE>(pipe_), payload)) {
        client_connected_.store(false);
        return false;
    }
    return true;
}

void IpcServer::ServerLoop() {
    while (running_.load()) {
        HANDLE h = CreateNamedPipeW(
            pipe_name_.c_str(),
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            1,
            65536,
            65536,
            0,
            nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            Sleep(250);
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(write_mutex_);
            pipe_ = h;
        }

        BOOL ok = ConnectNamedPipe(h, nullptr);
        DWORD err = GetLastError();
        if (!running_.load()) {
            std::lock_guard<std::mutex> lock(write_mutex_);
            if (pipe_ == h) {
                CloseHandle(h);
                pipe_ = nullptr;
            }
            break;
        }
        if (!ok && err != ERROR_PIPE_CONNECTED) {
            std::lock_guard<std::mutex> lock(write_mutex_);
            if (pipe_ == h) {
                CloseHandle(h);
                pipe_ = nullptr;
            }
            continue;
        }

        client_connected_.store(true);
        if (on_message_) {
            on_message_("EVENT|ipc_connected");
        }

        std::string accum;
        char buf[4096];
        while (running_.load()) {
            DWORD avail = 0;
            if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) {
                break;
            }
            if (avail == 0) {
                Sleep(15);
                continue;
            }
            DWORD bytes_read = 0;
            if (!ReadFile(h, buf, sizeof(buf), &bytes_read, nullptr) || bytes_read == 0) {
                break;
            }
            accum.append(buf, bytes_read);
            size_t nl = 0;
            while ((nl = accum.find('\n')) != std::string::npos) {
                std::string line = accum.substr(0, nl);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                accum.erase(0, nl + 1);
                if (!line.empty() && on_message_) {
                    on_message_(line);
                }
            }
        }

        client_connected_.store(false);
        if (on_message_) {
            on_message_("EVENT|ipc_disconnected");
        }
        {
            std::lock_guard<std::mutex> lock(write_mutex_);
            if (pipe_ == h) {
                DisconnectNamedPipe(h);
                CloseHandle(h);
                pipe_ = nullptr;
            }
        }
    }
}

IpcClient::~IpcClient() {
    Stop();
}

bool IpcClient::Start(IpcMessageHandler on_command, const std::wstring& pipe_name) {
    if (running_.load()) return true;
    on_command_ = std::move(on_command);
    pipe_name_ = pipe_name.empty() ? kIpcPipeName : pipe_name;
    running_.store(true);
    worker_ = std::thread(&IpcClient::ClientLoop, this);
    return true;
}

void IpcClient::Stop() {
    if (!running_.exchange(false)) return;
    {
        std::lock_guard<std::mutex> lock(write_mutex_);
        if (pipe_ != nullptr && pipe_ != INVALID_HANDLE_VALUE) {
            CloseHandle(static_cast<HANDLE>(pipe_));
            pipe_ = nullptr;
        }
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    connected_.store(false);
}

bool IpcClient::SendLine(const std::string& line) {
    if (!connected_.load()) return false;
    std::string payload = line;
    if (payload.empty() || payload.back() != '\n') {
        payload.push_back('\n');
    }
    std::lock_guard<std::mutex> lock(write_mutex_);
    if (!WriteAll(static_cast<HANDLE>(pipe_), payload)) {
        connected_.store(false);
        return false;
    }
    return true;
}

void IpcClient::ClientLoop() {
    while (running_.load()) {
        HANDLE h = CreateFileW(
            pipe_name_.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            Sleep(500);
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(write_mutex_);
            pipe_ = h;
        }
        connected_.store(true);

        std::string accum;
        char buf[4096];
        while (running_.load()) {
            DWORD avail = 0;
            if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) {
                break;
            }
            if (avail == 0) {
                Sleep(15);
                continue;
            }
            DWORD bytes_read = 0;
            if (!ReadFile(h, buf, sizeof(buf), &bytes_read, nullptr) || bytes_read == 0) {
                break;
            }
            accum.append(buf, bytes_read);
            size_t nl = 0;
            while ((nl = accum.find('\n')) != std::string::npos) {
                std::string line = accum.substr(0, nl);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                accum.erase(0, nl + 1);
                if (!line.empty() && on_command_) {
                    on_command_(line);
                }
            }
        }

        connected_.store(false);
        {
            std::lock_guard<std::mutex> lock(write_mutex_);
            if (pipe_ == h) {
                CloseHandle(h);
                pipe_ = nullptr;
            }
        }
        if (running_.load()) {
            Sleep(500);
        }
    }
}

} // namespace gotcoop
