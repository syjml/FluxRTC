//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#pragma once

#if defined(_WIN32)

#include <fluxrtc/types.hpp>
#include <fluxrtc/video_codec.hpp>
#include <fluxrtc/video_frame.hpp>

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace fluxrtc::detail {

/// Native Windows Media Foundation hardware video encoder backed by IMFDXGIDeviceManager.
/// Accepts D3D11Texture GPU frames directly via MFCreateDXGISurfaceBuffer (zero CPU copy),
/// performing GPU-side BGRA->NV12 & scaling via ID3D11VideoProcessor when needed.
class WinMfVideoEncoder {
public:
    WinMfVideoEncoder();
    ~WinMfVideoEncoder();

    WinMfVideoEncoder(const WinMfVideoEncoder&) = delete;
    WinMfVideoEncoder& operator=(const WinMfVideoEncoder&) = delete;

    [[nodiscard]] Status open(const VideoEncoderConfig& config);
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] std::string_view activeCodecName() const noexcept;

    void requestKeyframe() noexcept;
    [[nodiscard]] Status setBitrate(int32_t bitrateBps);

    [[nodiscard]] Status encode(const RawVideoFrameView& frame,
                                std::vector<EncodedVideoPacket>& outPackets);
    [[nodiscard]] Status flush(std::vector<EncodedVideoPacket>& outPackets);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc::detail

#endif // defined(_WIN32)
