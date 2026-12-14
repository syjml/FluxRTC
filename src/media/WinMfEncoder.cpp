//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#if defined(_WIN32)

#include "WinMfEncoder.hpp"

#include "WinD3D11Context.hpp"

#include <fluxrtc/annexb.hpp>
#include <fluxrtc/video_converter.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <codecapi.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <strmif.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace fluxrtc::detail {

namespace {

using Microsoft::WRL::ComPtr;

std::string hrStr(HRESULT hr) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return std::string(buf);
}

void ensureMfStarted() {
    static std::once_flag once;
    std::call_once(once, []() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        MFStartup(MF_VERSION, MFSTARTUP_LITE);
    });
}

bool isKeyframeByNalu(std::span<const uint8_t> annexB, VideoCodec codec) {
    for (const auto& n : AnnexBScanner(annexB)) {
        if (n.isKeyframe(codec)) {
            return true;
        }
    }
    return false;
}

bool hasParameterSets(std::span<const uint8_t> annexB, VideoCodec codec) {
    return extractParameterSets(codec, annexB).ready(codec);
}

void appendNalu4(std::vector<uint8_t>& out, std::span<const uint8_t> payload) {
    if (payload.empty()) return;
    static constexpr uint8_t kStart[4] = {0, 0, 0, 1};
    out.insert(out.end(), kStart, kStart + 4);
    out.insert(out.end(), payload.begin(), payload.end());
}

} // namespace

struct WinMfVideoEncoder::Impl {
    VideoEncoderConfig config{};
    std::string codecName{};
    bool opened{false};
    bool isAsync{false};
    bool providesSamples{false};
    DWORD outputBufferSize{0};
    int pendingNeedInput{0};

    ComPtr<ID3D11Device> d3dDevice{};
    ComPtr<ID3D11DeviceContext> d3dContext{};
    ComPtr<IMFDXGIDeviceManager> dxgiManager{};
    UINT dxgiResetToken{0};

    ComPtr<IMFTransform> mft{};
    ComPtr<IMFMediaEventGenerator> eventGen{};
    ComPtr<ICodecAPI> codecApi{};

    D3D11VideoProcessor gpuProcessor{};
    std::array<ComPtr<ID3D11Texture2D>, 4> nv12Pool{};
    size_t nv12PoolIdx{0};

    RawVideoFrame cpuNv12Scratch{};
    std::atomic<bool> forceKeyframe{false};
    std::vector<uint8_t> cachedParamSets{};

    void reset() noexcept {
        if (mft) {
            mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
            mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        }
        codecApi.Reset();
        eventGen.Reset();
        mft.Reset();
        dxgiManager.Reset();
        gpuProcessor.reset();
        for (auto& t : nv12Pool) {
            t.Reset();
        }
        d3dContext.Reset();
        d3dDevice.Reset();
        cpuNv12Scratch.reset();
        cachedParamSets.clear();
        codecName.clear();
        isAsync = false;
        providesSamples = false;
        outputBufferSize = 0;
        pendingNeedInput = 0;
        opened = false;
    }

