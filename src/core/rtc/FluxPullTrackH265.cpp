//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtc/FluxPullTrackH265.h>

#include <rtc/FluxRtcRtcp.h>
#include <rtp/FluxRtpHeader.h>
#include <internal/util/fluxrtptype.h>
#include <rtp/FluxRtpFUAPayload.h>

#include <rtc/FluxPullTrack.h>
#include <rtp/FluxRtpRawPayload.h>
#include <rtp/FluxRtpSTAPPayload.h>


#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxEndian.h>
#include <internal/util/sys/FluxTime.h>
#include <internal/video/FluxMeta.h>
#include <internal/video/FluxNalu.h>


#include <internal/util/fluxavinfo.h>


static void flux_clear_cached_video(FluxPullTrackH265 *track) {
	int32_t i;
	for (i = 0; i < FLUX_RTC_RECV_BUFFER_COUNT; i++) {
		if (track->cache_video_pkts[i].in_use) {
			std::memset(&track->cache_video_pkts[i], 0,
					sizeof(FluxH265PacketCache));
		}
	}
}

static int32_t flux_put_frame_video(FluxRtcContext *context,
		FluxPullTrackH265 *track, char *p, int64_t timestamp, int32_t nb) {
    if(nb>FLUX_VIDEO_ENCODE_BUFFER_LEN){
        fluxrtc::log::error("frame size is too large.size=%d",nb);
        return Flux_Ok;
    }
	track->videoFrame.uid = track->uid;
	track->videoFrame.payload = (uint8_t*) p;
	track->videoFrame.nb = nb;
	track->videoFrame.pts = timestamp;
	track->videoFrame.mediaType=Flux_VED_H265;
	if (context && context->peerCallback->recvCallback.receiveVideo) {
			context->peerCallback->recvCallback.receiveVideo(&track->videoFrame);
	}
	return Flux_Ok;
}


static int32_t flux_check_frame_complete(FluxPullTrackH265 *track,
		const uint16_t start, const uint16_t end) {
	uint16_t cnt = (end - start + 1);
	uint16_t fu_s_c = 0;
	uint16_t fu_e_c = 0;
	uint16_t i;
	int32_t index;
	FluxH265PacketCache *pkt;
	for (i = 0; i < cnt; ++i) {
		index = flux_cache_index((start + i));
		pkt = &track->cache_video_pkts[index];
		if (pkt->nalu_type == H265_kFuA) {
			if (pkt->fua2.start) {
				++fu_s_c;
			}

			if (pkt->fua2.end) {
				++fu_e_c;
			}
		}
	}

	return fu_s_c == fu_e_c;
}

static int32_t flux_find_next_lost_sn(FluxPullTrackH265 *track,
		uint16_t current_sn, uint16_t *end_sn) {
	uint16_t lost_sn;
	int32_t i,index;
	uint32_t last_ts =
			track->cache_video_pkts[flux_cache_index(track->header_sn)].ts;
	for (i = 0; i < FLUX_RTC_RECV_BUFFER_COUNT; ++i) {
		lost_sn = current_sn + i;
		index = flux_cache_index(lost_sn);

		if (!track->cache_video_pkts[index].in_use) {
			return lost_sn;
		}
		//check time first, avoid two small frame mixed case decode fail
		if (last_ts != track->cache_video_pkts[index].ts) {
			*end_sn = lost_sn - 1;
			return -1;
		}

		if (track->cache_video_pkts[index].end) {
			*end_sn = lost_sn;
			return -1;
		}
	}

	fluxrtc::log::error(
			"the cache is mess. the packet count of video frame is more than %u",
			FLUX_RTC_RECV_BUFFER_COUNT);
	return -2;
}


static fluxbool flux_h265_ap_has_keyframe(const char* payload, int32_t nb) {
	int32_t offset = 2;
	if (payload == NULL || nb < 6)
		return fluxfalse;
	while (offset + 2 <= nb) {
		uint16_t naluSize = ((uint16_t)(uint8_t)payload[offset] << 8) | (uint8_t)payload[offset + 1];
		offset += 2;
		if (naluSize < 2 || offset + naluSize > nb)
			break;
		uint8_t naluType = FLUX_HEVC_NALU_TYPE((uint8_t)payload[offset]);
		if (naluType == FLUX_NAL_UNIT_VPS || naluType == FLUX_NAL_UNIT_SPS ||
			naluType == FLUX_NAL_UNIT_PPS || fluxrtc::nalu::isH265Keyframe(naluType)) {
			return fluxtrue;
		}
		offset += naluSize;
	}
	return fluxfalse;
}

