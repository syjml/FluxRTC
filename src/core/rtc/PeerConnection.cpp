//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <fluxrtc/peer_connection.hpp>

#include <internal/rtc/FluxPeerConnection.h>
#include <internal/rtc/FluxPeerInfo.h>
#include <internal/util/fluxavinfo.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace fluxrtc {

static_assert(static_cast<int32_t>(VideoCodec::H264) == Flux_VED_H264);
static_assert(static_cast<int32_t>(VideoCodec::H265) == Flux_VED_H265);
static_assert(static_cast<int32_t>(AudioCodec::Opus) == Flux_AED_OPUS);
static_assert(static_cast<int32_t>(AudioCodec::Pcma) == Flux_AED_PCMA);
static_assert(static_cast<int32_t>(AudioCodec::Pcmu) == Flux_AED_PCMU);
static_assert(static_cast<int32_t>(Direction::SendRecv) == FluxSendrecv);
static_assert(static_cast<int32_t>(Direction::SendOnly) == FluxSendonly);
static_assert(static_cast<int32_t>(Direction::RecvOnly) == FluxRecvonly);
static_assert(static_cast<int32_t>(ConnectionState::Connected) == Flux_Conn_State_Connected);
static_assert(static_cast<int32_t>(IceMode::Full) == FluxIceModeFull);
static_assert(static_cast<int32_t>(IceMode::Lite) == FluxIceModeLite);
static_assert(static_cast<int32_t>(IpFamily::IPv4) == Flux_IpFamilyType_IPV4);
static_assert(static_cast<int32_t>(IpFamily::IPv6) == Flux_IpFamilyType_IPV6);
static_assert(static_cast<int32_t>(SocketProtocol::Udp) == Flux_Socket_Protocol_Udp);
static_assert(static_cast<int32_t>(SocketProtocol::Tcp) == Flux_Socket_Protocol_Tcp);
static_assert(static_cast<int32_t>(RequestType::SendKeyframe) == Flux_Req_Sendkeyframe);
static_assert(static_cast<int32_t>(DataChannelType::String) == FLUX_DATA_CHANNEL_STRING);
static_assert(static_cast<int32_t>(DataChannelType::Binary) == FLUX_DATA_CHANNEL_BINARY);

