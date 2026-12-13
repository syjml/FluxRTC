//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <rtp/FluxRtcpTWCC.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

namespace {

int64_t calculateDeltaUs(int64_t ts, int64_t last) {
	const int64_t divisor = kTwccFbReferenceTimeDivisor;
	int64_t deltaUs = (ts - last) % divisor;

	if (deltaUs > (divisor >> 1)) {
		deltaUs -= divisor;
	}

	deltaUs += (deltaUs < 0) ? (-kTwccFbDeltaUnit / 2) : (kTwccFbDeltaUnit / 2);
	deltaUs /= kTwccFbDeltaUnit;
	return deltaUs;
}

bool canAddToChunk(const FluxRtcpTWCCChunk& chunk, int32_t deltaSize) {
	if (chunk.size < kTwccFbTwoBitElements) {
		return true;
	}
	if (chunk.size < kTwccFbOneBitElements && !chunk.hasLargeDelta &&
	    deltaSize != kTwccFbLargeRecvDeltaBytes) {
		return true;
	}
	if (chunk.size < kTwccFbMaxRunLength && chunk.allSame &&
	    chunk.deltaSizes[0] == deltaSize) {
		fluxrtc::log::info("< %d && all_same && delta_size[0] %d == %d",
		                   kTwccFbMaxRunLength, chunk.deltaSizes[0], deltaSize);
		return true;
	}
	return false;
}

void addToChunk(FluxRtcpTWCCChunk& chunk, int32_t deltaSize) {
	if (chunk.size < kTwccFbMaxBitElements) {
		chunk.deltaSizes[chunk.size] = static_cast<uint8_t>(deltaSize);
	}
	chunk.size += 1;
	chunk.allSame = chunk.allSame && (deltaSize == chunk.deltaSizes[0]);
	chunk.hasLargeDelta = chunk.hasLargeDelta || (deltaSize >= kTwccFbLargeRecvDeltaBytes);
}

void resetChunk(FluxRtcpTWCCChunk& chunk) {
	chunk.size = 0;
	chunk.allSame = true;
	chunk.hasLargeDelta = false;
}

int32_t encodeChunkRunLength(FluxRecvTWCC& twcc, const FluxRtcpTWCCChunk& chunk) {
	if (!chunk.allSame || chunk.size > kTwccFbMaxRunLength) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "invalid run all_same:%d, size:%d",
		                               chunk.allSame ? 1 : 0, chunk.size);
	}
	const uint16_t encoded = static_cast<uint16_t>((chunk.deltaSizes[0] << 13) | chunk.size);
	twcc.encodedChucks.push(encoded);
	twcc.pktLen += static_cast<int32_t>(sizeof(encoded));
	return Flux_Ok;
}

int32_t encodeChunkOneBit(FluxRecvTWCC& twcc, const FluxRtcpTWCCChunk& chunk) {
	if (chunk.hasLargeDelta) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "invalid large delta");
	}
	uint16_t encoded = 0x8000;
	for (uint16_t i = 0; i < chunk.size; ++i) {
		encoded |= static_cast<uint16_t>(chunk.deltaSizes[i] << (kTwccFbOneBitElements - 1 - i));
	}
	twcc.encodedChucks.push(encoded);
	twcc.pktLen += static_cast<int32_t>(sizeof(encoded));
	return Flux_Ok;
}

int32_t encodeChunkTwoBit(FluxRecvTWCC& twcc, FluxRtcpTWCCChunk& chunk, size_t count, bool shift) {
	uint16_t encoded = 0xc000;
	for (size_t i = 0; i < count; ++i) {
		encoded |= static_cast<uint16_t>(chunk.deltaSizes[i] << (2 * (kTwccFbTwoBitElements - 1 - i)));
	}
	twcc.encodedChucks.push(encoded);
	twcc.pktLen += static_cast<int32_t>(sizeof(encoded));

	if (shift) {
		chunk.size = static_cast<uint16_t>(chunk.size - count);
		chunk.allSame = true;
		chunk.hasLargeDelta = false;
		for (uint16_t i = 0; i < chunk.size; ++i) {
			const uint8_t deltaSize = chunk.deltaSizes[i + count];
			chunk.deltaSizes[i] = deltaSize;
			chunk.allSame = chunk.allSame && (deltaSize == chunk.deltaSizes[0]);
			chunk.hasLargeDelta = chunk.hasLargeDelta || (deltaSize == kTwccFbLargeRecvDeltaBytes);
		}
	}
	return Flux_Ok;
}

