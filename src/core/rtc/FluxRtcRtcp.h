//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef SRC_FLUXRTC_FLUXRTCCONNECTION_H_
#define SRC_FLUXRTC_FLUXRTCCONNECTION_H_

#include <rtc/FluxRtcContext.h>
#include <rtc/FluxRtcSession.h>

#include <rtp/FluxRtpPacket.h>
#include <rtp/FluxRtpRecvNack.h>
#include <rtp/FluxReceiveNackBuffer.h>

#include <internal/util/sys/FluxTime.h>

int32_t flux_send_rtcppacket(FluxRtcContext *context, char *data, int32_t nb);
void flux_do_request_keyframe(FluxRtcContext* context,uint32_t ssrc);
int32_t flux_send_rtcp_fb_pli(FluxRtcContext* context,uint32_t ssrc);
int32_t flux_send_rtcp_fb_twcc(FluxRtcContext *context, FluxRecvTWCC* twcc,int32_t twcc_fb_count);
int32_t flux_send_rtcp_rr(FluxRtcContext* context,fluxbool isAudio,uint32_t ssrc, FluxReceiveNackBuffer *rtp_queue,
		const uint64_t last_send_systime, fluxrtc::time::NtpTimestamp* last_send_ntp);
int32_t flux_send_rtcp_sr(FluxRtcContext *context, fluxbool isAudio,uint32_t ssrc);
int32_t flux_send_rtcp_xr_rrtr(FluxRtcContext* context,uint32_t ssrc);
int32_t flux_check_send_nacks(FluxRtcContext* context,FluxRtpRecvNack *nack, uint32_t ssrc,
		uint32_t *sent_nacks, uint32_t *timeout_nacks) ;

#endif /* SRC_FLUXRTC_FLUXRTCCONNECTION_H_ */
