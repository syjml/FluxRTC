//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/fluxtype.h>

#include <cstdint>
#include <string>
#include <vector>

struct FluxSSRCGroup {
	std::vector<uint32_t> groups;
	std::string semantic;

	int32_t encode(fluxrtc::ByteBuffer& os) const;
};

struct FluxSSRCInfo {
	uint32_t ssrc = 0;
	std::string cname;
	std::string msid;
	std::string msid_tracker;
	std::string mslabel;
	std::string label;

	int32_t encode(fluxrtc::ByteBuffer& os) const;
};
