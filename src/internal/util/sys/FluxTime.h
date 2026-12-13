//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUXUTIL_SYS_FLUXTIME_H_
#define INCLUDE_FLUXUTIL_SYS_FLUXTIME_H_

#include <cstdint>
#include <type_traits>

namespace fluxrtc::time {

// Monotonic elapsed microseconds since first call (thread-safe, never jumps backward).
[[nodiscard]] uint64_t uptimeMicros() noexcept;

// Monotonic clock ticks in nanoseconds / microseconds / milliseconds.
[[nodiscard]] uint64_t steadyNanos() noexcept;
[[nodiscard]] uint64_t steadyMicros() noexcept;
[[nodiscard]] uint64_t steadyMillis() noexcept;

// Wall-clock Unix epoch time in microseconds / milliseconds.
[[nodiscard]] uint64_t wallMicros() noexcept;
[[nodiscard]] uint64_t wallMillis() noexcept;

// 64-bit NTP timestamp representation (32-bit seconds + 32-bit fractional seconds).
struct NtpTimestamp {
    uint64_t systemMs = 0;
    uint64_t ntp = 0;
    uint32_t seconds = 0;
    uint32_t fractions = 0;

    [[nodiscard]] static NtpTimestamp fromMillis(uint64_t ms) noexcept;
    [[nodiscard]] static NtpTimestamp fromNtp(uint64_t ntpValue) noexcept;
    [[nodiscard]] static uint64_t millisToNtp(uint64_t ms) noexcept;
    [[nodiscard]] static uint64_t ntpToMillis(uint64_t ntpValue) noexcept;

    // Middle 32 bits of the 64-bit NTP timestamp (used by RTCP SR/RR LSR field).
    [[nodiscard]] constexpr uint32_t compact32() const noexcept {
        return (seconds << 16) | (fractions >> 16);
    }
};

static_assert(std::is_trivially_copyable_v<NtpTimestamp>);

}  // namespace fluxrtc::time

#endif /* INCLUDE_FLUXUTIL_SYS_FLUXTIME_H_ */
