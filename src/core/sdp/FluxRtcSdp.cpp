//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <sdp/FluxRtcSdp.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxString.h>

#include <string>
#include <string_view>

namespace {

constexpr std::string_view kCRLF = "\r\n";

int32_t parseOrigin(FluxSdp& sdp, std::string_view content) {
	const auto tokens = fluxrtc::str::splitAny(content, " ");
	if (tokens.size() < 6) {
		return 1;
	}
	sdp.username = tokens[0];
	sdp.session_id = tokens[1];
	sdp.session_version = tokens[2];
	sdp.nettype = tokens[3];
	sdp.addrtype = tokens[4];
	sdp.unicast_address = tokens[5];
	return Flux_Ok;
}

int32_t parseTiming(FluxSdp& sdp, std::string_view content) {
	const auto tokens = fluxrtc::str::splitAny(content, " ");
	if (tokens.size() < 2) {
		return 1;
	}
	sdp.start_time = fluxrtc::str::parseInt64(tokens[0]);
	sdp.end_time = fluxrtc::str::parseInt64(tokens[1]);
	return Flux_Ok;
}

int32_t parseAttrGroup(FluxSdp& sdp, std::string_view value) {
	const auto tokens = fluxrtc::str::splitAny(value, " ");
	if (tokens.empty()) {
		return 1;
	}
	sdp.group_policy = tokens[0];
	for (size_t i = 1; i < tokens.size(); ++i) {
		sdp.groups.push_back(tokens[i]);
	}
	return Flux_Ok;
}

int32_t parseMediaDescription(FluxSdp& sdp, std::string_view content) {
	const auto tokens = fluxrtc::str::splitAny(content, " ");
	if (tokens.size() < 4) {
		return fluxrtc::log::errorCode(1, "rtcsdp_parse_media_description error content=%.*s",
		                               static_cast<int>(content.size()), content.data());
	}

	FluxMediaDesc& desc = sdp.media_descs.emplace_back();
	desc.type = tokens[0];
	desc.port = static_cast<int32_t>(fluxrtc::str::parseInt64(tokens[1]));
	desc.protos = tokens[2];
	desc.payload_types.reserve(tokens.size() - 3);
	for (size_t i = 3; i < tokens.size(); ++i) {
		FluxMediaPayloadType& pt = desc.payload_types.emplace_back();
		pt.payload_type = static_cast<int32_t>(fluxrtc::str::parseInt64(tokens[i]));
	}

	sdp.in_media_session = true;
	return Flux_Ok;
}

int32_t parseSessionAttribute(FluxSdp& sdp, std::string_view content) {
	if (content.starts_with("ice-lite")) {
		sdp.iceMode = FluxIceModeLite;
		return Flux_Ok;
	}

	const size_t colon = content.find(':');
	const std::string_view attribute = (colon == std::string_view::npos) ? std::string_view{} : content.substr(0, colon);
	const std::string_view value = (colon == std::string_view::npos) ? std::string_view{} : content.substr(colon + 1);

	if (attribute == "group") {
		return parseAttrGroup(sdp, value);
	}
	if (attribute == "msid-semantic") {
		const auto tokens = fluxrtc::str::splitAny(value, " ");
		if (!tokens.empty()) {
			sdp.msid_semantic = tokens[0];
			for (size_t i = 1; i < tokens.size(); ++i) {
				sdp.msids.push_back(tokens[i]);
			}
		}
		return Flux_Ok;
	}
	return sdp.session_info.parseAttribute(attribute, value);
}

int32_t parseLine(FluxSdp& sdp, std::string_view line) {
	const std::string_view content = line.substr(2);
	switch (line[0]) {
		case 'o':
			return parseOrigin(sdp, content);
		case 'v':
			sdp.version = content.empty() ? "0" : std::string(content);
			return Flux_Ok;
		case 's':
			sdp.session_name = std::string(content);
			return Flux_Ok;
		case 't':
			return parseTiming(sdp, content);
		case 'a':
			if (sdp.in_media_session && !sdp.media_descs.empty()) {
				return sdp.media_descs.back().parseLine(line);
			}
			return parseSessionAttribute(sdp, content);
		case 'm':
			return parseMediaDescription(sdp, content);
		case 'c':
			return Flux_Ok;
		default:
			fluxrtc::log::trace("ignore sdp line=%.*s", static_cast<int>(line.size()), line.data());
			return Flux_Ok;
	}
}

} // namespace

