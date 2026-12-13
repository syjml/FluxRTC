//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcp.h>

#include <internal/util/sys/FluxEndian.h>

int32_t FluxRtcpHeader::decode(const char* buf) {
	if (buf == nullptr) {
		return 1;
	}
	const uint8_t first = static_cast<uint8_t>(buf[0]);
	rc = static_cast<uint8_t>(first & 0x1F);
	padding = static_cast<uint8_t>(first & 0x20);
	version = static_cast<uint8_t>((first >> 6) & 0x3);
	type = static_cast<uint8_t>(buf[1]);
	length = fluxrtc::endian::getBe16(reinterpret_cast<const uint8_t*>(buf) + 2);
	return Flux_Ok;
}

int32_t FluxRtcpHeader::encode(fluxrtc::ByteBuffer& buf) const {
	const uint8_t first = static_cast<uint8_t>((version << 6) | (padding << 5) | rc);
	buf.writeU8(first);
	buf.writeU8(type);
	buf.writeBe16(static_cast<int16_t>(length));
	return Flux_Ok;
}
