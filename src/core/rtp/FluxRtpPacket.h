//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/fluxavinfo.h>
#include <rtp/FluxRtpBuffer.h>
#include <rtp/FluxRtpHeader.h>

#include <cstdint>

struct FluxRtpPacket {
	int32_t actual_buffer_size = 0;
	int32_t nalu_type = FluxAvcNaluTypeReserved;
	int32_t frame_type = FluxFrameTypeAudio;
	FluxRtpPacketPayloadType payload_type = FluxRtpPacketPayloadTypeUnknown;
	int32_t nb = 0;
	int32_t cached_payload_size = 0;
	char* payload = nullptr;
	FluxRtpHeader header{};

	void reset() noexcept;
	int32_t decode(fluxrtc::ByteBuffer& buf);
	char* wrap(FluxRtpBuffer* rtpb, const char* data, int32_t size);
	void setPadding(int32_t size) noexcept;
	void addPadding(int32_t size) noexcept;
};
