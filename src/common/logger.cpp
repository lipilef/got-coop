#include "logger.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace gotcoop {

namespace {
std::mutex g_log_mutex;

const char* LevelToStr(LogLevel level) {
    switch (level) {
        case LogLevel::Debug: return "DBG";
        case LogLevel::Info:  return "INF";
        case LogLevel::Warn:  return "WRN";
        case LogLevel::Error: return "ERR";
        default:              return "LOG";
    }
}
} // namespace

Logger& Logger::Instance() {
    static Logger inst;
    return inst;
}

Logger::~Logger() {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (file_handle_ != nullptr && file_handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(static_cast<HANDLE>(file_handle_));
        file_handle_ = nullptr;
    }
}

void Logger::SetLogFile(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (file_handle_ != nullptr && file_handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(static_cast<HANDLE>(file_handle_));
        file_handle_ = nullptr;
    }
    HANDLE h = CreateFileW(
        path.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        file_handle_ = h;
    }
}

void Logger::SetSink(LogSinkFn sink) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    sink_ = std::move(sink);
}

void Logger::SetMinLevel(LogLevel level) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    min_level_ = level;
}

void Logger::Log(LogLevel level, const char* tag, const std::string& message) {
    LogSinkFn local_sink;
    std::string line;
    {
        std::lock_guard<std::mutex> lock(g_log_mutex);
        if (static_cast<int>(level) < static_cast<int>(min_level_)) {
            return;
        }
        SYSTEMTIME st{};
        GetLocalTime(&st);
        char prefix[96];
        std::snprintf(
            prefix, sizeof(prefix),
            "[%02u:%02u:%02u.%03u][%s][%s] ",
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
            LevelToStr(level), tag ? tag : "got");
        line = std::string(prefix) + message;

        if (file_handle_ != nullptr && file_handle_ != INVALID_HANDLE_VALUE) {
            std::string with_nl = line + "\r\n";
            DWORD written = 0;
            WriteFile(
                static_cast<HANDLE>(file_handle_),
                with_nl.data(),
                static_cast<DWORD>(with_nl.size()),
                &written,
                nullptr);
        }
        local_sink = sink_;
    }

    if (local_sink) {
        local_sink(line);
    }
}

void Logger::LogFmt(LogLevel level, const char* tag, const char* fmt, ...) {
    char stack_buf[1024];
    va_list args;
    va_start(args, fmt);
    int len = std::vsnprintf(stack_buf, sizeof(stack_buf), fmt, args);
    va_end(args);

    if (len < 0) {
        return;
    }
    if (static_cast<size_t>(len) < sizeof(stack_buf)) {
        Log(level, tag, std::string(stack_buf, static_cast<size_t>(len)));
        return;
    }

    std::string dyn(static_cast<size_t>(len) + 1, '\0');
    va_start(args, fmt);
    std::vsnprintf(dyn.data(), dyn.size(), fmt, args);
    va_end(args);
    dyn.resize(static_cast<size_t>(len));
    Log(level, tag, dyn);
}

} // namespace gotcoop