int32_t encodeChunk(FluxRecvTWCC& twcc, FluxRtcpTWCCChunk& chunk) {
	if (canAddToChunk(chunk, 0) && canAddToChunk(chunk, 1) && canAddToChunk(chunk, 2)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "TWCC chunk");
	}

	if (chunk.allSame) {
		if (int32_t err = encodeChunkRunLength(twcc, chunk); err != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "encode run");
		}
		resetChunk(chunk);
		return Flux_Ok;
	}

	if (chunk.size == kTwccFbOneBitElements) {
		if (int32_t err = encodeChunkOneBit(twcc, chunk); err != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "encode chunk");
		}
		resetChunk(chunk);
		return Flux_Ok;
	}

	if (int32_t err = encodeChunkTwoBit(twcc, chunk, kTwccFbTwoBitElements, true); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode chunk");
	}
	return Flux_Ok;
}

int32_t encodeRemainingChunk(FluxRecvTWCC& twcc, FluxRtcpTWCCChunk& chunk) {
	if (chunk.allSame) {
		return encodeChunkRunLength(twcc, chunk);
	}
	if (chunk.size <= kTwccFbTwoBitElements) {
		return encodeChunkTwoBit(twcc, chunk, chunk.size, false);
	}
	return encodeChunkOneBit(twcc, chunk);
}

int32_t processPktChunk(FluxRecvTWCC& twcc, FluxRtcpTWCCChunk& chunk, int32_t deltaSize) {
	const size_t neededChunkSize = (chunk.size == 0) ? static_cast<size_t>(kTwccFbChunkBytes) : 0;
	const size_t mightOccupied = static_cast<size_t>(twcc.pktLen) + neededChunkSize + static_cast<size_t>(deltaSize);
	if (mightOccupied > kRtcpPacketSize) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "might_occupied %zu", mightOccupied);
	}

	if (canAddToChunk(chunk, deltaSize)) {
		addToChunk(chunk, deltaSize);
		return Flux_Ok;
	}
	if (int32_t err = encodeChunk(twcc, chunk); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode chunk, delta_size %u", deltaSize);
	}
	addToChunk(chunk, deltaSize);
	return Flux_Ok;
}

} // namespace

FluxRecvTWCC::FluxRecvTWCC() {
	header.padding = 0;
	header.type = FluxRtcpType_rtpfb;
	header.rc = 15;
	header.version = kRtcpVersion;
	sns.reserve(FLUX_RTC_RECV_BUFFER_COUNT);
	encodedChucks.reserve(5);
	pktDeltas.reserve(5);
}

FluxRecvTWCC::~FluxRecvTWCC() {
	sns.destroy();
	encodedChucks.destroy();
	pktDeltas.destroy();
}

void FluxRecvTWCC::clear() {
	encodedChucks.clear();
	pktDeltas.clear();
	nextBaseSn = 0;
}

int32_t FluxRecvTWCC::decode(fluxrtc::ByteBuffer& /*buffer*/) {
	return Flux_Ok;
}

