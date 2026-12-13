//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtpHeader.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

int32_t FluxRtpHeader::encode(fluxrtc::ByteBuffer& buf) const {
	// Encode the RTP fixed header, 12 bytes (@see RFC 1889 section 5.1)
	uint8_t v = static_cast<uint8_t>(0x80 | cc);
	if (padding_length > 0) {
		v |= 0x20;
	}
	if (extensions.has_ext) {
		v |= 0x10;
	}
	buf.writeU8(v);

	v = payload_type;
	if (marker) {
		v |= kRtpMarker;
	}
	buf.writeU8(v);

	buf.writeBe16(static_cast<int16_t>(sequence));
	buf.writeBe32(static_cast<int32_t>(timestamp));
	buf.writeBe32(static_cast<int32_t>(ssrc));

	for (uint8_t i = 0; i < cc; ++i) {
		buf.writeBe32(static_cast<int32_t>(csrc[i]));
	}

	if (extensions.has_ext) {
		if (int32_t err = fluxrtc::rtp::encodeExtensions(extensions, buf); err != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "encode rtp extension");
		}
	}

	return Flux_Ok;
}

int32_t FluxRtpHeader::decode(fluxrtc::ByteBuffer& buf) {
	if (!buf.require(12)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d+ bytes", 12);
	}

	const uint8_t first = buf.readU8();
	const bool padding = (first & 0x20) != 0;
	const bool hasExt = (first & 0x10) != 0;
	cc = static_cast<uint8_t>(first & 0x0F);

	const uint8_t second = buf.readU8();
	marker = (second & 0x80) == 0 ? 0 : 1;
	payload_type = static_cast<uint8_t>(second & 0x7F);

	sequence = static_cast<uint16_t>(buf.readBe16());
	timestamp = static_cast<uint32_t>(buf.readBe32());
	ssrc = static_cast<uint32_t>(buf.readBe32());

	for (uint8_t i = 0; i < cc; ++i) {
		csrc[i] = static_cast<uint32_t>(buf.readBe32());
	}

	if (hasExt) {
		extensions = {};
		if (int32_t err = fluxrtc::rtp::decodeExtensions(extensions, buf); err != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "fail to parse extension");
		}
	}

	if (padding && !ignore_padding && !buf.empty()) {
		padding_length = static_cast<uint8_t>(*(buf.data() + buf.capacity() - 1));
		if (!buf.require(padding_length)) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER,
			                               "padding requires %d bytes", padding_length);
		}
	}

	return Flux_Ok;
}
