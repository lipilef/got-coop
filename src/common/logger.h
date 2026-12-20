#pragma once

#include <functional>
#include <string>

namespace gotcoop {

enum class LogLevel {
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3,
};

using LogSinkFn = std::function<void(const std::string& formatted_line)>;

class Logger {
public:
    static Logger& Instance();

    void SetLogFile(const std::wstring& path);
    void SetSink(LogSinkFn sink);
    void SetMinLevel(LogLevel level);

    void Log(LogLevel level, const char* tag, const std::string& message);
    void LogFmt(LogLevel level, const char* tag, const char* fmt, ...);

private:
    Logger() = default;
    ~Logger();

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    void* file_handle_ = nullptr; // void* to keep header lightweight
    LogSinkFn sink_;
    LogLevel min_level_ = LogLevel::Info;
};

#define GOT_LOG_DEBUG(tag, ...) ::gotcoop::Logger::Instance().LogFmt(::gotcoop::LogLevel::Debug, tag, __VA_ARGS__)
#define GOT_LOG_INFO(tag, ...)  ::gotcoop::Logger::Instance().LogFmt(::gotcoop::LogLevel::Info,  tag, __VA_ARGS__)
#define GOT_LOG_WARN(tag, ...)  ::gotcoop::Logger::Instance().LogFmt(::gotcoop::LogLevel::Warn,  tag, __VA_ARGS__)
#define GOT_LOG_ERROR(tag, ...) ::gotcoop::Logger::Instance().LogFmt(::gotcoop::LogLevel::Error, tag, __VA_ARGS__)

} // namespace gotcoop
