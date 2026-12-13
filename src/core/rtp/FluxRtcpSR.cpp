//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpSR.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

namespace fluxrtc::rtcp {

void initSR(FluxRtcpCommon& comm) {
	comm.header.padding = 0;
	comm.header.type = FluxRtcpType_sr;
	comm.header.rc = 0;
	comm.header.version = kRtcpVersion;
	comm.header.length = 6;
	comm.ssrc = 0;

	if (comm.sr == nullptr) {
		comm.sr = new FluxRtcpSR{};
	} else {
		*comm.sr = {};
	}
}

void destroySR(FluxRtcpCommon& comm) noexcept {
	delete comm.sr;
	comm.sr = nullptr;
}

int32_t decodeSR(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	comm.data = buffer.head();
	comm.nb_data = buffer.left();

	if (int32_t err = decodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "decode header");
	}

	comm.sr->ntp = static_cast<uint64_t>(buffer.readBe64());
	comm.sr->rtp_ts = static_cast<uint32_t>(buffer.readBe32());
	comm.sr->send_rtp_packets = static_cast<uint32_t>(buffer.readBe32());
	comm.sr->send_rtp_bytes = static_cast<uint32_t>(buffer.readBe32());

	if (comm.header.rc > 0) {
		char buf[1500];
		buffer.readBytes(buf, comm.header.rc * 24);
	}

	return Flux_Ok;
}

int32_t encodeSR(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	if (!buffer.require(static_cast<int32_t>(srBytes(comm)))) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "requires %llu bytes",
		                               static_cast<unsigned long long>(srBytes(comm)));
	}

	if (int32_t err = encodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode header");
	}

	buffer.writeBe64(static_cast<int64_t>(comm.sr->ntp));
	buffer.writeBe32(static_cast<int32_t>(comm.sr->rtp_ts));
	buffer.writeBe32(static_cast<int32_t>(comm.sr->send_rtp_packets));
	buffer.writeBe32(static_cast<int32_t>(comm.sr->send_rtp_bytes));
	return Flux_Ok;
}

uint64_t srBytes(const FluxRtcpCommon& comm) noexcept {
	return static_cast<uint64_t>((comm.header.length + 1) * 4);
}

} // namespace fluxrtc::rtcp