int32_t FluxRecvTWCC::encode(fluxrtc::ByteBuffer& buffer) {
	if (!buffer.require(kMaxUDPDataSize)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "requires %d bytes", kMaxUDPDataSize);
	}

	FluxRtcpTWCCChunk chunk{};
	pktLen = kTwccFbPktHeaderSize;
	baseSn = (nextBaseSn == 0) ? sns[0] : nextBaseSn;

	const int64_t ts = tss[FLUX_GET_RECV_BUFFER_INDEX(baseSn)];
	referenceTime = static_cast<int32_t>((ts % kTwccFbReferenceTimeDivisor) / kTwccFbTimeMultiplier);
	int64_t lastTs = static_cast<int64_t>(referenceTime) * kTwccFbTimeMultiplier;

	uint16_t lastSnLocal = baseSn;
	uint16_t packetCount = 0;

	for (uint32_t i = 0; i < sns.size(); ++i) {
		if (pktLen + 2 >= buffer.left()) {
			break;
		}
		newSnsIndex = static_cast<uint16_t>(i);
		const uint16_t currentSn = sns[i];
		const int64_t currentTs = tss[FLUX_GET_RECV_BUFFER_INDEX(currentSn)];

		++packetCount;
		const int64_t deltaUs = calculateDeltaUs(currentTs, lastTs);
		const int16_t delta = static_cast<int16_t>(deltaUs);
		if (delta != deltaUs) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "twcc: delta:%lld, exceeds the 16bits",
			                               static_cast<long long>(deltaUs));
		}

		if (currentSn > static_cast<uint16_t>(lastSnLocal + 1)) {
			for (uint16_t lostSn = static_cast<uint16_t>(lastSnLocal + 1); lostSn < currentSn; ++lostSn) {
				processPktChunk(*this, chunk, 0);
				++packetCount;
			}
		}

		const int32_t recvDeltaSize = (delta >= 0 && delta <= 0xff) ? 1 : 2;
		if (int32_t err = processPktChunk(*this, chunk, recvDeltaSize); err != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "delta_size %d, failed to append_recv_delta", recvDeltaSize);
		}

		pktDeltas.push(static_cast<uint16_t>(delta));
		lastTs += static_cast<int64_t>(delta) * kTwccFbDeltaUnit;
		pktLen += recvDeltaSize;
		lastSnLocal = currentSn;
	}

	nextBaseSn = 0;

	if (chunk.size > 0) {
		if (int32_t err = encodeRemainingChunk(*this, chunk); err != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "encode chunk");
		}
	}

	if ((pktLen % 4) == 0) {
		header.length = static_cast<uint16_t>(pktLen / 4);
	} else {
		header.length = static_cast<uint16_t>((pktLen + 4 - (pktLen % 4)) / 4);
	}
	header.length -= 1;

	if (int32_t err = fluxrtc::rtcp::encodeHeader(header, ssrc, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode header");
	}
	buffer.writeBe32(static_cast<int32_t>(mediaSsrc));
	buffer.writeBe16(static_cast<int16_t>(baseSn));
	buffer.writeBe16(static_cast<int16_t>(packetCount));
	buffer.writeBe24(referenceTime);
	buffer.writeU8(fb_pkt_count);

	for (uint16_t ch : encodedChucks) {
		buffer.writeBe16(static_cast<int16_t>(ch));
	}
	for (uint16_t deltaItem : pktDeltas) {
		if (deltaItem <= 0xFF) {
			buffer.writeU8(static_cast<uint8_t>(deltaItem));
		} else {
			buffer.writeBe16(static_cast<int16_t>(deltaItem));
		}
	}
	while ((pktLen % 4) != 0) {
		buffer.writeU8(0);
		++pktLen;
	}

	clear();
	return Flux_Ok;
}

namespace fluxrtc::rtcp {

int32_t decodeTwcc(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	comm.data = buffer.head();
	comm.nb_data = buffer.left();

	if (int32_t err = decodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "twcc decode header");
	}

	comm.payloadLen = (comm.header.length + 1) * 4 - kFluxRtcpHeaderLength - 4;
	buffer.readBytes(reinterpret_cast<char*>(comm.payload), comm.payloadLen);
	return Flux_Ok;
}

void initTwcc(FluxRtcpCommon& comm) {
	comm.header.padding = 0;
	comm.header.type = FluxRtcpType_rtpfb;
	comm.header.rc = 15;
	comm.header.version = kRtcpVersion;
	if (comm.twcc == nullptr) {
		comm.twcc = new FluxRecvTWCC();
	}
}

void destroyTwcc(FluxRtcpCommon& comm) noexcept {
	delete static_cast<FluxRecvTWCC*>(comm.twcc);
	comm.twcc = nullptr;
}

} // namespace fluxrtc::rtcp
