//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXRTC_FLUXRTCTWCC_H_
#define SRC_FLUXRTC_FLUXRTCTWCC_H_

#include <internal/util/fluxtype.h>
#include <rtp/FluxRtcp.h>

#include <cstdint>

struct FluxTwccPacket {
	uint16_t sn = 0;
	uint16_t packetSize = 0;
	uint32_t isUse = 0;
	uint64_t localTs = 0;
	uint64_t remoteTs = 0;
};

struct FluxTwccSession {
	uint16_t lastReportedSn = 0;
	uint16_t sn = 0;
	uint64_t packetCount = 0;
	uint64_t lastLocalTs = 0;
	FluxTwccPacket twccPackets[FLUX_RTC_RECV_BUFFER_COUNT]{};
};

class FluxRtcTwcc {
public:
	FluxRtcTwcc() = default;
	~FluxRtcTwcc() = default;

	void insertLocal(uint16_t sn);
	void insertRemote(uint16_t sn, int64_t ts);
	int32_t decode(FluxRtcpCommon* comm);

	FluxTwccSession session{};
};

#endif /* SRC_FLUXRTC_FLUXRTCTWCC_H_ */
