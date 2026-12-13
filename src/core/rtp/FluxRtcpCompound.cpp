//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpCompound.h>

#include <internal/util/sys/FluxLog.h>
#include <rtp/FluxRtcpNack.h>
#include <rtp/FluxRtcpPli.h>
#include <rtp/FluxRtcpRR.h>
#include <rtp/FluxRtcpRpsi.h>
#include <rtp/FluxRtcpSR.h>
#include <rtp/FluxRtcpSli.h>
#include <rtp/FluxRtcpTWCC.h>
#include <rtp/FluxRtcpXr.h>

#include <utility>

void FluxRtcpCompound::init() {
	rtcpVector.reserve(5);
}

void FluxRtcpCompound::clear() noexcept {
	rtcpVector.clear();
}

int32_t FluxRtcpCompound::add(FluxRtcpCommon&& rtcp) {
	rtcpVector.push_back(std::move(rtcp));
	return Flux_Ok;
}

int32_t FluxRtcpCompound::decode(fluxrtc::ByteBuffer& buffer) {
	int32_t err = Flux_Ok;
	data = buffer.data();
	nb_data = buffer.capacity();

	while (!buffer.empty()) {
		FluxRtcpCommon rtcp;
		FluxRtcpHeader header{};
		header.decode(buffer.head());

		if (header.type == FluxRtcpType_sr) {
			fluxrtc::rtcp::initSR(rtcp);
			err = fluxrtc::rtcp::decodeSR(rtcp, buffer);
		} else if (header.type == FluxRtcpType_rr) {
			fluxrtc::rtcp::initRR(rtcp);
			err = fluxrtc::rtcp::decodeRR(rtcp, buffer);
		} else if (header.type == FluxRtcpType_rtpfb) {
			if (header.rc == 1) {
				fluxrtc::rtcp::initNack(rtcp, 0);
				fluxrtc::rtcp::decodeNack(rtcp, buffer);
			} else if (header.rc == 15) {
				fluxrtc::rtcp::initTwcc(rtcp);
				fluxrtc::rtcp::decodeTwcc(rtcp, buffer);
			}
		} else if (header.type == FluxRtcpType_psfb) {
			if (header.rc == 1) {
				fluxrtc::rtcp::initPli(rtcp);
				err = fluxrtc::rtcp::decodePli(rtcp, buffer);
			} else if (header.rc == 2) {
				fluxrtc::rtcp::initSli(rtcp, rtcp.ssrc);
				err = fluxrtc::rtcp::decodeSli(rtcp, buffer);
			} else if (header.rc == 3) {
				fluxrtc::rtcp::initRpsi(rtcp);
				fluxrtc::rtcp::decodeRpsi(rtcp, buffer);
			} else {
				fluxrtc::rtcp::initPsfb(rtcp);
				err = fluxrtc::rtcp::decodePsfb(rtcp, buffer);
			}
		} else if (header.type == FluxRtcpType_xr) {
			fluxrtc::rtcp::initXr(rtcp);
			err = fluxrtc::rtcp::decodeXr(rtcp, buffer);
		} else {
			err = fluxrtc::rtcp::decodeCommon(rtcp, buffer);
		}

		if (err != Flux_Ok) {
			const uint32_t headerType = rtcp.header.type;
			const uint32_t headerRc = rtcp.header.rc;
			if (err == ERROR_RTC_RTCP_EMPTY_RR) {
				err = Flux_Ok;
				continue;
			}
			return fluxrtc::log::errorCode(err, "decode rtcp type=%u rc=%u", headerType, headerRc);
		}

		add(std::move(rtcp));
	}

	return err;
}

int32_t FluxRtcpCompound::encode(fluxrtc::ByteBuffer& buffer) {
	if (!buffer.require(nb_bytes)) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "requires %d bytes", nb_bytes);
	}

	int32_t err = Flux_Ok;
	for (FluxRtcpCommon& rtcp : rtcpVector) {
		if (rtcp.header.type == FluxRtcpType_sr) {
			err = fluxrtc::rtcp::encodeSR(rtcp, buffer);
		} else if (rtcp.header.type == FluxRtcpType_rr) {
			err = fluxrtc::rtcp::encodeRR(rtcp, buffer);
		} else if (rtcp.header.type == FluxRtcpType_rtpfb) {
			if (rtcp.header.rc == 1) {
				err = fluxrtc::rtcp::encodeNack(rtcp, buffer);
			}
		} else if (rtcp.header.type == FluxRtcpType_psfb) {
			if (rtcp.header.rc == 1) {
				err = fluxrtc::rtcp::encodePli(rtcp, buffer);
			} else if (rtcp.header.rc == 3) {
				err = fluxrtc::rtcp::encodeRpsi(rtcp, buffer);
			} else if (rtcp.header.rc != 2) {
				err = fluxrtc::rtcp::encodePsfb(rtcp, buffer);
			}
		} else if (rtcp.header.type == FluxRtcpType_xr) {
			err = fluxrtc::rtcp::encodeXr(rtcp, buffer);
		} else {
			err = fluxrtc::rtcp::encodeCommon(rtcp, buffer);
		}
	}

	clear();
	return err;
}