static int32_t flux_is_keyframe2(FluxH265PacketCache *pkt) {
	if (pkt == NULL)
		return fluxfalse;
	if (pkt->nalu_type == H265_kStapA) {
		return flux_h265_ap_has_keyframe(pkt->payload, pkt->nb);
	}
	if (pkt->nalu_type == H265_kFuA) {
		if (pkt->fua2.start && fluxrtc::nalu::isH265Keyframe((uint8_t)pkt->fua2.nalu_type)) {
			return fluxtrue;
		}
		return fluxfalse;
	}
	if ((pkt->nalu_type == FLUX_NAL_UNIT_VPS)
			|| (pkt->nalu_type == FLUX_NAL_UNIT_SPS)
			|| (pkt->nalu_type == FLUX_NAL_UNIT_PPS)
			|| fluxrtc::nalu::isH265Keyframe((uint8_t)pkt->nalu_type)) {
		return fluxtrue;
	}
	return fluxfalse;
}


static int32_t flux_is_keyframe(FluxRtpPacket *pkt) {
	if (pkt == NULL || pkt->payload == NULL || pkt->nb < 2)
		return fluxfalse;
	if (pkt->nalu_type == H265_kStapA) {
		return flux_h265_ap_has_keyframe(pkt->payload, pkt->nb);
	}
	if (pkt->nalu_type == H265_kFuA) {
		if (pkt->nb >= 3) {
			uint8_t fuHeader = (uint8_t)pkt->payload[2];
			if ((fuHeader & kStart) && fluxrtc::nalu::isH265Keyframe(fuHeader & 0x3F)) {
				return fluxtrue;
			}
		}
		return fluxfalse;
	}
	if ((pkt->nalu_type == FLUX_NAL_UNIT_VPS)
			|| (pkt->nalu_type == FLUX_NAL_UNIT_SPS)
			|| (pkt->nalu_type == FLUX_NAL_UNIT_PPS)
			|| fluxrtc::nalu::isH265Keyframe((uint8_t)pkt->nalu_type)) {
		return fluxtrue;
	}
	return fluxfalse;
}



static void flux_copy(FluxPullTrackH265 *track, FluxRtpPacket *src,
		FluxH265PacketCache *pkt) {
	pkt->sn = src->header.sequence;
	pkt->end = src->header.marker;

	// For performance issue, do not copy the unused field.

	pkt->ts = src->header.timestamp;
	pkt->nalu_type = src->nalu_type;

	pkt->payload = src->payload;
	pkt->nb = src->nb;

	if (pkt->nalu_type == H265_kFuA) {
		track->buf.reset(src->payload, src->nb);
		pkt->fua2.decode(track->buf);
		pkt->payload = track->buf.head();
		pkt->nb = track->buf.left();
	}
}

