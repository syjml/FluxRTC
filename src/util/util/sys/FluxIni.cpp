//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/sys/FluxIni.h>
#include <internal/util/sys/FluxString.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fluxrtc {

namespace {

std::string_view trim(std::string_view text) noexcept {
    constexpr std::string_view kSpaces = " \t\r\n";
    const size_t begin = text.find_first_not_of(kSpaces);
    if (begin == std::string_view::npos) {
        return {};
    }
    const size_t end = text.find_last_not_of(kSpaces);
    return text.substr(begin, end - begin + 1);
}

} // namespace

IniFile::IniFile(std::string path) : path_(std::move(path)) {}

IniFile IniFile::fromWorkingDirectory(std::string_view fileName) {
    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (ec) {
        return IniFile(std::string(fileName));
    }
    return IniFile((cwd / std::filesystem::path(std::string(fileName))).string());
}

bool IniFile::load() {
    std::ifstream in(path_, std::ios::binary);
    if (!in) {
        loaded_ = false;
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    loadFromString(buffer.str());
    return true;
}

void IniFile::loadFromString(std::string_view text) {
    sections_.clear();
    std::string current;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos) {
            eol = text.size();
        }
        const std::string_view line = trim(text.substr(pos, eol - pos));
        pos = eol + 1;

        if (line.empty() || line.front() == ';' || line.front() == '#') {
            continue;
        }
        if (line.front() == '[') {
            const size_t close = line.find(']');
            if (close != std::string_view::npos) {
                current = std::string(trim(line.substr(1, close - 1)));
            }
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const std::string_view key = trim(line.substr(0, eq));
        const std::string_view value = trim(line.substr(eq + 1));
        if (!key.empty()) {
            sections_[current].insert_or_assign(std::string(key), std::string(value));
        }
    }
    loaded_ = true;
}

