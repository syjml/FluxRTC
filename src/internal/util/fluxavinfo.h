//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef INCLUDE_FLUXUTIL_FLUXAVINFO_H_
#define INCLUDE_FLUXUTIL_FLUXAVINFO_H_

#include <internal/util/fluxtype.h>

#include <functional>
#include <string_view>

#define FLUX_Frametype_Spspps 9
#define FLUX_Frametype_I 1
#define FLUX_Frametype_P 0
#define FLUX_Frametype_B 7
#define FLUX_Frametype_Audio 10

#define Flux_MJPEG_Header 0x37

// 8 = audio
#define    FluxFrameTypeAudio 8
// 9 = video
#define FluxFrameTypeVideo  9
// 18 = script data
#define kNalTypeMask       0x1F

#define FluxPcmuPayloadType 0
#define FluxPcmaPayloadType 8
#define FluxOpusPayloadType 111

#define FluxAV1PayloadType 123
#define FluxH264PayloadType 106
#define FluxH265PayloadType 126
#define FluxMjpegPayloadType 26

#define Flux_TWCC_ID 3

#define kDefaultLowLossThreshold 0.02f
#define kDefaultHighLossThreshold 0.1f


typedef enum FluxHevcNaluType
{
    FLUX_NAL_UNIT_CODED_SLICE_TRAIL_N = 0,
    FLUX_NAL_UNIT_CODED_SLICE_TRAIL_R, //1
    FLUX_NAL_UNIT_CODED_SLICE_TSA_N,   //2
    FLUX_NAL_UNIT_CODED_SLICE_TLA,     //3
    FLUX_NAL_UNIT_CODED_SLICE_STSA_N,  //4
    FLUX_NAL_UNIT_CODED_SLICE_STSA_R,  //5
    FLUX_NAL_UNIT_CODED_SLICE_RADL_N,  //6
    FLUX_NAL_UNIT_CODED_SLICE_DLP,     //7
    FLUX_NAL_UNIT_CODED_SLICE_RASL_N,  //8
    FLUX_NAL_UNIT_CODED_SLICE_TFD,     //9
    FLUX_NAL_UNIT_RESERVED_10,
    FLUX_NAL_UNIT_RESERVED_11,
    FLUX_NAL_UNIT_RESERVED_12,
    FLUX_NAL_UNIT_RESERVED_13,
    FLUX_NAL_UNIT_RESERVED_14,
    FLUX_NAL_UNIT_RESERVED_15,
    FLUX_NAL_UNIT_CODED_SLICE_BLA,      //16
    FLUX_NAL_UNIT_CODED_SLICE_BLANT,    //17
    FLUX_NAL_UNIT_CODED_SLICE_BLA_N_LP, //18
    FLUX_NAL_UNIT_CODED_SLICE_IDR,      //19
    FLUX_NAL_UNIT_CODED_SLICE_IDR_N_LP, //20
    FLUX_NAL_UNIT_CODED_SLICE_CRA,      //21
    FLUX_NAL_UNIT_VPS=32,                   //32
    FLUX_NAL_UNIT_SPS,                   // 33
    FLUX_NAL_UNIT_PPS,                   //34
    FLUX_NAL_UNIT_ACCESS_UNIT_DELIMITER, //35
    FLUX_NAL_UNIT_EOS,                   //36
    FLUX_NAL_UNIT_EOB,                   //37
    FLUX_NAL_UNIT_FILLER_DATA,           //38
    FLUX_NAL_UNIT_SEI ,                  //39Prefix SEI
    FLUX_NAL_UNIT_SEI_SUFFIX,            //40Suffix SEI
    FLUX_NAL_UNIT_RESERVED_41,
    FLUX_NAL_UNIT_RESERVED_42,
    FLUX_NAL_UNIT_RESERVED_43,
    FLUX_NAL_UNIT_RESERVED_44,
    FLUX_NAL_UNIT_RESERVED_45,
    FLUX_NAL_UNIT_RESERVED_46,
    FLUX_NAL_UNIT_RESERVED_47,
    FLUX_NAL_UNIT_UNSPECIFIED_48,
    FLUX_NAL_UNIT_UNSPECIFIED_49,
    FLUX_NAL_UNIT_UNSPECIFIED_50,
    FLUX_NAL_UNIT_UNSPECIFIED_51,
    FLUX_NAL_UNIT_UNSPECIFIED_52,
    FLUX_NAL_UNIT_UNSPECIFIED_53,
    FLUX_NAL_UNIT_UNSPECIFIED_54,
    FLUX_NAL_UNIT_UNSPECIFIED_55,
    FLUX_NAL_UNIT_UNSPECIFIED_56,
    FLUX_NAL_UNIT_UNSPECIFIED_57,
    FLUX_NAL_UNIT_UNSPECIFIED_58,
    FLUX_NAL_UNIT_UNSPECIFIED_59,
    FLUX_NAL_UNIT_UNSPECIFIED_60,
    FLUX_NAL_UNIT_UNSPECIFIED_61,
    FLUX_NAL_UNIT_UNSPECIFIED_62,
    FLUX_NAL_UNIT_UNSPECIFIED_63,
    FLUX_NAL_UNIT_INVALID,
}FluxHevcNaluType;

