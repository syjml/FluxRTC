//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <rtp/FluxRtpBuffer.h>

FluxRtpBuffer::FluxRtpBuffer(int32_t count, int32_t unitSize) {
	init(count, unitSize);
}

void FluxRtpBuffer::init(int32_t count, int32_t unitSize) {
	if (count <= 0 || unitSize <= 0) {
		destroy();
		return;
	}
	bufLen_ = count;
	unitSize_ = unitSize;
	index_ = 0;
	buffer_.assign(static_cast<size_t>(count) * static_cast<size_t>(unitSize), 0);
}

void FluxRtpBuffer::destroy() noexcept {
	buffer_.clear();
	buffer_.shrink_to_fit();
	bufLen_ = 0;
	unitSize_ = 0;
	index_ = 0;
}

char* FluxRtpBuffer::allocate() {
	if (buffer_.empty() || bufLen_ <= 0 || unitSize_ <= 0) {
		return nullptr;
	}
	++index_;
	if (index_ >= bufLen_) {
		index_ = 0;
	}
	return buffer_.data() + static_cast<size_t>(unitSize_) * static_cast<size_t>(index_);
}
