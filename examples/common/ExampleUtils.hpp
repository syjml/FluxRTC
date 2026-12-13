//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Tiny helpers shared by the FluxRTC example programs: "--key value" argument
// parsing, Ctrl+C handling and enum/string conversion.
//
#pragma once

#include <fluxrtc/types.hpp>

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace fluxrtc::examples {

class Args {
public:
    Args(int argc, char** argv) {
        for (int i = 1; i < argc; ++i) {
            std::string_view arg(argv[i]);
            if (!arg.starts_with("--")) {
                continue;
            }
            arg.remove_prefix(2);
            if (const auto eq = arg.find('='); eq != std::string_view::npos) {
                values_[std::string(arg.substr(0, eq))] = std::string(arg.substr(eq + 1));
            } else if (i + 1 < argc && !std::string_view(argv[i + 1]).starts_with("--")) {
                values_[std::string(arg)] = argv[++i];
            } else {
                values_[std::string(arg)] = "1"; // boolean flag
            }
        }
    }

    [[nodiscard]] bool has(std::string_view key) const { return values_.find(std::string(key)) != values_.end(); }

    [[nodiscard]] std::string get(std::string_view key, std::string_view fallback = {}) const {
        const auto it = values_.find(std::string(key));
        return it == values_.end() ? std::string(fallback) : it->second;
    }

    [[nodiscard]] int64_t getInt(std::string_view key, int64_t fallback) const {
        const auto it = values_.find(std::string(key));
        return it == values_.end() ? fallback : std::strtoll(it->second.c_str(), nullptr, 10);
    }

private:
    std::map<std::string, std::string> values_;
};

/// Set to false when the user presses Ctrl+C.
inline std::atomic<bool> g_running{true};

inline void installSignalHandlers() {
    std::signal(SIGINT, [](int) { g_running = false; });
    std::signal(SIGTERM, [](int) { g_running = false; });
}

[[nodiscard]] inline std::optional<VideoCodec> parseVideoCodec(std::string_view s) noexcept {
    if (s == "h264" || s == "H264" || s == "avc") return VideoCodec::H264;
    if (s == "h265" || s == "H265" || s == "hevc") return VideoCodec::H265;
    return std::nullopt;
}

[[nodiscard]] inline std::optional<SignalingServer> parseServer(std::string_view s) noexcept {
    if (s == "whip" || s == "whep") return SignalingServer::WhipWhep;
    if (s == "srs") return SignalingServer::Srs;
    if (s == "zlm") return SignalingServer::ZlMediaKit;
    return std::nullopt;
}

[[nodiscard]] constexpr const char* toString(VideoCodec c) noexcept {
    switch (c) {
        case VideoCodec::H264: return "H.264";
        case VideoCodec::H265: return "H.265";
        case VideoCodec::AV1:  return "AV1";
        case VideoCodec::VP8:  return "VP8";
        case VideoCodec::VP9:  return "VP9";
    }
    return "?";
}

[[nodiscard]] constexpr const char* toString(ConnectionState s) noexcept {
    switch (s) {
        case ConnectionState::New:          return "New";
        case ConnectionState::Connecting:   return "Connecting";
        case ConnectionState::Connected:    return "Connected";
        case ConnectionState::Disconnected: return "Disconnected";
        case ConnectionState::Failed:       return "Failed";
        case ConnectionState::Closed:       return "Closed";
    }
    return "?";
}

} // namespace fluxrtc::examples
