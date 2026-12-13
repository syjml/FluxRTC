//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <sdp/FluxMediaDesc.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxString.h>

#include <string>
#include <string_view>

namespace {

constexpr std::string_view kCRLF = "\r\n";

void writeStringView(fluxrtc::ByteBuffer& os, std::string_view sv) {
	if (!sv.empty()) {
		os.writeBytes(sv.data(), static_cast<int32_t>(sv.size()));
	}
}

int32_t parseAttrExtmap(FluxMediaDesc& desc, std::string_view value) {
	const size_t sp = value.find(' ');
	if (sp == std::string_view::npos) {
		return ERROR_RTC_SDP_DECODE;
	}
	const int32_t id = static_cast<int32_t>(fluxrtc::str::parseInt64(value.substr(0, sp)));
	for (const auto& existing : desc.extmaps) {
		if (existing.mapid == id) {
			return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE, "duplicate ext id: %d", id);
		}
	}
	desc.extmaps.push_back(FluxExtmap{id, std::string(value.substr(sp + 1))});
	return Flux_Ok;
}

int32_t parseAttrRtpmap(FluxMediaDesc& desc, std::string_view value) {
	const size_t sp = value.find(' ');
	if (sp == std::string_view::npos) {
		return ERROR_RTC_SDP_DECODE;
	}
	const int32_t pt = static_cast<int32_t>(fluxrtc::str::parseInt64(value.substr(0, sp)));
	FluxMediaPayloadType* payload = desc.findPayloadType(pt);
	if (payload == nullptr) {
		return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE,
		                               "can not find payload %d when parse rtpmap", pt);
	}

	const auto tokens = fluxrtc::str::splitAny(value.substr(sp + 1), "/");
	if (tokens.size() < 2) {
		return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE, "invalid rtpmap line=%.*s",
		                               static_cast<int>(value.size()), value.data());
	}

	payload->encoding_name = tokens[0];
	payload->clock_rate = static_cast<int32_t>(fluxrtc::str::parseInt64(tokens[1]));
	if (tokens.size() >= 3) {
		payload->encoding_param = tokens[2];
	}
	return Flux_Ok;
}

int32_t parseAttrRtcpFb(FluxMediaDesc& desc, std::string_view value) {
	const size_t sp = value.find(' ');
	if (sp == std::string_view::npos) {
		return ERROR_RTC_SDP_DECODE;
	}
	const int32_t pt = static_cast<int32_t>(fluxrtc::str::parseInt64(value.substr(0, sp)));
	FluxMediaPayloadType* payload = desc.findPayloadType(pt);
	if (payload == nullptr) {
		return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE,
		                               "can not find payload %d when parse rtcp-fb", pt);
	}
	payload->rtcp_fb.emplace_back(value.substr(sp + 1));
	return Flux_Ok;
}

int32_t parseAttrFmtp(FluxMediaDesc& desc, std::string_view value) {
	const size_t sp = value.find(' ');
	if (sp == std::string_view::npos || sp + 1 >= value.size()) {
		return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE,
		                               "can not find payload when parse fmtp");
	}
	const int32_t pt = static_cast<int32_t>(fluxrtc::str::parseInt64(value.substr(0, sp)));
	FluxMediaPayloadType* payload = desc.findPayloadType(pt);
	if (payload == nullptr) {
		return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE,
		                               "can not find payload %d when parse fmtp", pt);
	}
	payload->format_specific_param = std::string(value.substr(sp + 1));
	return Flux_Ok;
}

int32_t parseAttrMsid(FluxMediaDesc& desc, std::string_view value) {
	const auto tokens = fluxrtc::str::splitAny(value, " ");
	if (tokens.size() > 1) {
		desc.msid = tokens[0];
		desc.msid_tracker = tokens[1];
	}
	return Flux_Ok;
}

int32_t parseAttrSsrcGroup(FluxMediaDesc& desc, std::string_view value) {
	const auto tokens = fluxrtc::str::splitAny(value, " ");
	if (tokens.size() < 3) {
		return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE, "invalid ssrc-group line=%.*s",
		                               static_cast<int>(value.size()), value.data());
	}

	FluxSSRCGroup group;
	group.semantic = tokens[0];
	group.groups.reserve(tokens.size() - 1);
	for (size_t i = 1; i < tokens.size(); ++i) {
		group.groups.push_back(static_cast<uint32_t>(fluxrtc::str::parseInt64(tokens[i])));
	}
	desc.ssrc_groups.push_back(std::move(group));
	return Flux_Ok;
}