namespace {

// The core emits candidate-bearing SDP with CRLF escaped as the literal "\r\n" (for JSON
// signaling). The public API always returns plain RFC 4566 SDP.
std::string unescapeSdp(std::string sdp) {
    std::string out;
    out.reserve(sdp.size());
    for (size_t i = 0; i < sdp.size(); ++i) {
        if (sdp[i] == '\\' && i + 1 < sdp.size() && (sdp[i + 1] == 'r' || sdp[i + 1] == 'n')) {
            out.push_back(sdp[i + 1] == 'r' ? '\r' : '\n');
            ++i;
        } else {
            out.push_back(sdp[i]);
        }
    }
    return out;
}

void copyCString(char* dst, size_t dstSize, std::string_view src) {
    if (dst == nullptr || dstSize == 0) return;
    const size_t n = src.size() < (dstSize - 1) ? src.size() : (dstSize - 1);
    if (n > 0) {
        std::memcpy(dst, src.data(), n);
    }
    dst[n] = '\0';
}

VideoCodec toVideoCodec(int32_t mediaType) noexcept {
    switch (mediaType) {
        case Flux_VED_H265: return VideoCodec::H265;
        case Flux_VED_AV1:  return VideoCodec::AV1;
        case Flux_VED_VP8:  return VideoCodec::VP8;
        case Flux_VED_VP9:  return VideoCodec::VP9;
        case Flux_VED_H264:
        default:            return VideoCodec::H264;
    }
}

AudioCodec toAudioCodec(int32_t mediaType) noexcept {
    switch (mediaType) {
        case Flux_AED_AAC:   return AudioCodec::Aac;
        case Flux_AED_MP3:   return AudioCodec::Mp3;
        case Flux_AED_SPEEX: return AudioCodec::Speex;
        case Flux_AED_PCMA:  return AudioCodec::Pcma;
        case Flux_AED_PCMU:  return AudioCodec::Pcmu;
        case Flux_AED_OPUS:
        default:             return AudioCodec::Opus;
    }
}

void populatePeerInfo(FluxPeerInfo& dst, const PeerConfig& cfg) {
    initPeerInfo(dst);
    dst.uid = cfg.uid;
    dst.direction = static_cast<FluxRtcDirection>(cfg.direction);
    dst.iceMode = static_cast<FluxIceMode>(cfg.iceMode);
    dst.familyType = static_cast<FluxIpFamilyType>(cfg.ipFamily);

    dst.rtc.rtcLocalPort = cfg.localPort;
    dst.rtc.enableSdpCandidate = cfg.enableSdpCandidate ? fluxtrue : fluxfalse;
    dst.rtc.sessionTimeout = cfg.sessionTimeoutMs;
    dst.rtc.iceCandidateType = static_cast<int32_t>(cfg.iceServer.candidateType);
    dst.rtc.iceTransportPolicy = static_cast<FluxIceTransportPolicy>(cfg.iceServer.transportPolicy);
    dst.rtc.rtcSocketProtocol = static_cast<int32_t>(cfg.iceServer.rtcProtocol);
    dst.rtc.turnSocketProtocol = static_cast<int32_t>(cfg.iceServer.turnProtocol);
    dst.rtc.iceServerPort = cfg.iceServer.port;
    dst.rtc.maxTurnWaitTime = cfg.iceServer.maxTurnWaitMs;
    if (!cfg.iceServer.host.empty()) {
        copyCString(dst.rtc.iceServerIP, sizeof(dst.rtc.iceServerIP), cfg.iceServer.host);
    }
    if (!cfg.iceServer.username.empty()) {
        copyCString(dst.rtc.iceUserName, sizeof(dst.rtc.iceUserName), cfg.iceServer.username);
    }
    if (!cfg.iceServer.password.empty()) {
        copyCString(dst.rtc.icePassword, sizeof(dst.rtc.icePassword), cfg.iceServer.password);
    }

    dst.pushVideo.width = cfg.video.width;
    dst.pushVideo.height = cfg.video.height;
    dst.pushVideo.fps = cfg.video.fps;
    dst.pushVideo.videoEncoderType = static_cast<FluxVideoCodec>(cfg.video.codec);

    dst.pushAudio.sample = cfg.audio.sampleRate;
    dst.pushAudio.channel = cfg.audio.channels;
    dst.pushAudio.enableAudioFec = cfg.audio.enableFec ? 1 : 0;
    dst.pushAudio.audioEncoderType = static_cast<FluxAudioCodec>(cfg.audio.codec);
}

} // namespace

struct PeerConnection::Impl {
    PeerConfig config;
    PeerCallbacks callbacks;
    FluxPeerConnection pc{};
    std::unique_ptr<MediaPacer> pacer;
    std::mutex sendMutex;
    std::atomic<bool> closed{false};
    bool offerCreated{false}; // true => we are the offerer (ICE-controlling)

