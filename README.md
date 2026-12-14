# FluxRTC

**FluxRTC** 是一个基于 **C++20** 的跨平台实时音视频与 WebRTC 引擎，集成了音视频采集、像素处理、软硬件编解码、低延迟音频播放、WebRTC 传输协议栈以及主流推拉流信令，最终以**单个自包含动态库**（`libfluxrtc`）和**统一头文件**（`<fluxrtc/fluxrtc.hpp>`）交付。

---

## 核心能力

### 1. 媒体处理管线
- **音视频采集**（`VideoCapture` / `AudioCapture`）
  - 支持摄像头、桌面屏幕/窗口、麦克风、本地媒体文件/网络流，以及内置 `Synthetic` 合成测试源。
  - Windows 原生桌面采集支持 **WGC**（Windows Graphics Capture）、**DXGI**（Desktop Duplication）与 **GDI**（`BitBlt` / `PrintWindow`）三种后端，通过 `ScreenCaptureBackend` 枚举精确选择（传哪种用哪种，`Default` 按 `WGC → DXGI → GDI` 回退），并通过 `screenIndex`（默认 `0`）或 `windowHandle` 指定目标。
  - 提供跨平台设备枚举（macOS：`AVFoundation` / `CoreGraphics`；Windows：`dshow` / `EnumDisplayMonitors`；Linux：`v4l2` / `x11grab` / `pulse` / `alsa`）。
- **像素格式转换、缩放与旋转**（`RawVideoFrame` / `VideoConverter`）
  - 基于多平面视图与任意自定义 stride 设计，支持 `I420`、`YV12`、`NV12`、`NV21`、`YUY2`、`RGB24`、`BGR24`、`RGBA`、`BGRA`、`ARGB` 共 10 种格式互转、缩放与 0°/90°/180°/270° 旋转。
- **音视频编解码**（`VideoEncoder` / `VideoDecoder` / `AudioEncoder` / `AudioDecoder`）
  - 视频支持 H.264 / H.265，优先使用平台硬件加速（`VideoToolbox`、`NVENC`、`QSV`、`AMF`、`MediaFoundation`、`MediaCodec`、`VAAPI`）并支持自动回退软件编解码，统一输出带参数集的 4 字节 Annex-B 码流。
  - 音频支持 `Opus` / `G.711` / `AAC`，内置重采样与 FIFO 定长帧切片。
- **低延迟音频播放**（`AudioPlayer`）
  - 支持原生系统音频输出（macOS CoreAudio `AudioQueue`）及定时 `CallbackSink` 后端，内置重采样、音量与静音控制、欠载静音补帧和 `maxBufferMs` 延迟上限控制。

### 2. WebRTC 传输与信令
- **完整传输协议栈**（`PeerConnection` / `MediaPacer`）
  - 覆盖 ICE/STUN/TURN、DTLS 1.2、SRTP/SRTCP、RTP/RTCP（含 NACK、PLI/FIR、TWCC）、SDP 协商与 SCTP DataChannel。
  - 支持 `MediaPacer` 一次打包、1 对 N 扇出分发。
- **对称标准 Annex-B 视频接口（H.264 & H.265）**
  - 既可直接衔接内置 `VideoEncoder`，也可直接输入外部编码器产生的标准 3 字节（`00 00 01`）或 4 字节（`00 00 00 01`）Annex-B 码流。
  - 自动完成 NALU 分类、`VPS/SPS/PPS` 缓存与关键帧补齐，完整透传 **SEI**，接收端统一输出标准 4 字节 Annex-B 码流。
- **开箱即用信令客户端**（`connectSignaling`）
  - 支持标准 **WHIP / WHEP**，以及 **SRS**、**ZLMediaKit** 信令对接。
- **双 TLS 后端可选**
  - 支持 **MbedTLS 3**（默认）与 **OpenSSL**，通过 `--tls mbedtls|openssl` 切换。

### 3. 单动态库交付与零依赖集成
- 编译仅产出**单个自包含动态库**：`libfluxrtc.dylib`（macOS）、`libfluxrtc.so`（Linux）、`fluxrtc.dll` + `fluxrtc.lib`（Windows）。
- 所有内部实现与底层第三方依赖（FFmpeg、libyuv、MbedTLS/OpenSSL、libSRTP、usrsctp、nlohmann-json、libopus）均静态内置并隐藏符号，动态库仅导出 `fluxrtc::` 公开 C++20 API，不向调用方泄漏任何第三方头文件或符号冲突。
- 安装即提供标准 `FluxRTCConfig.cmake`，外部项目通过 `find_package(FluxRTC REQUIRED)` + `FluxRTC::FluxRTC` 一行即可接入。

