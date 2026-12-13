//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <ice/FluxRtcSocket.h>
#include <rtc/FluxRtcContext.h>

#include <internal/ssl/FluxSsl.h>
#include <ssl/FluxRtcDtls.h>

#include <internal/stream/FluxStreamType.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxSsrc.h>

#include <memory>
#include <mutex>

#if Flux_Enable_Dtls

namespace fluxrtc::ssl {

namespace {
std::mutex g_certMutex;
std::unique_ptr<Certificate> g_certificate;
int32_t g_certRefCount = 0;
bool g_userManaged = false;
} // namespace

void GlobalCertificate::ensureInitialized() {
	std::lock_guard<std::mutex> lock(g_certMutex);
	if (!g_certificate) {
		g_certificate = std::make_unique<Certificate>();
		g_certificate->generate();
	}
}

void GlobalCertificate::setUserManaged(bool userManaged) {
	std::lock_guard<std::mutex> lock(g_certMutex);
	g_userManaged = userManaged;
}

void GlobalCertificate::destroyUserManaged() {
	std::lock_guard<std::mutex> lock(g_certMutex);
	g_certificate.reset();
	shutdownSrtp();
}

Certificate* GlobalCertificate::acquire() {
	std::lock_guard<std::mutex> lock(g_certMutex);
	if (!g_certificate) {
		g_certificate = std::make_unique<Certificate>();
		g_certificate->generate();
	}
	++g_certRefCount;
	return g_certificate.get();
}

void GlobalCertificate::release() {
	std::lock_guard<std::mutex> lock(g_certMutex);
	if (g_userManaged || g_certRefCount <= 0) {
		return;
	}
	--g_certRefCount;
	if (g_certRefCount == 0 && g_certificate) {
		g_certificate.reset();
		shutdownSrtp();
	}
}

} // namespace fluxrtc::ssl
#endif

FluxRtcContext::~FluxRtcContext() {
	destroy();
}

void FluxRtcContext::init() {
	if (initialized_) {
		return;
	}

	state = Flux_Conn_State_New;
	audioEncodeCodec = Flux_AED_OPUS;
	videoEncodeCodec = Flux_VED_H264;
	audioDecodeCodec = Flux_AED_OPUS;
	videoDecodeCodec = Flux_VED_H264;

	enableAudioTrack = fluxfalse;
	enableVideoTrack = fluxfalse;

	audioDirection = FluxInactive;
	videoDirection = FluxInactive;

	audioSsrc = fluxrtc::rtp::generateSsrc();
	videoSsrc = fluxrtc::rtp::generateSsrc();

	h264PayloadType = FluxH264PayloadType;
	h265PayloadType = FluxH265PayloadType;
	audioPayloadType = FluxOpusPayloadType;
	opusPayloadType = FluxOpusPayloadType;
	pcmaPayloadType = FluxPcmaPayloadType;
	pcmuPayloadType = FluxPcmuPayloadType;

	twccId = Flux_TWCC_ID;

	sock = new FluxRtcSocket();

#if Flux_Enable_Dtls
	srtp = new fluxrtc::SrtpSession();
	cert = fluxrtc::ssl::GlobalCertificate::acquire();

	dtls = new FluxRtcDtls();
	dtls->session.sock = sock;
	dtls->session.srtp = srtp;
	dtls->session.cert = cert;
#endif

	videoTracks.reserve(5);

	initialized_ = true;
}

void FluxRtcContext::destroy() {
	if (!initialized_) {
		return;
	}
	initialized_ = false;

	if (sock && (sock->session.isStart || sock->session.threadStarted)) {
		sock->stop();
	}

	delete sock;
	sock = nullptr;

#if Flux_Enable_Dtls
	delete dtls;
	dtls = nullptr;
	delete srtp;
	srtp = nullptr;
	cert = nullptr;
	fluxrtc::ssl::GlobalCertificate::release();
#endif

	videoTracks.destroy();
}

bool FluxRtcContext::hasTrackSsrc(uint32_t ssrc, bool isAudio) const noexcept {
	if (isAudio) {
		return audioTrack.hasSsrc(ssrc);
	}
	for (const auto& vt : videoTracks) {
		if (vt.hasSsrc(ssrc)) {
			return true;
		}
	}
	return false;
}

FluxRtcTrack* FluxRtcContext::findTrack(uint32_t ssrc) noexcept {
	if (audioTrack.hasSsrc(ssrc)) {
		return &audioTrack;
	}
	for (auto& vt : videoTracks) {
		if (vt.ssrc == ssrc) {
			return &vt;
		}
	}
	return nullptr;
}