//for nalu data first byte
//#define FLUX_HEVC_NALU_TYPE(code) (FluxHevcNaluType)((code & 0x7E)>>1)
#define FLUX_HEVC_NALU_TYPE(code) (FluxHevcNaluType)((code >> 1) & 0x3F)
#define H265_kFuA 49
#define H265_kStapA 48

enum{
    FLUX_DATA_CHANNEL_DCEP = 50,
    FLUX_DATA_CHANNEL_STRING = 51,
    FLUX_DATA_CHANNEL_BINARY = 53,
    FLUX_DATA_CHANNEL_STRING_EMPTY = 56,
    FLUX_DATA_CHANNEL_BINARY_EMPTY = 57
};

typedef enum FluxYuvType{
    FluxYuy2,
    FluxI420,
    FluxYv12,
    FluxNv12,
    FluxNv21,
    FluxRgb,
    FluxArgb,
    FluxBgra,
    FluxP010,
    FluxP016
}FluxColorSpace;

typedef enum FluxRatate{
    Flux_Rotate0 = 0,      // No rotation.
    Flux_Rotate90 = 90,    // Rotate 90 degrees clockwise.
    Flux_Rotate180 = 180,  // Rotate 180 degrees.
    Flux_Rotate270 = 270,
}FluxRatate;
/**
 * the level for avc/h.264.
 * @see Annex A Profiles and levels, ISO_IEC_14496-10-AVC-2003.pdf, page 207.
 */
enum FluxAvcLevel
{
    FluxAvcLevelReserved = 0,

    FluxAvcLevel_1 = 10,
    FluxAvcLevel_11 = 11,
    FluxAvcLevel_12 = 12,
    FluxAvcLevel_13 = 13,
    FluxAvcLevel_2 = 20,
    FluxAvcLevel_21 = 21,
    FluxAvcLevel_22 = 22,
    FluxAvcLevel_3 = 30,
    FluxAvcLevel_31 = 31,
    FluxAvcLevel_32 = 32,
    FluxAvcLevel_4 = 40,
    FluxAvcLevel_41 = 41,
    FluxAvcLevel_5 = 50,
    FluxAvcLevel_51 = 51,
};

/**
 * Table 7-6 – Name association to slice_type
 * ISO_IEC_14496-10-AVC-2012.pdf, page 105.
 */
enum FluxAvcSliceType
{
    FluxAvcSliceTypeP   = 0,
    FluxAvcSliceTypeB   = 1,
    FluxAvcSliceTypeI   = 2,
    FluxAvcSliceTypeSP  = 3,
    FluxAvcSliceTypeSI  = 4,
    FluxAvcSliceTypeP1  = 5,
    FluxAvcSliceTypeB1  = 6,
    FluxAvcSliceTypeI1  = 7,
    FluxAvcSliceTypeSP1 = 8,
    FluxAvcSliceTypeSI1 = 9,
};


