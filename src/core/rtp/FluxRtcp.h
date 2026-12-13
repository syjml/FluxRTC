//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/fluxtype.h>

#include <cstdint>

inline constexpr int32_t kFluxRtcpHeaderLength = 4;

// RTCP Packet Types, @see http://www.networksorcery.com/enp/protocol/rtcp.htm
enum FluxRtcpType {
	FluxRtcpType_fir = 192,
	FluxRtcpType_sr = 200,
	FluxRtcpType_rr = 201,
	FluxRtcpType_sdes = 202,
	FluxRtcpType_bye = 203,
	FluxRtcpType_app = 204,
	FluxRtcpType_rtpfb = 205,
	FluxRtcpType_psfb = 206,
	FluxRtcpType_xr = 207,
};

// RTCP Header, @see http://tools.ietf.org/html/rfc3550#section-6.1
struct FluxRtcpHeader {
	uint8_t version = 0;
	uint8_t padding = 0;
	uint8_t rc = 0;
	uint8_t type = 0;
	uint16_t length = 0;

	int32_t decode(const char* buf);
	int32_t encode(fluxrtc::ByteBuffer& buf) const;
};

struct FluxRtcpSR {
	uint64_t ntp = 0;
	uint32_t rtp_ts = 0;
	uint32_t send_rtp_packets = 0;
	uint32_t send_rtp_bytes = 0;
};

struct FluxRtcpRB {
	uint32_t ssrc = 0;
	uint8_t fraction_lost = 0;
	uint32_t lost_packets = 0;
	uint32_t highest_sn = 0;
	uint32_t jitter = 0;
	uint32_t lsr = 0;
	uint32_t dlsr = 0;
};

struct FluxRtcpNack {
	uint32_t mediaSsrc = 0;
	uint32_t vsize = 0;
	uint32_t capacity = 0;
	uint16_t* nacks = nullptr;

	void clear();
	void addSn(uint16_t sn);
};

struct FluxRtcpRpsi {
	uint8_t pb = 0;
	uint8_t payload_type = 0;
	uint32_t mediaSsrc = 0;
	int32_t nb_native_rpsi = 0;
	char* native_rpsi = nullptr;
};

struct FluxRtcpSli {
	uint16_t first = 0;
	uint16_t number = 0;
	uint8_t picture = 0;
};

struct FluxRtcpCommon {
	uint32_t ssrc = 0;
	uint32_t mediaSsrc = 0;
	int32_t payloadLen = 0;
	int32_t nb_data = 0;
	char* data = nullptr;
	FluxRtcpRB* rb = nullptr;
	FluxRtcpSR* sr = nullptr;
	FluxRtcpNack* nack = nullptr;
	FluxRtcpRpsi* rpsi = nullptr;
	FluxRtcpSli* sli = nullptr;
	char* appName = nullptr;
	void* twcc = nullptr;
	FluxRtcpHeader header{};
	uint8_t payload[1500]{};

	FluxRtcpCommon() = default;
	~FluxRtcpCommon();

	FluxRtcpCommon(const FluxRtcpCommon&) = delete;
	FluxRtcpCommon& operator=(const FluxRtcpCommon&) = delete;

	FluxRtcpCommon(FluxRtcpCommon&& other) noexcept;
	FluxRtcpCommon& operator=(FluxRtcpCommon&& other) noexcept;

	void destroy() noexcept;
};
