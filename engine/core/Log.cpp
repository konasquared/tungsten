#include "engine/core/Log.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>

namespace tungsten {

namespace {
std::atomic<int> g_logLevel{static_cast<int>(LogLevel::Info)};
std::mutex g_logMutex;
Log::LogSink g_logSink;

const char* LevelToString(LogLevel level) {
    switch (level) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO ";
        case LogLevel::Warn:  return "WARN ";
        case LogLevel::Error: return "ERROR";
    }
    return "INFO ";
}
} // namespace

void Log::SetLevel(LogLevel level) {
    g_logLevel.store(static_cast<int>(level), std::memory_order_relaxed);
}

LogLevel Log::GetLevel() {
    return static_cast<LogLevel>(g_logLevel.load(std::memory_order_relaxed));
}

void Log::SetSink(LogSink sink) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_logSink = std::move(sink);
}

void Log::ClearSink() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_logSink = nullptr;
}

void Log::Write(LogLevel level, std::string_view category, std::string_view message) {
    if (static_cast<int>(level) < static_cast<int>(GetLevel())) {
        return;
    }

    using namespace std::chrono;
    static const auto startTime = steady_clock::now();
    const double elapsedSec = duration<double>(steady_clock::now() - startTime).count();

    LogSink sinkCopy;
    {
        std::lock_guard<std::mutex> lock(g_logMutex);
        FILE* stream = (level == LogLevel::Error || level == LogLevel::Warn) ? stderr : stdout;
        std::fprintf(stream, "[%8.3f] [%s] [%.*s] %.*s\n",
                     elapsedSec,
                     LevelToString(level),
                     static_cast<int>(category.size()), category.data(),
                     static_cast<int>(message.size()), message.data());
        if (level == LogLevel::Error) {
            std::fflush(stream);
        }
        sinkCopy = g_logSink;
    }
    if (sinkCopy) {
        sinkCopy(level, elapsedSec, category, message);
    }
}

} // namespace tungsten
