//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <fluxrtc/whip_client.hpp>

#include <internal/rtc/FluxWhip.h>
#include <internal/util/fluxavinfo.h>

#include <string>

namespace fluxrtc {

Status connectSignaling(PeerConnection& peer, std::string_view url, SignalingServer server) {
    auto* nativePeer = static_cast<FluxPeer*>(peer.nativePeerHandle());
    if (nativePeer == nullptr) {
        return Status::Error(-1, "PeerConnection is closed or invalid");
    }
    if (url.empty()) {
        return Status::Error(-1, "Signaling URL is empty");
    }

    int32_t err = Flux_Ok;
    switch (server) {
        case SignalingServer::WhipWhep:
            err = whip::connectWhipWhep(nativePeer, url);
            break;
        case SignalingServer::Srs:
            err = whip::connectSfu(nativePeer, url, Flux_Server_Srs);
            break;
        case SignalingServer::ZlMediaKit:
            err = whip::connectSfu(nativePeer, url, Flux_Server_Zlm);
            break;
    }

    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "connectSignaling failed");
}

} // namespace fluxrtc