static int32_t flux_packet_video(FluxRtcContext *context,
		FluxPullTrackH265 *track, const uint16_t start, const uint16_t end) {
	int32_t nalu_len,sn,j ;
	int32_t err = Flux_Ok;
	uint16_t index,i,tail_sn;
	uint16_t cnt = end - start + 1;
	FluxH265PacketCache *pkt;
	FluxH265PacketCache *header = &track->cache_video_pkts[flux_cache_index(
			start)];
	int64_t timestamp = header->ts;
	char *p = track->video_buffer;
	char *p_end = track->video_buffer + FLUX_VIDEO_ENCODE_BUFFER_LEN;
	fluxbool overflow = fluxfalse;
	fluxbool is_key = fluxfalse;

	for (i = 0; i < cnt; ++i) {
		index = flux_cache_index((start + i));
		if (flux_is_keyframe2(&track->cache_video_pkts[index])) {
			is_key = fluxtrue;
			break;
		}
	}

	if (is_key) {
		track->videoFrame.frametype=FLUX_Frametype_I;
		track->key_frame_ts = -1;
	} else {
		track->videoFrame.frametype=FLUX_Frametype_P;
	}

	nalu_len = 0;
	for (i = 0; i < cnt; ++i) {
		index = flux_cache_index((start + i));
		pkt = &track->cache_video_pkts[index];
		track->cache_video_pkts[index].in_use = fluxfalse;

		if (overflow) {
			std::memset(pkt, 0, sizeof(FluxH265PacketCache));
			continue;
		}

		if (pkt->nalu_type == H265_kFuA) {
			if (pkt->nb > 0) {
				if (pkt->fua2.start) {
					if (p + 6 + pkt->nb > p_end) {
						overflow = fluxtrue;
						fluxrtc::log::error("h265 fu start overflow");
						std::memset(pkt, 0, sizeof(FluxH265PacketCache));
						continue;
					}
					nalu_len = pkt->nb + 2;
					p += 4;
					*p++ = pkt->fua2.nalu_type << 1;
					*p++ = (pkt->fua2.header1 & 0x07) ? pkt->fua2.header1 : 0x01;
					std::memcpy(p, pkt->payload, pkt->nb);
					p += pkt->nb;
				} else {
					if (p + pkt->nb > p_end) {
						overflow = fluxtrue;
						fluxrtc::log::error("h265 fu cont overflow");
						std::memset(pkt, 0, sizeof(FluxH265PacketCache));
						continue;
					}
					nalu_len += pkt->nb;
					std::memcpy(p, pkt->payload, pkt->nb);
					p += pkt->nb;
					if (pkt->fua2.end && (p - (4 + nalu_len)) >= track->video_buffer) {
						//write start code back
						fluxrtc::endian::putBe32(p - (4 + nalu_len), 1);
					}
				}
				pkt->fua2.start = pkt->fua2.end = fluxfalse;
				pkt->fua2.nri = pkt->fua2.nalu_type = (FluxHevcNaluType) 0;
				pkt->fua2.header1 = 0;
				continue;
			}
		}

		if (pkt->nalu_type == H265_kStapA) {
			fluxrtc::ByteBuffer stap_buf;
			stap_buf.reset(pkt->payload, pkt->nb);
			track->stapData.reset();
			track->stapData.decodeH265(stap_buf);

			for (j = 0; j < track->stapData.nalus.size(); ++j) {
				FluxSample *sample = &track->stapData.nalus[j];
				if (sample->nb > 0) {
					if (p + 4 + sample->nb > p_end) {
						overflow = fluxtrue;
						fluxrtc::log::error("h265 ap overflow");
						break;
					}
					fluxrtc::endian::putBe32(p, 1);
					p += 4;
					std::memcpy(p, sample->bytes, sample->nb);
					p += sample->nb;
				}
			}
			track->stapData.reset();
			continue;
		}

		if (pkt->payload) {
			if (pkt->nb > 0) {
				if (p + 4 + pkt->nb > p_end) {
					overflow = fluxtrue;
					fluxrtc::log::error("h265 raw nalu overflow");
					std::memset(pkt, 0, sizeof(FluxH265PacketCache));
					continue;
				}
				fluxrtc::endian::putBe32(p, 1);
				p += 4;
				std::memcpy(p, pkt->payload, pkt->nb);
				p += pkt->nb;

				pkt->payload = NULL;

				continue;
			}
		}
		std::memset(&track->cache_video_pkts[index], 0,
				sizeof(FluxH265PacketCache));
	}

	if (!overflow && p > track->video_buffer) {
		if ((err = flux_put_frame_video(context, track, track->video_buffer,
				timestamp, p - track->video_buffer)) != Flux_Ok) {
			fluxrtc::log::warn("fail to pack video frame");
		}
	}

	track->header_sn = end + 1;
	tail_sn = 0;
	sn = flux_find_next_lost_sn(track, track->header_sn,&tail_sn);
	if (-1 == sn) {
		if (flux_check_frame_complete(track, track->header_sn,
				tail_sn)) {
			err = flux_packet_video(context, track, track->header_sn,
					tail_sn);
		}
	} else if (-2 == sn) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "video cache is overflow");
	} else {
		track->lost_sn = sn;
	}

	return err;
}

