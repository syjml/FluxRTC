//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <sdp/FluxMediaPayloadType.h>

#include <string>

namespace {
constexpr std::string_view kCRLF = "\r\n";
} // namespace

int32_t FluxMediaPayloadType::encode(fluxrtc::ByteBuffer& os) const {
	const std::string ptStr = std::to_string(payload_type);

	std::string out;
	out.reserve(128);
	out += "a=rtpmap:";
	out += ptStr;
	out += ' ';
	out += encoding_name;
	out += '/';
	out += std::to_string(clock_rate);
	if (!encoding_param.empty()) {
		out += '/';
		out += encoding_param;
	}
	out += kCRLF;

	for (const std::string& fb : rtcp_fb) {
		out += "a=rtcp-fb:";
		out += ptStr;
		out += ' ';
		out += fb;
		out += kCRLF;
	}

	if (!format_specific_param.empty()) {
		out += "a=fmtp:";
		out += ptStr;
		out += ' ';
		out += format_specific_param;
		out += kCRLF;
	}

	os.writeBytes(out.data(), static_cast<int32_t>(out.size()));
	return Flux_Ok;
}