---

## 公开 API 概览

调用方只需引入统一入口头文件 `#include <fluxrtc/fluxrtc.hpp>`：

| 头文件 | 主要类型 / 函数 | 说明 |
|---|---|---|
| `fluxrtc.hpp` | — | 统一聚合头文件 |
| `export.hpp` | `FLUX_API` | 跨平台动态库符号导入/导出宏 |
| `types.hpp` | `Status`、`Result<T>`、`PeerConfig`、`PeerCallbacks`、`VideoFrameView`、`AudioFrameView` | 核心类型、状态码与回调定义 |
| `annexb.hpp` | `AnnexBScanner`、`normalizeAnnexB4`、`extractParameterSets` | 零分配 Annex-B NALU 解析与规范化工具 |
| `video_frame.hpp` | `PixelFormat`、`RawVideoFrameView`、`RawVideoFrame` | 多平面原始视频帧视图与容器 |
| `video_converter.hpp` | `VideoConverter` | 像素格式转换、缩放、旋转、一步转换缩放 |
| `video_codec.hpp` | `VideoEncoder`、`VideoDecoder` | H.264 / H.265 软硬件编解码 |
| `video_capture.hpp` | `VideoCapture`、`VideoCaptureConfig`、`ScreenCaptureBackend` | 摄像头 / 桌面（WGC、DXGI、GDI）/ 文件 / 合成源采集与设备枚举 |
| `audio_frame.hpp` | `AudioSampleFormat`、`RawAudioFrameView`、`RawAudioFrame` | 原始 PCM 音频帧视图与容器 |
| `audio_codec.hpp` | `AudioEncoder`、`AudioDecoder` | Opus / G.711 / AAC 音频编解码 |
| `audio_capture.hpp` | `AudioCapture` | 麦克风 / 文件 / 合成源音频采集与设备枚举 |
| `audio_player.hpp` | `AudioPlayer` | 低延迟音频播放与音量/静音/缓冲控制 |
| `peer_connection.hpp` | `PeerConnection` | WebRTC 推拉流与 DataChannel 会话 |
| `pacer.hpp` | `MediaPacer` | 1 对 N 共享 RTP 打包发送器 |
| `whip_client.hpp` | `connectSignaling` | WHIP / WHEP / SRS / ZLMediaKit 信令协商 |

---

## 快速上手

### 1. 采集 → 编码 → WebRTC 推流

```cpp
#include <fluxrtc/fluxrtc.hpp>

fluxrtc::VideoEncoder encoder;
encoder.open({
    .codec = fluxrtc::VideoCodec::H264,
    .width = 1280,
    .height = 720,
    .fps = 30,
    .bitrateBps = 1'500'000,
    .preferHardware = true,
});

fluxrtc::PeerConfig peerCfg{};
peerCfg.direction = fluxrtc::Direction::SendOnly;
peerCfg.video.codec = fluxrtc::VideoCodec::H264;

fluxrtc::PeerCallbacks cbs{};
cbs.onKeyframeRequest = [&](uint32_t) { encoder.requestKeyframe(); };

fluxrtc::PeerConnection pusher(peerCfg, std::move(cbs));
fluxrtc::connectSignaling(pusher, "http://127.0.0.1:1985/rtc/v1/whip/?app=live&stream=live");

fluxrtc::VideoCapture capture;
capture.open({.sourceType = fluxrtc::VideoSourceType::Camera, .width = 1280, .height = 720, .fps = 30});
// 如需在 Windows 下采集桌面屏幕，可显式指定后端枚举（WGC / DXGI / GDI / Default）与屏幕索引（默认 0）：
// capture.open({
//     .sourceType = fluxrtc::VideoSourceType::Screen,
//     .width = 1280,
//     .height = 720,
//     .fps = 30,
//     .screenBackend = fluxrtc::ScreenCaptureBackend::WGC,
//     .screenIndex = 0,
// });
capture.start([&](const fluxrtc::RawVideoFrameView& raw) {
    std::vector<fluxrtc::EncodedVideoPacket> packets;
    if (encoder.encode(raw, packets).ok()) {
        for (const auto& pkt : packets) {
            pusher.sendVideo(pkt.data, pkt.pts);
        }
    }
});
```

