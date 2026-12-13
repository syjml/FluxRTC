//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/util/sys/FluxTime.h>

#include <chrono>

namespace fluxrtc::time {

namespace {

constexpr uint64_t kNtpFractionalUnit = uint64_t{1} << 32;

const std::chrono::steady_clock::time_point& startupTimePoint() noexcept {
    static const auto kStartup = std::chrono::steady_clock::now();
    return kStartup;
}

}  // namespace

uint64_t uptimeMicros() noexcept {
    const auto& start = startupTimePoint();
    const auto now = std::chrono::steady_clock::now();
    if (now <= start) {
        return 0;
    }
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(now - start).count());
}

uint64_t steadyNanos() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

uint64_t steadyMicros() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

uint64_t steadyMillis() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

uint64_t wallMicros() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

uint64_t wallMillis() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

NtpTimestamp NtpTimestamp::fromMillis(uint64_t ms) noexcept {
    NtpTimestamp out{};
    out.systemMs = ms;
    out.seconds = static_cast<uint32_t>(ms / 1000u);
    out.fractions = static_cast<uint32_t>(
        (static_cast<double>(ms % 1000u) / 1000.0) * static_cast<double>(kNtpFractionalUnit));
    out.ntp = (static_cast<uint64_t>(out.seconds) << 32) | out.fractions;
    return out;
}

NtpTimestamp NtpTimestamp::fromNtp(uint64_t ntpValue) noexcept {
    NtpTimestamp out{};
    out.ntp = ntpValue;
    out.seconds = static_cast<uint32_t>((ntpValue & 0xFFFFFFFF00000000ULL) >> 32);
    out.fractions = static_cast<uint32_t>(ntpValue & 0x00000000FFFFFFFFULL);
    out.systemMs = static_cast<uint64_t>(out.seconds) * 1000u +
                   static_cast<uint64_t>(
                       (static_cast<double>(out.fractions) * 1000.0) /
                       static_cast<double>(kNtpFractionalUnit));
    return out;
}

uint64_t NtpTimestamp::millisToNtp(uint64_t ms) noexcept {
    const uint32_t fractions = static_cast<uint32_t>(
        (static_cast<double>(ms % 1000u) / 1000.0) * static_cast<double>(kNtpFractionalUnit));
    const uint64_t seconds = (ms / 1000u) << 32;
    return seconds | fractions;
}

uint64_t NtpTimestamp::ntpToMillis(uint64_t ntpValue) noexcept {
    const uint64_t seconds = (ntpValue & 0xFFFFFFFF00000000ULL) >> 32;
    const uint64_t fractions = ntpValue & 0x00000000FFFFFFFFULL;
    return seconds * 1000u +
           static_cast<uint64_t>(
               (static_cast<double>(fractions) * 1000.0) /
               static_cast<double>(kNtpFractionalUnit));
}

}  // namespace fluxrtc::time
