//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXRTC_FLUXPLAY_H_
#define SRC_FLUXRTC_FLUXPLAY_H_

#include <rtc/FluxRtcStream.h>

#include <cstdint>

class FluxRtcPull {
public:
	FluxRtcPull(FluxRtcContext* context, FluxRtpBuffer* rtpBuffer);
	~FluxRtcPull();

	FluxRtcPull(const FluxRtcPull&) = delete;
	FluxRtcPull& operator=(const FluxRtcPull&) = delete;
	FluxRtcPull(FluxRtcPull&&) = delete;
	FluxRtcPull& operator=(FluxRtcPull&&) = delete;

	void updateRtt(FluxRtcContext* context, uint32_t ssrc, int32_t rtt);
	int32_t onRtcp(FluxRtcContext* context, FluxRtcpCommon* rtcp);
	int32_t onRtp(FluxRtcContext* context, char* data, int32_t nb_data);
	int32_t onRtcpSr(FluxRtcContext* context, FluxRtcpCommon* rtcp);
#if Flux_Enable_RTC_Audio
	FluxPullTrackAudio* getAudioTrack(FluxRtcContext* context, uint32_t ssrc);
#endif
#if Flux_Enable_RTC_Video
	FluxPullTrackVideo* getVideoTrack(FluxRtcContext* context, uint32_t ssrc);
	FluxPullTrackVideo* videoTrack() noexcept { return pullStream.videoTrack.get(); }
#endif
	int32_t onRtcpXr(FluxRtcContext* context, FluxRtcpCommon* rtcp);
	void updateSendReportTime(FluxRtcContext* context, uint32_t ssrc,
	                          fluxrtc::time::NtpTimestamp* ntp, uint32_t rtp_time);
	int32_t sendRtcpXrRrtr(FluxRtcContext* context);
	int32_t sendRtcpRr(FluxRtcContext* context);
	int32_t sendPeriodicTwcc(FluxRtcContext* context);
	int32_t checkSendNacks(FluxRtcContext* context);

	FluxRtcPullStream pullStream{};

private:
	int32_t onTwcc(FluxRtcContext* context, uint16_t sn);
};

#endif /* SRC_FLUXRTC_FLUXPLAY_H_ */