typedef enum
{
    // Unspecified
    FluxAvcNaluTypeReserved = 0,
    FluxAvcNaluTypeForbidden = 0,

    // Coded slice of a non-IDR picture slice_layer_without_partitioning_rbsp( )
    FluxAvcNaluTypeNonIDR = 1,
    // Coded slice data partition A slice_data_partition_a_layer_rbsp( )
    FluxAvcNaluTypeDataPartitionA = 2,
    // Coded slice data partition B slice_data_partition_b_layer_rbsp( )
    FluxAvcNaluTypeDataPartitionB = 3,
    // Coded slice data partition C slice_data_partition_c_layer_rbsp( )
    FluxAvcNaluTypeDataPartitionC = 4,
    // Coded slice of an IDR picture slice_layer_without_partitioning_rbsp( )
    FluxAvcNaluTypeIDR = 5,
    // Supplemental enhancement information (SEI) sei_rbsp( )
    FluxAvcNaluTypeSEI = 6,
    // Sequence parameter set seq_parameter_set_rbsp( )
    FluxAvcNaluTypeSPS = 7,
    // Picture parameter set pic_parameter_set_rbsp( )
    FluxAvcNaluTypePPS = 8,
    // Access unit delimiter access_unit_delimiter_rbsp( )
    FluxAvcNaluTypeAccessUnitDelimiter = 9,
    // End of sequence end_of_seq_rbsp( )
    FluxAvcNaluTypeEOSequence = 10,
    // End of stream end_of_stream_rbsp( )
    FluxAvcNaluTypeEOStream = 11,
    // Filler data filler_data_rbsp( )
    FluxAvcNaluTypeFilterData = 12,
    // Sequence parameter set extension seq_parameter_set_extension_rbsp( )
    FluxAvcNaluTypeSPSExt = 13,
    // Prefix NAL unit prefix_nal_unit_rbsp( )
    FluxAvcNaluTypePrefixNALU = 14,
    // Subset sequence parameter set subset_seq_parameter_set_rbsp( )
    FluxAvcNaluTypeSubsetSPS = 15,
    // Coded slice of an auxiliary coded picture without partitioning slice_layer_without_partitioning_rbsp( )
    FluxAvcNaluTypeLayerWithoutPartition = 19,
    // Coded slice extension slice_layer_extension_rbsp( )
    FluxAvcNaluTypeCodedSliceExt = 20,
}FluxAvcNaluType;

typedef enum FluxAvcProfile
{
    FluxAvcProfileReserved = 0,

    // @see ffmpeg, libavcodec/avcodec.h:2713
    FluxAvcProfileBaseline = 66,
    // FF_PROFILE_H264_CONSTRAINED  (1<<9)  // 8+1; constraint_set1_flag
    // FF_PROFILE_H264_CONSTRAINED_BASELINE (66|FF_PROFILE_H264_CONSTRAINED)
    FluxAvcProfileConstrainedBaseline = 578,
    FluxAvcProfileMain = 77,
    FluxAvcProfileExtended = 88,
    FluxAvcProfileHigh = 100,
    FluxAvcProfileHigh10 = 110,
    FluxAvcProfileHigh10Intra = 2158,
    FluxAvcProfileHigh422 = 122,
    FluxAvcProfileHigh422Intra = 2170,
    FluxAvcProfileHigh444 = 144,
    FluxAvcProfileHigh444Predictive = 244,
    FluxAvcProfileHigh444Intra = 2192,
}FluxAvcProfile;

typedef enum FluxHevcLevel {
    FluxHevcLevelReserved = 0,
    FluxHevcLevel_1 = 30,
    FluxHevcLevel_2 = 60,
    FluxHevcLevel_21 = 63,
    FluxHevcLevel_3 = 90,
    FluxHevcLevel_31 = 93,
    FluxHevcLevel_4 = 120,
    FluxHevcLevel_41 = 123,
    FluxHevcLevel_5 = 150,
    FluxHevcLevel_51 = 153,
    FluxHevcLevel_52 = 156,
    FluxHevcLevel_6 = 180,
    FluxHevcLevel_61 = 183,
    FluxHevcLevel_62 = 186,
}FluxHevcLevel;

typedef enum FluxHevcProfile {
    FluxHevcProfileReserved = 0,
    FluxHevcProfileMain = 1,
    FluxHevcProfileMain10 = 2,
    FluxHevcProfileMainStillPicture = 3,
    FluxHevcProfileRext = 4,
}FluxHevcProfile;

typedef enum FluxHevcTier {
    FluxTierMain,
    FluxTierHigh,
}FluxHevcTier;

typedef enum FluxAudioCodec{
    Flux_AED_AAC,
    Flux_AED_MP3,
    Flux_AED_SPEEX,
    Flux_AED_OPUS,
    Flux_AED_PCMA,
    Flux_AED_PCMU
}FluxAudioCodec;

typedef enum FluxVideoCodec{
    Flux_VED_H264,
    Flux_VED_H265,
    Flux_VED_AV1,
    Flux_VED_VP8,
    Flux_VED_VP9,
    Flux_VED_MJPEG
}FluxVideoCodec;


typedef enum {
    Flux_Conn_State_New,
    Flux_Conn_State_Connecting,
    Flux_Conn_State_Connected,
    Flux_Conn_State_Disconnected,
    Flux_Conn_State_Failed,
    Flux_Conn_State_Closed
}FluxRtcConnectionState;

