//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/util/buffer/FluxSortBuffer.h>

#include <algorithm>
#include <cstring>

FluxSortBuffer::FluxSortBuffer(int32_t cacheNum)
    : cacheNum_(cacheNum > 0 ? static_cast<size_t>(cacheNum) : 0) {}

void FluxSortBuffer::initFrames(int32_t capacity, int32_t unitSize) {
	if (capacity <= 0 || unitSize <= 0) {
		return;
	}
	capacity_ = static_cast<size_t>(capacity);
	unitSize_ = static_cast<size_t>(unitSize);
	active_.clear();
	active_.reserve(capacity_);
	pool_.clear();
	pool_.reserve(capacity_);
	hasPopped_ = false;
	lastPts_ = 0;

	for (size_t i = 0; i < capacity_; ++i) {
		auto slot = std::make_unique<Slot>();
		slot->storage.resize(unitSize_);
		slot->frame.payload = slot->storage.data();
		pool_.push_back(std::move(slot));
	}
}

void FluxSortBuffer::putFrame(int64_t pts, const FluxFrame* frame) {
	if (frame == nullptr || active_.size() >= capacity_) {
		return;
	}
	if (hasPopped_ && pts <= lastPts_) {
		return;
	}

	auto it = std::lower_bound(
	    active_.begin(), active_.end(), pts,
	    [](const std::unique_ptr<Slot>& slot, int64_t targetPts) { return slot->pts < targetPts; });
	if (it != active_.end() && (*it)->pts == pts) {
		// Duplicate timestamp: ignore.
		return;
	}

	std::unique_ptr<Slot> slot;
	if (!pool_.empty()) {
		slot = std::move(pool_.back());
		pool_.pop_back();
	} else {
		slot = std::make_unique<Slot>();
	}

	slot->pts = pts;
	slot->frame.mediaType = frame->mediaType;
	slot->frame.uid = frame->uid;
	slot->frame.frametype = frame->frametype;
	slot->frame.nb = frame->nb;
	slot->frame.pts = frame->pts;
	slot->frame.dts = frame->dts;

	const size_t bytes = frame->nb > 0 ? static_cast<size_t>(frame->nb) : 0;
	if (bytes > slot->storage.size()) {
		slot->storage.resize(bytes);
	}
	if (bytes > 0 && frame->payload != nullptr) {
		std::memcpy(slot->storage.data(), frame->payload, bytes);
	}
	slot->frame.payload = slot->storage.data();

	active_.insert(it, std::move(slot));
}

void FluxSortBuffer::removeFirst() {
	if (active_.size() <= cacheNum_ || active_.empty()) {
		return;
	}

	auto slot = std::move(active_.front());
	active_.erase(active_.begin());
	lastPts_ = slot->pts;
	hasPopped_ = true;
	pool_.push_back(std::move(slot));
}

FluxFrame* FluxSortBuffer::currentFrame() noexcept {
	if (active_.size() <= cacheNum_ || active_.empty()) {
		return nullptr;
	}
	return &active_.front()->frame;
}