    Impl(const PeerConfig& cfg, PeerCallbacks cbs)
        : config(cfg), callbacks(std::move(cbs)) {
        populatePeerInfo(pc.peer.peerInfo, config);

        pc.peer.peerCallback.recvCallback.receiveVideo = [this](FluxFrame* frame) {
            if (!frame || !frame->payload || frame->nb <= 0) return;
            if (closed.load(std::memory_order_acquire)) return;
            if (callbacks.onVideo) {
                VideoFrameView view{};
                view.data = std::span<const uint8_t>(frame->payload, static_cast<size_t>(frame->nb));
                view.pts = frame->pts;
                view.isKeyframe = (frame->frametype == FLUX_Frametype_I);
                view.codec = toVideoCodec(frame->mediaType);
                view.uid = frame->uid;
                callbacks.onVideo(view);
            }
        };

        pc.peer.peerCallback.recvCallback.receiveAudio = [this](FluxFrame* frame) {
            if (!frame || !frame->payload || frame->nb <= 0) return;
            if (closed.load(std::memory_order_acquire)) return;
            if (callbacks.onAudio) {
                AudioFrameView view{};
                view.data = std::span<const uint8_t>(frame->payload, static_cast<size_t>(frame->nb));
                view.pts = frame->pts;
                view.codec = toAudioCodec(frame->mediaType);
                view.uid = frame->uid;
                callbacks.onAudio(view);
            }
        };

        pc.peer.peerCallback.recvCallback.receiveMsg = [this](FluxFrame* frame) {
            if (!frame || !frame->payload || frame->nb < 0) return;
            if (closed.load(std::memory_order_acquire)) return;
            if (callbacks.onDataMessage) {
                DataMessageView view{};
                view.data = std::span<const uint8_t>(frame->payload, static_cast<size_t>(frame->nb));
                view.type = (frame->mediaType == FLUX_DATA_CHANNEL_STRING)
                                ? DataChannelType::String
                                : DataChannelType::Binary;
                view.uid = frame->uid;
                callbacks.onDataMessage(view);
            }
        };

        pc.peer.peerCallback.iceCallback.onConnectionStateChange = [this](int32_t /*uid*/, FluxRtcConnectionState state) {
            if (closed.load(std::memory_order_acquire)) return;
            if (callbacks.onConnectionStateChange) {
                callbacks.onConnectionStateChange(static_cast<ConnectionState>(state));
            }
        };

        pc.peer.peerCallback.iceCallback.onIceStateChange = [this](int32_t /*uid*/, FluxIceCandidateState state) {
            if (closed.load(std::memory_order_acquire)) return;
            if (callbacks.onIceStateChange) {
                callbacks.onIceStateChange(static_cast<IceState>(state));
            }
        };

        pc.peer.peerCallback.iceCallback.onIceGatheringState = [this](int32_t /*uid*/, FluxIceGatheringState state) {
            if (closed.load(std::memory_order_acquire)) return;
            if (callbacks.onIceGatheringStateChange) {
                callbacks.onIceGatheringStateChange(static_cast<IceGatheringState>(state));
            }
        };

        pc.peer.peerCallback.iceCallback.onIceCandidate = [this](int32_t /*uid*/, std::string_view sdp) {
            if (sdp.empty() || closed.load(std::memory_order_acquire)) return;
            if (callbacks.onIceCandidate) {
                callbacks.onIceCandidate(sdp);
            }
        };

        pc.peer.peerCallback.rtcCallback.sendRequest = [this](int32_t /*uid*/, uint32_t ssrc, FluxRequestType req) {
            if (closed.load(std::memory_order_acquire)) return;
            const auto mapped = static_cast<RequestType>(req);
            if (mapped == RequestType::SendKeyframe && callbacks.onKeyframeRequest) {
                callbacks.onKeyframeRequest(ssrc);
            }
            if (callbacks.onRtcRequest) {
                callbacks.onRtcRequest(ssrc, mapped);
            }
        };

        pc.peer.peerCallback.sslCallback.sslAlert = [this](int32_t /*uid*/, std::string_view type, std::string_view desc) {
            if (closed.load(std::memory_order_acquire)) return;
            if (callbacks.onSslAlert) {
                callbacks.onSslAlert(type, desc);
            }
        };

        pc.init();

        const auto dir = static_cast<FluxRtcDirection>(config.direction);
        if (config.enableAudio) {
            pc.addAudioTrack(static_cast<FluxAudioCodec>(config.audio.codec));
            pc.addTransceiver(FluxMediaAudio, dir);
        }
        if (config.enableVideo) {
            pc.addVideoTrack(static_cast<FluxVideoCodec>(config.video.codec));
            pc.addTransceiver(FluxMediaVideo, dir);
        }
        if (config.enableDataChannel) {
            pc.createDataChannel();
        }

        if (config.direction == Direction::SendOnly || config.direction == Direction::SendRecv) {
            pacer = std::make_unique<MediaPacer>();
            if (config.enableVideo) {
                pacer->initVideo(config.video.codec, config.video.packetBufferCapacity);
            }
            if (config.enableAudio) {
                pacer->initAudio(config.audio.codec, config.audio.sampleRate, config.audio.channels);
            }
        }
    }

