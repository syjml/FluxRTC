//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/util/sys/FluxSRtp.h>
#include <internal/util/sys/FluxLog.h>

#if Flux_Enable_Dtls

#include <cstring>
#include <vector>

namespace fluxrtc {

SrtpSession::~SrtpSession() {
    reset();
}

void SrtpSession::reset() noexcept {
    if (recvCtx_ != nullptr) {
        srtp_dealloc(recvCtx_);
        recvCtx_ = nullptr;
    }
    if (sendCtx_ != nullptr) {
        srtp_dealloc(sendCtx_);
        sendCtx_ = nullptr;
    }
}

int32_t SrtpSession::init(std::span<const uint8_t> recvKey,
                          std::span<const uint8_t> sendKey) {
    reset();

    srtp_policy_t policy{};
    srtp_crypto_policy_set_aes_cm_128_hmac_sha1_80(&policy.rtp);
    srtp_crypto_policy_set_aes_cm_128_hmac_sha1_80(&policy.rtcp);
    policy.ssrc.value = 0;
    policy.window_size = 8192;
    policy.allow_repeat_tx = 1;
    policy.next = nullptr;

    // Outbound send context
    policy.ssrc.type = ssrc_any_outbound;
    std::vector<uint8_t> sendKeyCopy(sendKey.begin(), sendKey.end());
    policy.key = sendKeyCopy.data();

    srtp_err_status_t status = srtp_create(&sendCtx_, &policy);
    if (status != srtp_err_status_ok) {
        reset();
        return fluxrtc::log::errorCode(ERROR_RTC_SRTP_INIT, "srtp create send r0=%u", status);
    }

    // Inbound receive context
    policy.ssrc.type = ssrc_any_inbound;
    std::vector<uint8_t> recvKeyCopy(recvKey.begin(), recvKey.end());
    policy.key = recvKeyCopy.data();

    status = srtp_create(&recvCtx_, &policy);
    if (status != srtp_err_status_ok) {
        reset();
        return fluxrtc::log::errorCode(ERROR_RTC_SRTP_INIT, "srtp create recv r0=%u", status);
    }

    return Flux_Ok;
}

int32_t SrtpSession::protectRtp(void* packet, int* length) {
    if (sendCtx_ == nullptr) {
        return fluxrtc::log::errorCode(ERROR_RTC_SRTP_PROTECT, "srtp not init");
    }
    std::lock_guard<std::mutex> lock(rtpMutex_);
    const srtp_err_status_t status = srtp_protect(sendCtx_, packet, length);
    if (status != srtp_err_status_ok) {
        return fluxrtc::log::errorCode(ERROR_RTC_SRTP_PROTECT, "rtp protect r0=%u", status);
    }
    return Flux_Ok;
}

int32_t SrtpSession::protectRtcp(void* packet, int* length) {
    if (sendCtx_ == nullptr) {
        return fluxrtc::log::errorCode(ERROR_RTC_SRTP_PROTECT, "not ready");
    }
    std::lock_guard<std::mutex> lock(rtcpMutex_);
    const srtp_err_status_t status = srtp_protect_rtcp(sendCtx_, packet, length);
    if (status != srtp_err_status_ok) {
        return fluxrtc::log::errorCode(ERROR_RTC_SRTP_PROTECT, "rtcp protect r0=%u", status);
    }
    return Flux_Ok;
}

int32_t SrtpSession::unprotectRtp(void* packet, int* length) {
    if (recvCtx_ == nullptr) {
        return fluxrtc::log::errorCode(ERROR_RTC_SRTP_UNPROTECT, "not ready");
    }
    const srtp_err_status_t status = srtp_unprotect(recvCtx_, packet, length);
    if (status != srtp_err_status_ok) {
        if (status == srtp_err_status_replay_fail) {
            return status;
        }
        return fluxrtc::log::errorCode(ERROR_RTC_SRTP_UNPROTECT, "rtp unprotect r0=%u", status);
    }
    return Flux_Ok;
}

int32_t SrtpSession::unprotectRtcp(void* packet, int* length) {
    if (recvCtx_ == nullptr) {
        return fluxrtc::log::errorCode(ERROR_RTC_SRTP_UNPROTECT, "not ready");
    }
    const srtp_err_status_t status = srtp_unprotect_rtcp(recvCtx_, packet, length);
    if (status != srtp_err_status_ok) {
        if (status == srtp_err_status_replay_fail) {
            return status;
        }
        return fluxrtc::log::errorCode(ERROR_RTC_SRTP_UNPROTECT, "rtcp unprotect r0=%u", status);
    }
    return Flux_Ok;
}

}  // namespace fluxrtc

#endif
