//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXRTC_FLUXRTCSTATS_H_
#define SRC_FLUXRTC_FLUXRTCSTATS_H_

#include <rtp/FluxRtcp.h>
#include <rtp/FluxRtpPacket.h>

#include <internal/util/fluxtype.h>

#include <cstdint>

struct FluxRemoteRecvStats {
	uint16_t startSn = 0;
	uint16_t maxSn = 0;
	uint16_t cycleCount = 0;
	uint16_t lastSn = 0;
	uint32_t lastExpected = 0;
	uint32_t lastLost = 0;
	uint64_t rtpPacketCount = 0;
	uint64_t lastRtpPcackCount = 0;

	uint64_t rtt = 0;
	uint64_t totalRtt = 0;
	double fractionLost = 0.0;
	uint64_t reportsReceived = 0;

	uint64_t lostVideoPacketCount = 0;
	uint64_t preLostVideoPacketCount = 0;
};

struct FluxRecvStats {
	FluxRemoteRecvStats audio{};
	FluxRemoteRecvStats video{};
};

struct FluxSendStats {
	uint32_t frameCount = 0;
	uint32_t pliCount = 0;
	uint32_t nackCount = 0;
	uint32_t reSenndNackPacketCount = 0;
	uint64_t videoRtpPacketCount = 0;
	uint64_t videoRtpBytes = 0;
	uint64_t audioRtpPacketCount = 0;
	uint64_t audioRtpBytes = 0;

	uint64_t preVideoRtpPacketCount = 0;
	uint64_t preAudioRtpPacketCount = 0;

	uint64_t lastVideoSendTime = 0;
	uint64_t lastAudioSendTime = 0;

	uint64_t audioStartTime = 0;
	uint64_t videoStartTime = 0;
};

class FluxRtcStats {
public:
	FluxRtcStats() = default;
	~FluxRtcStats() = default;

	void onPubVideoRtp(uint32_t pktLength);
	void onPubAudioRtp(FluxRtpPacket* pkt, fluxrtc::ByteBuffer* buf);
	void onPlayVideoRtp(FluxRtpPacket* pkt);
	void onPlayAudioRtp(FluxRtpPacket* pkt);
	int32_t onRecvRr(fluxbool isAudio, FluxRtcpCommon* rtcp);
	uint8_t getFractionLost(FluxRemoteRecvStats* stats);
	uint64_t getLostCount(const FluxRemoteRecvStats* stats) const;

	FluxSendStats sendStats{};
	FluxRecvStats recvStats{};

private:
	uint32_t getLostInterval(FluxRemoteRecvStats* stats);
	int64_t getExpectedPacketsInterval(FluxRemoteRecvStats* stats);
	void onPlayRtp(FluxRemoteRecvStats* stats, FluxRtpPacket* pkt);
};

#endif /* SRC_FLUXRTC_FLUXRTCSTATS_H_ */