    ~Impl() {
        closeInternal();
    }

    Status closeInternal() {
        bool expected = false;
        if (!closed.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
            return Status::Ok();
        }
        std::scoped_lock lock(sendMutex);
        pc.close();
        return Status::Ok();
    }
};

PeerConnection::PeerConnection(const PeerConfig& config, PeerCallbacks callbacks)
    : impl_(std::make_unique<Impl>(config, std::move(callbacks))) {}

PeerConnection::~PeerConnection() = default;
PeerConnection::PeerConnection(PeerConnection&&) noexcept = default;
PeerConnection& PeerConnection::operator=(PeerConnection&&) noexcept = default;

Result<std::string> PeerConnection::createOffer() {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) {
        return Result<std::string>::Error(-1, "PeerConnection is closed");
    }
    char* rawSdp = nullptr;
    const int32_t err = impl_->pc.createOffer(&rawSdp);
    if (err != Flux_Ok || rawSdp == nullptr) {
        if (rawSdp) { std::free(rawSdp); rawSdp = nullptr; }
        return Result<std::string>::Error(err, "createOffer failed");
    }
    std::string sdp(rawSdp);
    std::free(rawSdp);
    rawSdp = nullptr;
    impl_->offerCreated = true;
    return Result<std::string>::Ok(unescapeSdp(std::move(sdp)));
}

Result<std::string> PeerConnection::createAnswer() {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) {
        return Result<std::string>::Error(-1, "PeerConnection is closed");
    }
    std::string buf(16 * 1024, '\0');
    const int32_t err = impl_->pc.createAnswer(buf.data());
    if (err != Flux_Ok) {
        return Result<std::string>::Error(err, "createAnswer failed");
    }
    buf.resize(std::strlen(buf.c_str()));
    return Result<std::string>::Ok(unescapeSdp(std::move(buf)));
}

Status PeerConnection::setLocalDescription(std::string_view sdp) {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) {
        return Status::Error(-1, "PeerConnection is closed");
    }
    std::string copy(sdp);
    const int32_t err = impl_->pc.setLocalDescription(copy.data());
    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "setLocalDescription failed");
}

Status PeerConnection::setRemoteDescription(std::string_view sdp) {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) {
        return Status::Error(-1, "PeerConnection is closed");
    }
    // Core SDP parser expects LF line endings; accept CRLF and JSON-escaped input too.
    std::string copy = unescapeSdp(std::string(sdp));
    std::erase(copy, '\r');
    if (!impl_->offerCreated) {
        // Receiving an offer makes us the answerer: ICE-controlled / DTLS passive.
        // Must be known before the remote SDP is parsed (codec + candidate handling).
        impl_->pc.peer.peerInfo.rtc.isControlled = fluxtrue;
    }
    const int32_t err = impl_->pc.setRemoteDescription(copy.data());
    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "setRemoteDescription failed");
}

Status PeerConnection::addIceCandidate(std::string_view candidateSdp) {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) {
        return Status::Error(-1, "PeerConnection is closed");
    }
    std::string copy(candidateSdp);
    const int32_t err = impl_->pc.addIceCandidate(copy.data());
    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "addIceCandidate failed");
}

