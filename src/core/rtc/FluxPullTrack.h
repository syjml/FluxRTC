//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXRTC_FLUXPLAYTRACK_H_
#define SRC_FLUXRTC_FLUXPLAYTRACK_H_
#include <rtc/FluxPullTrackH.h>

void flux_create_pullTrack(FluxRtcContext* context,FluxPullTrack* track,int is_audio);
void flux_destroy_pullTrack(FluxPullTrack *track);
int32_t flux_pulltrack_do_check_send_nacks(FluxRtcContext *context,
		FluxPullTrack *track, uint32_t *timeout_nacks);
int32_t flux_pulltrack_on_nack(FluxRtcContext* context,FluxPullTrack* track,FluxRtpPacket *pkt);
int32_t flux_pulltrack_send_rtcp_rr(FluxRtcContext* context,fluxbool isAudio,FluxPullTrack* track);
int32_t flux_pulltrack_send_rtcp_xr_rrtr(FluxRtcContext* context,FluxPullTrack* track);
int32_t flux_pulltrack_has_ssrc(FluxRtcContext* context,FluxPullTrack* track,uint32_t ssrc);
void flux_pulltrack_update_rtt(FluxPullTrack* track,int32_t rtt);

void flux_pulltrack_update_send_report_time(FluxPullTrack* recv, fluxrtc::time::NtpTimestamp* ntp, uint32_t rtp_time);

#endif /* SRC_FLUXRTC_FLUXPLAYTRACK_H_ */