### 2. WebRTC 拉流 → 解码 → 音频播放

```cpp
#include <fluxrtc/fluxrtc.hpp>

fluxrtc::VideoDecoder vdec;
vdec.open({.codec = fluxrtc::VideoCodec::H264, .outputFormat = fluxrtc::PixelFormat::BGRA});

fluxrtc::AudioDecoder adec;
adec.open({.codec = fluxrtc::AudioCodec::Opus, .outputSampleRate = 48000, .outputChannels = 2});

fluxrtc::AudioPlayer player;
player.open({.sampleRate = 48000, .channels = 2, .frameDurationMs = 20});
player.start();

fluxrtc::PeerConfig pullCfg{};
pullCfg.direction = fluxrtc::Direction::RecvOnly;

fluxrtc::PeerCallbacks pullCbs{};
pullCbs.onVideo = [&](const fluxrtc::VideoFrameView& frame) {
    std::vector<fluxrtc::RawVideoFrame> decoded;
    if (vdec.decode(frame, decoded).ok()) {
        // 将解码后的 BGRA RawVideoFrame 提交到渲染层
    }
};
pullCbs.onAudio = [&](const fluxrtc::AudioFrameView& frame) {
    std::vector<fluxrtc::RawAudioFrame> pcmFrames;
    if (adec.decode(frame, pcmFrames).ok()) {
        for (const auto& pcm : pcmFrames) {
            player.push(pcm.view());
        }
    }
};

fluxrtc::PeerConnection puller(pullCfg, std::move(pullCbs));
fluxrtc::connectSignaling(puller, "http://127.0.0.1:1985/rtc/v1/whep/?app=live&stream=live");
```

### 3. 外部编码器直推（标准 Annex-B）

```cpp
// 直接输入 3 字节或 4 字节起始码的 H.264 / H.265 码流（自动保留 SEI）：
pusher.sendVideo(annexBBytes, ptsUs);
```

---

## 构建、安装与集成

### 1. 构建与测试

项目依赖通过 `vcpkg.json` 管理，由 `ci/build.py` 统一驱动构建，产物输出在 `build/<platform>-<arch>-<config>-<compiler>/`：

```bash
# 本机 Release 构建（默认 MbedTLS）并运行全部 15 项 CTest 测试
python3 ci/build.py --vcpkg-root /path/to/vcpkg --run-tests

# 本机 Debug 构建（切换 OpenSSL）并运行测试
python3 ci/build.py --config debug --tls openssl --vcpkg-root /path/to/vcpkg --run-tests

# 交叉编译示例
python3 ci/build.py --platform mac --arch arm64
python3 ci/build.py --platform ios --arch arm64
python3 ci/build.py --platform android --arch arm64 --android-ndk /path/to/ndk
python3 ci/build.py --platform linux --arch arm64
python3 ci/build.py --platform win --arch x64 --clang
```

### 2. 安装与外部项目接入

```bash
cmake --install build/mac-x64-release-clang --prefix /path/to/install
```

安装目录包含 `include/fluxrtc/*.hpp`、`lib/libfluxrtc.*`、`lib/cmake/FluxRTC/` 与 `bin/flux_*`。外部 CMake 项目无需配置 vcpkg 或任何第三方库，直接引入即可：

```cmake
cmake_minimum_required(VERSION 3.16)
project(my_app LANGUAGES CXX)

find_package(FluxRTC REQUIRED)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE FluxRTC::FluxRTC)
```

### 3. 运行示例程序

```bash
BUILD=build/mac-x64-release-clang

# 枚举本机可用的摄像头、屏幕和麦克风
$BUILD/examples/flux_capture_push --list-devices

# 合成源采集 -> H.264 / H.265 + Opus 编码 -> 本地 WebRTC 回环 -> 解码
$BUILD/examples/flux_capture_push --source synthetic --codec h264 --seconds 3
$BUILD/examples/flux_capture_push --source synthetic --codec h265 --seconds 3

# 摄像头实时推流至 WHIP 服务器
$BUILD/examples/flux_capture_push --source camera --codec h264 --url http://127.0.0.1:1985/rtc/v1/whip/?app=live&stream=cam

# Windows 桌面采集（通过 --screen-backend 选择 wgc / dxgi / gdi / default，--screen 选择第几块屏，默认 0）
$BUILD/examples/flux_capture_push --source screen --screen 0 --screen-backend wgc --codec h264 --seconds 3

# H.264 / H.265 裸码流逐比特一致本地推拉回环校验
$BUILD/examples/flux_loopback --file examples/media/sample.h264 --codec h264 --frames 150
$BUILD/examples/flux_loopback --file examples/media/sample.h265 --codec h265 --frames 150
```

