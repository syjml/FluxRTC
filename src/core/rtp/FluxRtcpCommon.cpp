//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpCommon.h>

#include <internal/util/sys/FluxLog.h>
#include <rtp/FluxRtcpApp.h>
#include <rtp/FluxRtcpNack.h>
#include <rtp/FluxRtcpRR.h>
#include <rtp/FluxRtcpRpsi.h>
#include <rtp/FluxRtcpSR.h>
#include <rtp/FluxRtcpSli.h>
#include <rtp/FluxRtcpTWCC.h>

#include <cstring>

FluxRtcpCommon::~FluxRtcpCommon() {
	destroy();
}

FluxRtcpCommon::FluxRtcpCommon(FluxRtcpCommon&& other) noexcept
    : ssrc(other.ssrc),
      mediaSsrc(other.mediaSsrc),
      payloadLen(other.payloadLen),
      nb_data(other.nb_data),
      data(other.data),
      rb(other.rb),
      sr(other.sr),
      nack(other.nack),
      rpsi(other.rpsi),
      sli(other.sli),
      appName(other.appName),
      twcc(other.twcc),
      header(other.header) {
	if (payloadLen > 0) {
		const size_t copyLen = static_cast<size_t>(payloadLen) <= sizeof(payload)
		                           ? static_cast<size_t>(payloadLen)
		                           : sizeof(payload);
		std::memcpy(payload, other.payload, copyLen);
	}
	other.data = nullptr;
	other.rb = nullptr;
	other.sr = nullptr;
	other.nack = nullptr;
	other.rpsi = nullptr;
	other.sli = nullptr;
	other.appName = nullptr;
	other.twcc = nullptr;
	other.payloadLen = 0;
	other.nb_data = 0;
}

FluxRtcpCommon& FluxRtcpCommon::operator=(FluxRtcpCommon&& other) noexcept {
	if (this == &other) {
		return *this;
	}
	destroy();

	ssrc = other.ssrc;
	mediaSsrc = other.mediaSsrc;
	payloadLen = other.payloadLen;
	nb_data = other.nb_data;
	data = other.data;
	rb = other.rb;
	sr = other.sr;
	nack = other.nack;
	rpsi = other.rpsi;
	sli = other.sli;
	appName = other.appName;
	twcc = other.twcc;
	header = other.header;
	if (payloadLen > 0) {
		const size_t copyLen = static_cast<size_t>(payloadLen) <= sizeof(payload)
		                           ? static_cast<size_t>(payloadLen)
		                           : sizeof(payload);
		std::memcpy(payload, other.payload, copyLen);
	}

	other.data = nullptr;
	other.rb = nullptr;
	other.sr = nullptr;
	other.nack = nullptr;
	other.rpsi = nullptr;
	other.sli = nullptr;
	other.appName = nullptr;
	other.twcc = nullptr;
	other.payloadLen = 0;
	other.nb_data = 0;
	return *this;
}

void FluxRtcpCommon::destroy() noexcept {
	fluxrtc::rtcp::destroySR(*this);
	fluxrtc::rtcp::destroyRR(*this);
	fluxrtc::rtcp::destroyNack(*this);
	fluxrtc::rtcp::destroyRpsi(*this);
	fluxrtc::rtcp::destroyTwcc(*this);
	fluxrtc::rtcp::destroySli(*this);
	fluxrtc::rtcp::destroyApp(*this);
	data = nullptr;
	nb_data = 0;
	payloadLen = 0;
}

namespace fluxrtc::rtcp {

int32_t decodeCommon(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	if (!buffer.require(kFluxRtcpHeaderLength + 4)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "require %d", kFluxRtcpHeaderLength + 4);
	}

	comm.header.decode(buffer.head());
	buffer.skip(kFluxRtcpHeaderLength);

	const int32_t payloadLen = comm.header.length * 4;
	if (payloadLen > buffer.left()) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP,
		                               "payload require payload len=%u, buffer left=%u",
		                               payloadLen, buffer.left());
	}
	comm.ssrc = static_cast<uint32_t>(buffer.readBe32());
	comm.payloadLen = payloadLen - 4;
	buffer.readBytes(reinterpret_cast<char*>(comm.payload), comm.payloadLen);
	return Flux_Ok;
}

int32_t encodeCommon(FluxRtcpCommon& /*comm*/, ByteBuffer& /*buffer*/) {
	return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "not implement");
}

int32_t decodeHeader(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	if (!buffer.require(kFluxRtcpHeaderLength + 4)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "require %d", kFluxRtcpHeaderLength + 4);
	}

	comm.header.decode(buffer.head());
	buffer.skip(kFluxRtcpHeaderLength);

	const int32_t payloadLen = comm.header.length * 4;
	if (payloadLen > buffer.left()) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP,
		                               "header require payload len=%u, buffer left=%u",
		                               payloadLen, buffer.left());
	}
	comm.ssrc = static_cast<uint32_t>(buffer.readBe32());
	return Flux_Ok;
}

int32_t encodeHeader(const FluxRtcpCommon& comm, ByteBuffer& buffer) {
	return encodeHeader(comm.header, comm.ssrc, buffer);
}

int32_t encodeHeader(const FluxRtcpHeader& header, uint32_t ssrc, ByteBuffer& buffer) {
	if (!buffer.require(kFluxRtcpHeaderLength + 4)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "require %d", kFluxRtcpHeaderLength + 4);
	}
	header.encode(buffer);
	buffer.writeBe32(static_cast<int32_t>(ssrc));
	return Flux_Ok;
}

uint64_t commonBytes(const FluxRtcpCommon& comm) noexcept {
	return static_cast<uint64_t>(kFluxRtcpHeaderLength + 4 + comm.payloadLen);
}

} // namespace fluxrtc::rtcp
