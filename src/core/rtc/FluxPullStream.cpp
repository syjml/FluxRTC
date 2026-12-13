//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtp.h>
#include <rtp/FluxRtcp.h>
#include <rtp/FluxRtcpSR.h>
#include <rtp/FluxRtcpXr.h>
#include <rtp/FluxRtcpTWCC.h>
#include <rtp/FluxRtpPacket.h>
#include <internal/util/fluxrtptype.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxSsrc.h>
#include <internal/util/sys/FluxSRtp.h>
#include <internal/util/buffer/FluxBuffer.h>

#include <rtc/FluxRtcRtcp.h>
#include <rtc/FluxPull.h>

#include <cstdlib>
#include <cstring>

FluxRtcPull::FluxRtcPull(FluxRtcContext* context, FluxRtpBuffer* rtpBuffer) {
	if (context == nullptr) {
		return;
	}

	pullStream.request_keyframe = fluxfalse;
	pullStream.twccEnabled = fluxfalse;

	pullStream.rtp.reset();

	pullStream.rtpBuffer = rtpBuffer;
#if Flux_Enable_RTC_Audio
	pullStream.audioTrack = std::make_unique<FluxPullTrackAudio>(context);
#endif
#if Flux_Enable_RTC_Video
	pullStream.videoTrack = std::make_unique<FluxPullTrackVideo>(context);
#endif
	pullStream.twccEnabled = context->twccId > 0 ? 1 : 0;

#if Flux_Enable_TWCC
	const int32_t twcc_id = context->twccId;
	if (pullStream.twccEnabled) {
		if (!pullStream.twcc) {
			pullStream.twcc = std::make_unique<FluxRecvTWCC>();
		}
		pullStream.twccId = twcc_id;
		pullStream.twcc->mediaSsrc = pullStream.videoTrack->session.track.ssrc;
	}
#endif
}

FluxRtcPull::~FluxRtcPull() {
#if Flux_Enable_RTC_Audio
	pullStream.audioTrack.reset();
#endif
#if Flux_Enable_RTC_Video
	pullStream.videoTrack.reset();
#endif
	pullStream.twcc.reset();
}

int32_t FluxRtcPull::onTwcc(FluxRtcContext* context, uint16_t sn) {
	if (context == nullptr) {
		return ERROR_RTC_PLAY;
	}

#if Flux_Enable_TWCC
	if (!pullStream.twcc->isSendtwcc && pullStream.twcc->newSnsIndex > 0 &&
	    pullStream.twcc->newSnsIndex < pullStream.twcc->sns.size()) {
		if (pullStream.twcc->newSnsIndex == pullStream.twcc->sns.size() - 1) {
			pullStream.twcc->sns.clear();
		} else {
			pullStream.twcc->sns.trimThrough(pullStream.twcc->newSnsIndex);
		}
		pullStream.twcc->newSnsIndex = 0;
	}
	const int32_t ind = FLUX_GET_RECV_BUFFER_INDEX(sn);
	pullStream.twcc->tss[ind] = static_cast<int64_t>(fluxrtc::time::steadyMicros());
	pullStream.twcc->sns.insert(sn);
	pullStream.twcc->newRecvSn = sn;
#else
	(void)sn;
#endif
	return Flux_Ok;
}

#if Flux_Enable_RTC_Video
FluxPullTrackVideo* FluxRtcPull::getVideoTrack(FluxRtcContext* context, uint32_t ssrc) {
	if (context == nullptr || !pullStream.videoTrack) {
		return nullptr;
	}
	if (pullStream.videoTrack->hasSsrc(context, ssrc)) {
		return pullStream.videoTrack.get();
	}
	return nullptr;
}
#endif

#if Flux_Enable_RTC_Audio
FluxPullTrackAudio* FluxRtcPull::getAudioTrack(FluxRtcContext* context, uint32_t ssrc) {
	if (context == nullptr || !pullStream.audioTrack) {
		return nullptr;
	}
	if (pullStream.audioTrack->hasSsrc(context, ssrc)) {
		return pullStream.audioTrack.get();
	}
	return nullptr;
}
#endif

void FluxRtcPull::updateRtt(FluxRtcContext* context, uint32_t ssrc, int32_t rtt) {
	if (context == nullptr) {
		return;
	}
#if Flux_Enable_RTC_Video
	if (FluxPullTrackVideo* video_track = getVideoTrack(context, ssrc)) {
		video_track->updateRtt(rtt);
		return;
	}
#endif
#if Flux_Enable_RTC_Audio
	if (FluxPullTrackAudio* audio_track = getAudioTrack(context, ssrc)) {
		audio_track->updateRtt(rtt);
		return;
	}
#endif
}

