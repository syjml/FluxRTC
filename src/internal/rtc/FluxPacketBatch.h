//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Immutable contiguous RTP packet batch shared safely across 1-to-N PeerConnections
// and per-connection O(1) NACK retransmission rings.
//
#pragma once

#include <cstdint>
#include <vector>

namespace fluxrtc::detail {

struct PacketSlice {
    uint32_t offset{0};
    uint32_t length{0};
    uint16_t sequence{0};
};

struct PacketBatch {
    std::vector<uint8_t> storage;      // Contiguous unencrypted RTP packet bytes for one frame
    std::vector<PacketSlice> slices;   // Offset, length, and sequence number per RTP packet
    bool isVideo{true};
};

} // namespace fluxrtc::detail
