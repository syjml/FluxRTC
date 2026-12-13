//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtpPacket.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

#include <cstring>

void FluxRtpPacket::reset() noexcept {
	header = {};
	payload_type = FluxRtpPacketPayloadTypeUnknown;
	actual_buffer_size = 0;
	nalu_type = FluxAvcNaluTypeReserved;
	frame_type = FluxFrameTypeAudio;
	cached_payload_size = 0;
	payload = nullptr;
	nb = 0;
}

int32_t FluxRtpPacket::decode(fluxrtc::ByteBuffer& buf) {
	if (int32_t err = header.decode(buf); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "rtp header");
	}

	const uint8_t padding = header.padding_length;
	if (!buf.require(padding)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires padding %d bytes", padding);
	}

	buf.trimBack(padding);
	payload = buf.head();
	nb = buf.left();
	payload_type = FluxRtpPacketPayloadTypeRaw;
	return Flux_Ok;
}

char* FluxRtpPacket::wrap(FluxRtpBuffer* rtpb, const char* data, int32_t size) {
	if (rtpb == nullptr || data == nullptr || size < 0) {
		return nullptr;
	}
	actual_buffer_size = size;
	char* p = rtpb->allocate();
	if (p != nullptr && size > 0) {
		std::memcpy(p, data, static_cast<size_t>(size));
	}
	return p;
}

void FluxRtpPacket::setPadding(int32_t size) noexcept {
	const int32_t prev = header.padding_length;
	header.padding_length = static_cast<uint8_t>(size);
	if (cached_payload_size != 0) {
		cached_payload_size += size - prev;
	}
}

void FluxRtpPacket::addPadding(int32_t size) noexcept {
	header.padding_length = static_cast<uint8_t>(header.padding_length + size);
	if (cached_payload_size != 0) {
		cached_payload_size += size;
	}
}
