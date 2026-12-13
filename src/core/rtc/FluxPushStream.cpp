//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtc/FluxPushStream.h>

#include <rtc/FluxPush.h>
#include <rtc/FluxRtcRtcp.h>
#include <rtc/FluxBandwidth.h>

#include <rtp/FluxRtpPacket.h>
#include <internal/util/fluxrtptype.h>
#include <rtp/FluxRtcpPsfbCommon.h>

#include <internal/util/sys/FluxLog.h>

#include <algorithm>
#include <cstring>

namespace {

constexpr size_t kSrtpAuthTagHeadroom = 64;

void ensurePacketBufferCapacity(std::vector<uint8_t>& buf, size_t payloadLen) {
	const size_t required = std::max<size_t>(kRtpPacketSize, payloadLen + kSrtpAuthTagHeadroom);
	if (buf.size() < required) {
		buf.resize(required);
	}
}

} // namespace

FluxRtcPush::FluxRtcPush(uint32_t audioSsrc, uint32_t videoSsrc) {
	pubStream.mw_msgs = 0;
	pubStream.audioSsrc = audioSsrc;
	pubStream.videoSsrc = videoSsrc;
	pubStream.sendBuffer.resize(kRtpPacketSize);
	pubStream.nackBuffer.resize(kRtpPacketSize);
}

int32_t FluxRtcPush::onRtcpRr(FluxRtcContext* context, FluxRtcpCommon* rtcp) {
	if (rtcp->ssrc == pubStream.audioSsrc) {
		return context->stats.onRecvRr(fluxtrue, rtcp);
	}
	if (rtcp->ssrc == pubStream.videoSsrc) {
		return context->stats.onRecvRr(fluxfalse, rtcp);
	}
	return Flux_Ok;
}

int32_t FluxRtcPush::onRtcpXr(FluxRtcContext* /*context*/, FluxRtcpCommon* /*rtcp*/) {
	return Flux_Ok;
}

int32_t FluxRtcPush::checkTwcc(FluxRtcContext* context) {
	int32_t err = Flux_Ok;
#if Flux_Enable_TWCC
	err = context->bandwidth.checkByTwcc(&context->twcc.session);
#else
	(void)context;
#endif
	return err;
}

int32_t FluxRtcPush::checkBandwidth(FluxRtcContext* context) {
	return context->bandwidth.checkBandWidth(
	    &context->stats, context->peerInfo, context->peerCallback, pubStream.videoSsrc);
}

int32_t FluxRtcPush::onRecvNack(FluxRtcContext* context, fluxbool isVideo, FluxRtcpNack* nack) {
	if (context == nullptr || nack == nullptr) {
		return ERROR_RTC_PUBLISH;
	}
	if (nack->vsize == 0) {
		return Flux_Ok;
	}

	const uint32_t ssrc = isVideo ? pubStream.videoSsrc : pubStream.audioSsrc;

	for (uint32_t i = 0; i < nack->vsize; ++i) {
		const uint16_t seq = nack->nacks[i];
		uint32_t pktLen = 0;
		bool found = false;

		{
			std::scoped_lock lock(nackMutex_);
			const NackSlot& slot = isVideo
			                           ? videoNackSlots_[seq & (kVideoNackCapacity - 1)]
			                           : audioNackSlots_[seq & (kAudioNackCapacity - 1)];
			if (slot.occupied && slot.sequence == seq && slot.batch &&
			    slot.sliceIndex < slot.batch->slices.size()) {
				const auto& slice = slot.batch->slices[slot.sliceIndex];
				if (slice.length > 0 &&
				    static_cast<size_t>(slice.offset) + slice.length <= slot.batch->storage.size()) {
					ensurePacketBufferCapacity(pubStream.nackBuffer, slice.length);
					std::memcpy(pubStream.nackBuffer.data(),
					            slot.batch->storage.data() + slice.offset,
					            slice.length);
					pktLen = slice.length;
					found = true;
				}
			}
		}

		if (!found) {
			continue;
		}

		uint8_t* buffer = pubStream.nackBuffer.data();
		if (isVideo) {
			flux_push_videoPacket(context, ssrc, buffer, pktLen);
		} else {
			flux_push_audioPacket(context, ssrc, buffer);
		}

		context->stats.sendStats.nackCount++;
		const int32_t err = flux_send_nackpacket(context, reinterpret_cast<char*>(buffer), static_cast<int32_t>(pktLen));
		if (err != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "raw send");
		}
	}

	return Flux_Ok;
}

int32_t FluxRtcPush::onRtcpNack(FluxRtcContext* context, FluxRtcpCommon* rtcp) {
	if (context == nullptr || rtcp == nullptr || rtcp->nack == nullptr) {
		return ERROR_RTC_PUBLISH;
	}

	fluxbool isVideo = fluxtrue;
	const uint32_t ssrc = rtcp->nack->mediaSsrc;

#if Flux_Enable_RTC_Audio
	if (ssrc == pubStream.audioSsrc) isVideo = fluxfalse;
#endif
#if Flux_Enable_RTC_Video
	if (ssrc == pubStream.videoSsrc) isVideo = fluxtrue;
#endif
	if (!ssrc) {
		return fluxrtc::log::errorCode(Flux_Ok, "track response nack  ssrc=%u", ssrc);
	}
	const int32_t err = onRecvNack(context, isVideo, rtcp->nack);
	if (err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "track response nack.  ssrc=%u", ssrc);
	}
	return err;
}

