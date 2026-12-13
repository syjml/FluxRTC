//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtc/FluxRtcTwcc.h>

#include <rtp/FluxRtcp.h>
#include <rtp/FluxRtcpTWCC.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxTime.h>
#include <internal/util/sys/FluxEndian.h>

#include <internal/util/fluxavinfo.h>
#include <internal/util/buffer/FluxBuffer.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace {

constexpr int32_t kTwccFbPayloadHeaderBytes = 12; // mediaSsrc(4) + baseSn(2) + pkcount(2) + refTime(3) + fbPktCount(1)

constexpr bool isTwcc2Bit(uint32_t chunk) noexcept { return ((chunk >> 14u) & 1u) != 0; }
constexpr bool isTwccRunLen(uint32_t chunk) noexcept { return ((chunk >> 15u) & 1u) == 0; }
constexpr uint32_t twccVectorSymbolSize(uint32_t chunk) noexcept { return isTwcc2Bit(chunk) ? 2u : 1u; }
constexpr uint32_t twccVectorSymbolMask(uint32_t chunk) noexcept { return isTwcc2Bit(chunk) ? 3u : 1u; }
constexpr uint8_t twccVectorStatus(uint32_t chunk, uint32_t i) noexcept {
	const uint32_t symSize = twccVectorSymbolSize(chunk);
	return static_cast<uint8_t>((chunk >> (14u - (i + 1u) * symSize)) & twccVectorSymbolMask(chunk));
}

bool decodeStatusDelta(fluxrtc::ByteBuffer& stream,
                       uint8_t statusSymbol,
                       bool& hasDelta,
                       int16_t& recvDelta) {
	hasDelta = false;
	recvDelta = 0;
	switch (statusSymbol) {
	case 0:
		return true;
	case 1:
		if (!stream.require(1)) {
			return false;
		}
		recvDelta = static_cast<int16_t>(stream.readU8());
		hasDelta = true;
		return true;
	case 2:
		if (!stream.require(2)) {
			return false;
		}
		recvDelta = static_cast<int16_t>(stream.readBe16());
		hasDelta = true;
		return true;
	default:
		// Status symbol 3 is undefined in TWCC; reject malformed packet.
		return false;
	}
}

} // namespace

void FluxRtcTwcc::insertLocal(uint16_t sn) {
	const int32_t ind = FLUX_GET_RECV_BUFFER_INDEX(sn);
	session.twccPackets[ind].isUse = 1;
	session.twccPackets[ind].sn = sn;
	session.twccPackets[ind].localTs = static_cast<uint64_t>(fluxrtc::time::steadyMicros());
	session.sn = sn;
	session.packetCount++;
}

void FluxRtcTwcc::insertRemote(uint16_t sn, int64_t ts) {
	const int32_t ind = FLUX_GET_RECV_BUFFER_INDEX(sn);
	session.twccPackets[ind].remoteTs = static_cast<uint64_t>(ts);
	session.lastReportedSn = sn;
}

int32_t FluxRtcTwcc::decode(FluxRtcpCommon* comm) {
	if (comm == nullptr || comm->payload == nullptr || comm->payloadLen < kTwccFbPayloadHeaderBytes) {
		return ERROR_RTC_RTCP_CHECK;
	}

	fluxrtc::ByteBuffer stream;
	stream.reset(reinterpret_cast<char*>(comm->payload), comm->payloadLen);
	if (!stream.require(kTwccFbPayloadHeaderBytes)) {
		return ERROR_RTC_RTCP_CHECK;
	}

	const uint32_t mediaSsrc = stream.readBe32();
	const uint16_t baseSn = stream.readBe16();
	const uint16_t pkcount = stream.readBe16();
	const uint32_t rawRefTime = stream.readBe24();
	const uint8_t fbPktCount = stream.readU8();

	(void)mediaSsrc;
	(void)fbPktCount;

	if (pkcount == 0) {
		return Flux_Ok;
	}

	// Keep 64-bit arithmetic to avoid int32_t signed overflow (max 24-bit * 64000 ~= 1.07e12).
	int64_t referenceTime = static_cast<int64_t>(rawRefTime) * kTwccFbTimeMultiplier;

	// Pass 1: collect and strictly validate all packet chunks.
	std::vector<uint16_t> chunks;
	uint16_t remainingPackets = pkcount;
	while (remainingPackets > 0) {
		if (!stream.require(kTwccFbChunkBytes)) {
			return ERROR_RTC_RTCP_CHECK;
		}
		const uint16_t chunk = stream.readBe16();
		uint32_t count = 0;
		if (isTwccRunLen(chunk)) {
			count = chunk & 0x1fffu;
			if (count == 0 || count > remainingPackets) {
				return ERROR_RTC_RTCP_CHECK;
			}
		} else {
			const uint32_t cap = isTwcc2Bit(chunk) ? 7u : 14u;
			count = std::min<uint32_t>(cap, static_cast<uint32_t>(remainingPackets));
		}
		chunks.push_back(chunk);
		remainingPackets = static_cast<uint16_t>(remainingPackets - count);
	}

	// Pass 2: parse all recv deltas into a staging list before mutating session state.
	std::vector<std::pair<uint16_t, int64_t>> parsed;
	parsed.reserve(pkcount);

	uint16_t packetSn = baseSn;
	remainingPackets = pkcount;

	for (const uint16_t chunk : chunks) {
		if (isTwccRunLen(chunk)) {
			const uint8_t statusSymbol = static_cast<uint8_t>((chunk >> 13u) & 3u);
			const uint32_t count = chunk & 0x1fffu;
			for (uint32_t i = 0; i < count; ++i) {
				bool hasDelta = false;
				int16_t recvDelta = 0;
				if (!decodeStatusDelta(stream, statusSymbol, hasDelta, recvDelta)) {
					return ERROR_RTC_RTCP_CHECK;
				}
				if (hasDelta) {
					referenceTime += static_cast<int64_t>(recvDelta) * kTwccFbDeltaUnit;
					parsed.emplace_back(packetSn, referenceTime);
				} else {
					parsed.emplace_back(packetSn, -1);
				}
				++packetSn;
				--remainingPackets;
			}
		} else {
			const uint32_t cap = isTwcc2Bit(chunk) ? 7u : 14u;
			const uint32_t statuses = std::min<uint32_t>(cap, static_cast<uint32_t>(remainingPackets));
			for (uint32_t i = 0; i < statuses; ++i) {
				const uint8_t statusSymbol = twccVectorStatus(chunk, i);
				bool hasDelta = false;
				int16_t recvDelta = 0;
				if (!decodeStatusDelta(stream, statusSymbol, hasDelta, recvDelta)) {
					return ERROR_RTC_RTCP_CHECK;
				}
				if (hasDelta) {
					referenceTime += static_cast<int64_t>(recvDelta) * kTwccFbDeltaUnit;
					parsed.emplace_back(packetSn, referenceTime);
				} else {
					parsed.emplace_back(packetSn, -1);
				}
				++packetSn;
				--remainingPackets;
			}
		}
	}

	// Commit only after the entire TWCC feedback packet has been validated.
	for (const auto& [sn, remoteTs] : parsed) {
		insertRemote(sn, remoteTs);
	}

	return Flux_Ok;
}
