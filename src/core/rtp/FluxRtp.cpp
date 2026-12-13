//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtp.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

#include <cstring>

#if Flux_OS_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

namespace fluxrtc::rtp {

namespace {

FluxRtpExtensionType findExtensionType(const FluxRtpExtensionTypes* types, int32_t id) {
	if (types == nullptr) {
		return kRtpExtensionNone;
	}
	for (int32_t type = kRtpExtensionNone + 1; type < kRtpExtensionNumberOfExtensions; ++type) {
		if (types->ids[type] == id) {
			return static_cast<FluxRtpExtensionType>(type);
		}
	}
	return kRtpExtensionNone;
}

int32_t decode0xBede(FluxRtpExtensions& ext, ByteBuffer& buf) {
	while (!buf.empty()) {
		if (!buf.require(1)) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 1);
		}

		const uint8_t v = static_cast<uint8_t>(*buf.head());
		if (v == 0) {
			buf.skip(1);
			continue;
		}

		const uint8_t id = static_cast<uint8_t>((v & 0xF0) >> 4);
		const uint8_t len = static_cast<uint8_t>((v & 0x0F) + 1);
		const FluxRtpExtensionType xtype = findExtensionType(ext.types, id);

		if (xtype == kRtpExtensionTransportSequenceNumber) {
			if (ext.decode_twcc_extension) {
				if (int32_t err = decodeTwccExtension(ext.twcc, buf); err != Flux_Ok) {
					return fluxrtc::log::errorCode(err, "decode twcc extension");
				}
				ext.has_ext = fluxtrue;
			} else {
				if (!buf.require(len + 1)) {
					return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", len + 1);
				}
				buf.skip(len + 1);
			}
		} else if (xtype == kRtpExtensionAudioLevel) {
			if (int32_t err = decodeOneByteExtension(ext.audio_level, buf); err != Flux_Ok) {
				return fluxrtc::log::errorCode(err, "decode audio level extension");
			}
			ext.has_ext = fluxtrue;
		} else {
			buf.skip(1 + len);
		}
	}
	return Flux_Ok;
}

} // namespace

uint32_t fastParseSsrc(const char* buf, int32_t size) {
	if (buf == nullptr || size < 12) {
		return 0;
	}
	uint32_t value = 0;
	auto* pp = reinterpret_cast<char*>(&value);
	const char* p = buf + 8;
	pp[3] = *p++;
	pp[2] = *p++;
	pp[1] = *p++;
	pp[0] = *p++;
	return value;
}

uint8_t fastParsePt(const char* buf, int32_t size) {
	if (buf == nullptr || size < 12) {
		return 0;
	}
	return static_cast<uint8_t>(buf[1] & 0x7f);
}

int32_t fastParseTwcc(const char* buf, int32_t size, uint8_t twccId, uint16_t& twccSn) {
	int32_t needSize = 12 + 4 + 3;
	if (buf == nullptr || size < needSize) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "required %d bytes, actual %d", needSize, size);
	}

	const uint8_t first = static_cast<uint8_t>(buf[0]);
	const bool extension = (first & 0x10) != 0;
	const uint8_t cc = static_cast<uint8_t>(first & 0x0F);

	if (!extension) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP, "no extension in rtp");
	}

	needSize += cc * 4;
	if (size < needSize) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "required %d bytes, actual %d", needSize, size);
	}
	buf += 12 + 4 * cc;

	uint16_t rawProfile = 0;
	std::memcpy(&rawProfile, buf, sizeof(rawProfile));
	const uint16_t profile = ntohs(rawProfile);
	if (profile != 0xBEDE) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "no support this type(0x%02x) extension", profile);
	}
	buf += 2;

	uint16_t rawExtLen = 0;
	std::memcpy(&rawExtLen, buf, sizeof(rawExtLen));
	uint16_t extLen = static_cast<uint16_t>(ntohs(rawExtLen) * 4);
	buf += 2;

	needSize += extLen;
	if (size < needSize) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "required %d bytes, actual %d", needSize, size);
	}

	while (extLen > 0) {
		const uint8_t v = static_cast<uint8_t>(buf[0]);
		++buf;
		--extLen;
		if (v == 0) {
			continue;
		}
		const uint8_t id = static_cast<uint8_t>((v & 0xF0) >> 4);
		const uint8_t len = static_cast<uint8_t>((v & 0x0F) + 1);
		if (id == twccId) {
			uint16_t rawSn = 0;
			std::memcpy(&rawSn, buf, sizeof(rawSn));
			twccSn = ntohs(rawSn);
			return Flux_Ok;
		}
		buf += len;
		extLen = (extLen >= len) ? static_cast<uint16_t>(extLen - len) : 0;
	}

	return Flux_Ok;
}