int32_t FluxRtcPush::onRtcpPsFeedback(FluxRtcContext* context, FluxRtcpCommon* rtcp) {
	if (context == nullptr) {
		return ERROR_RTC_PUBLISH;
	}

	const uint8_t fmt = rtcp->header.rc;
	switch (fmt) {
	case kPLI:
		if (pubStream.videoSsrc) {
			flux_do_request_keyframe(context, pubStream.videoSsrc);
		}
		break;
	case kSLI:
		fluxrtc::log::info("sli");
		break;
	case kRPSI:
		fluxrtc::log::info("rpsi");
		break;
	case kFIR:
		if (pubStream.videoSsrc) {
			flux_do_request_keyframe(context, pubStream.videoSsrc);
		}
		break;
	case kAFB:
		fluxrtc::log::info("afb");
		break;
	default:
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "unknown payload specific feedback=%u", fmt);
	}

	return Flux_Ok;
}

int32_t FluxRtcPush::onRtcp(FluxRtcContext* context, FluxRtcpCommon* rtcp) {
	if (context == nullptr || rtcp == nullptr) {
		return ERROR_RTC_PUBLISH;
	}

	if (FluxRtcpType_rr == rtcp->header.type) {
		return onRtcpRr(context, rtcp);
	} else if (FluxRtcpType_rtpfb == rtcp->header.type) {
		return onRtcpNack(context, rtcp);
	} else if (FluxRtcpType_psfb == rtcp->header.type) {
		return onRtcpPsFeedback(context, rtcp);
	} else if (FluxRtcpType_xr == rtcp->header.type) {
		return onRtcpXr(context, rtcp);
	} else if (FluxRtcpType_bye == rtcp->header.type) {
		return Flux_Ok;
	}
	return Flux_Ok;
}

int32_t FluxRtcPush::sendRtcpSr(FluxRtcContext* context) {
	if (flux_send_rtcp_sr(context, fluxtrue, pubStream.audioSsrc) != Flux_Ok) {
		return fluxrtc::log::errorCode(1, "send audio sr fail");
	}
	if (flux_send_rtcp_sr(context, fluxfalse, pubStream.videoSsrc) != Flux_Ok) {
		return fluxrtc::log::errorCode(1, "send video sr fail");
	}
	return Flux_Ok;
}

int32_t FluxRtcPush::onVideo(FluxRtcContext* context,
                             const std::shared_ptr<const fluxrtc::detail::PacketBatch>& videoBatch) {
	if (context == nullptr) {
		return ERROR_RTC_PUBLISH;
	}
	if (!videoBatch || videoBatch->slices.empty()) {
		return Flux_Ok;
	}

	{
		std::scoped_lock lock(nackMutex_);
		for (size_t i = 0; i < videoBatch->slices.size(); ++i) {
			const auto& slice = videoBatch->slices[i];
			videoNackSlots_[slice.sequence & (kVideoNackCapacity - 1)] = NackSlot{
			    .batch = videoBatch,
			    .sliceIndex = static_cast<uint32_t>(i),
			    .sequence = slice.sequence,
			    .occupied = true,
			};
		}
	}

	int32_t err = Flux_Ok;
	for (const auto& slice : videoBatch->slices) {
		if (slice.length == 0 ||
		    static_cast<size_t>(slice.offset) + slice.length > videoBatch->storage.size()) {
			continue;
		}
		ensurePacketBufferCapacity(pubStream.sendBuffer, slice.length);
		uint8_t* buffer = pubStream.sendBuffer.data();
		std::memcpy(buffer, videoBatch->storage.data() + slice.offset, slice.length);

		flux_push_videoPacket(context, pubStream.videoSsrc, buffer, slice.length);
		context->stats.onPubVideoRtp(static_cast<int32_t>(slice.length));
		if ((err = flux_send_avpacket2(context, buffer, slice.length)) != Flux_Ok) {
			break;
		}
	}
	return err;
}

int32_t FluxRtcPush::onAudio(FluxRtcContext* context,
                             const std::shared_ptr<const fluxrtc::detail::PacketBatch>& audioBatch) {
	if (context == nullptr) {
		return ERROR_RTC_PUBLISH;
	}
	if (!audioBatch || audioBatch->slices.empty()) {
		return Flux_Ok;
	}

	{
		std::scoped_lock lock(nackMutex_);
		for (size_t i = 0; i < audioBatch->slices.size(); ++i) {
			const auto& slice = audioBatch->slices[i];
			audioNackSlots_[slice.sequence & (kAudioNackCapacity - 1)] = NackSlot{
			    .batch = audioBatch,
			    .sliceIndex = static_cast<uint32_t>(i),
			    .sequence = slice.sequence,
			    .occupied = true,
			};
		}
	}

	int32_t err = Flux_Ok;
	for (const auto& slice : audioBatch->slices) {
		if (slice.length == 0 ||
		    static_cast<size_t>(slice.offset) + slice.length > audioBatch->storage.size()) {
			continue;
		}
		ensurePacketBufferCapacity(pubStream.sendBuffer, slice.length);
		uint8_t* buffer = pubStream.sendBuffer.data();
		std::memcpy(buffer, audioBatch->storage.data() + slice.offset, slice.length);

		flux_push_audioPacket(context, pubStream.audioSsrc, buffer);
		if ((err = flux_send_avpacket2(context, buffer, slice.length)) != Flux_Ok) {
			break;
		}
	}
	return err;
}
