//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <push/FluxPushDataSession.h>

#include <internal/util/fluxavinfo.h>
#include <internal/util/sys/FluxLog.h>

#include <cstdlib>
#include <cstring>
#include <vector>

void flux_pushData_reset(FluxPushData* pushData) {
	if (pushData == nullptr || pushData->pushData == nullptr) {
		return;
	}
	FluxPacketBuffer* pushDataBuffer = static_cast<FluxPushDataSession*>(pushData->pushData)->pushDataBuffer;
	pushDataBuffer->getIndex = pushDataBuffer->putIndex = 0;
	pushDataBuffer->vsize = 0;
}

FluxPushAudioData::FluxPushAudioData(FluxAudioCodec codec, uint32_t /*sample*/, uint32_t /*channel*/) {
	constexpr uint32_t rtpCount = 50;
	const uint32_t payloadSize = (codec == Flux_AED_PCMA || codec == Flux_AED_PCMU) ? 256u : 1024u;

	session_ = std::make_unique<FluxPushAudioDataSession>();
	session_->pushDataBuffer = flux_create_packetBuffer(rtpCount, payloadSize);
	flux_create_pushData(&session_->audioData, session_->pushDataBuffer);
	session_->audioPacket = std::make_unique<FluxAudioPacketizer>(
	    static_cast<FluxPushDataSession*>(session_->audioData.pushData));
}

FluxPushAudioData::~FluxPushAudioData() {
	if (!session_) {
		return;
	}
	session_->audioPacket.reset();
	flux_destroy_pushData(&session_->audioData);
	flux_destroy_packetBuffer(session_->pushDataBuffer);
	std::free(session_->pushDataBuffer);
	session_->pushDataBuffer = nullptr;
	session_.reset();
}

void FluxPushAudioData::reset() {
	if (!session_) {
		return;
	}
	flux_pushData_reset(&session_->audioData);
	if (session_->audioPacket) {
		session_->audioPacket->reset();
	}
}

FluxPushData* FluxPushAudioData::getData(FluxFrame* audioFrame) {
	if (!session_ || audioFrame == nullptr || !session_->audioPacket) {
		return nullptr;
	}
	const int32_t err = session_->audioPacket->onAudio(audioFrame);
	return err == Flux_Ok ? &session_->audioData : nullptr;
}

int32_t FluxPushAudioData::pushAudioData(FluxFrame* audioFrame, FluxPushCallback* callback) {
	if (!session_ || audioFrame == nullptr || callback == nullptr) {
		return 1;
	}
	FluxPushData* pushData = getData(audioFrame);
	if (pushData == nullptr) {
		return 1;
	}
	if (callback->onAudioData) {
		callback->onAudioData(pushData);
	}
	return Flux_Ok;
}

FluxPushData* FluxPushAudioData::data() noexcept {
	return session_ ? &session_->audioData : nullptr;
}

