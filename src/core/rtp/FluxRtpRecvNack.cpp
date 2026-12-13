//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtpRecvNack.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxMath.h>
#include <internal/util/sys/FluxTime.h>

#include <algorithm>
#include <cstring>

FluxRtpRecvNack::FluxRtpRecvNack(FluxReceiveNackBuffer* rtpBuf, size_t queueSize) {
	init(rtpBuf, queueSize);
}

FluxRtpRecvNack::~FluxRtpRecvNack() = default;

void FluxRtpRecvNack::init(FluxReceiveNackBuffer* rtpBuf, size_t queueSize) {
	opts.maxReqCount = 10;
	opts.maxAliveTime = 1000 * FLUX_UTIME_MILLISECONDS;
	opts.firstNackInterval = 10 * FLUX_UTIME_MILLISECONDS;
	opts.nackInterval = 50 * FLUX_UTIME_MILLISECONDS;
	opts.maxNackInterval = 500 * FLUX_UTIME_MILLISECONDS;
	opts.minNackInterval = 15 * FLUX_UTIME_MILLISECONDS;
	opts.nackCheckInterval = 15 * FLUX_UTIME_MILLISECONDS;

	queue.clear();
	queue.reserve(100);

	maxQueueSize = queueSize;
	rtp = rtpBuf;
	preCheckTime = 0;
	rtt = 0;

	rtcp.destroy();
}

void FluxRtpRecvNack::initRtcpNack(uint32_t ssrc) {
	if (rtcp.nack == nullptr) {
		fluxrtc::rtcp::initNack(rtcp, ssrc);
	}
}

void FluxRtpRecvNack::insertSingle(uint16_t seq) {
	FluxRtpNackInfo info{};
	info.sn = seq;
	info.generateTime = static_cast<int64_t>(fluxrtc::time::uptimeMicros());
	info.preReqNackTime = 0;
	info.reqNackCount = 0;

	if (queue.empty() || fluxrtc::math::rtpSeqDistance(queue.back().sn, seq) > 0) {
		queue.push_back(info);
		return;
	}

	auto it = std::lower_bound(
	    queue.begin(), queue.end(), seq,
	    [](const FluxRtpNackInfo& elem, uint16_t target) {
		    return fluxrtc::math::rtpSeqDistance(elem.sn, target) > 0;
	    });
	if (it != queue.end() && it->sn == seq) {
		return;
	}
	queue.insert(it, info);
}

void FluxRtpRecvNack::insert(uint16_t first, uint16_t last) {
	for (uint16_t s = first; s != last; ++s) {
		insertSingle(s);
	}
}

void FluxRtpRecvNack::remove(uint16_t seq) {
	for (auto it = queue.begin(); it != queue.end(); ++it) {
		if (it->sn == seq) {
			queue.erase(it);
			return;
		}
	}
}

FluxRtpNackInfo* FluxRtpRecvNack::find(uint16_t seq) {
	for (auto& entry : queue) {
		if (entry.sn == seq) {
			return &entry;
		}
	}
	return nullptr;
}

void FluxRtpRecvNack::checkQueueSize() {
	if (queue.size() >= maxQueueSize) {
		if (rtp != nullptr) {
			rtp->notifyNackListFull();
		}
		queue.clear();
	}
}

void FluxRtpRecvNack::collectNackSeqs(FluxRtcpNack* nack, uint32_t& timeoutNacks) {
	const int64_t now = static_cast<int64_t>(fluxrtc::time::uptimeMicros());
	if (now - preCheckTime < opts.nackCheckInterval) {
		return;
	}
	preCheckTime = now;

	for (auto it = queue.begin(); it != queue.end();) {
		const uint16_t seq = it->sn;
		const int64_t aliveTime = now - it->generateTime;

		if (aliveTime > opts.maxAliveTime || it->reqNackCount > opts.maxReqCount) {
			++timeoutNacks;
			if (rtp != nullptr) {
				rtp->notifyDropSeq(seq);
			}
			it = queue.erase(it);
			continue;
		}

		if (now - it->generateTime < opts.firstNackInterval) {
			break;
		}

		int64_t nackInterval = std::max(opts.minNackInterval, opts.nackInterval / 3);
		if (opts.nackInterval < 50 * FLUX_UTIME_MILLISECONDS) {
			nackInterval = std::max(opts.minNackInterval, opts.nackInterval);
		}

		if (now - it->preReqNackTime >= nackInterval) {
			++it->reqNackCount;
			it->preReqNackTime = now;
			nack->addSn(seq);
		}
		++it;
	}
}

void FluxRtpRecvNack::updateRtt(int32_t rttMs) {
	rtt = rttMs * FLUX_UTIME_MILLISECONDS;

	if (rtt > opts.nackInterval) {
		opts.nackInterval = static_cast<int64_t>(opts.nackInterval * 0.8 + rtt * 0.2);
	} else {
		opts.nackInterval = rtt;
	}

	opts.nackInterval = std::min(opts.nackInterval, opts.maxNackInterval);
}
