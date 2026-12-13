//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <sdp/FluxSdp.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxSocket.h>
#include <internal/util/sys/FluxString.h>
#include <sdp/FluxMediaDesc.h>
#include <sdp/FluxRtcSdp.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace fluxrtc::sdp {

namespace {

constexpr size_t kSdpBufferLen = 1024 * 12;

void populateVideoPayloadType(FluxVideoCodec codec, FluxMediaPayloadType& videoType) {
	videoType.clock_rate = 90000;
	if (codec == Flux_VED_H264) {
		videoType.format_specific_param =
		    "level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01f";
	} else if (codec == Flux_VED_H265) {
		videoType.format_specific_param =
		    "level-id=93;profile-id=1;tier-flag=0;tx-mode=SRST";
	}
	videoType.rtcp_fb.emplace_back("transport-cc");
	videoType.rtcp_fb.emplace_back("nack");
	videoType.rtcp_fb.emplace_back("nack pli");
}

void addLocalCandidate(FluxRtcSession* session, FluxMediaDesc& mediaDesc,
                       const std::string& localIp, int32_t localport) {
	FluxCandidate& cand = mediaDesc.candidates.emplace_back();
	cand.socketProtocol = static_cast<FluxSocketProtocol>(session->context.peerInfo->rtc.rtcSocketProtocol);
	cand.address.set(const_cast<char*>(localIp.c_str()), static_cast<uint16_t>(localport),
	                 session->context.peerInfo->familyType, cand.socketProtocol);
	cand.candidateType = session->ice.session.candidateType;
}

void applyDirection(FluxMediaDesc& mediaDesc, FluxRtcDirection role) {
	if (role == FluxRecvonly) {
		mediaDesc.recvonly = fluxtrue;
	} else if (role == FluxSendonly) {
		mediaDesc.sendonly = fluxtrue;
	} else if (role == FluxSendrecv) {
		mediaDesc.sendrecv = fluxtrue;
	}
}

void populateAudioPayloadType(FluxRtcSession* session, FluxMediaPayloadType& audioType,
                              FluxAudioCodec audioCodec) {
	if (audioCodec == Flux_AED_OPUS) {
		audioType.encoding_name = "opus";
		audioType.clock_rate = 48000;
		audioType.encoding_param = "2";
		audioType.format_specific_param = "minptime=10";
		audioType.payload_type = session->context.opusPayloadType;
	} else if (audioCodec == Flux_AED_PCMU) {
		audioType.encoding_name = "PCMU";
		audioType.clock_rate = 8000;
		audioType.payload_type = session->context.pcmuPayloadType;
	} else if (audioCodec == Flux_AED_PCMA) {
		audioType.encoding_name = "PCMA";
		audioType.clock_rate = 8000;
		audioType.payload_type = session->context.pcmaPayloadType;
	}
}

std::string generateRandomUuidLike() {
	char p0[16]{}, p1[16]{}, p2[16]{}, p3[16]{}, p4[16]{};
	fluxrtc::str::fillRandomAlphaNum(p0, 8);
	fluxrtc::str::fillRandomAlphaNum(p1, 4);
	fluxrtc::str::fillRandomAlphaNum(p2, 4);
	fluxrtc::str::fillRandomAlphaNum(p3, 4);
	fluxrtc::str::fillRandomAlphaNum(p4, 12);
	char out[64]{};
	std::snprintf(out, sizeof(out), "%s-%s-%s-%s-%s", p0, p1, p2, p3, p4);
	return std::string(out);
}

bool isH264PayloadType(std::string_view fmtp) {
	return fmtp.find("packetization-mode=1") != std::string_view::npos &&
	       fmtp.find("profile-level-id=42e01f") != std::string_view::npos;
}

bool isH265PayloadType(std::string_view fmtp) {
	return fmtp.find("profile-id=1") != std::string_view::npos;
}

void resolveRemoteAudioCodec(FluxRtcSession* session, const FluxMediaDesc& desc) {
	if (!session->isControlled) {
		return;
	}
	for (const auto& pt : desc.payload_types) {
		if (fluxrtc::str::equalsIgnoreCase(pt.encoding_name, "OPUS")) {
			session->context.opusPayloadType = pt.payload_type;
		}
		if (fluxrtc::str::equalsIgnoreCase(pt.encoding_name, "PCMU")) {
			session->context.pcmuPayloadType = pt.payload_type;
		}
		if (fluxrtc::str::equalsIgnoreCase(pt.encoding_name, "PCMA")) {
			session->context.pcmaPayloadType = pt.payload_type;
		}
	}
	switch (session->context.audioEncodeCodec) {
		case Flux_AED_OPUS: session->context.audioPayloadType = session->context.opusPayloadType; break;
		case Flux_AED_PCMA: session->context.audioPayloadType = session->context.pcmaPayloadType; break;
		case Flux_AED_PCMU: session->context.audioPayloadType = session->context.pcmuPayloadType; break;
		default: break;
	}
}

} // namespace

