//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/sys/FluxMath.h>

#include <cstdint>

enum FluxRtpPacketPayloadType {
	FluxRtpPacketPayloadTypeRaw,
	FluxRtpPacketPayloadTypeFUA2,
	FluxRtpPacketPayloadTypeFUA,
	FluxRtpPacketPayloadTypeNALU,
	FluxRtpPacketPayloadTypeSTAP,
	FluxRtpPacketPayloadTypeUnknown,
};

enum FluxRtpExtensionType {
	kRtpExtensionNone,
	kRtpExtensionTransportSequenceNumber,
	kRtpExtensionAudioLevel,
	kRtpExtensionNumberOfExtensions
};

struct FluxRtpExtensionTypes {
	uint8_t ids[kRtpExtensionNumberOfExtensions]{};
};

struct FluxRtpExtensionTwcc {
	fluxbool has_twcc = fluxfalse;
	uint8_t id = 0;
	uint16_t sn = 0;
};

struct FluxRtpExtensionOneByte {
	fluxbool has_ext = fluxfalse;
	int32_t id = 0;
	uint8_t value = 0;
};

struct FluxRtpExtensions {
	fluxbool has_ext = fluxfalse;
	fluxbool decode_twcc_extension = fluxfalse;
	FluxRtpExtensionTwcc twcc{};
	FluxRtpExtensionOneByte audio_level{};
	FluxRtpExtensionTypes* types = nullptr;
};

namespace fluxrtc::rtp {

// Fast parse the SSRC from RTP packet. Return 0 if invalid.
uint32_t fastParseSsrc(const char* buf, int32_t size);
uint8_t fastParsePt(const char* buf, int32_t size);
int32_t fastParseTwcc(const char* buf, int32_t size, uint8_t twccId, uint16_t& twccSn);

bool seqIsNewer(uint16_t value, uint16_t preValue);
bool seqIsRollback(uint16_t value, uint16_t preValue);
int32_t seqDistance(uint16_t value, uint16_t preValue);

int32_t encodeExtensions(const FluxRtpExtensions& ext, ByteBuffer& buf);
int32_t encodeTwccExtension(const FluxRtpExtensionTwcc& twcc, ByteBuffer& buf);
int32_t encodeOneByteExtension(const FluxRtpExtensionOneByte& one, ByteBuffer& buf);

int32_t decodeExtensions(FluxRtpExtensions& ext, ByteBuffer& buf);
int32_t decodeTwccExtension(FluxRtpExtensionTwcc& twcc, ByteBuffer& buf);
int32_t decodeOneByteExtension(FluxRtpExtensionOneByte& one, ByteBuffer& buf);

constexpr uint64_t twccExtensionBytes() noexcept { return 3; }
constexpr uint64_t oneByteExtensionBytes() noexcept { return 2; }

} // namespace fluxrtc::rtp
