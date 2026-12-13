//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for internal C++20 utilities: IniFile, fluxrtc::log, PeriodicTimer, WorkerThread.
//
#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/buffer/FluxSortBuffer.h>
#include <internal/util/sys/FluxIni.h>
#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxSocket.h>
#include <internal/util/sys/FluxTimer.h>
#include <internal/util/sys/FluxTime.h>
#include <internal/util/sys/FluxUrl.h>
#include <internal/util/sys/FluxVector.h>
#include <internal/util/sys/FluxWorkerThread.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>

#define FLUX_CHECK(cond)                                                                 \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n"; \
            std::abort();                                                                \
        }                                                                                \
    } while (0)

namespace {

using namespace std::chrono_literals;

void testIniFile() {
    fluxrtc::IniFile ini;
    ini.loadFromString(
        "; comment line\n"
        "# another comment\n"
        "[video]\r\n"
        "width = 1920\n"
        "height=1080\n"
        "rate2 = 1\n"
        "[rtc]\n"
        "iceServerIP = 10.0.0.1  \n"
        "[audio]\n"
        "enableMono=1\n");

    FLUX_CHECK(ini.isLoaded());
    FLUX_CHECK(ini.readInt("video", "width", 0) == 1920);
    FLUX_CHECK(ini.readInt("video", "height", 0) == 1080);
    FLUX_CHECK(ini.readInt("video", "rate", 777) == 777); // exact key match, "rate2" must not match
    FLUX_CHECK(ini.readString("rtc", "iceServerIP") == "10.0.0.1");
    FLUX_CHECK(ini.readString("missing", "key", "dflt") == "dflt");

    FluxAVInfo avinfo{};
    ini.loadAvInfo(avinfo);
    FLUX_CHECK(avinfo.video.width == 1920);
    FLUX_CHECK(avinfo.video.outWidth == 1280); // default
    FLUX_CHECK(std::strcmp(avinfo.rtc.iceServerIP, "10.0.0.1") == 0);
    FLUX_CHECK(std::strcmp(avinfo.rtc.iceUserName, "fluxrtc") == 0); // default
    FLUX_CHECK(avinfo.audio.channel == 1 && avinfo.audio.sample == 16000); // enableMono overrides

    fluxrtc::IniFile missing("/nonexistent/flux_config.ini");
    FLUX_CHECK(!missing.load());

    std::cout << "[PASS] testIniFile\n";
}

void testLog() {
    using fluxrtc::log::Level;
    const Level saved = fluxrtc::log::level();

    fluxrtc::log::setLevel(Level::Warning);
    FLUX_CHECK(fluxrtc::log::isEnabled(Level::Error));
    FLUX_CHECK(fluxrtc::log::isEnabled(Level::Warning));
    FLUX_CHECK(!fluxrtc::log::isEnabled(Level::Info));

    fluxrtc::log::setLevel(99); // clamped
    FLUX_CHECK(fluxrtc::log::level() == Level::Trace);
    fluxrtc::log::setLevel(-3);
    FLUX_CHECK(fluxrtc::log::level() == Level::Fatal);

    FLUX_CHECK(fluxrtc::log::errorCode(1234, "suppressed %d", 1) == 1234);

    fluxrtc::log::setLevel(saved);
    std::cout << "[PASS] testLog\n";
}

void testPeriodicTimer() {
    std::atomic<int> ticks{0};
    {
        fluxrtc::PeriodicTimer timer(10ms, [&] { ++ticks; });
        FLUX_CHECK(!timer.isRunning());
        timer.start();
        timer.start(); // idempotent
        std::this_thread::sleep_for(120ms);
        timer.stop();
        FLUX_CHECK(!timer.isRunning());
        const int afterStop = ticks.load();
        FLUX_CHECK(afterStop >= 3);
        std::this_thread::sleep_for(40ms);
        FLUX_CHECK(ticks.load() == afterStop); // no ticks after stop

        timer.start(); // restartable
        std::this_thread::sleep_for(40ms);
    } // destructor stops

    // Destroying the timer from inside its own task must not deadlock or crash.
    std::atomic<bool> fired{false};
    auto* selfStopping = new fluxrtc::PeriodicTimer(5ms, {});
    fluxrtc::PeriodicTimer* raw = selfStopping;
    fluxrtc::PeriodicTimer outer(5ms, [&] {
        if (!fired.exchange(true)) {
            delete raw;
        }
    });
    selfStopping->start();
    outer.start();
    std::this_thread::sleep_for(50ms);
    outer.stop();
    FLUX_CHECK(fired.load());

    std::atomic<int> selfTicks{0};
    fluxrtc::PeriodicTimer* inner = nullptr;
    inner = new fluxrtc::PeriodicTimer(5ms, [&] {
        if (++selfTicks == 2) {
            delete inner; // stop + destroy from within the task
        }
    });
    inner->start();
    std::this_thread::sleep_for(60ms);
    FLUX_CHECK(selfTicks.load() == 2);

    std::cout << "[PASS] testPeriodicTimer\n";
}

class CountingWorker : public fluxrtc::WorkerThread {
public:
    std::atomic<int32_t> m_isStart{0};
    std::atomic<bool> loop{false};
    std::atomic<int> iterations{0};

