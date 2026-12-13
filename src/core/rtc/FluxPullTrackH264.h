

//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXWEBRTC_FluxH264RecvTrack_H_
#define SRC_FLUXWEBRTC_FluxH264RecvTrack_H_


#include <rtc/FluxPullTrackH.h>

void flux_create_pullTrackH264(FluxRtcContext* context,FluxPullTrackH264* track);
void flux_destroy_pullTrackH264(FluxPullTrackH264* track);
int32_t flux_pulltrackH264_on_rtp(FluxRtcContext* context,FluxPullTrackH264* track,FluxRtpPacket *src);

#endif /* SRC_FLUXWEBRTC_FLUXRTCVIDEORECVTRACK_H_ */
