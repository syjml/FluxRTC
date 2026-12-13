//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// C++20 signaling client helper for WHIP / WHEP / SRS / ZLMediaKit servers.
//
#pragma once

#include <fluxrtc/export.hpp>
#include <fluxrtc/peer_connection.hpp>
#include <fluxrtc/types.hpp>

#include <string_view>

namespace fluxrtc {

// Performs SDP offer/answer exchange with a WHIP/WHEP, SRS, or ZLMediaKit server
// and attaches the resulting session to `peer`.
FLUX_API Status connectSignaling(
    PeerConnection& peer,
    std::string_view url,
    SignalingServer server = SignalingServer::WhipWhep);

} // namespace fluxrtc
