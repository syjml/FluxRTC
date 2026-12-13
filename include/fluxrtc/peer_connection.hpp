//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Modern C++20 WebRTC PeerConnection API (Pimpl, RAII, thread-safe push & callbacks).
// External encoders feed standard Annex-B H.264/H.265 directly via sendVideo();
// decoded RTP frames arrive as uniform 4-byte Annex-B via PeerCallbacks::onVideo.
//
#pragma once

#include <fluxrtc/export.hpp>
#include <fluxrtc/pacer.hpp>
#include <fluxrtc/types.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace fluxrtc {

class FLUX_API PeerConnection {
public:
    explicit PeerConnection(const PeerConfig& config, PeerCallbacks callbacks = {});
    ~PeerConnection();

    PeerConnection(const PeerConnection&) = delete;
    PeerConnection& operator=(const PeerConnection&) = delete;
    PeerConnection(PeerConnection&&) noexcept;
    PeerConnection& operator=(PeerConnection&&) noexcept;

    // -----------------------------------------------------------------------
    // Signaling (manual SDP / ICE exchange for P2P or custom signaling servers)
    // -----------------------------------------------------------------------
    [[nodiscard]] Result<std::string> createOffer();
    [[nodiscard]] Result<std::string> createAnswer();
    Status setLocalDescription(std::string_view sdp);
    Status setRemoteDescription(std::string_view sdp);
    Status addIceCandidate(std::string_view candidateSdp);

    // -----------------------------------------------------------------------
    // Direct Media & Data Push (standard Annex-B video, encoded audio, DataChannel)
    // -----------------------------------------------------------------------
    Status sendVideo(std::span<const uint8_t> annexBFrame, int64_t ptsUs);
    Status sendAudio(std::span<const uint8_t> encodedAudio, int64_t ptsUs);
    Status sendData(std::span<const uint8_t> data, DataChannelType type = DataChannelType::Binary);
    Status sendText(std::string_view text);

    // 1-to-N fan-out overloads using an external shared MediaPacer.
    Status sendPacketizedVideo(PacketizedMedia packetized);
    Status sendPacketizedAudio(PacketizedMedia packetized);

    // -----------------------------------------------------------------------
    // Session Control & State Inspection
    // -----------------------------------------------------------------------
    Status requestKeyframe();
    Status close();

    [[nodiscard]] bool isConnected() const noexcept;
    [[nodiscard]] bool isAlive() const noexcept;
    [[nodiscard]] ConnectionState connectionState() const noexcept;
    [[nodiscard]] IceCandidateType iceCandidateType() const noexcept;
    [[nodiscard]] const PeerConfig& config() const noexcept;

    // Internal native peer accessor for signaling helpers (e.g. WhipClient).
    [[nodiscard]] void* nativePeerHandle() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc
