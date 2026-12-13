//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/sys/FluxLog.h>
#include <internal/util/fluxtype.h>

#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>

#if Flux_OS_ANDROID
#include <android/log.h>
#endif

namespace fluxrtc::log {

namespace {

#if Flux_OS_ANDROID || Flux_OS_IOS
constexpr bool kFileLoggingSupported = false;
#else
constexpr bool kFileLoggingSupported = true;
#endif

constexpr std::array<const char*, 6> kLevelNames = {"FATAL", "ERROR", "WARNING", "INFO", "DEBUG", "TRACE"};

std::atomic<int32_t> g_level{static_cast<int32_t>(Level::Error)};
std::mutex g_mutex;
std::FILE* g_file = nullptr;

std::string formatV(const char* fmt, va_list args) {
    if (fmt == nullptr) {
        return {};
    }
    va_list copy;
    va_copy(copy, args);
    const int needed = std::vsnprintf(nullptr, 0, fmt, copy);
    va_end(copy);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    std::vsnprintf(out.data(), out.size() + 1, fmt, args);
    return out;
}

std::string timestampPrefix(Level level) {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#if Flux_OS_WIN
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char prefix[64];
    std::snprintf(prefix, sizeof(prefix), "[%02d:%02d:%02d] Flux %s: ",
                  local.tm_hour, local.tm_min, local.tm_sec,
                  kLevelNames[static_cast<size_t>(level)]);
    return prefix;
}

void emit(Level level, const std::string& message) {
    std::string line;
    if (level <= Level::Error) {
        line = timestampPrefix(level) + message + "\n";
    } else {
        line = message;
    }

#if Flux_OS_ANDROID
    static constexpr std::array<int, 6> kPriorities = {
        ANDROID_LOG_FATAL, ANDROID_LOG_ERROR, ANDROID_LOG_WARN,
        ANDROID_LOG_INFO, ANDROID_LOG_DEBUG, ANDROID_LOG_VERBOSE};
    __android_log_write(kPriorities[static_cast<size_t>(level)], "FluxRTC", message.c_str());
#endif

    std::lock_guard<std::mutex> lock(g_mutex);
#if !Flux_OS_ANDROID
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fflush(stdout);
#endif
    if (g_file != nullptr) {
        std::fwrite(line.data(), 1, line.size(), g_file);
        std::fflush(g_file);
    }
}

void emitV(Level level, const char* fmt, va_list args) {
    if (!isEnabled(level)) {
        return;
    }
    emit(level, formatV(fmt, args));
}

} // namespace

void setLevel(Level level) noexcept {
    g_level.store(static_cast<int32_t>(level), std::memory_order_relaxed);
}

void setLevel(int32_t level) noexcept {
    if (level < static_cast<int32_t>(Level::Fatal)) {
        level = static_cast<int32_t>(Level::Fatal);
    }
    if (level > static_cast<int32_t>(Level::Trace)) {
        level = static_cast<int32_t>(Level::Trace);
    }
    g_level.store(level, std::memory_order_relaxed);
}

Level level() noexcept {
    return static_cast<Level>(g_level.load(std::memory_order_relaxed));
}

bool isEnabled(Level lv) noexcept {
    return static_cast<int32_t>(lv) <= g_level.load(std::memory_order_relaxed);
}

bool openFilePath(std::string_view fullPath) {
    if constexpr (!kFileLoggingSupported) {
        (void)fullPath;
        return false;
    } else {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_file != nullptr) {
            return true;
        }
        const std::string path(fullPath);
        g_file = std::fopen(path.c_str(), "wb+");
        return g_file != nullptr;
    }
}

bool openFile(std::string_view directory) {
    std::filesystem::path dir;
    if (directory.empty()) {
        std::error_code ec;
        dir = std::filesystem::current_path(ec);
        if (ec) {
            return false;
        }
    } else {
        dir = std::filesystem::path(std::string(directory));
    }
    return openFilePath((dir / "flux_log.log").string());
}

void closeFile() noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != nullptr) {
        std::fclose(g_file);
        g_file = nullptr;
    }
}

void write(Level lv, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    emitV(lv, fmt, args);
    va_end(args);
}

#define FLUX_DEFINE_LOG_FUNCTION(name, lv) \
    void name(const char* fmt, ...) {      \
        va_list args;                      \
        va_start(args, fmt);               \
        emitV(lv, fmt, args);              \
        va_end(args);                      \
    }

FLUX_DEFINE_LOG_FUNCTION(fatal, Level::Fatal)
FLUX_DEFINE_LOG_FUNCTION(error, Level::Error)
FLUX_DEFINE_LOG_FUNCTION(warn, Level::Warning)
FLUX_DEFINE_LOG_FUNCTION(info, Level::Info)
FLUX_DEFINE_LOG_FUNCTION(debug, Level::Debug)
FLUX_DEFINE_LOG_FUNCTION(trace, Level::Trace)

#undef FLUX_DEFINE_LOG_FUNCTION

int32_t errorCode(int32_t code, const char* fmt, ...) {
    if (isEnabled(Level::Error)) {
        va_list args;
        va_start(args, fmt);
        const std::string message = formatV(fmt, args);
        va_end(args);

        char prefix[48];
        std::snprintf(prefix, sizeof(prefix), "(code %d) ", code);
        emit(Level::Error, prefix + message);
    }
    return code;
}

} // namespace fluxrtc::log