    Status allocateNv12Pool() {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(config.width);
        desc.Height = static_cast<UINT>(config.height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_NV12;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

        for (auto& tex : nv12Pool) {
            const HRESULT hr = d3dDevice->CreateTexture2D(&desc, nullptr, &tex);
            if (FAILED(hr) || !tex) {
                return Status::Error(static_cast<int>(hr),
                                     "WinMfVideoEncoder CreateTexture2D(NV12 pool) failed: " + hrStr(hr));
            }
        }
        nv12PoolIdx = 0;
        return Status::Ok();
    }

    Status collectOutputSample(IMFSample* sample, std::vector<EncodedVideoPacket>& outPackets) {
        if (!sample) return Status::Ok();

        ComPtr<IMFMediaBuffer> buf;
        HRESULT hr = sample->ConvertToContiguousBuffer(&buf);
        if (FAILED(hr) || !buf) {
            return Status::Error(static_cast<int>(hr), "MF ConvertToContiguousBuffer failed: " + hrStr(hr));
        }

        BYTE* data = nullptr;
        DWORD maxLen = 0;
        DWORD curLen = 0;
        hr = buf->Lock(&data, &maxLen, &curLen);
        if (FAILED(hr)) {
            return Status::Error(static_cast<int>(hr), "MF IMFMediaBuffer::Lock failed: " + hrStr(hr));
        }

        std::vector<uint8_t> annexB;
        if (data && curLen > 0) {
            annexB = normalizeAnnexB4({data, static_cast<size_t>(curLen)});
            if (annexB.empty()) {
                annexB.assign(data, data + curLen);
            }
        }
        buf->Unlock();

        if (annexB.empty()) {
            return Status::Ok();
        }

        // Cache SPS/PPS(/VPS) whenever encountered in the bitstream
        const auto ps = extractParameterSets(config.codec, annexB);
        if (ps.ready(config.codec)) {
            cachedParamSets.clear();
            if (config.codec == VideoCodec::H265 && !ps.vps.empty()) {
                appendNalu4(cachedParamSets, ps.vps);
            }
            appendNalu4(cachedParamSets, ps.sps);
            appendNalu4(cachedParamSets, ps.pps);
        }

        UINT32 cleanPoint = 0;
        sample->GetUINT32(MFSampleExtension_CleanPoint, &cleanPoint);
        const bool key = (cleanPoint != 0) || isKeyframeByNalu(annexB, config.codec);

        if (key && !cachedParamSets.empty() && !hasParameterSets(annexB, config.codec)) {
            std::vector<uint8_t> prefixed;
            prefixed.reserve(cachedParamSets.size() + annexB.size());
            prefixed.insert(prefixed.end(), cachedParamSets.begin(), cachedParamSets.end());
            prefixed.insert(prefixed.end(), annexB.begin(), annexB.end());
            annexB = std::move(prefixed);
        }

        LONGLONG sampleTimeHns = 0;
        sample->GetSampleTime(&sampleTimeHns);
        const int64_t ptsUs = sampleTimeHns / 10;

        EncodedVideoPacket pkt{};
        pkt.data = std::move(annexB);
        pkt.pts = ptsUs;
        pkt.dts = ptsUs;
        pkt.isKeyframe = key;
        pkt.codec = config.codec;
        outPackets.push_back(std::move(pkt));
        return Status::Ok();
    }

    Status pullOneOutput(std::vector<EncodedVideoPacket>& outPackets, bool& gotOutput) {
        gotOutput = false;

        MFT_OUTPUT_DATA_BUFFER outBuf{};
        outBuf.dwStreamID = 0;
        ComPtr<IMFSample> localSample;

        if (!providesSamples) {
            HRESULT hr = MFCreateSample(&localSample);
            if (FAILED(hr) || !localSample) {
                return Status::Error(static_cast<int>(hr), "MFCreateSample(output) failed");
            }
            ComPtr<IMFMediaBuffer> memBuf;
            const DWORD allocBytes = std::max<DWORD>(outputBufferSize, 512 * 1024);
            hr = MFCreateMemoryBuffer(allocBytes, &memBuf);
            if (FAILED(hr) || !memBuf) {
                return Status::Error(static_cast<int>(hr), "MFCreateMemoryBuffer(output) failed");
            }
            localSample->AddBuffer(memBuf.Get());
            outBuf.pSample = localSample.Get();
        }

        DWORD status = 0;
        const HRESULT hr = mft->ProcessOutput(0, 1, &outBuf, &status);
        if (outBuf.pEvents) {
            outBuf.pEvents->Release();
            outBuf.pEvents = nullptr;
        }

        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
            return Status::Ok();
        }
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
            ComPtr<IMFMediaType> newType;
            if (SUCCEEDED(mft->GetOutputAvailableType(0, 0, &newType)) && newType) {
                mft->SetOutputType(0, newType.Get(), 0);
            }
            MFT_OUTPUT_STREAM_INFO info{};
            if (SUCCEEDED(mft->GetOutputStreamInfo(0, &info))) {
                providesSamples = ((info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES |
                                                    MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0);
                outputBufferSize = info.cbSize;
            }
            return Status::Ok();
        }
        if (FAILED(hr)) {
            if (providesSamples && outBuf.pSample) {
                outBuf.pSample->Release();
            }
            return Status::Error(static_cast<int>(hr), "MF ProcessOutput failed: " + hrStr(hr));
        }

        IMFSample* produced = outBuf.pSample;
        Status st = collectOutputSample(produced, outPackets);
        if (providesSamples && produced) {
            produced->Release();
        }
        gotOutput = true;
        return st;
    }

