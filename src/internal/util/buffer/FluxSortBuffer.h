//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef SRC_FLUXUTIL_BUFFER2_FLUXSORTBUFFER_H_
#define SRC_FLUXUTIL_BUFFER2_FLUXSORTBUFFER_H_

#include <internal/util/fluxtype.h>
#include <internal/util/fluxavinfo.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

class FluxSortBuffer {
public:
	explicit FluxSortBuffer(int32_t cacheNum = 3);
	~FluxSortBuffer() = default;

	FluxSortBuffer(const FluxSortBuffer&) = delete;
	FluxSortBuffer& operator=(const FluxSortBuffer&) = delete;
	FluxSortBuffer(FluxSortBuffer&&) = delete;
	FluxSortBuffer& operator=(FluxSortBuffer&&) = delete;

	void initFrames(int32_t capacity, int32_t unitSize);
	void putFrame(int64_t pts, const FluxFrame* frame);
	void removeFirst();
	[[nodiscard]] FluxFrame* currentFrame() noexcept;
	[[nodiscard]] size_t size() const noexcept { return active_.size(); }

private:
	struct Slot {
		int64_t pts = 0;
		FluxFrame frame{};
		std::vector<uint8_t> storage;
	};

	size_t capacity_ = 5;
	size_t cacheNum_ = 3;
	size_t unitSize_ = 0;
	int64_t lastPts_ = 0;
	bool hasPopped_ = false;
	std::vector<std::unique_ptr<Slot>> active_;
	std::vector<std::unique_ptr<Slot>> pool_;
};

#endif /* SRC_FLUXUTIL_BUFFER2_FLUXSORTBUFFER_H_ */