typedef enum{
    FluxIceHost,
    FluxIceServerReflexive,
    FluxIceRelayed,
    FluxIcePeerReflexive
}FluxIceCandidateType;

typedef enum{
    FluxMediaAudio,
    FluxMediaVideo
}FluxMediaTrack;

typedef enum{
    FluxSendrecv,
    FluxSendonly,
    FluxRecvonly,
    FluxInactive
}FluxRtcDirection;


typedef enum FluxRequestType {
    Flux_Req_Sendkeyframe,
    Flux_Req_HighLostPacketRate,
    Flux_Req_LowLostPacketRate,
    Flux_Req_Connected,
    Flux_Req_Disconnected
}FluxRequestType;

typedef enum FluxRtcMessageType{
    FluxRTC_Decoder_Error
}FluxRtcMessageType;


typedef enum{
    FluxIceModeFull,
    FluxIceModeLite
}FluxIceMode;

typedef enum{
    FluxTransportAll,
    FluxTransportRelay
}FluxIceTransportPolicy;


typedef enum {
    FluxIceNew,
    FluxIceSuccess,
    FluxIceFail
}FluxIceCandidateState;

typedef enum {
    FluxIceGatherNew,
    FluxIceGathering,
    FluxIceGatherComplete
} FluxIceGatheringState;

typedef struct{
    int32_t uid;
    int32_t mediaType;
    int32_t frametype;
    int32_t nb;
    int64_t pts;
    int64_t dts;
    uint8_t* payload;
}FluxFrame;


struct FluxRect{
    short x;
    short y;
    short w;
    short h;
};
struct FluxColor{
    uint8_t r;
    uint8_t g;
    uint8_t b;
};
typedef struct  {
    int32_t vpsLen;
    int32_t spsLen;
    int32_t ppsLen;
    uint8_t vps[256];
    uint8_t sps[256];
    uint8_t pps[128];
}FluxH2645Conf;

typedef struct  {
    int32_t  vpsLen;
    int32_t  spsLen;
    int32_t  ppsLen;
    int32_t  vpsPos;
    int32_t  spsPos;
    int32_t  ppsPos;
}FluxH2645Meta;

typedef struct  {
    uint8_t buffer[128];
    int32_t bufLen;
}FluxRtmpMeta;

typedef struct  {
    int32_t isInit;
    FluxH2645Conf mp4Meta;
    //FluxRtmpMeta flvMeta;
    FluxRtmpMeta livingMeta;
}FluxVideoMeta;


enum FluxVideoHwType{
    Flux_Hw_Soft,
    FluxV_Hw_Intel,
    FluxV_Hw_Nvdia,
    FluxV_Hw_Android
};

struct FluxMessage{
    int32_t mediaType;
    int32_t nb;
    int64_t timestamp;
    char* payload;
};

typedef struct {
    int32_t nb;
    char* bytes;
}FluxSample;

typedef struct{
    uint16_t sequence;
    uint16_t length;
    uint32_t capacity;
    uint8_t* payload;
}FluxPacket;


typedef struct FluxAudioInfo {

    fluxbool enableMono;
    fluxbool enableAec;
    fluxbool enableAudioFec;
    fluxbool enableAudioHeader;

    int32_t sample;
    int32_t frameSize;
    int32_t bitrate;
    int32_t channel;

    int32_t echoPath;
    int32_t aecBufferFrames;
    int32_t audioCacheSize;
    int32_t audioCacheNum;
    int32_t audioPlayCacheNum;

    int32_t audioEncoderType;
    int32_t audioDecoderType;
    int32_t audioPlayType;

    int32_t aIndex;
    int32_t aSubIndex;
}FluxAudioInfo;

typedef struct FluxVideoInfo {
    int32_t width; //= 800
    int32_t height; //= 600
    int32_t outWidth;
    int32_t outHeight;
    int32_t rate; // 512
    int32_t frame; //25
    int32_t rotate; // 16
    int32_t bitDepth;

    int32_t videoCacheNum;
    int32_t evideoCacheNum;
    int32_t videoPlayCacheNum;

    FluxColorSpace videoCaptureFormat;
    FluxColorSpace videoEncoderFormat;
    FluxColorSpace videoDecoderFormat;

    int32_t videoEncoderType;
    int32_t videoDecoderType;
    int32_t videoEncHwType;
    int32_t videoDecHwType;
    int32_t vIndex;
}FluxVideoInfo;

