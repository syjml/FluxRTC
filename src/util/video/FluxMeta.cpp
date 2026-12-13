//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
// Modified for type-based Annex-B parameter-set parsing (3-byte and 4-byte start codes)
//
#include <internal/video/FluxMeta.h>
#include <internal/video/FluxNalu.h>
#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxEndian.h>

#include <internal/util/fluxavinfo.h>

namespace fluxrtc::meta {

void findStartCode(FluxVideoCodec pve, uint8_t *buf, int32_t bufLen,
		int32_t *vpsPos, int32_t *vpsLen,
		int32_t *spsPos, int32_t *spsLen,
		int32_t *ppsPos, int32_t *ppsLen)
{
	int32_t cursor = 0;
	nalu::Span nalu{};

	if (vpsPos) *vpsPos = 0;
	if (vpsLen) *vpsLen = 0;
	if (spsPos) *spsPos = 0;
	if (spsLen) *spsLen = 0;
	if (ppsPos) *ppsPos = 0;
	if (ppsLen) *ppsLen = 0;

	if (buf == NULL || bufLen <= 0)
		return;

	while (nalu::next(buf, bufLen, cursor, nalu)) {
		if (pve == Flux_VED_H265) {
			if (nalu.nb < 2) continue;
			uint8_t naluType = FLUX_HEVC_NALU_TYPE(nalu.data[0]);
			if (naluType == FLUX_NAL_UNIT_VPS) {
				if (vpsPos) *vpsPos = (int32_t)(nalu.data - buf);
				if (vpsLen) *vpsLen = nalu.nb;
			} else if (naluType == FLUX_NAL_UNIT_SPS) {
				if (spsPos) *spsPos = (int32_t)(nalu.data - buf);
				if (spsLen) *spsLen = nalu.nb;
			} else if (naluType == FLUX_NAL_UNIT_PPS) {
				if (ppsPos) *ppsPos = (int32_t)(nalu.data - buf);
				if (ppsLen) *ppsLen = nalu.nb;
			}
		} else {
			if (nalu.nb < 1) continue;
			uint8_t naluType = nalu.data[0] & kNalTypeMask;
			if (naluType == FluxAvcNaluTypeSPS) {
				if (spsPos) *spsPos = (int32_t)(nalu.data - buf);
				if (spsLen) *spsLen = nalu.nb;
			} else if (naluType == FluxAvcNaluTypePPS) {
				if (ppsPos) *ppsPos = (int32_t)(nalu.data - buf);
				if (ppsLen) *ppsLen = nalu.nb;
			}
		}
	}
}

int32_t findPreStartCode(uint8_t *buf, int32_t bufLen) {
	int32_t scLen = 0;
	return nalu::findStartCode(buf, bufLen, &scLen);
}

int32_t parseH264(FluxH2645Meta* meta, uint8_t *payload, int32_t nb) {
	int32_t cursor = 0;
	nalu::Span nalu{};

	if (meta == NULL || payload == NULL || nb <= 0)
		return 1;

	std::memset(meta, 0, sizeof(FluxH2645Meta));

	while (nalu::next(payload, nb, cursor, nalu)) {
		if (nalu.nb < 1) continue;
		uint8_t naluType = nalu.data[0] & kNalTypeMask;
		if (naluType == FluxAvcNaluTypeSPS && meta->spsLen == 0) {
			meta->spsPos = (int32_t)(nalu.data - payload);
			meta->spsLen = nalu.nb;
		} else if (naluType == FluxAvcNaluTypePPS && meta->ppsLen == 0) {
			meta->ppsPos = (int32_t)(nalu.data - payload);
			meta->ppsLen = nalu.nb;
		}
		if (meta->spsLen > 0 && meta->ppsLen > 0) {
			return Flux_Ok;
		}
	}

	return 1;
}

int32_t parseH265(FluxH2645Meta* meta, uint8_t *payload, int32_t nb) {
	int32_t cursor = 0;
	nalu::Span nalu{};

	if (meta == NULL || payload == NULL || nb <= 0)
		return 1;

	std::memset(meta, 0, sizeof(FluxH2645Meta));

	while (nalu::next(payload, nb, cursor, nalu)) {
		if (nalu.nb < 2) continue;
		uint8_t naluType = FLUX_HEVC_NALU_TYPE(nalu.data[0]);
		if (naluType == FLUX_NAL_UNIT_VPS && meta->vpsLen == 0) {
			meta->vpsPos = (int32_t)(nalu.data - payload);
			meta->vpsLen = nalu.nb;
		} else if (naluType == FLUX_NAL_UNIT_SPS && meta->spsLen == 0) {
			meta->spsPos = (int32_t)(nalu.data - payload);
			meta->spsLen = nalu.nb;
		} else if (naluType == FLUX_NAL_UNIT_PPS && meta->ppsLen == 0) {
			meta->ppsPos = (int32_t)(nalu.data - payload);
			meta->ppsLen = nalu.nb;
		}
		if (meta->vpsLen > 0 && meta->spsLen > 0 && meta->ppsLen > 0) {
			return Flux_Ok;
		}
	}

	return 1;
}


int32_t createH264(FluxH2645Conf* conf, uint8_t* payload, int32_t nb) {
	FluxH2645Meta meta = {0};

	if (conf == NULL || payload == NULL || nb <= 0)
		return 1;

	if (parseH264(&meta, payload, nb))
		return 1;

	if (meta.spsLen <= 0 || meta.ppsLen <= 0 ||
		meta.spsLen > (int32_t)sizeof(conf->sps) ||
		meta.ppsLen > (int32_t)sizeof(conf->pps)) {
		fluxrtc::log::error("h264 sps/pps length out of bounds: sps=%d pps=%d", meta.spsLen, meta.ppsLen);
		return 1;
	}

	conf->spsLen = meta.spsLen;
	conf->ppsLen = meta.ppsLen;
	std::memcpy(conf->sps, payload + meta.spsPos, meta.spsLen);
	std::memcpy(conf->pps, payload + meta.ppsPos, meta.ppsLen);
	return Flux_Ok;
}


int32_t createH265(FluxH2645Conf* conf, uint8_t* payload, int32_t nb) {
	FluxH2645Meta meta = {0};

	if (conf == NULL || payload == NULL || nb <= 0)
		return 1;

	if (parseH265(&meta, payload, nb))
		return 1;

	if (meta.vpsLen <= 0 || meta.spsLen <= 0 || meta.ppsLen <= 0 ||
		meta.vpsLen > (int32_t)sizeof(conf->vps) ||
		meta.spsLen > (int32_t)sizeof(conf->sps) ||
		meta.ppsLen > (int32_t)sizeof(conf->pps)) {
		fluxrtc::log::error("h265 vps/sps/pps length out of bounds: vps=%d sps=%d pps=%d",
				meta.vpsLen, meta.spsLen, meta.ppsLen);
		return 1;
	}

	conf->vpsLen = meta.vpsLen;
	conf->spsLen = meta.spsLen;
	conf->ppsLen = meta.ppsLen;
	std::memcpy(conf->vps, payload + meta.vpsPos, meta.vpsLen);
	std::memcpy(conf->sps, payload + meta.spsPos, meta.spsLen);
	std::memcpy(conf->pps, payload + meta.ppsPos, meta.ppsLen);
	return Flux_Ok;
}

int32_t getH264Sps(uint8_t* payload, int32_t nb, uint8_t** sps, int32_t* spsLen) {
	int32_t cursor = 0;
	nalu::Span nalu{};

	if (payload == NULL || nb <= 0 || sps == NULL || spsLen == NULL)
		return 1;

	while (nalu::next(payload, nb, cursor, nalu)) {
		if (nalu.nb >= 1 && (nalu.data[0] & kNalTypeMask) == FluxAvcNaluTypeSPS) {
			*sps = nalu.data;
			*spsLen = nalu.nb;
			return Flux_Ok;
		}
	}
	return 1;
}

int32_t getH265Sps(uint8_t *payload, int32_t nb, uint8_t **sps, int32_t *spsLen) {
	int32_t cursor = 0;
	nalu::Span nalu{};

	if (payload == NULL || nb <= 0 || sps == NULL || spsLen == NULL)
		return 1;

	while (nalu::next(payload, nb, cursor, nalu)) {
		if (nalu.nb >= 2 && FLUX_HEVC_NALU_TYPE(nalu.data[0]) == FLUX_NAL_UNIT_SPS) {
			*sps = nalu.data;
			*spsLen = nalu.nb;
			return Flux_Ok;
		}
	}
	return 1;
}


void getH264Flv( FluxH2645Conf *p_264, uint8_t *configBuf,
		int32_t *p_configLen) {
	uint8_t * szTmp;
	configBuf[0] = 0x17;
	configBuf[1] = 0x00;
	configBuf[2] = 0x00;
	configBuf[3] = 0x00;
	configBuf[4] = 0x00;
	configBuf[5] = 0x01;
	configBuf[6] = p_264->sps[1];//0x42;
	configBuf[7] = p_264->sps[2];//0xC0;
	configBuf[8] = p_264->sps[3];//0x29;		//0x29;  //AVCLevelIndication1f
	configBuf[9] = 0xff;		//03;//ff;//0x03; AVCLevelIndication
	configBuf[10] = 0xe1;		//01;//e1;//01;numOfSequenceParameterSets
	szTmp =  configBuf + 11;


    *szTmp++=0x00;
    *szTmp++=p_264->spsLen;

	std::memcpy(szTmp, p_264->sps, p_264->spsLen);
	szTmp += p_264->spsLen;
	*szTmp = 0x01;
	szTmp += 1;
    *szTmp++=0x00;
    *szTmp++=p_264->ppsLen;
	std::memcpy(szTmp, p_264->pps, p_264->ppsLen);

	szTmp += p_264->ppsLen;
	*p_configLen = szTmp - configBuf;
	szTmp = NULL;
}

void getH264FlvBySample( FluxSample* psps,  FluxSample* ppps,uint8_t *configBuf,int32_t *p_configLen){
	//type_codec1 + avc_type + composition time + fix header + count of sps + len of sps + sps + count of pps + len of pps + pps
				// int32_t nb_payload = 1 + 1 + 3 + 5 + 1 + 2 + sps->size + 1 + 2 + pps->size;
	uint8_t * szTmp;
	int32_t spsLen=psps->nb;
	int32_t ppsLen=ppps->nb;
	uint8_t* sps=(uint8_t*)psps->bytes;
	uint8_t* pps=(uint8_t*)ppps->bytes;

	configBuf[0] = 0x17;
	configBuf[1] = 0x00;
	configBuf[2] = 0x00;
	configBuf[3] = 0x00;
	configBuf[4] = 0x00;
	configBuf[5] = 0x01;
	configBuf[6] = sps[1];//0x42;
	configBuf[7] = sps[2];//0xC0;
	configBuf[8] = sps[3];//0x29;		//0x29;  //AVCLevelIndication1f
	configBuf[9] = 0xff;		//03;//ff;//0x03; AVCLevelIndication
	configBuf[10] = 0xe1;		//01;//e1;//01;numOfSequenceParameterSets
	szTmp = configBuf + 11;

	fluxrtc::endian::putBe16((char*) szTmp, (uint16_t) spsLen);
	szTmp+=2;
    //*szTmp++=0x00;
   // *szTmp++=spsLen;

	std::memcpy(szTmp, sps, spsLen);
	szTmp += spsLen;
	*szTmp = 0x01;
	szTmp += 1;

	fluxrtc::endian::putBe16((char*) szTmp, (uint16_t) ppsLen);
	szTmp+=2;
   // *szTmp++=0x00;
   // *szTmp++=ppsLen;
	std::memcpy(szTmp, pps, ppsLen);

	szTmp += ppsLen;
	*p_configLen = szTmp -  configBuf;
	szTmp = NULL;
}

void getH265Flv( FluxH2645Conf *p_264,	uint8_t *configBuf, int32_t *p_configLen) {
	int32_t i = 0;
	configBuf[i++] = 0x1C;
	configBuf[i++] = 0x00;

	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
//configurationVersion
	configBuf[i++] = 0x00;


	configBuf[i++] = p_264->sps[1];
//general_profile_compatibility_flags 32 bit
	configBuf[i++] = p_264->sps[2];
	configBuf[i++] = p_264->sps[3];
	configBuf[i++] = p_264->sps[4];
	configBuf[i++] = p_264->sps[5];

// 48 bit NUll nothing deal in rtmp
	configBuf[i++] = p_264->sps[6];
	configBuf[i++] = p_264->sps[7];
	configBuf[i++] = p_264->sps[8];
	configBuf[i++] = p_264->sps[9];
	configBuf[i++] = p_264->sps[10];
	configBuf[i++] = p_264->sps[11];

//general_level_idc
	configBuf[i++] = p_264->sps[12];


// 48 bit NUll nothing deal in rtmp
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;

//bit(16) avgFrameRate;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;

//bit(2) constantFrameRate;
// bit(3) numTemporalLayers;
///bit(1) temporalIdNested;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x03;

//fluxrtc::log::trace("HEVCDecoderConfigurationRecord data = %s\n", configBuf);
	configBuf[i++] = 0x20;  //vps 32
	configBuf[i++] = 0x0;
	configBuf[i++] = 0x01;
	configBuf[i++] = (p_264->vpsLen >> 8) & 0xff;
	configBuf[i++] = (p_264->vpsLen) & 0xff;
	std::memcpy(&configBuf[i], p_264->vps, p_264->vpsLen);
	i += p_264->vpsLen;

	configBuf[i++] = 0x21; //sps 33
	configBuf[i++] = (1 >> 8) & 0xff;
	configBuf[i++] = 1 & 0xff;
	configBuf[i++] = (p_264->spsLen >> 8) & 0xff;
	configBuf[i++] = (p_264->spsLen) & 0xff;
	std::memcpy(&configBuf[i], p_264->sps, p_264->spsLen);
	i += p_264->spsLen;

	configBuf[i++] = 0x22; //sps 33
	configBuf[i++] = (1 >> 8) & 0xff;
	configBuf[i++] = 1 & 0xff;
	configBuf[i++] = (p_264->ppsLen >> 8) & 0xff;
	configBuf[i++] = (p_264->ppsLen) & 0xff;
	std::memcpy(&configBuf[i], p_264->pps, p_264->ppsLen);
	i += p_264->ppsLen;
	*p_configLen = i;

}
void getH265FlvBySample( FluxSample* pvps, FluxSample* psps,  FluxSample* ppps, uint8_t *configBuf,int32_t *p_configLen){
	int32_t i = 0;
	int32_t vpsLen=pvps->nb;
	int32_t spsLen=psps->nb;
	int32_t ppsLen=ppps->nb;
	uint8_t* vps=(uint8_t*)pvps->bytes;
	uint8_t* sps=(uint8_t*)psps->bytes;
	uint8_t* pps=(uint8_t*)ppps->bytes;
	configBuf[i++] = 0x1C;
	configBuf[i++] = 0x00;

	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
	//configurationVersion
	configBuf[i++] = 0x00;


	configBuf[i++] = sps[1];
	//general_profile_compatibility_flags 32 bit
	configBuf[i++] = sps[2];
	configBuf[i++] = sps[3];
	configBuf[i++] = sps[4];
	configBuf[i++] = sps[5];

	// 48 bit NUll nothing deal in rtmp
	configBuf[i++] = sps[6];
	configBuf[i++] = sps[7];
	configBuf[i++] = sps[8];
	configBuf[i++] = sps[9];
	configBuf[i++] = sps[10];
	configBuf[i++] = sps[11];

	//general_level_idc
	configBuf[i++] = sps[12];


	// 48 bit NUll nothing deal in rtmp
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;

	//bit(16) avgFrameRate;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x00;

	//bit(2) constantFrameRate;
	// bit(3) numTemporalLayers;
	///bit(1) temporalIdNested;
	configBuf[i++] = 0x00;
	configBuf[i++] = 0x03;


	configBuf[i++] = 0x20;  //vps 32
	configBuf[i++] = 0x0;
	configBuf[i++] = 0x01;
	configBuf[i++] = (vpsLen >> 8) & 0xff;
	configBuf[i++] = (vpsLen) & 0xff;

	std::memcpy(&configBuf[i], vps, vpsLen);
	i += vpsLen;

	configBuf[i++] = 0x21; //sps 33
	configBuf[i++] = (1 >> 8) & 0xff;
	configBuf[i++] = 1 & 0xff;
	configBuf[i++] = (spsLen >> 8) & 0xff;
	configBuf[i++] = (spsLen) & 0xff;

	std::memcpy(&configBuf[i], sps, spsLen);
	i += spsLen;

	configBuf[i++] = 0x22; //sps 33
	configBuf[i++] = (1 >> 8) & 0xff;
	configBuf[i++] = 1 & 0xff;
	configBuf[i++] = (ppsLen >> 8) & 0xff;
	configBuf[i++] = (ppsLen) & 0xff;

	std::memcpy(&configBuf[i], pps, ppsLen);
	i += ppsLen;
	*p_configLen = i;
}


int32_t parseH265Header(uint8_t *payload, int32_t nb, uint8_t *src, int32_t *hLen) {
	FluxH2645Meta meta = {0};
	int32_t offset = 0;

	if (payload == NULL || nb <= 0 || src == NULL || hLen == NULL)
		return 1;

	if (parseH265(&meta, payload, nb) != Flux_Ok)
		return 1;

	fluxrtc::endian::putBe32((char*)(src + offset), 1);
	offset += 4;
	std::memcpy(src + offset, payload + meta.vpsPos, meta.vpsLen);
	offset += meta.vpsLen;

	fluxrtc::endian::putBe32((char*)(src + offset), 1);
	offset += 4;
	std::memcpy(src + offset, payload + meta.spsPos, meta.spsLen);
	offset += meta.spsLen;

	fluxrtc::endian::putBe32((char*)(src + offset), 1);
	offset += 4;
	std::memcpy(src + offset, payload + meta.ppsPos, meta.ppsLen);
	offset += meta.ppsLen;

	*hLen = offset;
	return Flux_Ok;
}

int32_t parseH264Header(uint8_t *payload, int32_t nb, uint8_t *src, int32_t *hLen) {
	FluxH2645Meta meta = {0};
	int32_t offset = 0;

	if (payload == NULL || nb <= 0 || src == NULL || hLen == NULL)
		return 1;

	if (parseH264(&meta, payload, nb) != Flux_Ok)
		return 1;

	fluxrtc::endian::putBe32((char*)(src + offset), 1);
	offset += 4;
	std::memcpy(src + offset, payload + meta.spsPos, meta.spsLen);
	offset += meta.spsLen;

	fluxrtc::endian::putBe32((char*)(src + offset), 1);
	offset += 4;
	std::memcpy(src + offset, payload + meta.ppsPos, meta.ppsLen);
	offset += meta.ppsLen;

	*hLen = offset;
	return Flux_Ok;
}

} // namespace fluxrtc::meta

