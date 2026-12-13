

//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXWEBRTC_FluxH265RecvTrack_H_
#define SRC_FLUXWEBRTC_FluxH265RecvTrack_H_


#include <rtc/FluxPullTrackH.h>
void flux_create_pullTrackH265(FluxRtcContext* context,FluxPullTrackH265* track);
void flux_destroy_pullTrackH265(FluxPullTrackH265* track);
int32_t flux_pulltrackH265_on_rtp(FluxRtcContext* context,FluxPullTrackH265* track,FluxRtpPacket *src);

#endif /* SRC_FLUXWEBRTC_FLUXRTCVIDEORECVTRACK_H_ */