static int32_t flux_packet_video_key_frame(FluxRtcContext *context,
		FluxPullTrackH265 *track, FluxRtpPacket *pkt) {
	int32_t sn ;
	int32_t err = Flux_Ok;
	uint16_t tail_sn;
	uint16_t index = flux_cache_index(pkt->header.sequence);

	if (-1 == track->key_frame_ts) {
		track->key_frame_ts = pkt->header.timestamp;
		track->header_sn = pkt->header.sequence;
		track->lost_sn = track->header_sn + 1;
		flux_clear_cached_video(track);
	} else if (track->key_frame_ts != pkt->header.timestamp) {
		//new key frame, clean cache
		track->key_frame_ts = pkt->header.timestamp;
		track->header_sn = pkt->header.sequence;
		track->lost_sn = track->header_sn + 1;
		flux_clear_cached_video(track);
	}

	track->cache_video_pkts[index].in_use = fluxtrue;
	flux_copy(track, pkt, &track->cache_video_pkts[index]);

	sn = track->lost_sn;
	tail_sn = 0;
	if (fluxrtc::math::rtpSeqDistance(track->header_sn, pkt->header.sequence) < 0) {
		// When receive previous pkt in the same frame, update header sn;
		track->header_sn = pkt->header.sequence;
		sn = flux_find_next_lost_sn(track, track->header_sn, &tail_sn);
	} else if (track->lost_sn == pkt->header.sequence) {
		sn = flux_find_next_lost_sn(track, track->lost_sn, &tail_sn);
	}

	if (-1 == sn) {
		if (flux_check_frame_complete(track, track->header_sn,
				tail_sn)) {
			if ((err = flux_packet_video(context, track,
					track->header_sn, tail_sn)) != Flux_Ok) {
				err = fluxrtc::log::errorCode(err, "fail to packet key frame");
			}
		}
	} else if (-2 == sn) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "video cache is overflow");
	} else {
		track->lost_sn = (uint16_t) sn;
	}

	return err;
}

int32_t flux_pulltrackH265_on_rtp(FluxRtcContext *context, FluxPullTrackH265 *track,
		FluxRtpPacket *src) {
	uint16_t tail_sn;
	int32_t index,sn,i ;
	int32_t err = Flux_Ok;
	if (src == NULL || src->payload == NULL || src->nb < 2) {
		return Flux_Ok;
	}
	src->nalu_type = FLUX_HEVC_NALU_TYPE(src->payload[0]);

	if (flux_is_keyframe(src)) {
		track->hasRequestKeyframe = fluxtrue;
		return flux_packet_video_key_frame(context, track, src);
	}

	if (!track->hasRequestKeyframe) {
		const uint64_t nowMs = static_cast<uint64_t>(fluxrtc::time::steadyMillis());
		if (track->lastPliRequestMs == 0 || (nowMs - track->lastPliRequestMs) >= kMinPliIntervalMs) {
			track->lastPliRequestMs = nowMs;
			for (const auto& vt : context->videoTracks) {
				flux_send_rtcp_fb_pli(context, vt.ssrc);
			}
		}
		return Flux_Ok;
	}


	// store in cache

	index = flux_cache_index(src->header.sequence);
	track->cache_video_pkts[index].in_use = fluxtrue;
	flux_copy(track, src, &track->cache_video_pkts[index]);

	// check whether to recovery lost packet and can construct a video frame
	if (track->lost_sn == src->header.sequence) {
		tail_sn = 0;
		sn = flux_find_next_lost_sn(track, track->lost_sn,
				&tail_sn);
		if (-1 == sn) {
			if (flux_check_frame_complete(track, track->header_sn,
					tail_sn)) {
				if ((err = flux_packet_video(context, track,
						track->header_sn, tail_sn)) != Flux_Ok) {
					err = fluxrtc::log::errorCode(err, "fail to pack video frame");
				}
			}
		} else if (-2 == sn) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER,
					"video cache is overflow");
		} else {
			track->lost_sn = (uint16_t) sn;
		}
	}

	return err;
}


void flux_create_pullTrackH265(FluxRtcContext *context, FluxPullTrackH265 *track) {

	track->key_frame_ts = -1;
	track->lost_sn = 0;
	track->header_sn = 0;
	track->hasRequestKeyframe = fluxfalse;
	track->lastPliRequestMs = 0;

	track->hasReceiveStap = -1;

	std::memset(track->cache_video_pkts, 0,
			FLUX_RTC_RECV_BUFFER_COUNT * sizeof(FluxH265PacketCache));
    track->video_buffer = (char*) std::calloc(1, FLUX_VIDEO_ENCODE_BUFFER_LEN);
    std::memset(track->video_buffer, 0, FLUX_VIDEO_ENCODE_BUFFER_LEN);

	track->stapData.init();

	track->uid = context->peerInfo->uid;

	std::memset(&track->videoFrame, 0, sizeof(FluxFrame));
}

void flux_destroy_pullTrackH265(FluxPullTrackH265 *track) {
	std::free(track->video_buffer);
	track->video_buffer = nullptr;
	track->stapData.reset();
}



