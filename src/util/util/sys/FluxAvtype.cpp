//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/rtc/FluxPeerInfo.h>
#include <internal/util/fluxavinfo.h>
#include <internal/util/fluxavinfotype.h>
#include <internal/util/fluxframebuffer.h>

#include <cstring>

namespace fluxrtc::frame {

void copyMetadata(const FluxFrame& src, FluxFrame& dst) {
	dst.mediaType = src.mediaType;
	dst.uid = src.uid;
	dst.frametype = src.frametype;
	dst.nb = src.nb;
	dst.pts = src.pts;
	dst.dts = src.dts;
}

void copy(const FluxFrame& src, FluxFrame& dst) {
	copyMetadata(src, dst);
	dst.payload = src.payload;
}

void copyBuffer(const FluxFrame& src, FluxFrame& dst) {
	copyMetadata(src, dst);
	if (src.payload != nullptr && dst.payload != nullptr && src.nb > 0) {
		std::memcpy(dst.payload, src.payload, static_cast<size_t>(src.nb));
	}
}

} // namespace fluxrtc::frame

namespace fluxrtc {

namespace {

void initVideoInfo(FluxVideoInfo& video) {
	video.width = 1280;
	video.height = 720;
	video.outWidth = 1280;
	video.outHeight = 720;
	video.rate = 2048000;
	video.frame = 30;
	video.rotate = 0;
	video.bitDepth = 8;

	video.videoCacheNum = 10;
	video.evideoCacheNum = 10;
	video.videoPlayCacheNum = 5;

	video.videoCaptureFormat = FluxYuy2;
	video.videoEncoderFormat = FluxI420;
	video.videoDecoderFormat = FluxI420;

	video.videoEncoderType = 0;
	video.videoDecoderType = 0;
	video.videoEncHwType = 0;
	video.videoDecHwType = 0;
	video.vIndex = 0;
}

void initAudioInfo(FluxAudioInfo& audio) {
	audio.sample = 48000;
	audio.frameSize = 960;
	audio.channel = 2;
	audio.bitrate = 128;
	audio.enableMono = fluxfalse;
	audio.enableAec = fluxfalse;
	audio.enableAudioFec = fluxtrue;
	audio.echoPath = 10;
	audio.aecBufferFrames = 0;
	audio.enableAudioHeader = fluxfalse;
	audio.audioEncoderType = 3;
	audio.audioDecoderType = 3;
	audio.audioPlayType = 0;
	audio.audioCacheNum = 10;
	audio.audioCacheSize = 10;
	audio.audioPlayCacheNum = 10;

	audio.aIndex = -1;
	audio.aSubIndex = 0;
}

void initSysInfo(FluxSysInfo& sys) {
	sys.familyType = Flux_IpFamilyType_IPV4;
	sys.enableLogFile = fluxfalse;
	sys.mediaServer = Flux_Server_Srs;
	sys.transType = Flux_Webrtc;
	sys.httpPort = 1988;
	sys.logLevel = 1;
}

void initEncInfo(FluxVideoEncInfo& enc) {
	enc.preset = 3;
	enc.level_idc = 31;
	enc.profile = 0;
	enc.keyint_max = 30;
	enc.enc_threads = 4;
	enc.gop = 60;
}

void initRtcInfo(FluxRtcInfo& rtc) {
	rtc.enableSdpCandidate = fluxfalse;
	rtc.sessionTimeout = 30 * 1000000;

	rtc.iceCandidateType = 0;
	rtc.iceServerPort = 3478;

	rtc.rtcSocketProtocol = Flux_Socket_Protocol_Udp;
	rtc.turnSocketProtocol = Flux_Socket_Protocol_Udp;

	rtc.rtcPort = 1985;
	rtc.rtcLocalPort = 16000;

	std::strcpy(rtc.iceServerIP, "127.0.0.1");
	std::strcpy(rtc.iceUserName, "fluxrtc");
	std::strcpy(rtc.icePassword, "fluxrtc");
}

} // namespace

void initAVInfo(FluxAVInfo& avinfo) {
	std::memset(&avinfo.video, 0, sizeof(FluxVideoInfo));
	std::memset(&avinfo.audio, 0, sizeof(FluxAudioInfo));
	std::memset(&avinfo.sys, 0, sizeof(FluxSysInfo));
	std::memset(&avinfo.enc, 0, sizeof(FluxVideoEncInfo));
	std::memset(&avinfo.rtc, 0, sizeof(FluxRtcInfo));

	initAudioInfo(avinfo.audio);
	initVideoInfo(avinfo.video);
	initSysInfo(avinfo.sys);
	initEncInfo(avinfo.enc);
	initRtcInfo(avinfo.rtc);
}

void initPeerInfo(FluxPeerInfo& peerInfo) {
	peerInfo.familyType = Flux_IpFamilyType_IPV4;
	peerInfo.userId = 2001;

	peerInfo.pushAudio.sample = 48000;
	peerInfo.pushAudio.channel = 2;
	peerInfo.pushAudio.audioEncoderType = Flux_AED_OPUS;
	peerInfo.pushAudio.enableAudioFec = fluxfalse;

	peerInfo.pushVideo.width = 1280;
	peerInfo.pushVideo.height = 720;
	peerInfo.pushVideo.fps = 30;
	peerInfo.pushVideo.videoEncoderType = Flux_VED_H264;

	peerInfo.rtc.isControlled = fluxfalse;
	peerInfo.rtc.enableSdpCandidate = fluxfalse;
	peerInfo.rtc.sessionTimeout = 30 * 1000000;

	peerInfo.rtc.iceCandidateType = 0;
	peerInfo.rtc.iceTransportPolicy = FluxTransportAll;
	peerInfo.rtc.iceServerPort = 3478;

	peerInfo.rtc.rtcSocketProtocol = Flux_Socket_Protocol_Udp;
	peerInfo.rtc.turnSocketProtocol = Flux_Socket_Protocol_Udp;

	peerInfo.rtc.rtcPort = 8000;
	peerInfo.rtc.rtcLocalPort = 16000;

	peerInfo.rtc.turnReqInterval = 50;
	peerInfo.rtc.maxTurnWaitTime = 1000;

	std::strcpy(peerInfo.rtc.iceServerIP, "127.0.0.1");
	std::strcpy(peerInfo.rtc.iceUserName, "fluxrtc");
	std::strcpy(peerInfo.rtc.icePassword, "fluxrtc");
}

void initPeerInfo(FluxPeerInfo& peerInfo, const FluxAVInfo& avinfo) {
	peerInfo.familyType = avinfo.sys.familyType;

	peerInfo.pushAudio.sample = avinfo.audio.sample;
	peerInfo.pushAudio.channel = avinfo.audio.channel;
	peerInfo.pushAudio.audioEncoderType = static_cast<FluxAudioCodec>(avinfo.audio.audioEncoderType);
	peerInfo.pushAudio.enableAudioFec = avinfo.audio.enableAudioFec;

	peerInfo.pushVideo.width = avinfo.video.outWidth;
	peerInfo.pushVideo.height = avinfo.video.outHeight;
	peerInfo.pushVideo.fps = avinfo.video.frame;
	peerInfo.pushVideo.videoEncoderType = static_cast<FluxVideoCodec>(avinfo.video.videoEncoderType);

	std::memcpy(&peerInfo.rtc, &avinfo.rtc, sizeof(FluxRtcInfo));
	peerInfo.rtc.isControlled = fluxfalse;
}

} // namespace fluxrtc
