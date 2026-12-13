//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUXUTIL_SYS_FLUXSRTP_H_
#define INCLUDE_FLUXUTIL_SYS_FLUXSRTP_H_

#include <internal/util/fluxtype.h>

#include <cstdint>
#include <mutex>
#include <span>

#if Flux_Enable_Dtls
#include <srtp2/srtp.h>

namespace fluxrtc {

// RAII wrapper around libsrtp inbound/outbound contexts with thread-safe
// RTP/RTCP protection via std::mutex + std::lock_guard.
class SrtpSession {
public:
    SrtpSession() = default;
    ~SrtpSession();

    SrtpSession(const SrtpSession&) = delete;
    SrtpSession& operator=(const SrtpSession&) = delete;
    SrtpSession(SrtpSession&&) = delete;
    SrtpSession& operator=(SrtpSession&&) = delete;

    [[nodiscard]] int32_t init(std::span<const uint8_t> recvKey,
                               std::span<const uint8_t> sendKey);
    void reset() noexcept;

    [[nodiscard]] int32_t protectRtp(void* packet, int* length);
    [[nodiscard]] int32_t protectRtcp(void* packet, int* length);
    [[nodiscard]] int32_t unprotectRtp(void* packet, int* length);
    [[nodiscard]] int32_t unprotectRtcp(void* packet, int* length);

    [[nodiscard]] bool isInitialized() const noexcept {
        return sendCtx_ != nullptr && recvCtx_ != nullptr;
    }

private:
    srtp_t recvCtx_ = nullptr;
    srtp_t sendCtx_ = nullptr;
    std::mutex rtpMutex_;
    std::mutex rtcpMutex_;
};

}  // namespace fluxrtc
#endif

#endif /* INCLUDE_FLUXUTIL_SYS_FLUXSRTP_H_ */
