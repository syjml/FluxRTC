//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxReceiveNackBuffer.h>

#include <internal/util/sys/FluxMath.h>

#include <algorithm>

FluxReceiveNackBuffer::FluxReceiveNackBuffer(int32_t cap) {
	init(cap);
}

void FluxReceiveNackBuffer::init(int32_t cap) {
	seqFlipBacks = 0;
	begin = 0;
	end = 0;
	capacity = static_cast<uint16_t>(cap);
	initialized = false;
	queue_.assign(capacity, 0);
}

void FluxReceiveNackBuffer::destroy() noexcept {
	queue_.clear();
	queue_.shrink_to_fit();
	capacity = 0;
	begin = 0;
	end = 0;
	initialized = false;
	seqFlipBacks = 0;
}

int32_t FluxReceiveNackBuffer::size() const noexcept {
	return fluxrtc::math::rtpSeqDistance(begin, end);
}

void FluxReceiveNackBuffer::set(uint16_t atSeq, uint16_t pkt) {
	if (capacity == 0 || queue_.empty()) {
		return;
	}
	queue_[atSeq % capacity] = pkt;
}

void FluxReceiveNackBuffer::remove(uint16_t atSeq) {
	if (capacity == 0 || queue_.empty()) {
		return;
	}
	queue_[atSeq % capacity] = -1;
}

int32_t FluxReceiveNackBuffer::at(uint16_t seq) const {
	if (capacity == 0 || queue_.empty()) {
		return -1;
	}
	return queue_[seq % capacity];
}

uint32_t FluxReceiveNackBuffer::extendedHighestSequence() const noexcept {
	return static_cast<uint32_t>(seqFlipBacks * 65536ULL + end - 1);
}

int32_t FluxReceiveNackBuffer::update(uint16_t seq) {
	if (!initialized) {
		initialized = true;
		begin = seq;
		end = static_cast<uint16_t>(seq + 1);
		return Flux_Ok;
	}

	if (fluxrtc::math::rtpSeqDistance(end, seq) >= 0) {
		if (seq < end) {
			++seqFlipBacks;
		}
		end = static_cast<uint16_t>(seq + 1);
		return Flux_Ok;
	}

	if (fluxrtc::math::rtpSeqDistance(seq, begin) > 0) {
		begin = seq;
		return ERROR_RTC_NACK_BUFFER;
	}

	return ERROR_RTC_NACK_BUFFER;
}

int32_t FluxReceiveNackBuffer::update(uint16_t seq, uint16_t& nackFirst, uint16_t& nackLast) {
	if (!initialized) {
		initialized = true;
		begin = seq;
		end = static_cast<uint16_t>(seq + 1);
		return Flux_Ok;
	}

	if (fluxrtc::math::rtpSeqDistance(end, seq) >= 0) {
		nackFirst = end;
		nackLast = seq;
		if (seq < end) {
			++seqFlipBacks;
		}
		end = static_cast<uint16_t>(seq + 1);
		return Flux_Ok;
	}

	if (fluxrtc::math::rtpSeqDistance(seq, begin) > 0) {
		nackFirst = seq;
		nackLast = begin;
		begin = seq;
		return ERROR_RTC_NACK_BUFFER;
	}

	return ERROR_RTC_NACK_BUFFER;
}

void FluxReceiveNackBuffer::clearHistory(uint16_t seq) {
	for (int32_t& slot : queue_) {
		if (slot < seq) {
			slot = -1;
		}
	}
}

void FluxReceiveNackBuffer::clearAllHistory() {
	std::fill(queue_.begin(), queue_.end(), -1);
}

void FluxReceiveNackBuffer::notifyNackListFull() {
	clearAllHistory();
	begin = 0;
	end = 0;
	initialized = false;
}

void FluxReceiveNackBuffer::notifyDropSeq(uint16_t seq) {
	remove(seq);
	advanceTo(static_cast<uint16_t>(seq + 1));
}
