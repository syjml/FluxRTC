//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/util/sys/FluxHttp.h>
#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxSocket.h>
#include <internal/util/sys/FluxString.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <optional>
#include <string>

namespace fluxrtc::http {

namespace {

constexpr size_t kChunkSize = 4096;

std::optional<int32_t> parseContentLength(std::string_view headerView) {
    // Case-insensitive search for "content-length:" per RFC 7230.
    constexpr std::string_view kNeedle = "content-length:";
    size_t pos = std::string_view::npos;
    for (size_t i = 0; i + kNeedle.size() <= headerView.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < kNeedle.size(); ++j) {
            if (std::tolower(static_cast<unsigned char>(headerView[i + j])) !=
                static_cast<unsigned char>(kNeedle[j])) {
                match = false;
                break;
            }
        }
        if (match && (i == 0 || headerView[i - 1] == '\n')) {
            pos = i;
            break;
        }
    }
    if (pos == std::string_view::npos) {
        return std::nullopt;
    }
    const size_t lineEnd = headerView.find('\n', pos);
    const std::string_view line =
        lineEnd == std::string_view::npos
            ? headerView.substr(pos)
            : headerView.substr(pos, lineEnd - pos);
    const int32_t digitPos = fluxrtc::str::findFirstDigit(line);
    if (digitPos < 0) {
        return std::nullopt;
    }
    return static_cast<int32_t>(fluxrtc::str::parseInt64(line.substr(static_cast<size_t>(digitPos))));
}

}  // namespace

int32_t post(const PostOptions& options, std::string& outRawResponse) {
    outRawResponse.clear();

    fluxrtc::net::IpAddress serverAddress;
    serverAddress.set(options.host,
                      static_cast<uint16_t>(options.port),
                      options.family,
                      Flux_Socket_Protocol_Tcp);
    auto socket = fluxrtc::net::Socket::create(options.family, Flux_Socket_Protocol_Tcp);

    if (socket.connect(serverAddress) == -1) {
        return fluxrtc::log::errorCode(ERROR_SOCKET, "http connect socket error(%d)",
                                       GetSockError());
    }

    std::string request;
    request.reserve(256 + options.apiPath.size() + options.host.size() + options.body.size());
    request.append("POST /");
    request.append(options.apiPath);
    request.append(" HTTP/1.1\r\nHost: ");
    request.append(options.host);
    request.push_back(':');
    request.append(std::to_string(options.port));
    request.append("\r\nAccept: */*\r\nConnection: close\r\nContent-Type: application/");
    request.append(options.isWhip ? "sdp" : "json;charset=UTF-8");
    request.append("\r\nContent-Length: ");
    request.append(std::to_string(options.body.size()));
    request.append("\r\n\r\n");
    request.append(options.body);

    const int32_t sent = socket.send(request.data(), static_cast<int32_t>(request.size()));
    if (sent < 1) {
        return fluxrtc::log::errorCode(ERROR_SOCKET, "http send server fail!");
    }

    int32_t err = 1;
    int32_t recvCount = 0;
    std::optional<int32_t> contentLen;
    size_t headerLen = 0;
    char chunk[kChunkSize];

    while (true) {
        const int32_t nBytes = socket.recv(chunk, static_cast<int32_t>(sizeof(chunk)), 0);
        if (nBytes > 0) {
            const std::string_view chunkView(chunk, static_cast<size_t>(nBytes));
            outRawResponse.append(chunkView);

            if (recvCount == 0) {
                const size_t firstLineEnd = outRawResponse.find('\n');
                const std::string_view statusLine =
                    firstLineEnd == std::string::npos
                        ? std::string_view(outRawResponse)
                        : std::string_view(outRawResponse).substr(0, firstLineEnd);
                if (statusLine.find("HTTP") == std::string_view::npos) {
                    break;
                }
                if (statusLine.find("200") != std::string_view::npos ||
                    statusLine.find("201") != std::string_view::npos) {
                    err = Flux_Ok;
                }
            }
            ++recvCount;

            if (headerLen == 0) {
                const size_t sep = outRawResponse.find("\r\n\r\n");
                if (sep == std::string::npos) {
                    continue;
                }
                headerLen = sep + 4;
                contentLen = parseContentLength(std::string_view(outRawResponse).substr(0, headerLen));
            }

            if (contentLen.has_value() && *contentLen >= 0 &&
                outRawResponse.size() >= headerLen + static_cast<size_t>(*contentLen)) {
                break;
            }
            continue;
        }

        if (nBytes == -1) {
            const int32_t sockerr = GetSockError();
            if (sockerr == EINTR || sockerr == EWOULDBLOCK || sockerr == EAGAIN) {
                continue;
            }
            fluxrtc::log::error("%s, recv returned %d. GetSockError(): %d (%s)",
                                __FUNCTION__, nBytes, sockerr, std::strerror(sockerr));
            break;
        }
        break;
    }

    return err;
}

}  // namespace fluxrtc::http
