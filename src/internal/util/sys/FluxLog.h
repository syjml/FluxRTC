//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <cstdint>
#include <string_view>

// Enables compile-time printf format checking (-Wformat) on GCC/Clang.
#if defined(__GNUC__) || defined(__clang__)
#define FLUX_PRINTF_FORMAT(fmtIndex, firstArg) __attribute__((format(printf, fmtIndex, firstArg)))
#else
#define FLUX_PRINTF_FORMAT(fmtIndex, firstArg)
#endif

namespace fluxrtc::log {

enum class Level : int32_t {
    Fatal = 0,
    Error = 1,
    Warning = 2,
    Info = 3,
    Debug = 4,
    Trace = 5,
};

/// Sets the maximum level that will be emitted (default: Level::Error).
void setLevel(Level level) noexcept;

/// Numeric overload for configuration files (0=Fatal ... 5=Trace, clamped).
void setLevel(int32_t level) noexcept;

[[nodiscard]] Level level() noexcept;
[[nodiscard]] bool isEnabled(Level level) noexcept;

/// Mirrors log output into "<directory>/flux_log.log" (current working directory when empty).
bool openFile(std::string_view directory = {});

/// Mirrors log output into the file at @p fullPath.
bool openFilePath(std::string_view fullPath);

/// Stops mirroring log output to a file.
void closeFile() noexcept;

/// Emits a message at @p level. Error/Fatal messages get a "[HH:MM:SS] Flux LEVEL: " prefix and newline.
void write(Level level, const char* fmt, ...) FLUX_PRINTF_FORMAT(2, 3);

void fatal(const char* fmt, ...) FLUX_PRINTF_FORMAT(1, 2);
void error(const char* fmt, ...) FLUX_PRINTF_FORMAT(1, 2);
void warn(const char* fmt, ...) FLUX_PRINTF_FORMAT(1, 2);
void info(const char* fmt, ...) FLUX_PRINTF_FORMAT(1, 2);
void debug(const char* fmt, ...) FLUX_PRINTF_FORMAT(1, 2);
void trace(const char* fmt, ...) FLUX_PRINTF_FORMAT(1, 2);

/// Logs "(code <code>) <message>" at Level::Error and returns @p code, so callers can write
/// `return fluxrtc::log::errorCode(ERROR_X, "...");`.
int32_t errorCode(int32_t code, const char* fmt, ...) FLUX_PRINTF_FORMAT(2, 3);

} // namespace fluxrtc::log
