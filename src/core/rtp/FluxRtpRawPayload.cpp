//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtpRawPayload.h>

#include <internal/util/sys/FluxLog.h>

int32_t FluxRtpRawData::encode(fluxrtc::ByteBuffer& buf) const {
	if (nb <= 0) {
		return Flux_Ok;
	}
	if (!buf.require(nb)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", nb);
	}
	buf.writeBytes(payload, nb);
	return Flux_Ok;
}

int32_t FluxRtpRawData::decode(fluxrtc::ByteBuffer& buf) {
	if (buf.empty()) {
		return Flux_Ok;
	}
	payload = buf.head();
	nb = buf.left();
	return Flux_Ok;
}
