//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpXr.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

namespace fluxrtc::rtcp {

void initXr(FluxRtcpCommon& comm) {
	comm.header.padding = 0;
	comm.header.type = FluxRtcpType_xr;
	comm.header.rc = 0;
	comm.header.version = kRtcpVersion;
	comm.ssrc = 0;
}

int32_t decodeXr(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	comm.data = buffer.head();
	comm.nb_data = buffer.left();

	if (int32_t err = decodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "decode rtcp xr header");
	}

	const int32_t len = (comm.header.length + 1) * 4 - 8;
	buffer.skip(len);
	return Flux_Ok;
}

int32_t encodeXr(FluxRtcpCommon& /*comm*/, ByteBuffer& /*buffer*/) {
	return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "not support");
}

} // namespace fluxrtc::rtcp
