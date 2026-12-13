//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpSli.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

namespace fluxrtc::rtcp {

void initSli(FluxRtcpCommon& comm, uint32_t senderSsrc) {
	if (comm.sli == nullptr) {
		comm.sli = new FluxRtcpSli{};
	} else {
		*comm.sli = {};
	}

	comm.header.padding = 0;
	comm.header.type = FluxRtcpType_psfb;
	comm.header.rc = kSLI;
	comm.header.version = kRtcpVersion;
	comm.ssrc = senderSsrc;
}

void destroySli(FluxRtcpCommon& comm) noexcept {
	delete comm.sli;
	comm.sli = nullptr;
}

int32_t encodeSli(FluxRtcpCommon& /*comm*/, ByteBuffer& /*buffer*/) {
	return Flux_Ok;
}

int32_t decodeSli(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	comm.data = buffer.head();
	comm.nb_data = buffer.left();

	if (int32_t err = decodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "decode rtcp sli header");
	}

	comm.mediaSsrc = static_cast<uint32_t>(buffer.readBe32());
	const int32_t len = (comm.header.length + 1) * 4 - 12;
	buffer.skip(len);
	return Flux_Ok;
}

} // namespace fluxrtc::rtcp
