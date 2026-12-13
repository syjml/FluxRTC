//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <rtc/FluxBandwidth.h>
#include <rtc/FluxRtcStats.h>

int32_t FluxBandwidth::checkBandWidth(FluxRtcStats* stats, FluxPeerInfo* peerInfo,
                                      FluxPeerCallback* peerCallback, uint32_t ssrc) {
	session.lostRate = 0.0;

	if (stats->recvStats.video.fractionLost < kDefaultHighLossThreshold &&
	    session.preLostRateState == FluxLowLostRate) {
		return Flux_Ok;
	}

	if (stats->recvStats.video.fractionLost > kDefaultHighLossThreshold) {
		session.hightLostCount++;
		session.lowLostCount = 0;
		if (session.hightLostCount >= Flux_LostRate_defaultCount) {
			session.lostRate = stats->recvStats.video.fractionLost;
			session.lostRateState = FluxHighLostRate;
		}
	} else {
		session.lowLostCount++;
		session.hightLostCount = 0;
		if (session.lowLostCount >= Flux_LostRate_defaultCount) {
			session.lostRate = stats->recvStats.video.fractionLost;
			session.lostRateState = FluxLowLostRate;
		}
	}

	if (session.preLostRateState == session.lostRateState) {
		return Flux_Ok;
	}

	if (session.lostRateState == FluxHighLostRate) {
		if (peerCallback->rtcCallback.sendRequest) {
			peerCallback->rtcCallback.sendRequest(peerInfo->uid, ssrc, Flux_Req_HighLostPacketRate);
		}
	} else if (session.lostRateState == FluxLowLostRate) {
		if (peerCallback->rtcCallback.sendRequest) {
			peerCallback->rtcCallback.sendRequest(peerInfo->uid, ssrc, Flux_Req_LowLostPacketRate);
		}
	}

	session.preLostRateState = session.lostRateState;
	return Flux_Ok;
}

int32_t FluxBandwidth::checkByTwcc(FluxTwccSession* /*twcc*/) {
	return Flux_Ok;
}

int32_t FluxBandwidth::estimate(FluxTwccSession* /*twcc*/) {
	return Flux_Ok;
}
