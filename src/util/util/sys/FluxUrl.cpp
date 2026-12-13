//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/util/sys/FluxUrl.h>
#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxSocket.h>

#include <charconv>
#include <string>

namespace fluxrtc::url {

namespace {

struct AuthoritySplit {
    std::string_view host;
    std::optional<int32_t> port;
    std::string_view path;  // excludes leading '/'
    bool hasPath = false;
};

std::optional<AuthoritySplit> splitAuthorityAndPath(std::string_view rest) {
    if (rest.empty()) {
        fluxrtc::log::warn("No hostname in URL!");
        return std::nullopt;
    }

    AuthoritySplit out{};
    const size_t slashPos = rest.find('/');
    const std::string_view authority =
        slashPos == std::string_view::npos ? rest : rest.substr(0, slashPos);
    if (slashPos != std::string_view::npos) {
        out.hasPath = true;
        out.path = rest.substr(slashPos + 1);
    }

    std::string_view portStr;
    if (!authority.empty() && authority.front() == '[') {
        const size_t closeBracket = authority.find(']');
        if (closeBracket == std::string_view::npos) {
            return std::nullopt;
        }
        out.host = authority.substr(1, closeBracket - 1);
        if (closeBracket + 1 < authority.size() && authority[closeBracket + 1] == ':') {
            portStr = authority.substr(closeBracket + 2);
        }
    } else {
        const size_t colonPos = authority.find(':');
        if (colonPos != std::string_view::npos) {
            out.host = authority.substr(0, colonPos);
            portStr = authority.substr(colonPos + 1);
        } else {
            out.host = authority;
        }
    }

    if (out.host.empty()) {
        fluxrtc::log::warn("No hostname in URL!");
        return std::nullopt;
    }

    if (!portStr.empty()) {
        uint32_t parsedPort = 0;
        const auto [ptr, ec] =
            std::from_chars(portStr.data(), portStr.data() + portStr.size(), parsedPort);
        if (ec != std::errc{} || ptr != portStr.data() + portStr.size() || parsedPort > 65535u) {
            fluxrtc::log::warn("Invalid port number!");
        } else {
            out.port = static_cast<int32_t>(parsedPort);
        }
    }

    return out;
}

void splitAppAndStream(std::string_view path, std::string& app, std::string& stream) {
    // Preserve legacy behavior: up to 3 path segments before the final stream segment.
    size_t splitPos = std::string_view::npos;
    size_t searchFrom = 0;
    for (int depth = 0; depth < 3; ++depth) {
        const size_t nextSlash = path.find('/', searchFrom);
        if (nextSlash == std::string_view::npos) {
            break;
        }
        splitPos = nextSlash;
        searchFrom = nextSlash + 1;
    }

    if (splitPos == std::string_view::npos) {
        app.assign(path);
        stream.clear();
    } else {
        app.assign(path.substr(0, splitPos));
        stream.assign(path.substr(splitPos + 1));
    }
}

std::string resolveHostOrRaw(FluxIpFamilyType familyType, std::string_view host) {
    if (host.size() >= 256) {
        fluxrtc::log::warn("Hostname exceeds 255 characters!");
        return std::string(host);
    }
    char resolved[128] = {};
    if (fluxrtc::net::resolveHost(familyType, host, resolved, sizeof(resolved)) == Flux_Ok &&
        resolved[0] != '\0') {
        return std::string(resolved);
    }
    return std::string(host);
}

}  // namespace

std::optional<ParsedUrl> parseMediaUrl(FluxIpFamilyType familyType, std::string_view rawUrl) {
    const size_t sep = rawUrl.find("://");
    if (sep == std::string_view::npos) {
        fluxrtc::log::error("Media URL: No :// in url!");
        return std::nullopt;
    }

    ParsedUrl out{};
    const std::string_view scheme = rawUrl.substr(0, sep);
    if (scheme == "rtmp") {
        out.netType = Flux_Rtmp;
        out.port = 1935;
    } else if (scheme == "webrtc") {
        out.netType = Flux_Webrtc;
        out.port = 1985;
    } else {
        return std::nullopt;
    }

    const auto split = splitAuthorityAndPath(rawUrl.substr(sep + 3));
    if (!split) {
        return std::nullopt;
    }

    out.server = resolveHostOrRaw(familyType, split->host);
    if (split->port) {
        out.port = *split->port;
    }
    if (split->hasPath) {
        splitAppAndStream(split->path, out.app, out.stream);
    }
    return out;
}

std::optional<ParsedUrl> parseHttpUrl(FluxIpFamilyType familyType, std::string_view rawUrl) {
    const size_t sep = rawUrl.find("://");
    if (sep == std::string_view::npos) {
        fluxrtc::log::error("HTTP URL: No :// in url!");
        return std::nullopt;
    }

    ParsedUrl out{};
    const std::string_view scheme = rawUrl.substr(0, sep);
    if (scheme == "http" || scheme == "https" || scheme == "webrtc") {
        out.netType = Flux_Webrtc;
        out.port = 1985;
    } else {
        return std::nullopt;
    }

    const auto split = splitAuthorityAndPath(rawUrl.substr(sep + 3));
    if (!split) {
        return std::nullopt;
    }

    out.server = resolveHostOrRaw(familyType, split->host);
    if (split->port) {
        out.port = *split->port;
    }
    if (split->hasPath) {
        out.stream.assign(split->path);
    }
    return out;
}

std::optional<ParsedUrl> parseWebSocketUrl(
    FluxIpFamilyType /*familyType*/, std::string_view rawUrl) {
    const size_t sep = rawUrl.find("://");
    if (sep == std::string_view::npos) {
        fluxrtc::log::error("WebSocket URL: No :// in url!");
        return std::nullopt;
    }

    ParsedUrl out{};
    const std::string_view scheme = rawUrl.substr(0, sep);
    if (scheme == "ws") {
        out.netType = static_cast<int32_t>(WebSocketScheme::Ws);
        out.port = 8088;
    } else if (scheme == "wss") {
        out.netType = static_cast<int32_t>(WebSocketScheme::Wss);
        out.port = 8089;
    } else if (scheme == "http") {
        out.netType = static_cast<int32_t>(WebSocketScheme::Http);
        out.port = 8088;
    } else if (scheme == "https") {
        out.netType = static_cast<int32_t>(WebSocketScheme::Https);
        out.port = 8089;
    } else {
        return std::nullopt;
    }

    const auto split = splitAuthorityAndPath(rawUrl.substr(sep + 3));
    if (!split) {
        return std::nullopt;
    }

    out.server.assign(split->host);
    if (split->port) {
        out.port = *split->port;
    }
    if (split->hasPath) {
        std::string unusedStream;
        splitAppAndStream(split->path, out.app, unusedStream);
    }
    return out;
}

}  // namespace fluxrtc::url