namespace {

bool classifyNalu(FluxVideoCodec codec, const FluxNaluSpan& nalu, FluxH2645Conf* conf,
                  bool& isKeyframe, bool& shouldSend) {
	isKeyframe = false;
	shouldSend = false;

	if (codec == Flux_VED_H264) {
		if (nalu.nb < 1) return false;
		const uint8_t naluType = nalu.data[0] & kNalTypeMask;

		if (naluType == FluxAvcNaluTypeSPS) {
			if (conf) {
				if (nalu.nb <= static_cast<int32_t>(sizeof(conf->sps))) {
					std::memcpy(conf->sps, nalu.data, static_cast<size_t>(nalu.nb));
					conf->spsLen = nalu.nb;
				} else {
					fluxrtc::log::error("h264 sps too large (%d > %d)", nalu.nb, static_cast<int32_t>(sizeof(conf->sps)));
				}
			}
			return true;
		}
		if (naluType == FluxAvcNaluTypePPS) {
			if (conf) {
				if (nalu.nb <= static_cast<int32_t>(sizeof(conf->pps))) {
					std::memcpy(conf->pps, nalu.data, static_cast<size_t>(nalu.nb));
					conf->ppsLen = nalu.nb;
				} else {
					fluxrtc::log::error("h264 pps too large (%d > %d)", nalu.nb, static_cast<int32_t>(sizeof(conf->pps)));
				}
			}
			return true;
		}
		if (naluType == FluxAvcNaluTypeAccessUnitDelimiter ||
		    naluType == FluxAvcNaluTypeEOSequence ||
		    naluType == FluxAvcNaluTypeEOStream ||
		    naluType == FluxAvcNaluTypeFilterData) {
			return true;
		}
		if (naluType == FluxAvcNaluTypeIDR) {
			isKeyframe = true;
			shouldSend = true;
			return true;
		}
		if (naluType == FluxAvcNaluTypeSEI ||
		    fluxrtc::nalu::isH264Vcl(naluType) ||
		    naluType == FluxAvcNaluTypeLayerWithoutPartition ||
		    naluType == FluxAvcNaluTypeCodedSliceExt) {
			shouldSend = true;
			return true;
		}
		return true;
	}

	if (codec == Flux_VED_H265) {
		if (nalu.nb < 2) return false;
		const uint8_t naluType = FLUX_HEVC_NALU_TYPE(nalu.data[0]);

		if (naluType == FLUX_NAL_UNIT_VPS) {
			if (conf) {
				if (nalu.nb <= static_cast<int32_t>(sizeof(conf->vps))) {
					std::memcpy(conf->vps, nalu.data, static_cast<size_t>(nalu.nb));
					conf->vpsLen = nalu.nb;
				} else {
					fluxrtc::log::error("h265 vps too large (%d > %d)", nalu.nb, static_cast<int32_t>(sizeof(conf->vps)));
				}
			}
			return true;
		}
		if (naluType == FLUX_NAL_UNIT_SPS) {
			if (conf) {
				if (nalu.nb <= static_cast<int32_t>(sizeof(conf->sps))) {
					std::memcpy(conf->sps, nalu.data, static_cast<size_t>(nalu.nb));
					conf->spsLen = nalu.nb;
				} else {
					fluxrtc::log::error("h265 sps too large (%d > %d)", nalu.nb, static_cast<int32_t>(sizeof(conf->sps)));
				}
			}
			return true;
		}
		if (naluType == FLUX_NAL_UNIT_PPS) {
			if (conf) {
				if (nalu.nb <= static_cast<int32_t>(sizeof(conf->pps))) {
					std::memcpy(conf->pps, nalu.data, static_cast<size_t>(nalu.nb));
					conf->ppsLen = nalu.nb;
				} else {
					fluxrtc::log::error("h265 pps too large (%d > %d)", nalu.nb, static_cast<int32_t>(sizeof(conf->pps)));
				}
			}
			return true;
		}
		if (naluType == FLUX_NAL_UNIT_ACCESS_UNIT_DELIMITER ||
		    naluType == FLUX_NAL_UNIT_EOS ||
		    naluType == FLUX_NAL_UNIT_EOB ||
		    naluType == FLUX_NAL_UNIT_FILLER_DATA) {
			return true;
		}
		if (fluxrtc::nalu::isH265Keyframe(naluType)) {
			isKeyframe = true;
			shouldSend = true;
			return true;
		}
		if (fluxrtc::nalu::isH265Sei(naluType) || fluxrtc::nalu::isH265Vcl(naluType)) {
			shouldSend = true;
			return true;
		}
		return true;
	}

	return false;
}

} // namespace

FluxPushVideoData::FluxPushVideoData(FluxVideoCodec codec, uint32_t pktCount) {
	session_ = std::make_unique<FluxPushVideoDataSession>();
	session_->pushDataBuffer = flux_create_packetBuffer(pktCount, kRtpPacketSize);
	session_->codec = codec;
	flux_create_pushData(&session_->videoData, session_->pushDataBuffer);

	auto* dataSession = static_cast<FluxPushDataSession*>(session_->videoData.pushData);
	if (codec == Flux_VED_H264) {
		session_->videoPacket = createH264VideoPacketizer(dataSession);
	} else if (codec == Flux_VED_H265) {
		session_->videoPacket = createH265VideoPacketizer(dataSession);
	}
}

FluxPushVideoData::~FluxPushVideoData() {
	if (!session_) {
		return;
	}
	session_->videoPacket.reset();
	flux_destroy_pushData(&session_->videoData);
	flux_destroy_packetBuffer(session_->pushDataBuffer);
	std::free(session_->pushDataBuffer);
	session_->pushDataBuffer = nullptr;
	session_.reset();
}