    Status pumpAsyncEvents(bool waitForInput, bool waitForDrain, std::vector<EncodedVideoPacket>& outPackets) {
        if (!eventGen) return Status::Ok();

        while (true) {
            const DWORD flags = (waitForInput && pendingNeedInput == 0) || waitForDrain
                                    ? 0
                                    : MF_EVENT_FLAG_NO_WAIT;
            ComPtr<IMFMediaEvent> evt;
            const HRESULT hr = eventGen->GetEvent(flags, &evt);
            if (hr == MF_E_NO_EVENTS_AVAILABLE) {
                break;
            }
            if (FAILED(hr) || !evt) {
                return Status::Error(static_cast<int>(hr), "MF GetEvent failed: " + hrStr(hr));
            }

            MediaEventType type = MEUnknown;
            evt->GetType(&type);
            if (type == METransformNeedInput) {
                ++pendingNeedInput;
                if (waitForInput && !waitForDrain) {
                    break;
                }
            } else if (type == METransformHaveOutput) {
                bool got = false;
                if (auto st = pullOneOutput(outPackets, got); !st) {
                    return st;
                }
            } else if (type == METransformDrainComplete) {
                if (waitForDrain) {
                    break;
                }
            } else if (type == MEError) {
                HRESULT errHr = E_FAIL;
                evt->GetStatus(&errHr);
                return Status::Error(static_cast<int>(errHr), "MF async encoder MEError: " + hrStr(errHr));
            }
        }
        return Status::Ok();
    }

