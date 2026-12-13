//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtc/FluxRtcStream.h>
#include <rtc/FluxPullTrackH265.h>

#include <rtp/FluxRtpHeader.h>
#include <internal/util/fluxrtptype.h>
#include <rtp/FluxRtpRawPayload.h>
#include <rtp/FluxRtpFUAPayload.h>
#include <rtp/FluxRtpSTAPPayload.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxEndian.h>
#include <internal/video/FluxMeta.h>

#include <rtc/FluxRtcRtcp.h>
#include <rtc/FluxPullTrack.h>
#include <rtc/FluxPullTrackH264.h>

#include <cstdlib>

#if Flux_Enable_RTC_Video

FluxPullTrackVideo::FluxPullTrackVideo(FluxRtcContext* context) {
	flux_create_pullTrack(context, &session.track, fluxfalse);

	auto* h264Track = new FluxPullTrackH264{};
	session.h264Track = h264Track;
	flux_create_pullTrackH264(context, h264Track);

#if Flux_Enable_H265_Encoding
	auto* h265Track = new FluxPullTrackH265{};
	session.h265Track = h265Track;
	flux_create_pullTrackH265(context, h265Track);
#endif
}

FluxPullTrackVideo::~FluxPullTrackVideo() {
	flux_destroy_pullTrack(&session.track);
	if (session.h264Track) {
		auto* h264 = static_cast<FluxPullTrackH264*>(session.h264Track);
		flux_destroy_pullTrackH264(h264);
		delete h264;
		session.h264Track = nullptr;
	}
#if Flux_Enable_H265_Encoding
	if (session.h265Track) {
		auto* h265 = static_cast<FluxPullTrackH265*>(session.h265Track);
		flux_destroy_pullTrackH265(h265);
		delete h265;
		session.h265Track = nullptr;
	}
#endif
}

int32_t FluxPullTrackVideo::onRtp(FluxRtcContext* context, FluxRtpPacket* src) {
	if (context == nullptr || src == nullptr) {
		return 1;
	}

	// Dispatch by the negotiated RTP payload type so one receiver can play either codec
	// (the remote decides H.264 vs H.265; the local side must not assume).
	const uint8_t pt = src->header.payload_type;
	if (session.h265Track && pt == context->h265PayloadType) {
		flux_pulltrackH265_on_rtp(context, static_cast<FluxPullTrackH265*>(session.h265Track), src);
	} else if (session.h264Track) {
		flux_pulltrackH264_on_rtp(context, static_cast<FluxPullTrackH264*>(session.h264Track), src);
	}

	return Flux_Ok;
}

int32_t FluxPullTrackVideo::onNack(FluxRtcContext* context, FluxRtpPacket* pkt) {
	return flux_pulltrack_on_nack(context, &session.track, pkt);
}

int32_t FluxPullTrackVideo::checkNacks(FluxRtcContext* context) {
	uint32_t timeout_nacks = 0;
	const int32_t err = flux_pulltrack_do_check_send_nacks(context, &session.track, &timeout_nacks);
	if (err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "video");
	}
	return err;
}

void FluxPullTrackVideo::setRequestKeyframeState(int32_t state) {
	if (session.h264Track) {
		auto* h264 = static_cast<FluxPullTrackH264*>(session.h264Track);
		h264->hasRequestKeyframe = state;
		if (!state) {
			h264->lastPliRequestMs = 0;
		}
	}
	if (session.h265Track) {
		auto* h265 = static_cast<FluxPullTrackH265*>(session.h265Track);
		h265->hasRequestKeyframe = state;
		if (!state) {
			h265->lastPliRequestMs = 0;
		}
	}
}

int32_t FluxPullTrackVideo::hasSsrc(FluxRtcContext* context, uint32_t ssrc) {
	return flux_pulltrack_has_ssrc(context, &session.track, ssrc);
}

void FluxPullTrackVideo::updateRtt(int32_t rtt) {
	flux_pulltrack_update_rtt(&session.track, rtt);
}

void FluxPullTrackVideo::updateSendReportTime(fluxrtc::time::NtpTimestamp* ntp, uint32_t rtp_time) {
	flux_pulltrack_update_send_report_time(&session.track, ntp, rtp_time);
}

int32_t FluxPullTrackVideo::sendRtcpRr(FluxRtcContext* context) {
	return flux_pulltrack_send_rtcp_rr(context, fluxfalse, &session.track);
}

int32_t FluxPullTrackVideo::sendRtcpXrRrtr(FluxRtcContext* context) {
	return flux_pulltrack_send_rtcp_xr_rrtr(context, &session.track);
}

#endif