void FluxRtcPull::updateSendReportTime(FluxRtcContext* context, uint32_t ssrc,
                                       fluxrtc::time::NtpTimestamp* ntp, uint32_t rtp_time) {
	if (context == nullptr) {
		return;
	}
#if Flux_Enable_RTC_Video
	if (FluxPullTrackVideo* video_track = getVideoTrack(context, ssrc)) {
		video_track->updateSendReportTime(ntp, rtp_time);
	}
#endif
#if Flux_Enable_RTC_Audio
	if (FluxPullTrackAudio* audio_track = getAudioTrack(context, ssrc)) {
		audio_track->updateSendReportTime(ntp, rtp_time);
	}
#endif
}

int32_t FluxRtcPull::sendRtcpRr(FluxRtcContext* context) {
	int32_t err = Flux_Ok;
	if (context == nullptr) {
		return ERROR_RTC_PLAY;
	}

#if Flux_Enable_RTC_Video
	if (pullStream.videoTrack && (err = pullStream.videoTrack->sendRtcpRr(context)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "track=%u", pullStream.videoTrack->session.track.ssrc);
	}
#endif

#if Flux_Enable_RTC_Audio
	if (pullStream.audioTrack && (err = pullStream.audioTrack->sendRtcpRr(context)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "track=%u", pullStream.audioTrack->session.ssrc);
	}
#endif

	return err;
}

int32_t FluxRtcPull::sendRtcpXrRrtr(FluxRtcContext* context) {
	int32_t err = Flux_Ok;
	if (context == nullptr) {
		return ERROR_RTC_PLAY;
	}

#if Flux_Enable_RTC_Video
	if (pullStream.videoTrack && (err = pullStream.videoTrack->sendRtcpXrRrtr(context)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "track=%u", pullStream.videoTrack->session.track.ssrc);
	}
#endif

#if Flux_Enable_RTC_Audio
	if (pullStream.audioTrack && (err = pullStream.audioTrack->sendRtcpXrRrtr(context)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "track=%u", pullStream.audioTrack->session.ssrc);
	}
#endif

	return err;
}

int32_t FluxRtcPull::onRtp(FluxRtcContext* context, char* data, int32_t nb_data) {
	int32_t err = Flux_Ok;
	int32_t nb_plaintext = nb_data;
	char* plaintext = data;

	if (context == nullptr) {
		return ERROR_RTC_PLAY;
	}

#if Flux_Enable_TWCC
	if (pullStream.twccEnabled && (data[0] & 0x10)) {
		uint16_t twcc_sn = 0;
		if ((err = fluxrtc::rtp::fastParseTwcc(data, nb_data, pullStream.twccId, twcc_sn)) == Flux_Ok) {
			if ((err = onTwcc(context, twcc_sn)) != Flux_Ok) {
				return fluxrtc::log::errorCode(err, "on twcc");
			}
		}
	}
#endif

#if Flux_Enable_Dtls
	if ((err = context->srtp->unprotectRtp(plaintext, &nb_plaintext)) != Flux_Ok) {
		if (err == srtp_err_status_replay_fail) {
			return Flux_Ok;
		}
		fluxrtc::ByteBuffer b;
		b.reset(data, nb_data);
		FluxRtpHeader h{};
		h.ignore_padding = fluxtrue;

		h.decode(b);
		return fluxrtc::log::errorCode(err,
		                               "marker=%u, pt=%u, seq=%u, ts=%u, ssrc=%u, pad=%u, payload=%uB",
		                               h.marker, h.payload_type, h.sequence, h.timestamp, h.ssrc,
		                               h.padding_length, nb_data - b.pos());
	}
#endif

	pullStream.rtp.reset();
	pullStream.buf.reset(
	    pullStream.rtp.wrap(pullStream.rtpBuffer, plaintext, nb_plaintext), nb_plaintext);

	pullStream.rtp.header.ignore_padding = fluxfalse;

	if ((err = pullStream.rtp.decode(pullStream.buf)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "decode rtp packet");
	}

	const uint32_t ssrc = pullStream.rtp.header.ssrc;

#if Flux_Enable_RTC_Audio
	if (FluxPullTrackAudio* audio_track = getAudioTrack(context, ssrc)) {
		pullStream.rtp.frame_type = FluxFrameTypeAudio;
		if ((err = audio_track->onRtp(context, &pullStream.rtp)) != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "on audio");
		}
		context->stats.onPlayAudioRtp(&pullStream.rtp);
		if ((err = audio_track->onNack(context, &pullStream.rtp)) != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "on nack");
		}
		return err;
	}
#endif

#if Flux_Enable_RTC_Video
	if (FluxPullTrackVideo* video_track = getVideoTrack(context, ssrc)) {
		pullStream.rtp.frame_type = FluxFrameTypeVideo;
		if ((err = video_track->onRtp(context, &pullStream.rtp)) != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "on video");
		}
		context->stats.onPlayVideoRtp(&pullStream.rtp);
		if ((err = video_track->onNack(context, &pullStream.rtp)) != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "on nack");
		}
		return err;
	}
#endif

	return fluxrtc::log::errorCode(ERROR_RTC_RTP, "unknown ssrc=%u,sn=%hu,size=%d",
	                               ssrc, pullStream.rtp.header.sequence, pullStream.rtp.nb);
}

