#pragma once

#include <format>
#include <functional>
#include <string>
#include <string_view>

namespace tungsten {

enum class LogLevel {
    Trace = 0,
    Debug,
    Info,
    Warn,
    Error
};

class Log {
public:
    using LogSink = std::function<void(LogLevel level, double elapsedSec, std::string_view category, std::string_view message)>;

    static void SetLevel(LogLevel level);
    static LogLevel GetLevel();

    static void SetSink(LogSink sink);
    static void ClearSink();

    static void Write(LogLevel level, std::string_view category, std::string_view message);

    template <typename... Args>
    static void LogFormatted(LogLevel level, std::string_view category,
                             std::format_string<Args...> fmt, Args&&... args) {
        if (static_cast<int>(level) < static_cast<int>(GetLevel())) {
            return;
        }
        Write(level, category, std::format(fmt, std::forward<Args>(args)...));
    }
};

} // namespace tungsten

#define TUNGSTEN_LOG_TRACE(cat, fmt, ...) \
    ::tungsten::Log::LogFormatted(::tungsten::LogLevel::Trace, cat, fmt __VA_OPT__(,) __VA_ARGS__)
#define TUNGSTEN_LOG_DEBUG(cat, fmt, ...) \
    ::tungsten::Log::LogFormatted(::tungsten::LogLevel::Debug, cat, fmt __VA_OPT__(,) __VA_ARGS__)
#define TUNGSTEN_LOG_INFO(cat, fmt, ...) \
    ::tungsten::Log::LogFormatted(::tungsten::LogLevel::Info, cat, fmt __VA_OPT__(,) __VA_ARGS__)
#define TUNGSTEN_LOG_WARN(cat, fmt, ...) \
    ::tungsten::Log::LogFormatted(::tungsten::LogLevel::Warn, cat, fmt __VA_OPT__(,) __VA_ARGS__)
#define TUNGSTEN_LOG_ERROR(cat, fmt, ...) \
    ::tungsten::Log::LogFormatted(::tungsten::LogLevel::Error, cat, fmt __VA_OPT__(,) __VA_ARGS__)