bool seqIsNewer(uint16_t value, uint16_t preValue) {
	return fluxrtc::math::rtpSeqDistance(preValue, value) > 0;
}

bool seqIsRollback(uint16_t value, uint16_t preValue) {
	return seqIsNewer(value, preValue) && (preValue > value);
}

int32_t seqDistance(uint16_t value, uint16_t preValue) {
	return fluxrtc::math::rtpSeqDistance(preValue, value);
}

int32_t encodeOneByteExtension(const FluxRtpExtensionOneByte& one, ByteBuffer& buf) {
	if (!buf.require(2)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 2);
	}
	const uint8_t idLen = static_cast<uint8_t>((one.id & 0x0F) << 4);
	buf.writeU8(idLen);
	buf.writeU8(one.value);
	return Flux_Ok;
}

int32_t encodeTwccExtension(const FluxRtpExtensionTwcc& twcc, ByteBuffer& buf) {
	if (!buf.require(3)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 3);
	}
	const uint8_t idLen = static_cast<uint8_t>(((twcc.id & 0x0F) << 4) | 0x01);
	buf.writeU8(idLen);
	buf.writeBe16(static_cast<int16_t>(twcc.sn));
	return Flux_Ok;
}

int32_t encodeExtensions(const FluxRtpExtensions& ext, ByteBuffer& buf) {
	buf.writeBe16(static_cast<int16_t>(0xBEDE));

	int32_t len = 0;
	if (ext.twcc.has_twcc) {
		len += static_cast<int32_t>(twccExtensionBytes());
	}
	if (ext.audio_level.has_ext) {
		len += static_cast<int32_t>(oneByteExtensionBytes());
	}

	const int32_t paddingCount = (len % 4 == 0) ? 0 : (4 - len % 4);
	len += paddingCount;

	if (!buf.require(len)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", len);
	}

	buf.writeBe16(static_cast<int16_t>(len / 4));

	if (ext.twcc.has_twcc) {
		if (int32_t err = encodeTwccExtension(ext.twcc, buf); err != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "encode twcc extension");
		}
	}
	if (ext.audio_level.has_ext) {
		if (int32_t err = encodeOneByteExtension(ext.audio_level, buf); err != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "encode audio level extension");
		}
	}
	if (paddingCount > 0) {
		std::memset(buf.head(), 0, static_cast<size_t>(paddingCount));
		buf.skip(paddingCount);
	}
	return Flux_Ok;
}

int32_t decodeExtensions(FluxRtpExtensions& ext, ByteBuffer& buf) {
	if (!buf.require(4)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires 4 bytes");
	}

	const uint16_t profileId = static_cast<uint16_t>(buf.readBe16());
	const uint16_t extLen = static_cast<uint16_t>(buf.readBe16());

	if (profileId == 0xBEDE) {
		ByteBuffer xbuf;
		xbuf.reset(buf.head(), extLen * 4);
		buf.skip(extLen * 4);
		return decode0xBede(ext, xbuf);
	}
	if (profileId == 0x1000) {
		buf.skip(extLen * 4);
		return Flux_Ok;
	}
	return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "fail to parse extension");
}

int32_t decodeTwccExtension(FluxRtpExtensionTwcc& twcc, ByteBuffer& buf) {
	if (!buf.require(1)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 1);
	}
	const uint8_t v = buf.readU8();
	twcc.id = static_cast<uint8_t>((v & 0xF0) >> 4);
	const uint8_t len = static_cast<uint8_t>(v & 0x0F);
	if (!twcc.id || len != 1) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP, "invalid twcc id=%d, len=%d", twcc.id, len);
	}
	if (!buf.require(2)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 2);
	}
	twcc.sn = static_cast<uint16_t>(buf.readBe16());
	twcc.has_twcc = fluxtrue;
	return Flux_Ok;
}

int32_t decodeOneByteExtension(FluxRtpExtensionOneByte& one, ByteBuffer& buf) {
	if (!buf.require(2)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "requires %d bytes", 2);
	}
	const uint8_t v = buf.readU8();
	one.id = (v & 0xF0) >> 4;
	const uint8_t len = static_cast<uint8_t>(v & 0x0F);
	if (!one.id || len != 0) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP, "invalid rtp extension id=%d, len=%d",
		                               one.id, static_cast<int32_t>(len));
	}
	one.value = buf.readU8();
	one.has_ext = fluxtrue;
	return Flux_Ok;
}

} // namespace fluxrtc::rtp
