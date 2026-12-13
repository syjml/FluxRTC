//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtpSTAPPayload.h>

#include <internal/util/fluxavinfo.h>
#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

FluxRtpSTAPData::~FluxRtpSTAPData() {
	nalus.destroy();
}

void FluxRtpSTAPData::init() {
	nalus.reserve(5);
}

void FluxRtpSTAPData::reset() {
	nb = 0;
	nri = 0;
	payload = nullptr;
	nalus.clear();
}

FluxSample* FluxRtpSTAPData::getH264Sps() {
	for (FluxSample& sample : nalus) {
		if (!sample.nb) continue;
		if ((sample.bytes[0] & kNalTypeMask) == FluxAvcNaluTypeSPS) {
			return &sample;
		}
	}
	return nullptr;
}

FluxSample* FluxRtpSTAPData::getH264Pps() {
	for (FluxSample& sample : nalus) {
		if (!sample.nb) continue;
		if ((sample.bytes[0] & kNalTypeMask) == FluxAvcNaluTypePPS) {
			return &sample;
		}
	}
	return nullptr;
}

FluxSample* FluxRtpSTAPData::getH265Vps() {
	for (FluxSample& sample : nalus) {
		if (!sample.nb) continue;
		if (FLUX_HEVC_NALU_TYPE(sample.bytes[0]) == FLUX_NAL_UNIT_VPS) {
			return &sample;
		}
	}
	return nullptr;
}

FluxSample* FluxRtpSTAPData::getH265Sps() {
	for (FluxSample& sample : nalus) {
		if (!sample.nb) continue;
		if (FLUX_HEVC_NALU_TYPE(sample.bytes[0]) == FLUX_NAL_UNIT_SPS) {
			return &sample;
		}
	}
	return nullptr;
}

FluxSample* FluxRtpSTAPData::getH265Pps() {
	for (FluxSample& sample : nalus) {
		if (!sample.nb) continue;
		if (FLUX_HEVC_NALU_TYPE(sample.bytes[0]) == FLUX_NAL_UNIT_PPS) {
			return &sample;
		}
	}
	return nullptr;
}

int32_t FluxRtpSTAPData::decodeH264(fluxrtc::ByteBuffer& buf) {
	if (!buf.require(1)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 1);
	}

	const uint8_t v = buf.readU8();
	if ((v & 0x80) != 0) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "forbidden_zero_bit should be zero");
	}
	nri = v & (~kNalTypeMask);

	while (!buf.empty()) {
		if (!buf.require(2)) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 2);
		}
		const int32_t size = buf.readBe16();
		if (!buf.require(size)) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", size);
		}

		FluxSample sample{};
		sample.bytes = buf.head();
		sample.nb = size;
		buf.skip(size);
		nalus.push(sample);
	}

	return Flux_Ok;
}

int32_t FluxRtpSTAPData::encodeH264(fluxrtc::ByteBuffer& buf) const {
	if (!buf.require(1)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 1);
	}

	const uint8_t v = static_cast<uint8_t>(24 | (nri & (~kNalTypeMask)));
	buf.writeU8(v);

	for (const FluxSample& sample : nalus) {
		if (!buf.require(2 + sample.nb)) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 2 + sample.nb);
		}
		buf.writeBe16(static_cast<int16_t>(sample.nb));
		buf.writeBytes(sample.bytes, sample.nb);
	}

	return Flux_Ok;
}

int32_t FluxRtpSTAPData::decodeH265(fluxrtc::ByteBuffer& buf) {
	if (!buf.require(2)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 2);
	}

	const uint8_t v = buf.readU8();
	buf.skip(1);
	nri = FLUX_HEVC_NALU_TYPE(v);

	while (!buf.empty()) {
		if (!buf.require(2)) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 2);
		}
		const int32_t size = buf.readBe16();
		if (!buf.require(size)) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", size);
		}

		FluxSample sample{};
		sample.bytes = buf.head();
		sample.nb = size;
		buf.skip(size);
		nalus.push(sample);
	}

	return Flux_Ok;
}

int32_t FluxRtpSTAPData::encodeH265(fluxrtc::ByteBuffer& buf) const {
	if (!buf.require(2)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 2);
	}

	// AP header, @see https://tools.ietf.org/html/rfc7798#section-4.4.2 (TID must be >= 1)
	buf.writeU8(static_cast<uint8_t>(H265_kStapA << 1));
	buf.writeU8(0x01);

	for (const FluxSample& sample : nalus) {
		if (!buf.require(2 + sample.nb)) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 2 + sample.nb);
		}
		buf.writeBe16(static_cast<int16_t>(sample.nb));
		buf.writeBytes(sample.bytes, sample.nb);
	}

	return Flux_Ok;
}