int32_t genLocalSdpBuffer(FluxRtcSession* session, int32_t /*localport*/, char* dst,
                          FluxRtcDirection audioRole, FluxRtcDirection videoRole, FluxIceMode iceMode) {
	int32_t midNum = 0;

	FluxSdp localSdp;
	localSdp.iceMode = iceMode;
	localSdp.version = "0";
	localSdp.username = "FluxRTC";
	localSdp.session_id = std::to_string(reinterpret_cast<uintptr_t>(&localSdp));
	localSdp.session_version = "2";
	localSdp.nettype = "IN";
	localSdp.addrtype = (session->context.peerInfo->familyType == Flux_IpFamilyType_IPV4) ? "IP4" : "IP6";
	localSdp.unicast_address = "0.0.0.0";
	localSdp.session_name = "FluxRTCSession";
	localSdp.msid_semantic = "WMS";
	localSdp.msids.emplace_back("FluxRTCLiveStream");

	localSdp.media_descs.reserve(3);
	int32_t audioIdx = -1;
	int32_t videoIdx = -1;
	int32_t dataIdx = -1;

#if Flux_Enable_RTC_Audio
	if (session->context.enableAudioTrack) {
		audioIdx = static_cast<int32_t>(localSdp.media_descs.size());
		auto& desc = localSdp.media_descs.emplace_back();
		desc.familyType = session->context.peerInfo->familyType;
		desc.iceMode = localSdp.iceMode;
		desc.type = "audio";
		desc.port = 9;
		desc.protos = "UDP/TLS/RTP/SAVPF";
		desc.rtcp_mux = fluxtrue;
		desc.rtcp_rsize = fluxtrue;
		desc.mid = std::to_string(midNum++);
	}
#endif

#if Flux_Enable_RTC_Video
	if (session->context.enableVideoTrack) {
		videoIdx = static_cast<int32_t>(localSdp.media_descs.size());
		auto& desc = localSdp.media_descs.emplace_back();
		desc.familyType = session->context.peerInfo->familyType;
		desc.iceMode = localSdp.iceMode;
		desc.type = "video";
		desc.port = 9;
		desc.protos = "UDP/TLS/RTP/SAVPF";
		desc.rtcp_mux = fluxtrue;
		desc.rtcp_rsize = fluxtrue;
		desc.mid = std::to_string(midNum++);
	}
#endif

#if Flux_Enable_Datachannel
	if (session->enableDatachannel) {
		dataIdx = static_cast<int32_t>(localSdp.media_descs.size());
		auto& desc = localSdp.media_descs.emplace_back();
		desc.familyType = session->context.peerInfo->familyType;
		desc.iceMode = localSdp.iceMode;
		desc.type = "application";
		desc.port = 9;
		desc.protos = "UDP/DTLS/SCTP webrtc-datachannel";
		desc.rtcp_mux = fluxfalse;
		desc.rtcp_rsize = fluxfalse;
		desc.mid = std::to_string(midNum++);
		desc.sctp_port = fluxtrue;
	}
#endif

	FluxMediaDesc* audioDesc = (audioIdx >= 0) ? &localSdp.media_descs[static_cast<size_t>(audioIdx)] : nullptr;
	FluxMediaDesc* videoDesc = (videoIdx >= 0) ? &localSdp.media_descs[static_cast<size_t>(videoIdx)] : nullptr;
	FluxMediaDesc* dataDesc = (dataIdx >= 0) ? &localSdp.media_descs[static_cast<size_t>(dataIdx)] : nullptr;
	(void)dataDesc;

	localSdp.group_policy = "BUNDLE";
	for (int32_t a = 0; a < midNum; ++a) {
		localSdp.groups.push_back(std::to_string(a));
	}

#if Flux_Enable_RTC_Audio
	if (audioDesc) applyDirection(*audioDesc, audioRole);
#endif
#if Flux_Enable_RTC_Video
	if (videoDesc) applyDirection(*videoDesc, videoRole);
#endif

	char ufragBuf[32]{};
	fluxrtc::str::fillRandomAlphaNum(ufragBuf, 7);
	std::snprintf(session->ice.session.local_ufrag, sizeof(session->ice.session.local_ufrag), "%s", ufragBuf);

	char pwdBuf[64]{};
	fluxrtc::str::fillRandomAlphaNum(pwdBuf, 32);
	std::snprintf(session->ice.session.localIcePwd, sizeof(session->ice.session.localIcePwd), "%s", pwdBuf);

	const std::string setupStr = session->isControlled ? "passive" : "active";
#if Flux_Enable_Dtls
	const std::string fingerprintStr = session->context.cert ? session->context.cert->fingerprint() : std::string{};
#else
	const std::string fingerprintStr =
	    "EF:7A:50:9C:05:8C:EF:84:4D:72:B2:74:30:BA:FD:82:76:D1:C3:FE:0C:A0:10:43:B8:6C:B2:ED:B3:F7:77:8B";
#endif

	for (auto& desc : localSdp.media_descs) {
		desc.session_info.ice_ufrag = ufragBuf;
		desc.session_info.ice_pwd = pwdBuf;
		desc.session_info.fingerprint_algo = "sha-256";
		if (iceMode == FluxIceModeFull) {
			desc.session_info.ice_options = "trickle";
		}
		desc.session_info.fingerprint = fingerprintStr;
		desc.session_info.setup = setupStr;
	}

#if Flux_Enable_RTC_Video
	if (videoDesc) {
		videoDesc->extmaps.push_back(FluxExtmap{session->context.twccId, std::string(kTwccExtUri)});
	}
#endif

#if Flux_Enable_RTC_Audio
	if (audioDesc) {
		if (session->context.audioDirection == FluxRecvonly) {
			populateAudioPayloadType(session, audioDesc->payload_types.emplace_back(), Flux_AED_OPUS);
			populateAudioPayloadType(session, audioDesc->payload_types.emplace_back(), Flux_AED_PCMU);
			populateAudioPayloadType(session, audioDesc->payload_types.emplace_back(), Flux_AED_PCMA);
		} else {
			auto& pt = audioDesc->payload_types.emplace_back();
			pt.payload_type = session->context.audioPayloadType;
			populateAudioPayloadType(session, pt, session->context.audioEncodeCodec);
		}
	}
#endif

#if Flux_Enable_RTC_Video
	if (videoDesc) {
		if (videoRole == FluxRecvonly) {
			auto& h264Pt = videoDesc->payload_types.emplace_back();
			h264Pt.payload_type = session->context.h264PayloadType;
			h264Pt.encoding_name = "H264";
			populateVideoPayloadType(Flux_VED_H264, h264Pt);

			auto& h265Pt = videoDesc->payload_types.emplace_back();
			h265Pt.payload_type = session->context.h265PayloadType;
			h265Pt.encoding_name = "H265";
			populateVideoPayloadType(Flux_VED_H265, h265Pt);
		} else {
			auto& pt = videoDesc->payload_types.emplace_back();
			const FluxVideoCodec encType = session->context.peerInfo->pushVideo.videoEncoderType;
			if (encType == Flux_VED_H264) {
				pt.payload_type = session->context.h264PayloadType;
				pt.encoding_name = "H264";
			} else if (encType == Flux_VED_H265) {
				pt.payload_type = session->context.h265PayloadType;
				pt.encoding_name = "H265";
			} else if (encType == Flux_VED_AV1) {
				pt.payload_type = FluxAV1PayloadType;
				pt.encoding_name = Flux_AV1_Name;
			} else if (encType == Flux_VED_MJPEG) {
				pt.payload_type = FluxMjpegPayloadType;
				pt.encoding_name = "MJPEG";
			}
			populateVideoPayloadType(encType, pt);
		}
	}
#endif

#if Flux_Enable_RTC_Audio
	if (audioDesc) {
		auto& ssrcInfo = audioDesc->ssrc_infos.emplace_back();
		ssrcInfo.ssrc = session->context.audioSsrc;
		ssrcInfo.cname = "FluxRTC";
		ssrcInfo.mslabel = "FluxRTC";
		ssrcInfo.msid = "FluxRTC";
		const std::string tracker = generateRandomUuidLike();
		ssrcInfo.msid_tracker = tracker;
		ssrcInfo.label = tracker;
	}
#endif

#if Flux_Enable_RTC_Video
	if (videoDesc) {
		auto& ssrcInfo = videoDesc->ssrc_infos.emplace_back();
		ssrcInfo.ssrc = session->context.videoSsrc;
		ssrcInfo.cname = "FluxRTC";
		ssrcInfo.mslabel = "FluxRTC";
		ssrcInfo.msid = "FluxRTC";
		const std::string tracker = generateRandomUuidLike();
		ssrcInfo.msid_tracker = tracker;
		ssrcInfo.label = tracker;
	}
#endif

	if (session->isControlled && session->context.peerInfo->rtc.enableSdpCandidate) {
		const int32_t port = session->context.peerInfo->rtc.rtcLocalPort;
		const auto iplists = fluxrtc::net::localIpAddresses(session->context.peerInfo->familyType);
		for (auto& desc : localSdp.media_descs) {
			for (const auto& ip : iplists) {
				addLocalCandidate(session, desc, ip, port);
			}
		}
	}

	std::vector<char> srcBuf(kSdpBufferLen, 0);
	fluxrtc::ByteBuffer buf;
	buf.reset(srcBuf.data(), static_cast<int32_t>(srcBuf.size()));
	localSdp.encode(buf);

	if (session->context.peerInfo->rtc.enableSdpCandidate) {
		fluxrtc::str::replaceInto(srcBuf.data(), dst, "\r\n", "\\r\\n");
	} else {
		std::strcpy(dst, srcBuf.data());
	}

	return Flux_Ok;
}