    void stop() override { loop = false; }

protected:
    void run() override {
        m_isStart = 1;
        loop = true;
        while (loop) {
            ++iterations;
            std::this_thread::sleep_for(1ms);
        }
        m_isStart = 0;
    }
};

void testWorkerThread() {
    CountingWorker worker;
    FLUX_CHECK(worker.start() == 0);
    while (!worker.m_isStart) {
        std::this_thread::sleep_for(1ms);
    }
    std::this_thread::sleep_for(20ms);
    fluxrtc::requestStop(&worker);
    fluxrtc::waitUntilStopped(&worker);
    worker.join();
    FLUX_CHECK(worker.m_isStart == 0);
    FLUX_CHECK(worker.iterations.load() > 0);

    CountingWorker* none = nullptr;
    fluxrtc::requestStop(none);     // null-safe
    fluxrtc::waitUntilStopped(none);

    std::cout << "[PASS] testWorkerThread\n";
}

void testNetAddress() {
    fluxrtc::net::IpAddress a;
    a.set("192.168.1.10", 8000, Flux_IpFamilyType_IPV4, Flux_Socket_Protocol_Udp);
    FLUX_CHECK(a.family() == Flux_IpFamilyType_IPV4);
    FLUX_CHECK(a.protocol() == Flux_Socket_Protocol_Udp);
    FLUX_CHECK(a.port() == 8000);
    FLUX_CHECK(a.ipString() == "192.168.1.10");

    fluxrtc::net::IpAddress b = a;
    FLUX_CHECK(a.equalsEndpoint(b));
    b.setPort(9000);
    FLUX_CHECK(!a.equalsEndpoint(b));
    FLUX_CHECK(b.port() == 9000);

    fluxrtc::net::IpAddress c;
    c.setIPv4Network(a.ipv4(), a.networkPort());
    FLUX_CHECK(c.equalsEndpoint(a));
    FLUX_CHECK(c.ipString() == "192.168.1.10");

    uint8_t v6[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    fluxrtc::net::IpAddress d;
    d.setIPv6(v6, 5000, Flux_Socket_Protocol_Tcp);
    FLUX_CHECK(d.family() == Flux_IpFamilyType_IPV6);
    FLUX_CHECK(d.port() == 5000);
    FLUX_CHECK(d.ipString() == "::1");
    FLUX_CHECK(d.equalsEndpoint(d));
    FLUX_CHECK(!d.equalsEndpoint(a));

    FLUX_CHECK(!fluxrtc::net::isUsableLocalIp("127.0.0.1"));
    FLUX_CHECK(!fluxrtc::net::isUsableLocalIp("169.254.1.2"));
    FLUX_CHECK(fluxrtc::net::isUsableLocalIp("192.168.1.10"));

    // RAII Socket default / move semantics without requiring OS port bind
    fluxrtc::net::Socket empty;
    FLUX_CHECK(!empty.isValid());
    fluxrtc::net::Socket moved(std::move(empty));
    FLUX_CHECK(!moved.isValid());

    std::cout << "[PASS] testNetAddress\n";
}

void testVectorContainers() {
    // 1. Vector<T>: zero-init safe, auto-grow, emplaceZero, removeAt, range-for
    fluxrtc::Vector<int32_t> ints{};
    FLUX_CHECK(ints.empty());
    FLUX_CHECK(ints.size() == 0);
    for (int32_t i = 0; i < 20; ++i) {
        ints.push(i * 10);
    }
    FLUX_CHECK(ints.size() == 20);
    FLUX_CHECK(ints.front() == 0);
    FLUX_CHECK(ints.back() == 190);
    ints.removeAt(0);
    FLUX_CHECK(ints.size() == 19);
    FLUX_CHECK(ints[0] == 10);
    int32_t& z = ints.emplaceZero();
    FLUX_CHECK(z == 0);
    FLUX_CHECK(ints.size() == 20);
    int32_t sum = 0;
    for (int32_t v : ints) {
        sum += v;
    }
    FLUX_CHECK(sum == 1900);
    ints.clear();
    FLUX_CHECK(ints.empty());
    ints.destroy();
    ints.destroy(); // idempotent

    // 2. Vector<T*>: pointer specialization helpers (pushNonNull, removeAt, destroyAndFreeElements)
    fluxrtc::Vector<int32_t*> ptrs{};
    ptrs.pushNonNull(nullptr);
    FLUX_CHECK(ptrs.empty());
    for (int32_t i = 0; i < 12; ++i) {
        auto* p = static_cast<int32_t*>(std::calloc(1, sizeof(int32_t)));
        *p = i + 1;
        ptrs.pushNonNull(p);
    }
    FLUX_CHECK(ptrs.size() == 12);
    std::free(ptrs[3]);
    ptrs.removeAt(3);
    FLUX_CHECK(ptrs.size() == 11);
    FLUX_CHECK(*ptrs[3] == 5);
    ptrs.destroyAndFreeElements();
    FLUX_CHECK(ptrs.empty());

    // 3. StringList: push string_view & const char*, clear frees safely, destroy idempotent
    fluxrtc::StringList strs{};
    strs.push("transport-cc");
    strs.push(std::string_view("nack pli", 4));
    strs.push(static_cast<const char*>(nullptr));
    FLUX_CHECK(strs.size() == 2);
    FLUX_CHECK(strs.view(0) == "transport-cc");
    FLUX_CHECK(strs.view(1) == "nack");
    strs.clear();
    FLUX_CHECK(strs.empty());
    strs.push("reused");
    FLUX_CHECK(strs.size() == 1);
    FLUX_CHECK(std::strcmp(strs[0], "reused") == 0);
    strs.destroy();
    strs.destroy();

    // 4. SortedUint16List: sorted insertion without pre-reserve + trimThrough boundary safety
    fluxrtc::SortedUint16List sorted{};
    const uint16_t input[] = {50, 10, 30, 20, 40};
    for (uint16_t v : input) {
        sorted.insert(v);
    }
    FLUX_CHECK(sorted.size() == 5);
    FLUX_CHECK(sorted[0] == 10 && sorted[1] == 20 && sorted[2] == 30 &&
               sorted[3] == 40 && sorted[4] == 50);
    sorted.trimThrough(1); // drops [0, 1] -> keeps {30, 40, 50}
    FLUX_CHECK(sorted.size() == 3);
    FLUX_CHECK(sorted[0] == 30 && sorted[1] == 40 && sorted[2] == 50);
    sorted.trimThrough(99); // out-of-range clears safely
    FLUX_CHECK(sorted.empty());
    sorted.destroy();

    std::cout << "[PASS] testVectorContainers\n";
}

void testUrlAndTime() {
    // 1. fluxrtc::url
    auto media = fluxrtc::url::parseMediaUrl(
        Flux_IpFamilyType_IPV4, "webrtc://127.0.0.1:1985/live/test_stream");
    FLUX_CHECK(media.has_value());
    FLUX_CHECK(media->netType == Flux_Webrtc);
    FLUX_CHECK(media->port == 1985);
    FLUX_CHECK(media->server == "127.0.0.1");
    FLUX_CHECK(media->app == "live");
    FLUX_CHECK(media->stream == "test_stream");

    auto http = fluxrtc::url::parseHttpUrl(
        Flux_IpFamilyType_IPV4, "http://127.0.0.1:8080/rtc/v1/whip/?app=live&stream=s1");
    FLUX_CHECK(http.has_value());
    FLUX_CHECK(http->port == 8080);
    FLUX_CHECK(http->server == "127.0.0.1");
    FLUX_CHECK(http->stream == "rtc/v1/whip/?app=live&stream=s1");

    auto ws = fluxrtc::url::parseWebSocketUrl(
        Flux_IpFamilyType_IPV4, "wss://signal.example.com:8443/room/abc");
    FLUX_CHECK(ws.has_value());
    FLUX_CHECK(ws->netType == static_cast<int32_t>(fluxrtc::url::WebSocketScheme::Wss));
    FLUX_CHECK(ws->port == 8443);
    FLUX_CHECK(ws->server == "signal.example.com");
    FLUX_CHECK(ws->app == "room");

    auto v6 = fluxrtc::url::parseWebSocketUrl(
        Flux_IpFamilyType_IPV6, "ws://[::1]:9000/chat");
    FLUX_CHECK(v6.has_value());
    FLUX_CHECK(v6->server == "::1");
    FLUX_CHECK(v6->port == 9000);
    FLUX_CHECK(v6->app == "chat");

    FLUX_CHECK(!fluxrtc::url::parseMediaUrl(Flux_IpFamilyType_IPV4, "invalid-url").has_value());
    FLUX_CHECK(!fluxrtc::url::parseHttpUrl(Flux_IpFamilyType_IPV4, "ftp://127.0.0.1/a").has_value());

    // 2. fluxrtc::time & NtpTimestamp
    const uint64_t t1 = fluxrtc::time::uptimeMicros();
    std::this_thread::sleep_for(5ms);
    const uint64_t t2 = fluxrtc::time::uptimeMicros();
    FLUX_CHECK(t2 >= t1);
    FLUX_CHECK(fluxrtc::time::steadyNanos() > 0);
    FLUX_CHECK(fluxrtc::time::wallMillis() > 0);

    const uint64_t ms = 1234567ULL;
    const auto ntp = fluxrtc::time::NtpTimestamp::fromMillis(ms);
    FLUX_CHECK(ntp.seconds == 1234u);
    FLUX_CHECK(ntp.ntp == fluxrtc::time::NtpTimestamp::millisToNtp(ms));
    const auto roundtrip = fluxrtc::time::NtpTimestamp::fromNtp(ntp.ntp);
    FLUX_CHECK(roundtrip.seconds == ntp.seconds);
    FLUX_CHECK(roundtrip.systemMs == ms || roundtrip.systemMs + 1 == ms);
    FLUX_CHECK(fluxrtc::time::NtpTimestamp::ntpToMillis(ntp.ntp) == roundtrip.systemMs);
    FLUX_CHECK(ntp.compact32() == ((ntp.seconds << 16) | (ntp.fractions >> 16)));

    std::cout << "[PASS] testUrlAndTime\n";
}

void testByteBuffer() {
    char raw[128] = {};
    fluxrtc::ByteBuffer w(raw, sizeof(raw));
    FLUX_CHECK(w.pos() == 0);
    FLUX_CHECK(w.left() == 128);
    FLUX_CHECK(!w.empty());
    FLUX_CHECK(w.require(128));
    FLUX_CHECK(!w.require(129));
    FLUX_CHECK(!w.require(-1));

    w.writeU8(0xABu);
    w.writeBe16(0x1234u);
    w.writeLe16(0x5678u);
    w.writeBe24(0x9ABCDEu);
    w.writeLe24(0x13579Bu);
    w.writeBe32(0xDEADBEEFu);
    w.writeLe32(0xCAFEBABEu);
    w.writeBe64(0x0123456789ABCDEFULL);
    w.writeLe64(0xFEDCBA9876543210ULL);
    w.writeString("FluxRTC");
    const uint8_t payload[3] = {0xAA, 0xBB, 0xCC};
    w.writeBytes(payload, 3);

    const int32_t written = w.pos();
    FLUX_CHECK(written == 1 + 2 + 2 + 3 + 3 + 4 + 4 + 8 + 8 + 7 + 3);
    FLUX_CHECK(w.writtenSpan().size() == static_cast<size_t>(written));

    // Verify wire byte order for Be16 & Le16 (specifically catching the legacy readLe16 bug)
    FLUX_CHECK(static_cast<uint8_t>(raw[1]) == 0x12 && static_cast<uint8_t>(raw[2]) == 0x34);
    FLUX_CHECK(static_cast<uint8_t>(raw[3]) == 0x78 && static_cast<uint8_t>(raw[4]) == 0x56);

    fluxrtc::ByteBuffer r(raw, written);
    FLUX_CHECK(r.readU8() == 0xABu);
    FLUX_CHECK(r.readBe16() == 0x1234u);
    FLUX_CHECK(r.readLe16() == 0x5678u);
    FLUX_CHECK(r.readBe24() == 0x9ABCDEu);
    FLUX_CHECK(r.readLe24() == 0x13579Bu);
    FLUX_CHECK(r.readBe32() == 0xDEADBEEFu);
    FLUX_CHECK(r.readLe32() == 0xCAFEBABEu);
    FLUX_CHECK(r.readBe64() == 0x0123456789ABCDEFULL);
    FLUX_CHECK(r.readLe64() == 0xFEDCBA9876543210ULL);
    FLUX_CHECK(r.readString(7) == "FluxRTC");
    uint8_t readPayload[3] = {};
    r.readBytes(readPayload, 3);
    FLUX_CHECK(readPayload[0] == 0xAA && readPayload[1] == 0xBB && readPayload[2] == 0xCC);
    FLUX_CHECK(r.empty());

    // Out-of-bounds read/write guards & trimBack
    FLUX_CHECK(r.readBe32() == 0u);
    r.reset(raw, 10);
    r.trimBack(4);
    FLUX_CHECK(r.capacity() == 6);
    r.skip(2);
    FLUX_CHECK(r.left() == 4);

    std::cout << "[PASS] testByteBuffer\n";
}

void testSortBuffer() {
    FluxSortBuffer sb(2);
    sb.initFrames(8, 32);

    auto makeFrame = [](int64_t pts, uint8_t tag, uint8_t* storage) {
        storage[0] = tag;
        storage[1] = static_cast<uint8_t>(tag + 1);
        FluxFrame f{};
        f.pts = pts;
        f.nb = 2;
        f.payload = storage;
        return f;
    };

    uint8_t tmp[4]{};
    // Insert out of order + duplicate
    auto f30 = makeFrame(30, 0x30, tmp);
    sb.putFrame(30, &f30);
    auto f10 = makeFrame(10, 0x10, tmp);
    sb.putFrame(10, &f10);
    // Below cacheNum (2): currentFrame must still be nullptr (no unsigned underflow)
    FLUX_CHECK(sb.size() == 2);
    FLUX_CHECK(sb.currentFrame() == nullptr);

    auto f20 = makeFrame(20, 0x20, tmp);
    sb.putFrame(20, &f20);
    sb.putFrame(20, &f20); // duplicate ignored
    FLUX_CHECK(sb.size() == 3);

    // Ready to emit lowest PTS = 10
    FluxFrame* cur = sb.currentFrame();
    FLUX_CHECK(cur != nullptr && cur->pts == 10 && cur->payload[0] == 0x10);
    sb.removeFirst();
    FLUX_CHECK(sb.size() == 2);
    FLUX_CHECK(sb.currentFrame() == nullptr);

    // Late frame (pts <= lastPts=10) must be dropped
    auto f05 = makeFrame(5, 0x05, tmp);
    sb.putFrame(5, &f05);
    FLUX_CHECK(sb.size() == 2);

    // Next frame pts = 40 pushes pts = 20 out in order
    auto f40 = makeFrame(40, 0x40, tmp);
    sb.putFrame(40, &f40);
    cur = sb.currentFrame();
    FLUX_CHECK(cur != nullptr && cur->pts == 20 && cur->payload[0] == 0x20);
    sb.removeFirst();

    std::cout << "[PASS] testSortBuffer\n";
}

} // namespace

int main() {
    testIniFile();
    testLog();
    testPeriodicTimer();
    testWorkerThread();
    testNetAddress();
    testVectorContainers();
    testUrlAndTime();
    testByteBuffer();
    testSortBuffer();
    std::cout << "All FluxRTC internal utility tests PASSED!\n";
    return 0;
}