    Status configureCodecApi() {
        if (FAILED(mft.As(&codecApi)) || !codecApi) {
            return Status::Ok();
        }

        auto setU32 = [&](const GUID& key, UINT32 val) {
            VARIANT v{};
            v.vt = VT_UI4;
            v.ulVal = val;
            codecApi->SetValue(&key, &v);
        };
        auto setBool = [&](const GUID& key, bool val) {
            VARIANT v{};
            v.vt = VT_BOOL;
            v.boolVal = val ? VARIANT_TRUE : VARIANT_FALSE;
            codecApi->SetValue(&key, &v);
        };

        setU32(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
        setU32(CODECAPI_AVEncCommonMeanBitRate, static_cast<UINT32>(std::max(100'000, config.bitrateBps)));
        setU32(CODECAPI_AVEncMPVGOPSize, static_cast<UINT32>(std::max(1, config.gopSize)));
        if (config.lowLatency) {
            setBool(CODECAPI_AVLowLatencyMode, true);
            setU32(CODECAPI_AVEncMPVDefaultBPictureCount, 0);
        }
        return Status::Ok();
    }

    Status tryActivateMft(IMFActivate* activate, const GUID& outSubtype) {
        ComPtr<IMFTransform> candidate;
        HRESULT hr = activate->ActivateObject(IID_PPV_ARGS(&candidate));
        if (FAILED(hr) || !candidate) {
            return Status::Error(static_cast<int>(hr), "MF ActivateObject failed: " + hrStr(hr));
        }

        // Check async MFT attribute and unlock if required
        bool asyncMft = false;
        ComPtr<IMFAttributes> attrs;
        if (SUCCEEDED(candidate->GetAttributes(&attrs)) && attrs) {
            UINT32 asyncFlag = 0;
            if (SUCCEEDED(attrs->GetUINT32(MF_TRANSFORM_ASYNC, &asyncFlag)) && asyncFlag != 0) {
                asyncMft = true;
                attrs->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
            }
        }

        // Inject D3D11 DXGI Device Manager before negotiating media types (enables zero-copy surfaces)
        hr = candidate->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER,
                                       reinterpret_cast<ULONG_PTR>(dxgiManager.Get()));
        if (FAILED(hr)) {
            candidate.Reset();
            return Status::Error(static_cast<int>(hr), "MF SET_D3D_MANAGER failed: " + hrStr(hr));
        }

        // Configure output media type (H.264 / H.265)
        ComPtr<IMFMediaType> outType;
        hr = MFCreateMediaType(&outType);
        if (FAILED(hr) || !outType) {
            return Status::Error(static_cast<int>(hr), "MFCreateMediaType(output) failed");
        }
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, outSubtype);
        outType->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(std::max(100'000, config.bitrateBps)));
        outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE,
                           static_cast<UINT32>(config.width), static_cast<UINT32>(config.height));
        MFSetAttributeRatio(outType.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(config.fps), 1);
        MFSetAttributeRatio(outType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        if (config.codec == VideoCodec::H264) {
            outType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
        }

        hr = candidate->SetOutputType(0, outType.Get(), 0);
        if (FAILED(hr)) {
            return Status::Error(static_cast<int>(hr), "MF SetOutputType failed: " + hrStr(hr));
        }

        // Configure input media type (NV12)
        ComPtr<IMFMediaType> inType;
        hr = MFCreateMediaType(&inType);
        if (FAILED(hr) || !inType) {
            return Status::Error(static_cast<int>(hr), "MFCreateMediaType(input) failed");
        }
        inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(inType.Get(), MF_MT_FRAME_SIZE,
                           static_cast<UINT32>(config.width), static_cast<UINT32>(config.height));
        MFSetAttributeRatio(inType.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(config.fps), 1);
        MFSetAttributeRatio(inType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

        hr = candidate->SetInputType(0, inType.Get(), 0);
        if (FAILED(hr)) {
            return Status::Error(static_cast<int>(hr), "MF SetInputType(NV12) failed: " + hrStr(hr));
        }

        ComPtr<IMFMediaEventGenerator> gen;
        if (asyncMft) {
            hr = candidate.As(&gen);
            if (FAILED(hr) || !gen) {
                return Status::Error(static_cast<int>(hr), "MF async MFT missing IMFMediaEventGenerator");
            }
        }

        mft = candidate;
        eventGen = gen;
        isAsync = asyncMft;

        configureCodecApi();

        MFT_OUTPUT_STREAM_INFO outInfo{};
        if (SUCCEEDED(mft->GetOutputStreamInfo(0, &outInfo))) {
            providesSamples = ((outInfo.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES |
                                                   MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0);
            outputBufferSize = outInfo.cbSize;
        }

        hr = mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        if (FAILED(hr)) {
            reset();
            return Status::Error(static_cast<int>(hr), "MF NOTIFY_BEGIN_STREAMING failed: " + hrStr(hr));
        }
        hr = mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        if (FAILED(hr)) {
            reset();
            return Status::Error(static_cast<int>(hr), "MF NOTIFY_START_OF_STREAM failed: " + hrStr(hr));
        }

        return Status::Ok();
    }
};

WinMfVideoEncoder::WinMfVideoEncoder() : impl_(std::make_unique<Impl>()) {}
WinMfVideoEncoder::~WinMfVideoEncoder() { close(); }

Status WinMfVideoEncoder::open(const VideoEncoderConfig& config) {
    close();

    if (config.codec != VideoCodec::H264 && config.codec != VideoCodec::H265) {
        return Status::Error(-1, "WinMfVideoEncoder only supports H.264 and H.265");
    }
    if (config.width <= 0 || config.height <= 0 || config.fps <= 0) {
        return Status::Error(-1, "WinMfVideoEncoder requires positive width, height, and fps");
    }
    if ((config.width & 1) != 0 || (config.height & 1) != 0) {
        return Status::Error(-1, "WinMfVideoEncoder NV12 requires even width and height");
    }

    ensureMfStarted();

    auto& sharedD3D = SharedD3D11Context::instance();
    if (auto st = sharedD3D.ensure(); !st) {
        return st;
    }

    impl_->config = config;
    impl_->d3dDevice = sharedD3D.device();
    impl_->d3dContext = sharedD3D.context();

    HRESULT hr = MFCreateDXGIDeviceManager(&impl_->dxgiResetToken, &impl_->dxgiManager);
    if (FAILED(hr) || !impl_->dxgiManager) {
        close();
        return Status::Error(static_cast<int>(hr), "MFCreateDXGIDeviceManager failed: " + hrStr(hr));
    }
    hr = impl_->dxgiManager->ResetDevice(impl_->d3dDevice.Get(), impl_->dxgiResetToken);
    if (FAILED(hr)) {
        close();
        return Status::Error(static_cast<int>(hr), "IMFDXGIDeviceManager::ResetDevice failed: " + hrStr(hr));
    }

    if (auto st = impl_->allocateNv12Pool(); !st) {
        close();
        return st;
    }

    const GUID outSubtype = (config.codec == VideoCodec::H265) ? MFVideoFormat_HEVC : MFVideoFormat_H264;
    MFT_REGISTER_TYPE_INFO outReg{MFMediaType_Video, outSubtype};
    IMFActivate** activates = nullptr;
    UINT32 count = 0;

    hr = MFTEnumEx(
        MFT_CATEGORY_VIDEO_ENCODER,
        MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER,
        nullptr,
        &outReg,
        &activates,
        &count);
    if (FAILED(hr) || count == 0 || !activates) {
        if (activates) CoTaskMemFree(activates);
        close();
        return Status::Error(-1, "No hardware Media Foundation encoder MFT available");
    }

    Status lastErr = Status::Error(-1, "Failed to initialize any hardware MF encoder MFT");
    bool activated = false;
    for (UINT32 i = 0; i < count; ++i) {
        if (!activated && activates[i]) {
            lastErr = impl_->tryActivateMft(activates[i], outSubtype);
            if (lastErr.ok()) {
                activated = true;
            }
        }
        if (activates[i]) {
            activates[i]->Release();
        }
    }
    CoTaskMemFree(activates);

    if (!activated) {
        close();
        return lastErr;
    }

    impl_->codecName = (config.codec == VideoCodec::H265) ? "mf_d3d11_hevc" : "mf_d3d11_h264";
    impl_->opened = true;
    return Status::Ok();
}

void WinMfVideoEncoder::close() noexcept {
    if (impl_) {
        impl_->reset();
    }
}

bool WinMfVideoEncoder::isOpen() const noexcept {
    return impl_ && impl_->opened;
}

std::string_view WinMfVideoEncoder::activeCodecName() const noexcept {
    return impl_ ? std::string_view(impl_->codecName) : std::string_view{};
}

void WinMfVideoEncoder::requestKeyframe() noexcept {
    if (impl_) {
        impl_->forceKeyframe.store(true, std::memory_order_release);
    }
}

Status WinMfVideoEncoder::setBitrate(int32_t bitrateBps) {
    if (!isOpen() || bitrateBps <= 0) {
        return Status::Error(-1, "WinMfVideoEncoder is not open or bitrate invalid");
    }
    impl_->config.bitrateBps = bitrateBps;
    if (impl_->codecApi) {
        VARIANT v{};
        v.vt = VT_UI4;
        v.ulVal = static_cast<UINT32>(bitrateBps);
        impl_->codecApi->SetValue(&CODECAPI_AVEncCommonMeanBitRate, &v);
    }
    return Status::Ok();
}

Status WinMfVideoEncoder::encode(const RawVideoFrameView& frame,
                                 std::vector<EncodedVideoPacket>& outPackets) {
    if (!isOpen()) {
        return Status::Error(-1, "WinMfVideoEncoder is not open");
    }
    if (!frame.isValid()) {
        return Status::Error(-1, "Invalid input RawVideoFrameView");
    }

    ComPtr<IMFMediaBuffer> mediaBuf;

    if (frame.isGpu() && frame.gpu.type == FrameMemoryType::D3D11Texture) {
        // Zero-copy GPU path: keep texture in VRAM -> optional GPU VideoProcessor NV12/scale -> MF DXGI buffer
        ComPtr<ID3D11Texture2D> srcTex;
        uint32_t srcSlice = 0;
        if (auto st = resolveD3D11TextureOnDevice(frame.gpu, impl_->d3dDevice.Get(), srcTex, srcSlice); !st) {
            return st;
        }

        D3D11_TEXTURE2D_DESC srcDesc{};
        srcTex->GetDesc(&srcDesc);

        ID3D11Texture2D* feedTex = nullptr;
        UINT feedSlice = 0;

        if (srcDesc.Format == DXGI_FORMAT_NV12 &&
            static_cast<int32_t>(srcDesc.Width) == impl_->config.width &&
            static_cast<int32_t>(srcDesc.Height) == impl_->config.height) {
            // Direct pass-through: zero copy, zero conversion!
            feedTex = srcTex.Get();
            feedSlice = srcSlice;
        } else {
            // GPU VRAM conversion/scaling (e.g. 5K BGRA -> 720p NV12) via ID3D11VideoProcessor
            auto& dstTex = impl_->nv12Pool[impl_->nv12PoolIdx];
            impl_->nv12PoolIdx = (impl_->nv12PoolIdx + 1) % impl_->nv12Pool.size();
            if (auto st = impl_->gpuProcessor.process(
                    impl_->d3dDevice.Get(), impl_->d3dContext.Get(),
                    srcTex.Get(), srcSlice, frame.width, frame.height,
                    dstTex.Get(), impl_->config.width, impl_->config.height); !st) {
                return st;
            }
            feedTex = dstTex.Get();
            feedSlice = 0;
        }

        HRESULT hr = MFCreateDXGISurfaceBuffer(
            __uuidof(ID3D11Texture2D), feedTex, feedSlice, FALSE, &mediaBuf);
        if (FAILED(hr) || !mediaBuf) {
            return Status::Error(static_cast<int>(hr), "MFCreateDXGISurfaceBuffer failed: " + hrStr(hr));
        }

        ComPtr<IMF2DBuffer> buf2d;
        if (SUCCEEDED(mediaBuf.As(&buf2d)) && buf2d) {
            DWORD len = 0;
            if (SUCCEEDED(buf2d->GetContiguousLength(&len)) && len > 0) {
                mediaBuf->SetCurrentLength(len);
            }
        }
    } else {
        // CPU RawVideoFrameView input -> NV12 MF memory buffer
        const int32_t w = impl_->config.width;
        const int32_t h = impl_->config.height;
        if (impl_->cpuNv12Scratch.width() != w || impl_->cpuNv12Scratch.height() != h ||
            impl_->cpuNv12Scratch.format() != PixelFormat::NV12) {
            impl_->cpuNv12Scratch.allocate(PixelFormat::NV12, w, h, frame.pts);
        }
        if (auto st = VideoConverter::convertAndScale(frame, impl_->cpuNv12Scratch.mutableView()); !st) {
            return st;
        }

        const auto bytes = impl_->cpuNv12Scratch.bytes();
        HRESULT hr = MFCreateMemoryBuffer(static_cast<DWORD>(bytes.size()), &mediaBuf);
        if (FAILED(hr) || !mediaBuf) {
            return Status::Error(static_cast<int>(hr), "MFCreateMemoryBuffer(input) failed");
        }
        BYTE* dst = nullptr;
        hr = mediaBuf->Lock(&dst, nullptr, nullptr);
        if (FAILED(hr) || !dst) {
            return Status::Error(static_cast<int>(hr), "IMFMediaBuffer::Lock(input) failed");
        }
        std::memcpy(dst, bytes.data(), bytes.size());
        mediaBuf->Unlock();
        mediaBuf->SetCurrentLength(static_cast<DWORD>(bytes.size()));
    }

    ComPtr<IMFSample> sample;
    HRESULT hr = MFCreateSample(&sample);
    if (FAILED(hr) || !sample) {
        return Status::Error(static_cast<int>(hr), "MFCreateSample(input) failed");
    }
    sample->AddBuffer(mediaBuf.Get());
    sample->SetSampleTime(static_cast<LONGLONG>(frame.pts) * 10);
    sample->SetSampleDuration(10'000'000LL / std::max(1, impl_->config.fps));

    if (impl_->isAsync) {
        if (auto st = impl_->pumpAsyncEvents(true, false, outPackets); !st) {
            return st;
        }
    }

    if (impl_->forceKeyframe.exchange(false, std::memory_order_acq_rel) && impl_->codecApi) {
        VARIANT v{};
        v.vt = VT_UI4;
        v.ulVal = 1;
        impl_->codecApi->SetValue(&CODECAPI_AVEncVideoForceKeyFrame, &v);
    }

    hr = impl_->mft->ProcessInput(0, sample.Get(), 0);
    if (FAILED(hr)) {
        return Status::Error(static_cast<int>(hr), "MF ProcessInput failed: " + hrStr(hr));
    }

    if (impl_->isAsync) {
        if (impl_->pendingNeedInput > 0) {
            --impl_->pendingNeedInput;
        }
        return impl_->pumpAsyncEvents(false, false, outPackets);
    }

    while (true) {
        bool got = false;
        if (auto st = impl_->pullOneOutput(outPackets, got); !st) {
            return st;
        }
        if (!got) {
            break;
        }
    }
    return Status::Ok();
}

Status WinMfVideoEncoder::flush(std::vector<EncodedVideoPacket>& outPackets) {
    if (!isOpen()) {
        return Status::Error(-1, "WinMfVideoEncoder is not open");
    }

    impl_->mft->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
    if (impl_->isAsync) {
        return impl_->pumpAsyncEvents(false, true, outPackets);
    }

    while (true) {
        bool got = false;
        if (auto st = impl_->pullOneOutput(outPackets, got); !st) {
            return st;
        }
        if (!got) {
            break;
        }
    }
    return Status::Ok();
}

} // namespace fluxrtc::detail

#endif // defined(_WIN32)