typedef struct FluxVideoEncInfo {
    int32_t preset;
    int32_t level_idc;
    int32_t profile;
    int32_t keyint_max;
    int32_t enc_threads;
    int32_t gop;
}FluxVideoEncInfo;

typedef struct FluxSysInfo {
    fluxbool enableLogFile;
    FluxIpFamilyType familyType;

    int32_t mediaServer;
    int32_t httpPort;
    int32_t transType;
    int32_t logLevel;

}FluxSysInfo;

typedef struct FluxRtcInfo {
    fluxbool isControlled;
    fluxbool enableSdpCandidate;

    int32_t  sessionTimeout;
    int32_t  iceCandidateType;

    FluxIceTransportPolicy iceTransportPolicy;

    int32_t  iceServerPort;

    int32_t  rtcSocketProtocol;
    int32_t  turnSocketProtocol;

    int32_t  rtcPort;
    int32_t  rtcLocalPort;

    int32_t turnReqInterval;
    int32_t maxTurnWaitTime;

    char iceServerIP[64];
    char iceUserName[32];
    char icePassword[64];
}FluxRtcInfo;

typedef struct{
    fluxbool enableMqttTls;
    int32_t  mqttPort;
    int32_t  maxReconnectTimes;
    int32_t  reconnectIntervalTime;
    char mqttServerIP[32];
    char mqttUserName[32];
    char mqttPassword[64];
}FluxMqttInfo;

typedef struct FluxAVInfo{
    FluxSysInfo sys;
    FluxAudioInfo audio;
    FluxVideoInfo video;
    FluxVideoEncInfo enc;
    FluxRtcInfo rtc;
    FluxMqttInfo* mqtt;
}FluxAVInfo;

typedef struct {
    enum FluxAudioCodec encode;
    int32_t sample;
    int32_t channel;
    int32_t audioClock;
    int32_t fec;
}FluxAudioParam;

typedef struct  {
    enum FluxVideoCodec encode;
    int32_t videoClock;
}FluxVideoParam;

struct FluxSslCallback {
    std::function<void(int32_t uid, std::string_view type, std::string_view desc)> sslAlert;
};

struct FluxReceiveCallback {
    std::function<void(FluxFrame* audioFrame)> receiveAudio;
    std::function<void(FluxFrame* videoFrame)> receiveVideo;
    std::function<void(FluxFrame* msgFrame)> receiveMsg;
};

struct FluxIceCallback {
    std::function<void(int32_t uid, FluxIceCandidateState iceState)> onIceStateChange;
    std::function<void(int32_t uid, FluxRtcConnectionState connectionState)> onConnectionStateChange;
    std::function<void(int32_t uid, std::string_view sdp)> onIceCandidate;
    std::function<void(int32_t uid, FluxIceGatheringState gatherState)> onIceGatheringState;
};

struct FluxRtcCallback {
    std::function<void(int32_t puid, FluxAudioParam* audio, FluxVideoParam* video)> setMediaConfig;
    std::function<void(int32_t puid, uint32_t ssrc, FluxRequestType req)> sendRequest;
};

struct FluxPushData {
    void* pushData = nullptr;
};

struct FluxPeerCallback {
    FluxSslCallback sslCallback{};
    FluxRtcCallback rtcCallback{};
    FluxReceiveCallback recvCallback{};
    FluxIceCallback iceCallback{};
};

typedef struct{
    int32_t enableAudioFec;
    int32_t sample;
    int32_t channel;

    FluxAudioCodec  audioEncoderType;
}FluxPushAudioInfo;

typedef struct{
    int32_t width;
    int32_t height;
    int32_t fps;
    FluxVideoCodec  videoEncoderType;
}FluxPushVideoInfo;

typedef struct{
    int32_t uid;
    int32_t userId;
    int32_t remotePort;
    FluxIceMode iceMode;
    FluxIpFamilyType familyType;
    FluxRtcDirection direction;
    char remoteIp[64];
    FluxRtcInfo rtc;
    FluxPushAudioInfo pushAudio;
    FluxPushVideoInfo pushVideo;
}FluxPeerInfo;

typedef struct{
    void* conn;
    FluxPeerInfo peerInfo;
    FluxPeerCallback peerCallback;
}FluxPeer;



FluxSample* flux_sample_copy(FluxSample* src);

#endif /* INCLUDE_FLUXUTIL_FLUXAVINFO_H_ */
