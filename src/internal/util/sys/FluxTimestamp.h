//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUXUTIL_SYS_FLUXTIMESTAMP_H_
#define INCLUDE_FLUXUTIL_SYS_FLUXTIMESTAMP_H_

#include <internal/util/fluxtype.h>

#include <cstdint>

class FluxTimestamp {
public:
	FluxTimestamp() = default;
	~FluxTimestamp() = default;

	void initAudioTime() noexcept;
	void setAudioSample(uint32_t sample) noexcept;
	void initVideoTime() noexcept;
	void setAudioTime() noexcept;
	void setVideoTime(uint64_t ts) noexcept;

	[[nodiscard]] uint64_t videoTimestamp() const noexcept;
	[[nodiscard]] uint64_t audioTimestamp() const noexcept;

private:
	uint64_t atime_ = 0;
	uint64_t unitAudioTime_ = 0;
	uint64_t baseTimestamp_ = 0;
	uint64_t preTimestamp_ = 0;
	uint64_t curVideoTimestamp_ = 0;
};

#endif /* INCLUDE_FLUXUTIL_SYS_FLUXTIMESTAMP_H_ */
