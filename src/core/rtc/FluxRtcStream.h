//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef SRC_FLUXRTC_FLUXRTCSTREAM_H_
#define SRC_FLUXRTC_FLUXRTCSTREAM_H_

#include <internal/util/sys/FluxTime.h>
#include <internal/rtc/FluxPushData.h>
#include <push/FluxPushDataSession.h>
#include <rtp/FluxReceiveNackBuffer.h>
#include <rtp/FluxRtpPacket.h>
#include <rtp/FluxRtpRecvNack.h>
#include <rtp/FluxRtcpTWCC.h>
#include <rtc/FluxRtcContext.h>
#include <internal/util/buffer/FluxSortBuffer.h>

#include <cstdint>
#include <memory>
#include <vector>

struct FluxPullTrack {
	fluxbool enableAudioBuffer = fluxfalse;
	fluxbool isAudio = fluxfalse;

	uint16_t last_seq = 0;

	int32_t uid = 0;
	uint32_t ssrc = 0;

	int64_t last_sender_report_rtp_time = 0;
	uint64_t last_sender_report_sys_time = 0;

	FluxReceiveNackBuffer* rtp_queue = nullptr;
	FluxRtpRecvNack* nack_receiver = nullptr;

	FluxFrame audioFrame{};
	fluxrtc::time::NtpTimestamp last_sender_report_ntp{};
	std::unique_ptr<FluxSortBuffer> sortBuffer;
};

#if Flux_Enable_RTC_Audio
class FluxPullTrackAudio {
public:
	explicit FluxPullTrackAudio(FluxRtcContext* context);
	~FluxPullTrackAudio();

	FluxPullTrackAudio(const FluxPullTrackAudio&) = delete;
	FluxPullTrackAudio& operator=(const FluxPullTrackAudio&) = delete;
	FluxPullTrackAudio(FluxPullTrackAudio&&) = delete;
	FluxPullTrackAudio& operator=(FluxPullTrackAudio&&) = delete;

	int32_t onRtp(FluxRtcContext* context, FluxRtpPacket* ppkt);
	int32_t onNack(FluxRtcContext* context, FluxRtpPacket* pkt);
	int32_t checkNacks(FluxRtcContext* context);
	int32_t hasSsrc(FluxRtcContext* context, uint32_t ssrc);
	void updateRtt(int32_t rtt);
	void updateSendReportTime(fluxrtc::time::NtpTimestamp* ntp, uint32_t rtp_time);
	int32_t sendRtcpRr(FluxRtcContext* context);
	int32_t sendRtcpXrRrtr(FluxRtcContext* context);

	FluxPullTrack session{};
};
#endif

#if Flux_Enable_RTC_Video
struct FluxPullTrackSession {
	FluxPullTrack track{};
	void* h264Track = nullptr;
	void* h265Track = nullptr;
};

class FluxPullTrackVideo {
public:
	explicit FluxPullTrackVideo(FluxRtcContext* context);
	~FluxPullTrackVideo();

	FluxPullTrackVideo(const FluxPullTrackVideo&) = delete;
	FluxPullTrackVideo& operator=(const FluxPullTrackVideo&) = delete;
	FluxPullTrackVideo(FluxPullTrackVideo&&) = delete;
	FluxPullTrackVideo& operator=(FluxPullTrackVideo&&) = delete;

	int32_t onRtp(FluxRtcContext* context, FluxRtpPacket* pkt);
	int32_t onNack(FluxRtcContext* context, FluxRtpPacket* pkt);
	int32_t checkNacks(FluxRtcContext* context);
	void setRequestKeyframeState(int32_t state);
	int32_t hasSsrc(FluxRtcContext* context, uint32_t ssrc);
	void updateRtt(int32_t rtt);
	void updateSendReportTime(fluxrtc::time::NtpTimestamp* ntp, uint32_t rtp_time);
	int32_t sendRtcpRr(FluxRtcContext* context);
	int32_t sendRtcpXrRrtr(FluxRtcContext* context);

	FluxPullTrackSession session{};
};
#endif

struct FluxPushStream {
	uint32_t audioSsrc = 0;
	uint32_t videoSsrc = 0;
	int32_t mw_msgs = 0;
	std::vector<uint8_t> sendBuffer;
	std::vector<uint8_t> nackBuffer;
};

struct FluxRtcPullStream {
	uint8_t request_keyframe = 0;
	uint8_t twccFbCount = 0;
	uint16_t twccEnabled = 0;
	int32_t twccId = 0;

	int64_t last_time_send_twcc = 0;
	std::unique_ptr<FluxRecvTWCC> twcc;

	FluxRtpBuffer* rtpBuffer = nullptr;
	FluxRtpPacket rtp{};
	fluxrtc::ByteBuffer buf;
#if Flux_Enable_RTC_Audio
	std::unique_ptr<FluxPullTrackAudio> audioTrack;
#endif
#if Flux_Enable_RTC_Video
	std::unique_ptr<FluxPullTrackVideo> videoTrack;
#endif
};

#endif /* SRC_FLUXRTC_FLUXRTCSTREAM_H_ */
