//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtpFUAPayload.h>

#include <internal/util/fluxavinfo.h>
#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

#include <cstring>

int32_t FuaH264DataCache::decode(fluxrtc::ByteBuffer& buf) {
	if (!buf.require(2)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 2);
	}
	// FU indicator, @see https://tools.ietf.org/html/rfc6184#section-5.8
	uint8_t v = buf.readU8();
	nri = static_cast<FluxAvcNaluType>(v & (~kNalTypeMask));

	// FU header, @see https://tools.ietf.org/html/rfc6184#section-5.8
	v = buf.readU8();
	start = v & kStart;
	end = v & kEnd;
	nalu_type = static_cast<FluxAvcNaluType>(v & kNalTypeMask);

	if (!buf.require(1)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 1);
	}
	return Flux_Ok;
}

int32_t FluxFuaH264Data::encode(fluxrtc::ByteBuffer& buf) const {
	if (!buf.require(2 + nb)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 2 + nb);
	}

	char* p = buf.head();
	uint8_t fuIndicate = static_cast<uint8_t>(kFuA | (nri & (~kNalTypeMask)));
	*p++ = static_cast<char>(fuIndicate);

	uint8_t fuHeader = static_cast<uint8_t>(nalu_type);
	if (start) fuHeader |= kStart;
	if (end) fuHeader |= kEnd;
	*p++ = static_cast<char>(fuHeader);

	std::memcpy(p, payload, static_cast<size_t>(nb));
	buf.skip(2 + nb);
	return Flux_Ok;
}

int32_t FuaH265DataCache::decode(fluxrtc::ByteBuffer& buf) {
	if (!buf.require(3)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "decode_h265_fua requires %d bytes", 3);
	}
	// FU indicator, @see https://tools.ietf.org/html/rfc7798#section-4.4.3
	uint8_t v = buf.readU8();
	nri = static_cast<FluxHevcNaluType>((v >> 1) & 0x3f);
	header1 = buf.readU8();

	v = buf.readU8();
	start = v & kStart;
	end = v & kEnd;
	nalu_type = static_cast<FluxHevcNaluType>(v & 0x3F);

	if (!buf.require(1)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "decode_h265_fua requires %d bytes", 1);
	}
	return Flux_Ok;
}

int32_t FluxFuaH265Data::encode(fluxrtc::ByteBuffer& buf) const {
	if (!buf.require(3 + nb)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 3 + nb);
	}

	char* p = buf.head();
	// FU indicator, @see https://tools.ietf.org/html/rfc7798#section-4.4.3
	*p++ = static_cast<char>((H265_kFuA << 1) | (static_cast<uint8_t>(nri) & 0x01));
	*p++ = static_cast<char>((header1 & 0x07) ? header1 : 0x01);

	uint8_t fuHeader = static_cast<uint8_t>(nalu_type);
	if (start) fuHeader |= kStart;
	if (end) fuHeader |= kEnd;
	*p++ = static_cast<char>(fuHeader);

	std::memcpy(p, payload, static_cast<size_t>(nb));
	buf.skip(3 + nb);
	return Flux_Ok;
}
