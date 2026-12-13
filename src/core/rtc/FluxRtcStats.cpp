//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtc/FluxRtcStats.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxTime.h>

void FluxRtcStats::onPubVideoRtp(uint32_t pktLength) {
	sendStats.videoRtpPacketCount++;
	sendStats.videoRtpBytes += pktLength;
	sendStats.lastVideoSendTime = fluxrtc::time::uptimeMicros();

	if (sendStats.videoStartTime == 0) {
		sendStats.videoStartTime = sendStats.lastVideoSendTime;
	}
}

void FluxRtcStats::onPubAudioRtp(FluxRtpPacket* /*pkt*/, fluxrtc::ByteBuffer* buf) {
	sendStats.audioRtpPacketCount++;
	sendStats.audioRtpBytes += static_cast<uint64_t>(buf->pos());
	sendStats.lastAudioSendTime = fluxrtc::time::uptimeMicros();
	if (sendStats.audioStartTime == 0) {
		sendStats.audioStartTime = sendStats.lastAudioSendTime;
	}
}

uint64_t FluxRtcStats::getLostCount(const FluxRemoteRecvStats* stats) const {
	const int64_t expected = (static_cast<int64_t>(stats->cycleCount) << 16) + stats->maxSn - stats->startSn + 1;
	const int64_t ret = expected - static_cast<int64_t>(stats->rtpPacketCount);
	return ret > 0 ? static_cast<uint64_t>(ret) : 0;
}

uint32_t FluxRtcStats::getLostInterval(FluxRemoteRecvStats* stats) {
	const uint32_t lost = static_cast<uint32_t>(getLostCount(stats));
	if (lost < stats->lastLost) {
		return 0;
	}
	const uint32_t ret = lost - stats->lastLost;
	stats->lastLost = lost;
	return ret;
}

int64_t FluxRtcStats::getExpectedPacketsInterval(FluxRemoteRecvStats* stats) {
	const int64_t expected = (static_cast<int64_t>(stats->cycleCount) << 16) + stats->maxSn - stats->startSn + 1;
	const int64_t ret = expected - static_cast<int64_t>(stats->lastExpected);
	stats->lastExpected = static_cast<uint32_t>(expected);
	return ret;
}

uint8_t FluxRtcStats::getFractionLost(FluxRemoteRecvStats* stats) {
	const int64_t expected_interval = getExpectedPacketsInterval(stats);
	if (expected_interval <= 0) {
		return 0;
	}
	const uint32_t lostInterval = getLostInterval(stats);
	return static_cast<uint8_t>((lostInterval << 8) / static_cast<uint64_t>(expected_interval));
}

void FluxRtcStats::onPlayRtp(FluxRemoteRecvStats* stats, FluxRtpPacket* pkt) {
	const uint16_t seq = pkt->header.sequence;

	if (stats->lastSn > 0xFF00 && seq < 0xFF &&
	    (!stats->cycleCount || stats->rtpPacketCount - stats->lastRtpPcackCount > 0x1FFF)) {
		stats->cycleCount++;
		stats->lastRtpPcackCount = stats->rtpPacketCount;
		stats->maxSn = seq;
	} else if (seq > stats->maxSn) {
		stats->maxSn = seq;
	}

	if (!stats->rtpPacketCount) {
		stats->startSn = seq;
	} else if (!stats->cycleCount && seq < stats->startSn) {
		stats->startSn = seq;
	}

	stats->lastSn = seq;
	stats->rtpPacketCount++;
}

void FluxRtcStats::onPlayVideoRtp(FluxRtpPacket* pkt) {
	onPlayRtp(&recvStats.video, pkt);
}

void FluxRtcStats::onPlayAudioRtp(FluxRtpPacket* /*pkt*/) {
	recvStats.audio.rtpPacketCount++;
}

int32_t FluxRtcStats::onRecvRr(fluxbool isAudio, FluxRtcpCommon* rtcp) {
	FluxRemoteRecvStats* stats = isAudio ? &recvStats.audio : &recvStats.video;
	const uint32_t dlsr = rtcp->rb->dlsr;
	const uint32_t lastSr = rtcp->rb->lsr;
	const uint32_t currTime = static_cast<uint32_t>(
	    (fluxrtc::time::uptimeMicros() - (isAudio ? sendStats.audioStartTime : sendStats.videoStartTime)) / 1000);
	const uint32_t currNtp =
	    static_cast<uint32_t>((fluxrtc::time::NtpTimestamp::millisToNtp(currTime) >> 16) & 0xffffffffu);
	const double fractionLost = static_cast<double>(rtcp->rb->fraction_lost) / 255.0;
	const uint32_t rtt = (currNtp - lastSr - dlsr) * 1000 / 65536;

	if (fractionLost > -1.0) {
		stats->fractionLost = fractionLost;
	}

	stats->totalRtt += rtt;
	stats->rtt = rtt > 0 ? rtt : 1;
	stats->reportsReceived++;
	return Flux_Ok;
}