---

## 目录结构

```text
FluxRTC/
├── CMakeLists.txt              # C++20 根构建配置（单动态库目标 FluxRTC::FluxRTC）
├── vcpkg.json                  # 依赖清单（ffmpeg、libyuv、libsrtp、mbedtls/openssl、usrsctp、nlohmann-json）
├── ci/                         # 跨平台 Python 统一构建脚本与依赖缓存
│   ├── build.py
│   └── vcpkg_cache.py
├── cmake/
│   ├── FluxRTCConfig.cmake.in  # find_package(FluxRTC) 包配置模板
│   ├── fluxrtc.exports         # macOS 公开符号导出白名单
│   └── toolchains/             # 交叉编译工具链
├── include/fluxrtc/            # 公开 C++20 头文件（唯一对外安装头目录）
├── src/
│   ├── media/                  # 采集、像素转换、FFmpeg 编解码、音频播放
│   ├── core/                   # PeerConnection、MediaPacer、ICE/STUN/TURN、DTLS、SRTP、RTP/RTCP、SDP、SCTP
│   ├── whip/                   # WhipClient 与 WHIP/WHEP/SRS/ZLMediaKit 信令
│   ├── util/                   # 缓冲、Annex-B、Socket、线程、定时器与日志
│   └── internal/               # 私有内部头文件
├── examples/                   # 命令行示例（flux_push、flux_pull、flux_loopback、flux_capture_push）
└── tests/                      # 15 套 C++20 自动化 CTest 单元测试
```

---

## 单元测试（15 项 CTest）

| 测试目标 | 覆盖内容 |
|---|---|
| `fluxrtc_public_headers` | 仅包含 `include/` 并以 `-Wall -Wextra -Wpedantic` 验证 `<fluxrtc/fluxrtc.hpp>` 零外部依赖编译 |
| `fluxrtc_sdk_api` | `PeerConnection`、`MediaPacer`、`AnnexBScanner` 公开接口 |
| `fluxrtc_annexb_roundtrip` | Annex-B NALU 扫描、参数集提取、H.264 / H.265 RTP 推拉闭环 |
| `fluxrtc_rtp_rtcp` | RTP / RTCP 编解码、扩展头、H.264 / H.265 FU/STAP/AP 拆合包、NACK 与 TWCC |
| `fluxrtc_sdp` | Candidate JSON、SDP 编解码闭环与会话协商 |
| `fluxrtc_ice_stun` | STUN RFC 5389 属性/HMAC/Fingerprint、ICE 状态机与 Agent 候选配对 |
| `fluxrtc_dtls_srtp` | HMAC/MD5/ECDSA 证书、SRTP/SRTCP 防重放与进程内完整 DTLS 1.2 握手 |
| `fluxrtc_rtc_regressions` | 1-to-N 并发扇出与每连接 $O(1)$ NACK 隔离、TWCC 边界/溢出校验、H.264/H.265 首帧前 PLI 节流 |
| `fluxrtc_signaling` | WHIP / WHEP、SRS 与 ZLMediaKit 信令交互 |
| `fluxrtc_video_converter` | 10 种 YUV/RGB 格式互转、自定义 stride、缩放与旋转 |
| `fluxrtc_codec` | H.264 / H.265 软硬件编解码、Opus 重采样/FIFO 切片与 G.711 |
| `fluxrtc_capture` | 设备枚举、合成源/文件源采集、Windows 桌面采集（WGC/DXGI/GDI）与实时采集编码管线 |
| `fluxrtc_audio_player` | CoreAudio / CallbackSink 音频播放、重采样、音量/静音与延迟上限 |
| `fluxrtc_internal_utils` | `IniFile`、日志、`PeriodicTimer`、`WorkerThread` |
| `fluxrtc_access_unit_reader` | Annex-B 裸码流按帧读取器 |

---

## 许可协议

本项目基于 **MIT License** 开源（详见 [LICENSE](LICENSE)）。