int32_t parseAttrSsrc(FluxMediaDesc& desc, std::string_view value) {
	const size_t sp = value.find(' ');
	if (sp == std::string_view::npos) {
		return ERROR_RTC_SDP_DECODE;
	}
	const uint32_t ssrc = static_cast<uint32_t>(fluxrtc::str::parseInt64(value.substr(0, sp)));
	const std::string_view attrPart = value.substr(sp + 1);
	const size_t colon = attrPart.find(':');
	if (colon == std::string_view::npos) {
		return Flux_Ok;
	}

	const std::string_view ssrcAttr = attrPart.substr(0, colon);
	const std::string_view ssrcVal = attrPart.substr(colon + 1);
	FluxSSRCInfo& info = desc.fetchOrCreateSsrcInfo(ssrc);

	if (ssrcAttr == "cname") {
		info.cname = std::string(ssrcVal);
		info.ssrc = ssrc;
	} else if (ssrcAttr == "msid") {
		const auto tokens = fluxrtc::str::splitAny(ssrcVal, " ");
		if (tokens.empty()) {
			return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE, "invalid ssrc line=%.*s",
			                               static_cast<int>(value.size()), value.data());
		}
		info.msid = (tokens.size() == 1) ? std::string(ssrcVal) : tokens[0];
		if (tokens.size() > 1) {
			info.msid_tracker = tokens[1];
		}
	} else if (ssrcAttr == "mslabel") {
		info.mslabel = std::string(ssrcVal);
	} else if (ssrcAttr == "label") {
		info.label = std::string(ssrcVal);
	}
	return Flux_Ok;
}

int32_t parseAttrCandidate(FluxMediaDesc& desc, std::string_view value) {
	FluxCandidate cand{};
	if (int32_t err = cand.parse(value, desc.familyType); err != Flux_Ok) {
		return err;
	}
	desc.candidates.push_back(cand);
	return Flux_Ok;
}

int32_t parseAttribute(FluxMediaDesc& desc, std::string_view content) {
	const size_t colon = content.find(':');
	const std::string_view attribute = (colon == std::string_view::npos) ? content : content.substr(0, colon);
	const std::string_view value = (colon == std::string_view::npos) ? std::string_view{} : content.substr(colon + 1);

	if (attribute == "extmap") {
		return parseAttrExtmap(desc, value);
	}
	if (attribute == "rtpmap") {
		return parseAttrRtpmap(desc, value);
	}
	if (attribute == "rtcp") {
		return Flux_Ok;
	}
	if (attribute == "rtcp-fb") {
		return parseAttrRtcpFb(desc, value);
	}
	if (attribute == "fmtp") {
		return parseAttrFmtp(desc, value);
	}
	if (attribute == "mid") {
		desc.mid = std::string(value);
		return Flux_Ok;
	}
	if (attribute == "msid") {
		return parseAttrMsid(desc, value);
	}
	if (attribute == "ssrc") {
		return parseAttrSsrc(desc, value);
	}
	if (attribute == "ssrc-group") {
		return parseAttrSsrcGroup(desc, value);
	}
	if (attribute == "candidate") {
		return parseAttrCandidate(desc, value);
	}
	if (attribute == "rtcp-mux") {
		desc.rtcp_mux = fluxtrue;
		return Flux_Ok;
	}
	if (attribute == "rtcp-rsize") {
		desc.rtcp_rsize = fluxtrue;
		return Flux_Ok;
	}
	if (attribute.starts_with("recvonly")) {
		desc.recvonly = fluxtrue;
		return Flux_Ok;
	}
	if (attribute.starts_with("sendonly")) {
		desc.sendonly = fluxtrue;
		return Flux_Ok;
	}
	if (attribute.starts_with("sendrecv")) {
		desc.sendrecv = fluxtrue;
		return Flux_Ok;
	}
	if (attribute.starts_with("inactive")) {
		desc.inactive = fluxtrue;
		return Flux_Ok;
	}
	return desc.session_info.parseAttribute(attribute, value);
}

} // namespace

int32_t FluxSessionInfo::encode(fluxrtc::ByteBuffer& os, FluxIceMode iceMode) const {
	std::string out;
	out.reserve(256);

	if (!ice_ufrag.empty()) {
		out += "a=ice-ufrag:";
		out += ice_ufrag;
		out += kCRLF;
	}
	if (!ice_pwd.empty()) {
		out += "a=ice-pwd:";
		out += ice_pwd;
		out += kCRLF;
	}
	if (iceMode == FluxIceModeFull && !ice_options.empty()) {
		out += "a=ice-options:";
		out += ice_options;
		out += kCRLF;
	}
	if (!fingerprint_algo.empty() && !fingerprint.empty()) {
		out += "a=fingerprint:";
		out += fingerprint_algo;
		out += ' ';
		out += fingerprint;
		out += kCRLF;
	}
	if (!setup.empty()) {
		out += "a=setup:";
		out += setup;
		out += kCRLF;
	}

	writeStringView(os, out);
	return Flux_Ok;
}