void FluxPushVideoData::reset() {
	if (!session_) {
		return;
	}
	flux_pushData_reset(&session_->videoData);
	if (session_->videoPacket) {
		session_->videoPacket->reset();
	}
}

bool FluxPushVideoData::hasMediaPayload(const FluxFrame* videoFrame) const {
	if (!session_ || videoFrame == nullptr || videoFrame->payload == nullptr || videoFrame->nb <= 0) {
		return false;
	}

	int32_t cursor = 0;
	FluxNaluSpan nalu{};
	while (fluxrtc::nalu::next(videoFrame->payload, videoFrame->nb, cursor, nalu)) {
		bool isKey = false;
		bool shouldSend = false;
		if (classifyNalu(session_->codec, nalu, nullptr, isKey, shouldSend) && shouldSend) {
			return true;
		}
	}
	return false;
}

FluxPushData* FluxPushVideoData::getData(FluxFrame* videoFrame) {
	if (!session_ || !session_->videoPacket || videoFrame == nullptr ||
	    videoFrame->payload == nullptr || videoFrame->nb <= 0) {
		return nullptr;
	}

	int32_t cursor = 0;
	int32_t naluCount = 0;
	bool hasKeyframe = false;
	std::vector<FluxNaluSpan> sendList;
	sendList.reserve(16);

	FluxNaluSpan nalu{};
	while (fluxrtc::nalu::next(videoFrame->payload, videoFrame->nb, cursor, nalu)) {
		bool isKey = false;
		bool shouldSend = false;
		naluCount++;

		if (!classifyNalu(session_->codec, nalu, &session_->conf, isKey, shouldSend)) {
			continue;
		}
		if (isKey) {
			hasKeyframe = true;
		}
		if (shouldSend) {
			sendList.push_back(nalu);
		}
	}

	if (naluCount == 0) {
		fluxrtc::log::warn("video frame has no Annex-B start code (nb=%d), dropped", videoFrame->nb);
		return &session_->videoData;
	}

	// Parameter-set-only config frame: cached in session_->conf, emit 0 RTP packets safely.
	if (sendList.empty()) {
		return &session_->videoData;
	}

	int32_t err = Flux_Ok;
	if (hasKeyframe) {
		bool confReady = false;
		if (session_->codec == Flux_VED_H264) {
			confReady = (session_->conf.spsLen > 0 && session_->conf.ppsLen > 0);
		} else if (session_->codec == Flux_VED_H265) {
			confReady = (session_->conf.vpsLen > 0 && session_->conf.spsLen > 0 && session_->conf.ppsLen > 0);
		}

		if (confReady) {
			err = session_->videoPacket->onMeta(&session_->conf, videoFrame->pts);
			if (err != Flux_Ok) {
				return nullptr;
			}
		} else {
			fluxrtc::log::warn("keyframe arrived before complete parameter sets (codec=%d)", session_->codec);
		}
	}

	for (size_t i = 0; i < sendList.size(); ++i) {
		FluxFrame naluFrame = *videoFrame;
		const fluxbool isLast = (i + 1 == sendList.size()) ? fluxtrue : fluxfalse;
		naluFrame.payload = sendList[i].data;
		naluFrame.nb = sendList[i].nb;
		naluFrame.frametype = hasKeyframe ? FLUX_Frametype_I : FLUX_Frametype_P;

		err = session_->videoPacket->onVideo(&naluFrame, isLast);
		if (err != Flux_Ok) {
			break;
		}
	}

	return err == Flux_Ok ? &session_->videoData : nullptr;
}

int32_t FluxPushVideoData::pushVideoData(FluxFrame* videoFrame, FluxPushCallback* callback) {
	if (!session_ || videoFrame == nullptr || callback == nullptr) {
		return 1;
	}
	FluxPushData* pushData = getData(videoFrame);
	if (pushData == nullptr) {
		return 1;
	}
	if (callback->onVideoData) {
		callback->onVideoData(pushData);
	}
	return Flux_Ok;
}

FluxPushData* FluxPushVideoData::data() noexcept {
	return session_ ? &session_->videoData : nullptr;
}

FluxPacketBuffer* FluxPushVideoData::packetBuffer() noexcept {
	return session_ ? session_->pushDataBuffer : nullptr;
}
