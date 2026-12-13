//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <fluxrtc/pacer.hpp>

#include <internal/rtc/FluxPacketBatch.h>
#include <internal/rtc/FluxPeerConnection.h>
#include <internal/util/fluxavinfo.h>
#include <push/FluxPushDataSession.h>

#include <cstring>
#include <mutex>

namespace fluxrtc {

namespace {

std::shared_ptr<const detail::PacketBatch> buildImmutableBatch(FluxPushData* pushData, bool isVideo) {
    if (pushData == nullptr || pushData->pushData == nullptr) {
        return nullptr;
    }

    auto* dataSession = static_cast<FluxPushDataSession*>(pushData->pushData);
    FluxPacketBuffer* buf = dataSession->pushDataBuffer;
    auto batch = std::make_shared<detail::PacketBatch>();
    batch->isVideo = isVideo;

    if (buf == nullptr || buf->vsize <= 0) {
        flux_pushData_reset(pushData);
        return batch;
    }

    // First pass: calculate total contiguous byte size without losing packet order.
    const uint16_t count = static_cast<uint16_t>(buf->vsize);
    size_t totalBytes = 0;
    uint16_t idx = buf->getIndex;
    for (uint16_t i = 0; i < count; ++i) {
        const FluxPacket& pkt = buf->packetData[idx];
        if (pkt.payload != nullptr && pkt.length > 0) {
            totalBytes += static_cast<size_t>(pkt.length);
        }
        if (++idx >= buf->capacity) {
            idx = 0;
        }
    }

    batch->storage.reserve(totalBytes);
    batch->slices.reserve(count);

    while (FluxPacket* pkt = flux_pkt_getPacket(buf)) {
        if (pkt->payload == nullptr || pkt->length <= 0) {
            continue;
        }
        const uint32_t offset = static_cast<uint32_t>(batch->storage.size());
        const uint32_t length = static_cast<uint32_t>(pkt->length);
        batch->storage.insert(batch->storage.end(), pkt->payload, pkt->payload + length);
        batch->slices.push_back(detail::PacketSlice{
            .offset = offset,
            .length = length,
            .sequence = pkt->sequence,
        });
    }

    // Clear the scratch ring immediately before releasing the pacer lock.
    flux_pushData_reset(pushData);
    return batch;
}

} // namespace

size_t PacketizedMedia::packetCount() const noexcept {
    return batch ? batch->slices.size() : 0;
}

struct MediaPacer::Impl {
    FluxPacer pacer;
    std::mutex mutex;
};

MediaPacer::MediaPacer() : impl_(std::make_unique<Impl>()) {}
MediaPacer::~MediaPacer() = default;
MediaPacer::MediaPacer(MediaPacer&&) noexcept = default;
MediaPacer& MediaPacer::operator=(MediaPacer&&) noexcept = default;

Status MediaPacer::initVideo(VideoCodec codec, int32_t packetCapacity) {
    if (!impl_) return Status::Error(-1, "MediaPacer moved-from");
    std::scoped_lock lock(impl_->mutex);
    const int32_t err = impl_->pacer.initVideo(static_cast<FluxVideoCodec>(codec), packetCapacity);
    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "initVideo failed");
}

Status MediaPacer::initAudio(AudioCodec codec, int32_t sampleRate, int32_t channels) {
    if (!impl_) return Status::Error(-1, "MediaPacer moved-from");
    std::scoped_lock lock(impl_->mutex);
    const int32_t err = impl_->pacer.initAudio(static_cast<FluxAudioCodec>(codec), sampleRate, channels);
    return err == Flux_Ok ? Status::Ok() : Status::Error(err, "initAudio failed");
}

void MediaPacer::reset() {
    if (!impl_) return;
    std::scoped_lock lock(impl_->mutex);
    impl_->pacer.reset();
}

void MediaPacer::resetVideoTime() {
    if (!impl_) return;
    std::scoped_lock lock(impl_->mutex);
    impl_->pacer.resetVideoTime();
}

void MediaPacer::resetAudioTime() {
    if (!impl_) return;
    std::scoped_lock lock(impl_->mutex);
    impl_->pacer.resetAudioTime();
}

PacketizedMedia MediaPacer::packetizeVideo(std::span<const uint8_t> annexBFrame, int64_t ptsUs) {
    if (!impl_ || annexBFrame.empty()) return {};
    std::scoped_lock lock(impl_->mutex);
    FluxFrame frame{};
    frame.payload = const_cast<uint8_t*>(annexBFrame.data());
    frame.nb = static_cast<int32_t>(annexBFrame.size());
    frame.pts = ptsUs;
    FluxPushData* data = impl_->pacer.getVideoData(&frame);
    return PacketizedMedia{buildImmutableBatch(data, true)};
}

PacketizedMedia MediaPacer::packetizeAudio(std::span<const uint8_t> encodedAudio, int64_t ptsUs) {
    if (!impl_ || encodedAudio.empty()) return {};
    std::scoped_lock lock(impl_->mutex);
    FluxFrame frame{};
    frame.payload = const_cast<uint8_t*>(encodedAudio.data());
    frame.nb = static_cast<int32_t>(encodedAudio.size());
    frame.pts = ptsUs;
    FluxPushData* data = impl_->pacer.getAudioData(&frame);
    return PacketizedMedia{buildImmutableBatch(data, false)};
}

} // namespace fluxrtc