int32_t genLocalSdp(FluxRtcSession* session, int32_t localport, char** psdp,
                    FluxRtcDirection audioRole, FluxRtcDirection videoRole, FluxIceMode iceMode) {
	auto* dst = static_cast<char*>(std::calloc(1, kSdpBufferLen));
	*psdp = dst;
	return genLocalSdpBuffer(session, localport, dst, audioRole, videoRole, iceMode);
}

int32_t parseRemoteSdp(FluxRtcSession* session, FluxSdp& sdp) {
	session->ice.session.remoteIceMode = sdp.iceMode;

	for (auto& desc : sdp.media_descs) {
		if (std::strlen(session->ice.session.remoteIcePwd) == 0 && !desc.session_info.ice_pwd.empty()) {
			std::snprintf(session->ice.session.remoteIcePwd,
			              sizeof(session->ice.session.remoteIcePwd),
			              "%s", desc.session_info.ice_pwd.c_str());
		}
		if (std::strlen(session->ice.session.remote_ufrag) == 0 && !desc.session_info.ice_ufrag.empty()) {
			std::snprintf(session->ice.session.remote_ufrag,
			              sizeof(session->ice.session.remote_ufrag),
			              "%s", desc.session_info.ice_ufrag.c_str());
		}

		if (fluxrtc::str::equalsIgnoreCase(desc.type, "audio")) {
#if Flux_Enable_RTC_Audio
			if (desc.sendonly) {
				session->context.audioDirection = FluxRecvonly;
			} else if (desc.recvonly) {
				session->context.audioDirection = FluxSendonly;
			} else if (desc.sendrecv) {
				session->context.audioDirection = FluxSendrecv;
			}
			if (!desc.ssrc_infos.empty()) {
				session->context.audioTrack.ssrc = desc.ssrc_infos[0].ssrc;
			}
			resolveRemoteAudioCodec(session, desc);
#endif
		} else if (fluxrtc::str::equalsIgnoreCase(desc.type, "video")) {
#if Flux_Enable_RTC_Video
			if (desc.sendonly) {
				session->context.videoDirection = FluxRecvonly;
			} else if (desc.recvonly) {
				session->context.videoDirection = FluxSendonly;
			} else if (desc.sendrecv) {
				session->context.videoDirection = FluxSendrecv;
			}

			for (const auto& info : desc.ssrc_infos) {
				FluxRtcTrack videoTrack{};
				videoTrack.ssrc = info.ssrc;
				session->context.videoTracks.push(videoTrack);
			}

			for (const auto& payload : desc.payload_types) {
				if (fluxrtc::str::equalsIgnoreCase(payload.encoding_name, "H264")) {
					if (isH264PayloadType(payload.format_specific_param)) {
						session->context.h264PayloadType = payload.payload_type;
					}
				} else if (fluxrtc::str::equalsIgnoreCase(payload.encoding_name, "H265")) {
					if (isH265PayloadType(payload.format_specific_param)) {
						session->context.h265PayloadType = payload.payload_type;
					}
				}
			}

			for (const auto& ext : desc.extmaps) {
				if (ext.extmap.find(kTwccExtUri) != std::string::npos) {
					session->context.twccId = ext.mapid;
				}
			}
#endif
		}

		for (const auto& ssrcGroup : desc.ssrc_groups) {
			if (ssrcGroup.groups.size() < 2) {
				continue;
			}
			if (FluxRtcTrack* trackDesc = session->context.findTrack(ssrcGroup.groups[0])) {
				if (ssrcGroup.semantic == "FID") {
					trackDesc->rtxSsrc = ssrcGroup.groups[1];
				} else if (ssrcGroup.semantic == "FEC") {
					trackDesc->fecSsrc = ssrcGroup.groups[1];
				}
			}
		}

		if (!desc.candidates.empty()) {
			session->ice.session.sdpWithCandidate = fluxtrue;
			for (auto& cand : desc.candidates) {
				session->ice.addSdpCandidate(&cand);
			}
		}
	}

	return Flux_Ok;
}

} // namespace fluxrtc::sdp