FluxMediaDesc* FluxSdp::findMediaDesc(std::string_view type) {
	for (auto& desc : media_descs) {
		if (desc.type == type) {
			return &desc;
		}
	}
	return nullptr;
}

int32_t FluxSdp::updateMsid(std::string_view id) {
	msids.clear();
	msids.emplace_back(id);
	for (auto& desc : media_descs) {
		if (int32_t err = desc.updateMsid(id); err != Flux_Ok) {
			fluxrtc::log::trace("\ndesc %s update msid %.*s",
			                    desc.mid.c_str(), static_cast<int>(id.size()), id.data());
			return err;
		}
	}
	return Flux_Ok;
}

int32_t FluxSdp::encode(fluxrtc::ByteBuffer& os) const {
	std::string out;
	out.reserve(512);

	out += "v=";
	out += version;
	out += kCRLF;

	out += "o=";
	out += username;
	out += ' ';
	out += session_id;
	out += ' ';
	out += session_version;
	out += ' ';
	out += nettype;
	out += ' ';
	out += addrtype;
	out += ' ';
	out += unicast_address;
	out += kCRLF;

	out += "s=";
	out += session_name;
	out += kCRLF;

	out += "t=";
	out += std::to_string(start_time);
	out += ' ';
	out += std::to_string(end_time);
	out += kCRLF;

	if (iceMode == FluxIceModeLite) {
		out += "a=ice-lite";
		out += kCRLF;
	}

	if (!group_policy.empty() || !groups.empty()) {
		out += "a=group:";
		out += group_policy;
		for (const std::string& grp : groups) {
			out += ' ';
			out += grp;
		}
		out += kCRLF;
	}

	out += "a=msid-semantic: ";
	out += msid_semantic;
	for (const std::string& msid : msids) {
		out += ' ';
		out += msid;
	}
	out += kCRLF;

	os.writeBytes(out.data(), static_cast<int32_t>(out.size()));

	if (int32_t err = session_info.encode(os, iceMode); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode session info failed");
	}

	for (const auto& desc : media_descs) {
		if (int32_t err = desc.encode(os); err != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "encode media description failed");
		}
	}

	return Flux_Ok;
}

int32_t FluxSdp::parse(std::string_view sdpStr) {
	auto lines = fluxrtc::str::splitAny(sdpStr, "\n");
	iceMode = FluxIceModeFull;

	for (std::string& line : lines) {
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		if (line.size() < 2 || line[1] != '=') {
			return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE, "invalid sdp line=%s", line.c_str());
		}
		if (int32_t err = parseLine(*this, line); err != Flux_Ok) {
			return fluxrtc::log::errorCode(1, "parse sdp line failed:%s", line.c_str());
		}
	}

	for (auto& mediaDesc : media_descs) {
		for (auto& ssrcInfo : mediaDesc.ssrc_infos) {
			if (ssrcInfo.msid.empty()) ssrcInfo.msid = mediaDesc.msid;
			if (ssrcInfo.msid_tracker.empty()) ssrcInfo.msid_tracker = mediaDesc.msid_tracker;
			if (ssrcInfo.mslabel.empty()) ssrcInfo.mslabel = mediaDesc.msid;
			if (ssrcInfo.label.empty()) ssrcInfo.label = mediaDesc.msid_tracker;
		}
	}

	return Flux_Ok;
}
