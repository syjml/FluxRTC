# FluxRTC 示例程序

这些示例**只使用对外公开的 C++20 SDK**（`#include <fluxrtc/fluxrtc.hpp>`），不依赖任何 `src/internal` 头文件，可以直接当作接入模板。

FluxRTC 自身不做编解码：示例里用 Annex-B 裸码流文件扮演“外部编码器”，把一帧帧完整的访问单元（含 VPS/SPS/PPS/SEI）交给 `PeerConnection::sendVideo()`；拉流端收到的每一帧都是统一的 4 字节起始码 Annex-B，直接交给你的解码器即可。

| 程序 | 作用 |
|---|---|
| `flux_push` | 读取 `.h264` / `.h265` 文件，按帧率推流到 WHIP / SRS / ZLMediaKit |
| `flux_pull` | 从 WHEP / SRS / ZLMediaKit 拉流，把收到的视频写成 Annex-B 文件 |
| `flux_loopback` | 不需要媒体服务器：同一进程内一推一拉，走真实 ICE + DTLS + SRTP，逐帧校验收发一致 |

## 编译

```bash
# 依赖通过 vcpkg 安装（libsrtp / mbedtls / usrsctp）
export VCPKG_ROOT=~/vcpkg
python3 ci/build.py            # 产物在 build/<平台>-<架构>-<配置>-<编译器>/examples/
```

## 生成测试码流

```bash
./examples/scripts/make_samples.sh      # 生成 examples/media/sample.h264 与 sample.h265（需要 ffmpeg）
```

## 本机自测（无需服务器）

```bash
./build/mac-x64-release-clang/examples/flux_loopback --file examples/media/sample.h264
./build/mac-x64-release-clang/examples/flux_loopback --file examples/media/sample.h265 --out rx.h265
```

输出 `PASS` 表示所有收到的画面与发送的完全一致（按 slice 数据逐字节比对），且接收率 ≥ 95%。

## 配合 SRS 推拉流

```bash
docker run --rm -it -p 1985:1985 -p 8000:8000/udp -e CANDIDATE=<本机IP> ossrs/srs:6

# 推流（WHIP）
flux_push --url "http://127.0.0.1:1985/rtc/v1/whip/?app=live&stream=test" \
          --file examples/media/sample.h264 --fps 30 --loop

# 拉流（WHEP）
flux_pull --url "http://127.0.0.1:1985/rtc/v1/whep/?app=live&stream=test" \
          --out received.h264 --duration 10

ffprobe received.h264
```

H.265 推拉流加 `--codec h265`（推流端按扩展名 `.h265/.hevc` 会自动识别），服务器需支持 WebRTC H.265（如 SRS 6+）。

## 接入要点（对照 `flux_push.cpp`）

```cpp
fluxrtc::PeerConfig cfg;
cfg.direction   = fluxrtc::Direction::SendOnly;
cfg.enableAudio = false;
cfg.video.codec = fluxrtc::VideoCodec::H265;

fluxrtc::PeerCallbacks cbs;
cbs.onKeyframeRequest = [&](uint32_t) { encoder.forceIdr(); };   // 远端 PLI/FIR → 让编码器出 IDR

fluxrtc::PeerConnection pc(cfg, std::move(cbs));
fluxrtc::connectSignaling(pc, whipUrl);                          // WHIP / SRS / ZLM

// 编码器每输出一帧：
pc.sendVideo(annexBFrame, ptsUs);   // 3/4 字节起始码均可；SEI 保留；独立的 SPS/PPS 会被缓存并随 IDR 发送
```
