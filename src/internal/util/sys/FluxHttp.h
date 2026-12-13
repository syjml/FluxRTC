//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef SRC_FLUXUSERDATA_INCLUDE_FluxHttpSocket_H_
#define SRC_FLUXUSERDATA_INCLUDE_FluxHttpSocket_H_

#include <internal/util/fluxtype.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace fluxrtc::http {

struct PostOptions {
    bool isWhip = false;
    FluxIpFamilyType family = Flux_IpFamilyType_IPV4;
    std::string_view host;
    int32_t port = 0;
    std::string_view apiPath;
    std::string_view body;
};

// Executes an HTTP/1.1 POST request over a raw TCP socket and appends the
// raw HTTP response (headers + body) into outRawResponse.
// Returns Flux_Ok on HTTP 200/201, non-zero otherwise.
[[nodiscard]] int32_t post(const PostOptions& options, std::string& outRawResponse);

}  // namespace fluxrtc::http

#endif /* SRC_FLUXUSERDATA_INCLUDE_FluxHttpSocket_H_ */
