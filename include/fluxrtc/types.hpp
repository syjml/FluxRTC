//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace fluxrtc {

// ---------------------------------------------------------------------------
// Core Codec & Transport Enums (strictly typed C++20 enums)
// ---------------------------------------------------------------------------
enum class VideoCodec : int32_t {
    H264 = 0,
    H265 = 1,
    AV1  = 2,
    VP8  = 3,
    VP9  = 4,
};

enum class AudioCodec : int32_t {
    Aac   = 0,
    Mp3   = 1,
    Speex = 2,
    Opus  = 3,
    Pcma  = 4,
    Pcmu  = 5,
};

enum class Direction : int32_t {
    SendRecv = 0,
    SendOnly = 1,
    RecvOnly = 2,
    Inactive = 3,
};

enum class MediaTrack : int32_t {
    Audio = 0,
    Video = 1,
};

enum class ConnectionState : int32_t {
    New          = 0,
    Connecting   = 1,
    Connected    = 2,
    Disconnected = 3,
    Failed       = 4,
    Closed       = 5,
};

enum class IceState : int32_t {
    New     = 0,
    Success = 1,
    Fail    = 2,
};

enum class IceGatheringState : int32_t {
    New       = 0,
    Gathering = 1,
    Complete  = 2,
};

enum class IceMode : int32_t {
    Full = 0,
    Lite = 1,
};

enum class IceTransportPolicy : int32_t {
    All   = 0,
    Relay = 1,
};

enum class IceCandidateType : int32_t {
    Host            = 0,
    ServerReflexive = 1,
    Relayed         = 2,
    PeerReflexive   = 3,
};

enum class IpFamily : int32_t {
    IPv4 = 0,
    IPv6 = 1,
};

enum class SocketProtocol : int32_t {
    Udp = 0,
    Tcp = 1,
};

enum class SignalingServer : int32_t {
    WhipWhep   = 0,
    Srs        = 1,
    ZlMediaKit = 2,
};

enum class RequestType : int32_t {
    SendKeyframe  = 0,
    HighLossRate  = 1,
    LowLossRate   = 2,
    Connected     = 3,
    Disconnected  = 4,
};

enum class DataChannelType : int32_t {
    String = 51,
    Binary = 53,
};

// ---------------------------------------------------------------------------
// Error / Result Types (C++20 compatible, no exceptions required)
// ---------------------------------------------------------------------------
struct Status {
    int32_t code{0};
    std::string message;

    [[nodiscard]] bool ok() const noexcept { return code == 0; }
    [[nodiscard]] explicit operator bool() const noexcept { return ok(); }

    static Status Ok() { return {}; }
    static Status Error(int32_t errCode, std::string msg = {}) {
        return Status{errCode == 0 ? -1 : errCode, std::move(msg)};
    }
};

template <typename T>
struct Result {
    Status status{};
    std::optional<T> value{};

    [[nodiscard]] bool ok() const noexcept { return status.ok() && value.has_value(); }
    [[nodiscard]] explicit operator bool() const noexcept { return ok(); }

    [[nodiscard]] const T& operator*() const { return *value; }
    [[nodiscard]] T& operator*() { return *value; }
    [[nodiscard]] const T* operator->() const { return &(*value); }
    [[nodiscard]] T* operator->() { return &(*value); }

    static Result<T> Ok(T val) {
        return Result<T>{Status::Ok(), std::move(val)};
    }
    static Result<T> Error(int32_t errCode, std::string msg = {}) {
        return Result<T>{Status::Error(errCode, std::move(msg)), std::nullopt};
    }
};

// ---------------------------------------------------------------------------
// Configuration Structs
// ---------------------------------------------------------------------------
struct IceServerConfig {
    std::string host;
    uint16_t port{3478};
    std::string username;
    std::string password;
    IceCandidateType candidateType{IceCandidateType::Host};
    IceTransportPolicy transportPolicy{IceTransportPolicy::All};
    SocketProtocol rtcProtocol{SocketProtocol::Udp};
    SocketProtocol turnProtocol{SocketProtocol::Udp};
    int32_t maxTurnWaitMs{3000};
};

struct VideoConfig {
    VideoCodec codec{VideoCodec::H264};
    int32_t width{1280};
    int32_t height{720};
    int32_t fps{30};
    int32_t packetBufferCapacity{1024};
};

struct AudioConfig {
    AudioCodec codec{AudioCodec::Opus};
    int32_t sampleRate{48000};
    int32_t channels{2};
    bool enableFec{false};
};

struct PeerConfig {
    int32_t uid{0};
    Direction direction{Direction::SendRecv};
    IceMode iceMode{IceMode::Full};
    IpFamily ipFamily{IpFamily::IPv4};
    uint16_t localPort{16000};
    bool enableSdpCandidate{true};
    bool enableAudio{true};
    bool enableVideo{true};
    bool enableDataChannel{false};
    int32_t sessionTimeoutMs{30000};

    VideoConfig video{};
    AudioConfig audio{};
    IceServerConfig iceServer{};
};

// ---------------------------------------------------------------------------
// Media Frame & Callback Views (zero-copy spans)
// ---------------------------------------------------------------------------
struct VideoFrameView {
    std::span<const uint8_t> data{}; // Standard 4-byte Annex-B (00 00 00 01), SEI preserved
    int64_t pts{0};
    bool isKeyframe{false};
    VideoCodec codec{VideoCodec::H264};
    int32_t uid{0};
};

struct AudioFrameView {
    std::span<const uint8_t> data{};
    int64_t pts{0};
    AudioCodec codec{AudioCodec::Opus};
    int32_t uid{0};
};

struct DataMessageView {
    std::span<const uint8_t> data{};
    DataChannelType type{DataChannelType::Binary};
    int32_t uid{0};

    [[nodiscard]] std::string_view asText() const noexcept {
        return {reinterpret_cast<const char*>(data.data()), data.size()};
    }
};

struct PeerCallbacks {
    std::function<void(const VideoFrameView&)> onVideo;
    std::function<void(const AudioFrameView&)> onAudio;
    std::function<void(const DataMessageView&)> onDataMessage;

    std::function<void(ConnectionState)> onConnectionStateChange;
    std::function<void(IceState)> onIceStateChange;
    std::function<void(IceGatheringState)> onIceGatheringStateChange;
    std::function<void(std::string_view)> onIceCandidate;

    // Triggered when remote peer sends PLI/FIR asking the external encoder for a keyframe.
    std::function<void(uint32_t ssrc)> onKeyframeRequest;
    std::function<void(uint32_t ssrc, RequestType)> onRtcRequest;
    std::function<void(std::string_view type, std::string_view desc)> onSslAlert;
};

} // namespace fluxrtc
