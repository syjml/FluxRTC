//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtc/FluxRtcStream.h>
#include <rtc/FluxPullTrack.h>

#include <internal/util/sys/FluxLog.h>

#include <rtp/FluxRtpHeader.h>
#include <rtp/FluxRtpRawPayload.h>
#include <rtp/FluxRtpFUAPayload.h>
#include <rtp/FluxRtpSTAPPayload.h>

#include <cstdlib>

#if Flux_Enable_RTC_Audio

FluxPullTrackAudio::FluxPullTrackAudio(FluxRtcContext* context) {
	flux_create_pullTrack(context, &session, fluxtrue);

	if (session.enableAudioBuffer && !session.sortBuffer) {
		session.sortBuffer = std::make_unique<FluxSortBuffer>(3);
		session.sortBuffer->initFrames(8, 1500);
	}
}

FluxPullTrackAudio::~FluxPullTrackAudio() {
	session.sortBuffer.reset();
	flux_destroy_pullTrack(&session);
}

int32_t FluxPullTrackAudio::onRtp(FluxRtcContext* context, FluxRtpPacket* ppkt) {
	if (ppkt->payload) {
		session.audioFrame.uid = context->peerInfo->uid;
		session.audioFrame.payload = reinterpret_cast<uint8_t*>(ppkt->payload);
		session.audioFrame.nb = ppkt->nb;
		session.audioFrame.pts = ppkt->header.timestamp;

		if (session.sortBuffer) {
			session.sortBuffer->putFrame(session.audioFrame.pts, &session.audioFrame);
			FluxFrame* frame = session.sortBuffer->currentFrame();
			if (frame && context) {
				if (context->peerCallback->recvCallback.receiveAudio) {
					context->peerCallback->recvCallback.receiveAudio(frame);
				}
				session.sortBuffer->removeFirst();
			}
		} else {
			if (context && context->peerCallback->recvCallback.receiveAudio) {
				context->peerCallback->recvCallback.receiveAudio(&session.audioFrame);
			}
		}
	}

	return Flux_Ok;
}

int32_t FluxPullTrackAudio::onNack(FluxRtcContext* context, FluxRtpPacket* pkt) {
	return flux_pulltrack_on_nack(context, &session, pkt);
}

int32_t FluxPullTrackAudio::checkNacks(FluxRtcContext* context) {
	uint32_t timeout_nacks = 0;
	const int32_t err = flux_pulltrack_do_check_send_nacks(context, &session, &timeout_nacks);
	if (err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "audio");
	}
	return err;
}

int32_t FluxPullTrackAudio::hasSsrc(FluxRtcContext* context, uint32_t ssrc) {
	return flux_pulltrack_has_ssrc(context, &session, ssrc);
}

void FluxPullTrackAudio::updateRtt(int32_t rtt) {
	flux_pulltrack_update_rtt(&session, rtt);
}

void FluxPullTrackAudio::updateSendReportTime(fluxrtc::time::NtpTimestamp* ntp, uint32_t rtp_time) {
	flux_pulltrack_update_send_report_time(&session, ntp, rtp_time);
}

int32_t FluxPullTrackAudio::sendRtcpRr(FluxRtcContext* context) {
	return flux_pulltrack_send_rtcp_rr(context, fluxtrue, &session);
}

int32_t FluxPullTrackAudio::sendRtcpXrRrtr(FluxRtcContext* context) {
	return flux_pulltrack_send_rtcp_xr_rrtr(context, &session);
}

#endif