int32_t FluxSessionInfo::parseAttribute(std::string_view attribute, std::string_view value) {
	if (attribute == "ice-ufrag") {
		if (ice_ufrag.empty()) ice_ufrag = std::string(value);
	} else if (attribute == "ice-pwd") {
		if (ice_pwd.empty()) ice_pwd = std::string(value);
	} else if (attribute == "ice-options") {
		if (ice_options.empty()) ice_options = std::string(value);
	} else if (attribute == "fingerprint") {
		if (fingerprint_algo.empty()) {
			const size_t sp = value.find(' ');
			if (sp != std::string_view::npos) {
				fingerprint_algo = std::string(value.substr(0, sp));
				fingerprint = std::string(value.substr(sp + 1));
			}
		}
	} else if (attribute == "setup") {
		if (setup.empty()) setup = std::string(value);
	}
	return Flux_Ok;
}

int32_t FluxMediaDesc::encode(fluxrtc::ByteBuffer& os) const {
	std::string header;
	header.reserve(256);
	header += "m=";
	header += type;
	header += ' ';
	header += std::to_string(port);
	header += ' ';
	header += protos;
	for (const auto& pt : payload_types) {
		header += ' ';
		header += std::to_string(pt.payload_type);
	}
	header += kCRLF;

	if (familyType == Flux_IpFamilyType_IPV4) {
		header += "c=IN IP4 0.0.0.0";
	} else {
		header += "c=IN IP6 0:0:0:0:0:0:0:0";
	}
	header += kCRLF;
	writeStringView(os, header);

	if (int32_t err = session_info.encode(os, iceMode); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode session info failed");
	}

	std::string attrs;
	attrs.reserve(256);
	attrs += "a=mid:";
	attrs += mid;
	attrs += kCRLF;

	if (!msid.empty()) {
		attrs += "a=msid:";
		attrs += msid;
		if (!msid_tracker.empty()) {
			attrs += ' ';
			attrs += msid_tracker;
		}
		attrs += kCRLF;
	}

	for (const auto& ext : extmaps) {
		attrs += "a=extmap:";
		attrs += std::to_string(ext.mapid);
		attrs += ' ';
		attrs += ext.extmap;
		attrs += kCRLF;
	}

	if (sendonly) { attrs += "a=sendonly"; attrs += kCRLF; }
	if (recvonly) { attrs += "a=recvonly"; attrs += kCRLF; }
	if (sendrecv) { attrs += "a=sendrecv"; attrs += kCRLF; }
	if (inactive) { attrs += "a=inactive"; attrs += kCRLF; }
	if (rtcp_mux) { attrs += "a=rtcp-mux"; attrs += kCRLF; }
	if (rtcp_rsize) { attrs += "a=rtcp-rsize"; attrs += kCRLF; }
	writeStringView(os, attrs);

	for (const auto& pt : payload_types) {
		if (int32_t err = pt.encode(os); err != Flux_Ok) {
			return fluxrtc::log::errorCode(1, "encode media payload failed");
		}
	}

	for (const auto& info : ssrc_infos) {
		if (int32_t err = info.encode(os); err != Flux_Ok) {
			return fluxrtc::log::errorCode(1, "encode ssrc failed");
		}
	}

	if (sctp_port) {
		writeStringView(os, "a=sctp-port:5000\r\n");
	}

	int32_t foundation = 0;
	for (const auto& cand : candidates) {
		cand.toBuffer(foundation++, os);
	}

	return Flux_Ok;
}

int32_t FluxMediaDesc::updateMsid(std::string_view id) {
	for (auto& info : ssrc_infos) {
		info.msid = std::string(id);
		info.mslabel = std::string(id);
	}
	return Flux_Ok;
}

int32_t FluxMediaDesc::parseLine(std::string_view line) {
	if (line.size() < 2) {
		return Flux_Ok;
	}
	const std::string_view content = line.substr(2);
	switch (line[0]) {
		case 'a':
			return parseAttribute(*this, content);
		case 'c':
			return Flux_Ok;
		default:
			fluxrtc::log::trace("ignore media line=%.*s", static_cast<int>(line.size()), line.data());
			return Flux_Ok;
	}
}

FluxMediaPayloadType* FluxMediaDesc::findPayloadType(int32_t payloadType) {
	for (auto& pt : payload_types) {
		if (pt.payload_type == payloadType) {
			return &pt;
		}
	}
	return nullptr;
}

bool FluxMediaDesc::hasEncodingName(std::string_view encodingName) const {
	for (const auto& pt : payload_types) {
		if (fluxrtc::str::equalsIgnoreCase(pt.encoding_name, encodingName)) {
			return true;
		}
	}
	return false;
}

FluxSSRCInfo& FluxMediaDesc::fetchOrCreateSsrcInfo(uint32_t ssrc) {
	for (auto& info : ssrc_infos) {
		if (info.ssrc == ssrc) {
			return info;
		}
	}
	FluxSSRCInfo& added = ssrc_infos.emplace_back();
	added.ssrc = ssrc;
	return added;
}