std::optional<std::string> IniFile::find(std::string_view section, std::string_view key) const {
    const auto sec = sections_.find(section);
    if (sec == sections_.end()) {
        return std::nullopt;
    }
    const auto it = sec->second.find(key);
    if (it == sec->second.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::string IniFile::readString(std::string_view section, std::string_view key,
                                std::string_view defaultValue) const {
    auto value = find(section, key);
    return value ? std::move(*value) : std::string(defaultValue);
}

int32_t IniFile::readInt(std::string_view section, std::string_view key, int32_t defaultValue) const {
    const auto value = find(section, key);
    if (!value || value->empty()) {
        return defaultValue;
    }
    return static_cast<int32_t>(str::parseInt64(*value));
}

void IniFile::readStringInto(std::string_view section, std::string_view key, char* dst, size_t dstSize,
                             std::string_view defaultValue) const {
    if (dst == nullptr || dstSize == 0) {
        return;
    }
    const std::string value = readString(section, key, defaultValue);
    const size_t n = value.size() < dstSize - 1 ? value.size() : dstSize - 1;
    std::memcpy(dst, value.data(), n);
    dst[n] = '\0';
}

void IniFile::loadVideo(FluxVideoInfo& video) const {
    video = FluxVideoInfo{};
    video.width = readInt("video", "width", 1280);
    video.height = readInt("video", "height", 720);
    video.outWidth = readInt("video", "outWidth", 1280);
    video.outHeight = readInt("video", "outHeight", 720);
    video.rate = readInt("video", "rate", 2048000);
    video.frame = readInt("video", "frame", 10);
    video.rotate = readInt("video", "rotate", 0);
    video.bitDepth = readInt("video", "bitDepth", 8);

    video.videoCacheNum = readInt("video", "videoCacheNum", 50);
    video.evideoCacheNum = readInt("video", "evideoCacheNum", 50);
    video.videoPlayCacheNum = readInt("video", "videoPlayCacheNum", 5);

    video.videoCaptureFormat = static_cast<FluxColorSpace>(readInt("video", "videoCaptureFormat", FluxYuy2));
    video.videoEncoderFormat = static_cast<FluxColorSpace>(readInt("video", "videoEncoderFormat", FluxI420));
    video.videoDecoderFormat = static_cast<FluxColorSpace>(readInt("video", "videoDecoderFormat", FluxI420));

    video.videoEncoderType = readInt("video", "videoEncoderType", 0);
    video.videoDecoderType = readInt("video", "videoDecoderType", 0);
    video.videoEncHwType = readInt("video", "videoEncHwType", 0);
    video.videoDecHwType = readInt("video", "videoDecHwType", 0);
    video.vIndex = readInt("video", "vIndex", 0);
}

void IniFile::loadAudio(FluxAudioInfo& audio) const {
    audio = FluxAudioInfo{};
    audio.sample = readInt("audio", "sample", 48000);
    audio.frameSize = readInt("audio", "frameSize", 960);
    audio.channel = readInt("audio", "channel", 2);
    audio.bitrate = readInt("audio", "bitrate", 128);
    audio.enableMono = readInt("audio", "enableMono", fluxfalse);
    audio.enableAec = readInt("audio", "enableAec", fluxfalse);
    audio.enableAudioFec = readInt("audio", "enableAudioFec", fluxtrue);

    audio.echoPath = readInt("audio", "echoPath", 10);
    audio.aecBufferFrames = readInt("audio", "aecBufferFrames", 0);
    audio.enableAudioHeader = readInt("audio", "enableAudioHeader", 0);
    audio.audioEncoderType = readInt("audio", "audioEncoderType", Flux_AED_OPUS);
    audio.audioDecoderType = readInt("audio", "audioDecoderType", Flux_AED_OPUS);
    audio.audioPlayType = readInt("audio", "audioPlayType", 0);
    audio.audioCacheNum = readInt("audio", "audioCacheNum", 100);
    audio.audioCacheSize = readInt("audio", "audioCacheSize", 100);
    audio.audioPlayCacheNum = readInt("audio", "audioPlayCacheNum", 10);

    audio.aIndex = readInt("audio", "aIndex", 0);
    audio.aSubIndex = readInt("audio", "aSubIndex", 0);

    if (audio.enableMono) {
        if (audio.audioEncoderType < 2) audio.audioEncoderType = 2;
        if (audio.audioDecoderType < 2) audio.audioDecoderType = 2;
        audio.channel = 1;
        audio.sample = 16000;
        audio.frameSize = 320;
    }
}

void IniFile::loadSys(FluxSysInfo& sys) const {
    sys = FluxSysInfo{};
    sys.familyType = static_cast<FluxIpFamilyType>(readInt("sys", "familyType", Flux_IpFamilyType_IPV4));
    sys.enableLogFile = readInt("sys", "enableLogFile", fluxtrue);
    sys.transType = readInt("sys", "transType", Flux_Webrtc);
    sys.mediaServer = readInt("sys", "mediaServer", 0);
    sys.httpPort = readInt("sys", "httpPort", 1988);
    sys.logLevel = readInt("sys", "logLevel", 1);
}

void IniFile::loadEnc(FluxVideoEncInfo& enc) const {
    enc = FluxVideoEncInfo{};
    enc.preset = readInt("enc", "preset", 3);
    enc.level_idc = readInt("enc", "level_idc", 31);
    enc.profile = readInt("enc", "profile", 0);
    enc.keyint_max = readInt("enc", "keyint_max", 30);
    enc.enc_threads = readInt("enc", "enc_threads", 4);
    enc.gop = readInt("enc", "gop", 30);
}

void IniFile::loadRtc(FluxRtcInfo& rtc) const {
    rtc = FluxRtcInfo{};
    rtc.enableSdpCandidate = readInt("rtc", "enableSdpCandidate", fluxfalse);
    rtc.sessionTimeout = readInt("rtc", "sessionTimeout", 30 * 1000000);

    rtc.iceCandidateType = readInt("rtc", "iceCandidateType", 0);
    rtc.iceServerPort = readInt("rtc", "iceServerPort", 3478);

    rtc.rtcSocketProtocol = readInt("rtc", "rtcSocketProtocol", Flux_Socket_Protocol_Udp);
    rtc.turnSocketProtocol = readInt("rtc", "turnSocketProtocol", Flux_Socket_Protocol_Udp);

    rtc.rtcPort = readInt("rtc", "rtcPort", 1985);
    rtc.rtcLocalPort = readInt("rtc", "rtcLocalPort", 16000);

    readStringInto("rtc", "iceServerIP", rtc.iceServerIP, sizeof(rtc.iceServerIP), "127.0.0.1");
    readStringInto("rtc", "iceUserName", rtc.iceUserName, sizeof(rtc.iceUserName), "fluxrtc");
    readStringInto("rtc", "icePassword", rtc.icePassword, sizeof(rtc.icePassword), "fluxrtc");
}

void IniFile::loadAvInfo(FluxAVInfo& avinfo) const {
    loadAudio(avinfo.audio);
    loadVideo(avinfo.video);
    loadSys(avinfo.sys);
    loadEnc(avinfo.enc);
    loadRtc(avinfo.rtc);
}

} // namespace fluxrtc
