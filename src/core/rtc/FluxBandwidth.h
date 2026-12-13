//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef SRC_FLUXRTC_FLUXBANDWIDTH_H_
#define SRC_FLUXRTC_FLUXBANDWIDTH_H_

#include <rtc/FluxRtcTwcc.h>
#include <rtc/FluxRtcStats.h>
#include <internal/util/fluxavinfo.h>

#include <cstdint>

#define Flux_LostRate_defaultCount 5

typedef enum {
	FluxLowLostRate,
	FluxHighLostRate
} FluxLostRateState;

struct FluxBandwidthSession {
	int32_t hightLostCount = 0;
	int32_t lowLostCount = 0;
	int32_t lastCheckSn = 0;
	int32_t preCheckSn = 0;
	int32_t lossPacketCount = 0;

	double lostRate = 0.0;

	FluxLostRateState lostRateState = FluxLowLostRate;
	FluxLostRateState preLostRateState = FluxLowLostRate;
};

class FluxBandwidth {
public:
	FluxBandwidth() = default;
	~FluxBandwidth() = default;

	int32_t estimate(FluxTwccSession* twcc);
	int32_t checkByTwcc(FluxTwccSession* twcc);
	int32_t checkBandWidth(FluxRtcStats* stats, FluxPeerInfo* peerInfo,
	                       FluxPeerCallback* peerCallback, uint32_t ssrc);

	FluxBandwidthSession session{};
};

#endif /* SRC_FLUXRTC_FLUXBANDWIDTH_H_ */
