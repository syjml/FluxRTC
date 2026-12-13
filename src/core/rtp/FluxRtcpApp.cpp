//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpApp.h>

#include <internal/util/sys/FluxLog.h>

#include <cstdlib>
#include <cstring>

namespace fluxrtc::rtcp {

namespace {
constexpr int32_t kAppNameBytes = 4;
} // namespace

void initApp(FluxRtcpCommon& comm) {
	comm.ssrc = 0;
	comm.header.padding = 0;
	comm.header.type = FluxRtcpType_app;
	comm.header.rc = 0;
	comm.header.version = kRtcpVersion;
	if (comm.appName == nullptr) {
		comm.appName = static_cast<char*>(std::calloc(kAppNameBytes + 1, 1));
	}
}

void destroyApp(FluxRtcpCommon& comm) noexcept {
	std::free(comm.appName);
	comm.appName = nullptr;
}

int32_t encodeApp(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	if (!buffer.require(static_cast<int32_t>(appBytes(comm)))) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "requires %llu bytes",
		                               static_cast<unsigned long long>(appBytes(comm)));
	}

	if (int32_t err = encodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode header");
	}

	char nameBuf[kAppNameBytes]{};
	if (comm.appName != nullptr) {
		std::memcpy(nameBuf, comm.appName, kAppNameBytes);
	}
	buffer.writeBytes(nameBuf, kAppNameBytes);
	buffer.writeBytes(reinterpret_cast<char*>(comm.payload), comm.payloadLen);
	return Flux_Ok;
}

int32_t decodeApp(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	comm.data = buffer.head();
	comm.nb_data = buffer.left();

	if (int32_t err = decodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "decode header");
	}

	if (comm.header.type != FluxRtcpType_app || !buffer.require(kAppNameBytes)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "not rtcp app");
	}

	char nameBuf[kAppNameBytes + 1]{};
	buffer.readBytes(nameBuf, kAppNameBytes);

	if (comm.appName == nullptr) {
		comm.appName = static_cast<char*>(std::calloc(kAppNameBytes + 1, 1));
	}
	std::memcpy(comm.appName, nameBuf, kAppNameBytes);

	comm.payloadLen = (comm.header.length + 1) * 4 - 8 - kAppNameBytes;
	if (comm.payloadLen > 0) {
		buffer.readBytes(reinterpret_cast<char*>(comm.payload), comm.payloadLen);
	}
	return Flux_Ok;
}

bool isApp(const uint8_t* data, int32_t nbData) {
	if (data == nullptr || nbData < 12) {
		return false;
	}
	FluxRtcpHeader header{};
	if (header.decode(reinterpret_cast<const char*>(data)) != Flux_Ok) {
		return false;
	}
	return header.version == kRtcpVersion &&
	       header.type == FluxRtcpType_app &&
	       header.length >= 2;
}

int32_t setAppPayload(FluxRtcpCommon& comm, const uint8_t* payload, int32_t len) {
	if (len > (kRtcpPacketSize - 12)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "invalid payload length %d", len);
	}
	comm.payloadLen = (len + 3) / 4 * 4;
	std::memcpy(comm.payload, payload, static_cast<size_t>(len));
	if (comm.payloadLen > len) {
		std::memset(&comm.payload[len], 0, static_cast<size_t>(comm.payloadLen - len));
	}
	comm.header.length = static_cast<uint16_t>(comm.payloadLen / 4 + 3 - 1);
	return Flux_Ok;
}

uint64_t appBytes(const FluxRtcpCommon& comm) noexcept {
	return static_cast<uint64_t>(kFluxRtcpHeaderLength) + sizeof(comm.ssrc) +
	       static_cast<uint64_t>(kAppNameBytes) + static_cast<uint64_t>(comm.payloadLen);
}

} // namespace fluxrtc::rtcp
