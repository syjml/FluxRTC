//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <sdp/FluxSSRCInfo.h>

#include <internal/util/sys/FluxLog.h>

#include <string>

namespace {
constexpr std::string_view kCRLF = "\r\n";
} // namespace

int32_t FluxSSRCInfo::encode(fluxrtc::ByteBuffer& os) const {
	if (ssrc == 0) {
		return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE, "invalid ssrc");
	}

	const std::string ssrcStr = std::to_string(ssrc);
	std::string out;
	out.reserve(160);

	out += "a=ssrc:";
	out += ssrcStr;
	out += " cname:";
	out += cname;
	out += kCRLF;

	if (!msid.empty()) {
		out += "a=ssrc:";
		out += ssrcStr;
		out += " msid:";
		out += msid;
		if (!msid_tracker.empty()) {
			out += ' ';
			out += msid_tracker;
		}
		out += kCRLF;
	}

	if (!mslabel.empty()) {
		out += "a=ssrc:";
		out += ssrcStr;
		out += " mslabel:";
		out += mslabel;
		out += kCRLF;
	}

	if (!label.empty()) {
		out += "a=ssrc:";
		out += ssrcStr;
		out += " label:";
		out += label;
		out += kCRLF;
	}

	os.writeBytes(out.data(), static_cast<int32_t>(out.size()));
	return Flux_Ok;
}

int32_t FluxSSRCGroup::encode(fluxrtc::ByteBuffer& os) const {
	if (semantic.empty()) {
		return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE, "invalid semantics");
	}
	if (groups.empty()) {
		return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE, "invalid ssrcs");
	}

	std::string out = "a=ssrc-group:" + semantic;
	for (uint32_t ssrc : groups) {
		out += ' ';
		out += std::to_string(ssrc);
	}
	os.writeBytes(out.data(), static_cast<int32_t>(out.size()));
	return Flux_Ok;
}
