//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef FLUXRTC_FLUXPUSH_H_
#define FLUXRTC_FLUXPUSH_H_
#include <rtc/FluxRtcSession.h>

int32_t flux_send_avpacket(FluxRtcSession *session, FluxRtpPacket *pkt,	fluxrtc::ByteBuffer *pbuf);
int32_t flux_send_avpacket2(FluxRtcContext *context, uint8_t* data,uint32_t length);
int32_t flux_send_nackpacket(FluxRtcContext *context, char *data, int32_t nb);
void flux_push_audioPacket(FluxRtcContext *context, uint32_t audioSSrc,uint8_t* data);
void flux_push_videoPacket(FluxRtcContext *context, uint32_t videoSSrc,uint8_t* data,uint32_t length);

#endif /* SRC_FLUXRTC_FLUXPUSH_H_ */