int32_t FluxRtcPull::checkSendNacks(FluxRtcContext* context) {
	int32_t err = Flux_Ok;
	if (context == nullptr) {
		return ERROR_RTC_PLAY;
	}

#if Flux_Enable_RTC_Video
	if (pullStream.videoTrack && (err = pullStream.videoTrack->checkNacks(context)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "video track=%d", pullStream.videoTrack->session.track.ssrc);
	}
#endif

#if Flux_Enable_RTC_Audio
	if (pullStream.audioTrack && (err = pullStream.audioTrack->checkNacks(context)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "audio track=%d", pullStream.audioTrack->session.ssrc);
	}
#endif
	return err;
}

int32_t FluxRtcPull::sendPeriodicTwcc(FluxRtcContext* context) {
	if (context == nullptr) {
		return ERROR_RTC_PLAY;
	}

#if Flux_Enable_TWCC
	if (pullStream.twcc->sns.empty()) {
		return Flux_Ok;
	}
	pullStream.last_time_send_twcc = fluxrtc::time::uptimeMicros();
	pullStream.twcc->isSendtwcc = 1;
	pullStream.twcc->fb_pkt_count = pullStream.twccFbCount;
	pullStream.twccFbCount++;

	flux_send_rtcp_fb_twcc(context, pullStream.twcc.get(), pullStream.twccFbCount);
	pullStream.twcc->isSendtwcc = 0;
#endif
	return Flux_Ok;
}

int32_t FluxRtcPull::onRtcpXr(FluxRtcContext* context, FluxRtcpCommon* rtcp) {
	if (context == nullptr) {
		return ERROR_RTC_PLAY;
	}

	fluxrtc::ByteBuffer stream;
	stream.reset(rtcp->data, rtcp->nb_data);
	stream.skip(1);
	const uint8_t pt = stream.readU8();
	if (pt != kXR) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP_CHECK, "invalid XR packet");
	}

	const uint16_t length = static_cast<uint16_t>((stream.readBe16() + 1) * 4);
	stream.skip(4);

	if (length > rtcp->nb_data) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP_CHECK,
		                               "invalid XR packet, length=%u, nb_buf=%d", length, rtcp->nb_data);
	}

	while (stream.pos() + 4 < length) {
		const uint8_t bt = stream.readU8();
		stream.skip(1);
		const int32_t ptblocklength = stream.readBe16();
		const uint16_t block_length = static_cast<uint16_t>((ptblocklength + 1) * 4);

		if (stream.pos() + block_length - 4 > rtcp->nb_data) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTCP_CHECK,
			                               "invalid XR packet block, block_length=%u, nb_buf=%d",
			                               block_length, rtcp->nb_data);
		}

		if (bt == 5) {
			for (int32_t i = 4; i < block_length; i += 12) {
				const uint32_t ssrc = stream.readBe32();
				const uint32_t lrr = stream.readBe32();
				const uint32_t dlrr = stream.readBe32();

				const auto cur_ntp = fluxrtc::time::NtpTimestamp::fromMillis(
				    fluxrtc::time::uptimeMicros() / 1000);
				const uint32_t compact_ntp = cur_ntp.compact32();

				const int32_t rtt_ntp = static_cast<int32_t>(compact_ntp - lrr - dlrr);
				const int32_t rtt = ((rtt_ntp * 1000) >> 16) + ((rtt_ntp >> 16) * 1000);
				fluxrtc::log::trace("ssrc=%u, compact_ntp=%u, lrr=%u, dlrr=%u, rtt=%d",
				                    ssrc, compact_ntp, lrr, dlrr, rtt);
				if (context->peerInfo->direction == FluxRecvonly) {
					updateRtt(context, ssrc, rtt);
				}
			}
		} else if (bt == 4) {
			stream.skip(4);
			stream.skip(4);
		}
	}

	return Flux_Ok;
}

int32_t FluxRtcPull::onRtcpSr(FluxRtcContext* context, FluxRtcpCommon* rtcp) {
	if (context == nullptr) {
		return ERROR_RTC_PLAY;
	}
	auto flux_ntp = fluxrtc::time::NtpTimestamp::fromNtp(rtcp->sr->ntp);
	updateSendReportTime(context, rtcp->ssrc, &flux_ntp, rtcp->sr->rtp_ts);
	return Flux_Ok;
}

int32_t FluxRtcPull::onRtcp(FluxRtcContext* context, FluxRtcpCommon* rtcp) {
	if (context == nullptr || rtcp == nullptr) {
		return ERROR_RTC_PLAY;
	}
	if (FluxRtcpType_sr == rtcp->header.type) {
		return onRtcpSr(context, rtcp);
	} else if (FluxRtcpType_xr == rtcp->header.type) {
		return onRtcpXr(context, rtcp);
	} else if (FluxRtcpType_sdes == rtcp->header.type || FluxRtcpType_bye == rtcp->header.type) {
		return Flux_Ok;
	}
	return Flux_Ok;
}
