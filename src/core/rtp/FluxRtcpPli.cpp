//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpPli.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

namespace fluxrtc::rtcp {

void initPli(FluxRtcpCommon& comm) {
	comm.header.padding = 0;
	comm.header.type = FluxRtcpType_psfb;
	comm.header.rc = kPLI;
	comm.header.version = kRtcpVersion;
	comm.ssrc = 0;
}

int32_t encodePli(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	if (!buffer.require(static_cast<int32_t>(commonBytes(comm)))) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "requires %llu bytes",
		                               static_cast<unsigned long long>(commonBytes(comm)));
	}

	comm.header.length = 2;
	if (int32_t err = encodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode header");
	}

	buffer.writeBe32(static_cast<int32_t>(comm.mediaSsrc));
	return Flux_Ok;
}

int32_t decodePli(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	comm.data = buffer.head();
	comm.nb_data = buffer.left();

	if (int32_t err = decodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "decode rtcp pli header");
	}

	comm.mediaSsrc = static_cast<uint32_t>(buffer.readBe32());
	return Flux_Ok;
}

} // namespace fluxrtc::rtcp