Status PeerConnection::sendVideo(std::span<const uint8_t> annexBFrame, int64_t ptsUs) {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) {
        return Status::Error(-1, "PeerConnection is closed");
    }
    if (!impl_->pacer) {
        return Status::Error(-1, "PeerConnection is not configured for sending");
    }
    std::scoped_lock lock(impl_->sendMutex);
    auto packetized = impl_->pacer->packetizeVideo(annexBFrame, ptsUs);
    if (!packetized) {
        return Status::Error(-1, "packetizeVideo failed");
    }
    const int32_t err = impl_->pc.onVideo(packetized.batch);
    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "sendVideo failed");
}

Status PeerConnection::sendAudio(std::span<const uint8_t> encodedAudio, int64_t ptsUs) {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) {
        return Status::Error(-1, "PeerConnection is closed");
    }
    if (!impl_->pacer) {
        return Status::Error(-1, "PeerConnection is not configured for sending");
    }
    std::scoped_lock lock(impl_->sendMutex);
    auto packetized = impl_->pacer->packetizeAudio(encodedAudio, ptsUs);
    if (!packetized) {
        return Status::Error(-1, "packetizeAudio failed");
    }
    const int32_t err = impl_->pc.onAudio(packetized.batch);
    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "sendAudio failed");
}

Status PeerConnection::sendData(std::span<const uint8_t> data, DataChannelType type) {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) {
        return Status::Error(-1, "PeerConnection is closed");
    }
    std::scoped_lock lock(impl_->sendMutex);
    FluxFrame frame{};
    frame.uid = impl_->config.uid;
    frame.mediaType = static_cast<int32_t>(type);
    frame.payload = const_cast<uint8_t*>(data.data());
    frame.nb = static_cast<int32_t>(data.size());
    const int32_t err = impl_->pc.onMessage(&frame);
    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "sendData failed");
}

Status PeerConnection::sendText(std::string_view text) {
    return sendData(
        std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()),
        DataChannelType::String);
}

Status PeerConnection::sendPacketizedVideo(PacketizedMedia packetized) {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) {
        return Status::Error(-1, "PeerConnection is closed");
    }
    if (!packetized) {
        return Status::Ok();
    }
    std::scoped_lock lock(impl_->sendMutex);
    const int32_t err = impl_->pc.onVideo(packetized.batch);
    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "sendPacketizedVideo failed");
}

Status PeerConnection::sendPacketizedAudio(PacketizedMedia packetized) {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) {
        return Status::Error(-1, "PeerConnection is closed");
    }
    if (!packetized) {
        return Status::Ok();
    }
    std::scoped_lock lock(impl_->sendMutex);
    const int32_t err = impl_->pc.onAudio(packetized.batch);
    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "sendPacketizedAudio failed");
}

Status PeerConnection::requestKeyframe() {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) {
        return Status::Error(-1, "PeerConnection is closed");
    }
    const int32_t err = impl_->pc.sendRequestPli();
    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "requestKeyframe failed");
}

Status PeerConnection::close() {
    if (!impl_) return Status::Ok();
    return impl_->closeInternal();
}

bool PeerConnection::isConnected() const noexcept {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) return false;
    return impl_->pc.isConnected() != fluxfalse;
}

bool PeerConnection::isAlive() const noexcept {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) return false;
    return impl_->pc.isAlive() != fluxfalse;
}

ConnectionState PeerConnection::connectionState() const noexcept {
    if (!impl_) return ConnectionState::Closed;
    if (impl_->closed.load(std::memory_order_acquire)) return ConnectionState::Closed;
    return static_cast<ConnectionState>(impl_->pc.connectionState());
}

IceCandidateType PeerConnection::iceCandidateType() const noexcept {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) return IceCandidateType::Host;
    return static_cast<IceCandidateType>(impl_->pc.iceCandidateType());
}

const PeerConfig& PeerConnection::config() const noexcept {
    return impl_->config;
}

void* PeerConnection::nativePeerHandle() noexcept {
    if (!impl_ || impl_->closed.load(std::memory_order_acquire)) return nullptr;
    return &impl_->pc.peer;
}

} // namespace fluxrtc
