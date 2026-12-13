//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpBye.h>

#include <internal/util/sys/FluxLog.h>

namespace fluxrtc::rtcp {

void initBye(FluxRtcpCommon& comm) {
	comm.ssrc = 0;
	comm.header.padding = 0;
	comm.header.type = FluxRtcpType_bye;
	comm.header.rc = 0;
	comm.header.version = kRtcpVersion;
}

int32_t encodeBye(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	if (int32_t err = encodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode header");
	}
	return Flux_Ok;
}

int32_t decodeBye(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	comm.data = buffer.head();
	comm.nb_data = buffer.left();

	if (int32_t err = decodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "decode header");
	}
	return Flux_Ok;
}

} // namespace fluxrtc::rtcp
