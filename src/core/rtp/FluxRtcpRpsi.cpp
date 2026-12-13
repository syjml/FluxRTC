//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpRpsi.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

namespace fluxrtc::rtcp {

void initRpsi(FluxRtcpCommon& comm) {
	if (comm.rpsi == nullptr) {
		comm.rpsi = new FluxRtcpRpsi{};
	} else {
		*comm.rpsi = {};
	}

	comm.header.padding = 0;
	comm.header.type = FluxRtcpType_psfb;
	comm.header.rc = kRPSI;
	comm.header.version = kRtcpVersion;
	comm.ssrc = 0;
}

void destroyRpsi(FluxRtcpCommon& comm) noexcept {
	delete comm.rpsi;
	comm.rpsi = nullptr;
}

int32_t decodeRpsi(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	comm.data = buffer.head();
	comm.nb_data = buffer.left();

	if (int32_t err = decodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "decode header");
	}

	comm.rpsi->mediaSsrc = static_cast<uint32_t>(buffer.readBe32());
	const int32_t len = (comm.header.length + 1) * 4 - 12;
	buffer.skip(len);
	return Flux_Ok;
}

int32_t encodeRpsi(FluxRtcpCommon& /*comm*/, ByteBuffer& /*buffer*/) {
	return Flux_Ok;
}

} // namespace fluxrtc::rtcp
