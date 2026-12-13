//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpPsfbCommon.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

namespace fluxrtc::rtcp {

void initPsfb(FluxRtcpCommon& comm) {
	comm.header.padding = 0;
	comm.header.type = FluxRtcpType_psfb;
	comm.header.rc = 1;
	comm.header.version = kRtcpVersion;
}

int32_t decodePsfb(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	comm.data = buffer.head();
	comm.nb_data = buffer.left();

	if (int32_t err = decodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "decode header");
	}

	comm.mediaSsrc = static_cast<uint32_t>(buffer.readBe32());
	const int32_t len = (comm.header.length + 1) * 4 - 12;
	buffer.skip(len);
	return Flux_Ok;
}

int32_t encodePsfb(FluxRtcpCommon& /*comm*/, ByteBuffer& /*buffer*/) {
	return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "not support");
}

} // namespace fluxrtc::rtcp
