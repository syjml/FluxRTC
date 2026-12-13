//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <rtc/FluxRtcRtcp.h>
#include <rtc/FluxPullTrackH.h>
#include <rtc/FluxPullTrack.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/video/FluxNalu.h>

#include <math.h>

int32_t flux_pulltrack_has_ssrc(FluxRtcContext *context, FluxPullTrack *track,
		uint32_t ssrc) {
	return context->hasTrackSsrc(ssrc, track->isAudio != 0) ? 1 : 0;
}

void flux_pulltrack_update_rtt(FluxPullTrack *track, int32_t rtt) {
	track->nack_receiver->updateRtt(rtt);

}

void flux_pulltrack_update_send_report_time(FluxPullTrack *track, fluxrtc::time::NtpTimestamp *ntp,
		uint32_t rtp_time) {

	track->last_sender_report_ntp = *ntp;
	track->last_sender_report_rtp_time = rtp_time;

	track->last_sender_report_sys_time = fluxrtc::time::uptimeMicros();
}

int32_t flux_pulltrack_send_rtcp_rr(FluxRtcContext *context,fluxbool isAudio,FluxPullTrack *track) {
	int32_t err = Flux_Ok;

	uint32_t ssrc = track->ssrc;
	const uint64_t last_time = track->last_sender_report_sys_time;


	if ((err = flux_send_rtcp_rr(context, isAudio,ssrc, track->rtp_queue, last_time,
			&track->last_sender_report_ntp)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "ssrc=%u, last_time=%lld", ssrc, last_time);
	}

	return err;
}

int32_t flux_pulltrack_send_rtcp_xr_rrtr(FluxRtcContext *context,
		FluxPullTrack *track) {
	int32_t err = Flux_Ok;

	if ((err = flux_send_rtcp_xr_rrtr(context, track->ssrc)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "ssrc=%u", track->ssrc);
	}

	return err;
}


int32_t flux_pulltrack_on_nack(FluxRtcContext *context, FluxPullTrack *track,FluxRtpPacket *pkt) {

	uint16_t seq = pkt->header.sequence;
	// insert check nack
	uint16_t nack_first, nack_last;
	uint32_t timeout_nacks;
	int32_t err = Flux_Ok;

	if (!track->nack_receiver->isEmpty()) {
		FluxRtpNackInfo *nack_info = track->nack_receiver->find(seq);
		if (nack_info) {
			//receive lost seq
			fluxrtc::log::trace("\nreceive nack seq=%hu", seq);
			track->nack_receiver->remove(seq);
			return err;
		}
	}
	nack_first = 0;
	nack_last = 0;

	track->rtp_queue->update(seq, nack_first, nack_last);
	if (fluxrtc::math::rtpSeqDistance(nack_first, nack_last) > 0) {
		fluxrtc::log::trace("\nnack check: lost current seq=%u, nack range [%u, %u]", seq,nack_first, nack_last);
		track->nack_receiver->insert(nack_first, nack_last);
		track->nack_receiver->checkQueueSize();

	}

//insert nack
	track->rtp_queue->set(seq, pkt->header.sequence);
	if (!track->nack_receiver->isEmpty()) {
		timeout_nacks = 0;
		flux_pulltrack_do_check_send_nacks(context, track, &timeout_nacks);
	}

	return err;
}

int32_t flux_pulltrack_do_check_send_nacks(FluxRtcContext *context,FluxPullTrack *track, uint32_t *timeout_nacks) {
	uint32_t sent_nacks = 0;
	return flux_check_send_nacks(context, track->nack_receiver, track->ssrc,&sent_nacks, timeout_nacks);

}

void flux_create_pullTrack(FluxRtcContext *context, FluxPullTrack *track, fluxbool is_audio) {

	if (track == NULL)
		return;

	track->uid = context->peerInfo->uid;
	track->isAudio = is_audio;
	if (is_audio) {
		track->ssrc = context->audioTrack.ssrc;
		track->rtp_queue = new FluxReceiveNackBuffer(100);
		track->nack_receiver = new FluxRtpRecvNack(track->rtp_queue, 100 * 2 / 3);
	} else {
        if (!context->videoTracks.empty()) track->ssrc = context->videoTracks[0].ssrc;
		track->rtp_queue = new FluxReceiveNackBuffer(1000);
		track->nack_receiver = new FluxRtpRecvNack(track->rtp_queue, 1000 * 2 / 3);
	}
	track->last_sender_report_rtp_time = 0;
	track->last_sender_report_sys_time = 0;

	track->last_seq = 0;
	track->enableAudioBuffer=fluxtrue;
	track->sortBuffer=NULL;
	std::memset(&track->audioFrame, 0, sizeof(FluxFrame));
}

void flux_destroy_pullTrack(FluxPullTrack *track) {

	if (track == NULL)
		return;

	delete track->nack_receiver;
	track->nack_receiver = nullptr;
	delete track->rtp_queue;
	track->rtp_queue = nullptr;
}




