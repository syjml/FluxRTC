//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/sys/FluxVector.h>
#include <rtc/FluxRtcTwcc.h>
#include <rtp/FluxRtcpCommon.h>
#include <rtp/FluxRtp.h>

#include <cstdint>

inline constexpr int32_t kTwccFbPktHeaderSize = 4 + 8 + 8;
inline constexpr int32_t kTwccFbChunkBytes = 2;
inline constexpr int32_t kTwccFbPktFormat = 15;
inline constexpr int32_t kTwccFbPayloadType = 205;
inline constexpr int32_t kTwccFbMaxPktStatusCount = 0xffff;
inline constexpr int64_t kTwccFbDeltaUnit = 250; // multiple of 250us
inline constexpr int64_t kTwccFbTimeMultiplier = kTwccFbDeltaUnit * (1 << 8); // 250us -> 64ms
inline constexpr int64_t kTwccFbReferenceTimeDivisor = (1LL << 24) * kTwccFbTimeMultiplier;

inline constexpr uint16_t kTwccFbMaxRunLength = 0x1fff;
inline constexpr uint16_t kTwccFbOneBitElements = 14;
inline constexpr uint16_t kTwccFbTwoBitElements = 7;
inline constexpr int32_t kTwccFbLargeRecvDeltaBytes = 2;
inline constexpr uint16_t kTwccFbMaxBitElements = kTwccFbOneBitElements;

struct FluxRtpTwcc {
	uint16_t sn = 0;
	uint16_t isUse = 0;
	int64_t ts = 0;
};

struct FluxRtcpTWCCChunk {
	uint8_t deltaSizes[kTwccFbMaxBitElements]{};
	uint16_t size = 0;
	bool allSame = true;
	bool hasLargeDelta = false;
};

struct FluxRecvTWCC {
	uint8_t fb_pkt_count = 0;
	uint8_t isSendtwcc = 0;
	uint16_t newSnsIndex = 0;
	uint16_t newRecvSn = 0;
	uint16_t lastSn = 0;
	uint16_t baseSn = 0;
	uint16_t nextBaseSn = 0;

	uint32_t ssrc = 0;
	uint32_t mediaSsrc = 0;
	int32_t pktLen = 0;
	int32_t referenceTime = 0;
	FluxRtcpHeader header{};

	int64_t tss[FLUX_RTC_RECV_BUFFER_COUNT]{};
	fluxrtc::SortedUint16List sns;
	fluxrtc::Vector<uint16_t> encodedChucks;
	fluxrtc::Vector<uint16_t> pktDeltas;

	FluxRecvTWCC();
	~FluxRecvTWCC();

	FluxRecvTWCC(const FluxRecvTWCC&) = delete;
	FluxRecvTWCC& operator=(const FluxRecvTWCC&) = delete;

	void clear();
	int32_t decode(fluxrtc::ByteBuffer& buffer);
	int32_t encode(fluxrtc::ByteBuffer& buffer);
};

namespace fluxrtc::rtcp {

void initTwcc(FluxRtcpCommon& comm);
void destroyTwcc(FluxRtcpCommon& comm) noexcept;
int32_t decodeTwcc(FluxRtcpCommon& comm, ByteBuffer& buffer);

} // namespace fluxrtc::rtcp
