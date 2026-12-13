//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <rtp/FluxReceiveNackBuffer.h>
#include <rtp/FluxRtcpNack.h>

#include <cstddef>
#include <cstdint>
#include <vector>

struct FluxNackOption {
	int32_t maxReqCount = 10;
	int64_t maxAliveTime = 0;
	int64_t firstNackInterval = 0;
	int64_t nackInterval = 0;
	int64_t maxNackInterval = 0;
	int64_t minNackInterval = 0;
	int64_t nackCheckInterval = 0;
};

struct FluxRtpNackInfo {
	uint16_t sn = 0;
	int64_t generateTime = 0;
	int64_t preReqNackTime = 0;
	int32_t reqNackCount = 0;
};

class FluxRtpRecvNack {
public:
	FluxRtpRecvNack() = default;
	FluxRtpRecvNack(FluxReceiveNackBuffer* rtp, size_t queueSize);
	~FluxRtpRecvNack();

	FluxRtpRecvNack(const FluxRtpRecvNack&) = delete;
	FluxRtpRecvNack& operator=(const FluxRtpRecvNack&) = delete;

	void init(FluxReceiveNackBuffer* rtp, size_t queueSize);
	void initRtcpNack(uint32_t ssrc);
	void insert(uint16_t first, uint16_t last);
	void remove(uint16_t seq);
	FluxRtpNackInfo* find(uint16_t seq);
	void updateRtt(int32_t rttMs);
	void checkQueueSize();
	[[nodiscard]] bool isEmpty() const noexcept { return queue.empty(); }
	void collectNackSeqs(FluxRtcpNack* nack, uint32_t& timeoutNacks);

	int32_t rtt = 0;
	int64_t preCheckTime = 0;
	size_t maxQueueSize = 0;
	FluxReceiveNackBuffer* rtp = nullptr;
	FluxNackOption opts{};
	FluxRtcpCommon rtcp{};
	std::vector<FluxRtpNackInfo> queue;

private:
	void insertSingle(uint16_t seq);
};
