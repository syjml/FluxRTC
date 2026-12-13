//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include "AccessUnitReader.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>

namespace fluxrtc::examples {

namespace {

// NAL types that, when they follow a VCL NAL of the current picture, open a new access unit
// (ITU-T H.264 7.4.1.2.3 / H.265 7.4.2.4.4).
bool startsNewAccessUnitH264(uint8_t type) noexcept {
    return type == 6 || type == 7 || type == 8 || type == 9 || (type >= 14 && type <= 18);
}

bool startsNewAccessUnitH265(uint8_t type) noexcept {
    return (type >= 32 && type <= 35) || type == 39 || (type >= 41 && type <= 44) || (type >= 48 && type <= 55);
}

// first_mb_in_slice == 0 (H.264) / first_slice_segment_in_pic_flag == 1 (H.265):
// the slice is the first one of a new picture.
bool isFirstSliceOfPicture(const NaluView& nalu, VideoCodec codec) noexcept {
    if (codec == VideoCodec::H264) {
        // ue(v) first_mb_in_slice == 0 is encoded as a single '1' bit.
        return nalu.payload.size() >= 2 && (nalu.payload[1] & 0x80u) != 0;
    }
    return nalu.payload.size() >= 3 && (nalu.payload[2] & 0x80u) != 0;
}

} // namespace

std::optional<AccessUnitReader> AccessUnitReader::open(const std::filesystem::path& path, VideoCodec codec) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return AccessUnitReader(std::move(bytes), codec);
}

AccessUnitReader::AccessUnitReader(std::vector<uint8_t> bytes, VideoCodec codec)
    : bytes_(std::move(bytes)), codec_(codec) {
    index();
}

void AccessUnitReader::index() {
    units_.clear();
    const std::span<const uint8_t> all(bytes_);

    bool open = false;
    bool sawVcl = false;
    Range current{};

    auto closeCurrent = [&](size_t endPos) {
        if (open && sawVcl) {
            current.end = endPos;
            units_.push_back(current);
        }
        open = false;
        sawVcl = false;
        current = Range{};
    };

    for (const auto& nalu : AnnexBScanner(all)) {
        const bool vcl = nalu.isVcl(codec_);
        bool newUnit = false;
        if (sawVcl) {
            if (vcl) {
                newUnit = isFirstSliceOfPicture(nalu, codec_);
            } else if (codec_ == VideoCodec::H264) {
                newUnit = startsNewAccessUnitH264(nalu.h264Type());
            } else {
                newUnit = startsNewAccessUnitH265(nalu.h265Type());
            }
        }
        if (newUnit) {
            closeCurrent(nalu.startCodePos);
        }
        if (!open) {
            open = true;
            current.begin = nalu.startCodePos;
        }
        if (vcl) {
            sawVcl = true;
            current.keyframe = current.keyframe || nalu.isKeyframe(codec_);
        }
    }
    closeCurrent(bytes_.size());
}

AccessUnit AccessUnitReader::at(size_t index) const {
    const Range& r = units_.at(index);
    return AccessUnit{std::span<const uint8_t>(bytes_).subspan(r.begin, r.end - r.begin), r.keyframe};
}

size_t AccessUnitReader::keyframeCount() const noexcept {
    return static_cast<size_t>(std::count_if(units_.begin(), units_.end(), [](const Range& r) { return r.keyframe; }));
}

std::optional<size_t> AccessUnitReader::nextKeyframe(size_t from) const noexcept {
    if (units_.empty()) {
        return std::nullopt;
    }
    for (size_t i = 0; i < units_.size(); ++i) {
        const size_t idx = (from + i) % units_.size();
        if (units_[idx].keyframe) {
            return idx;
        }
    }
    return std::nullopt;
}

VideoCodec guessCodecFromPath(const std::filesystem::path& path) noexcept {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".h265" || ext == ".hevc" || ext == ".265") {
        return VideoCodec::H265;
    }
    return VideoCodec::H264;
}

} // namespace fluxrtc::examples
