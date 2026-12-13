//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUXUTIL_SYS_FLUXURL_H_
#define INCLUDE_FLUXUTIL_SYS_FLUXURL_H_

#include <internal/util/fluxtype.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace fluxrtc::url {

enum class WebSocketScheme : int32_t {
    Ws = 0,
    Wss = 1,
    Http = 2,
    Https = 3,
};

struct ParsedUrl {
    int32_t netType = 0;
    int32_t port = 0;
    std::string server;
    std::string app;
    std::string stream;
};

// Parses webrtc://host[:port]/app/stream or rtmp://host[:port]/app/stream
// (resolves hostname to IP string according to familyType).
[[nodiscard]] std::optional<ParsedUrl> parseMediaUrl(
    FluxIpFamilyType familyType, std::string_view rawUrl);

// Parses http://host[:port]/path, https://host[:port]/path, or webrtc://host[:port]/path
// (resolves hostname to IP string; puts the path after the first '/' in ParsedUrl::stream).
[[nodiscard]] std::optional<ParsedUrl> parseHttpUrl(
    FluxIpFamilyType familyType, std::string_view rawUrl);

// Parses ws://, wss://, http://, or https:// WebSocket endpoints
// (keeps raw hostname in ParsedUrl::server and path prefix in ParsedUrl::app).
[[nodiscard]] std::optional<ParsedUrl> parseWebSocketUrl(
    FluxIpFamilyType familyType, std::string_view rawUrl);

}  // namespace fluxrtc::url

#endif /* INCLUDE_FLUXUTIL_SYS_FLUXURL_H_ */
