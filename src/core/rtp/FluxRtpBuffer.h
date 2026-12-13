//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>

#include <cstdint>
#include <vector>

class FluxRtpBuffer {
public:
	FluxRtpBuffer() = default;
	FluxRtpBuffer(int32_t count, int32_t unitSize);
	~FluxRtpBuffer() = default;

	FluxRtpBuffer(const FluxRtpBuffer&) = delete;
	FluxRtpBuffer& operator=(const FluxRtpBuffer&) = delete;

	void init(int32_t count, int32_t unitSize);
	void destroy() noexcept;
	char* allocate();

private:
	std::vector<char> buffer_;
	int32_t bufLen_ = 0;
	int32_t unitSize_ = 0;
	int32_t index_ = 0;
};
