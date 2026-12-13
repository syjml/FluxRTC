//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>

#include <cstdint>
#include <vector>

class FluxReceiveNackBuffer {
public:
	FluxReceiveNackBuffer() = default;
	explicit FluxReceiveNackBuffer(int32_t capacity);
	~FluxReceiveNackBuffer() = default;

	FluxReceiveNackBuffer(const FluxReceiveNackBuffer&) = delete;
	FluxReceiveNackBuffer& operator=(const FluxReceiveNackBuffer&) = delete;

	void init(int32_t capacity);
	void destroy() noexcept;

	[[nodiscard]] bool empty() const noexcept { return begin == end; }
	[[nodiscard]] int32_t size() const noexcept;
	void advanceTo(uint16_t seq) noexcept { begin = seq; }
	void set(uint16_t at, uint16_t pkt);
	void remove(uint16_t at);
	[[nodiscard]] int32_t at(uint16_t seq) const;
	[[nodiscard]] uint32_t extendedHighestSequence() const noexcept;

	int32_t update(uint16_t seq);
	int32_t update(uint16_t seq, uint16_t& nackFirst, uint16_t& nackLast);

	void clearHistory(uint16_t seq);
	void clearAllHistory();
	void notifyNackListFull();
	void notifyDropSeq(uint16_t seq);

	uint16_t begin = 0;
	uint16_t end = 0;
	uint16_t capacity = 0;
	bool initialized = false;
	uint64_t seqFlipBacks = 0;

private:
	std::vector<int32_t> queue_;
};
