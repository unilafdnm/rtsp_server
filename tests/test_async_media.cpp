// Stage 14 acceptance for unilafdnm/rtsp_server.
// Uses actual MediaSource, RtpSink, EventScheduler and RTSP server.
// Test-only synthetic payloads; not a codec/decoder test.
#include "MediaSource.h"
#include "RtpSink.h"
#include "EventScheduler.h"
#include "ThreadPool.h"
#include "UsageEnvironment.h"
#include "MediaSession.h"
#include "MediaSessionManager.h"
#include "RtspServer.h"
#include "InetAddress.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
constexpr uint16_t PORT = 18554;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void pump(EventScheduler& scheduler) {
    scheduler.handleTriggerEvent();
    scheduler.getPoller()->handleEvent(5);
    scheduler.handleTriggerEvent();
}

void pumpFor(EventScheduler& scheduler, std::chrono::milliseconds duration) {
    const auto end = Clock::now() + duration;
    while (Clock::now() < end) pump(scheduler);
}

void until(EventScheduler& scheduler, const std::function<bool()>& predicate,
           std::chrono::milliseconds timeout, const char* message) {
    const auto end = Clock::now() + timeout;
    while (!predicate()) {
        check(Clock::now() < end, message);
        pump(scheduler);
    }
    check(Clock::now() < end, message);
}

// First read, and optionally a later read, block behind test-controlled gates.
// The gate uses its own mutex, never MediaSource::mMutex.
class ControlledSource final : public MediaSource {
public:
    ControlledSource(UsageEnvironment* env, int frames, int stallAt = -1,
                     int failAt = -1)
        : MediaSource(env, 25), mFramesToProduce(frames),
          mStallAt(stallAt), mFailAt(failAt),
          mReactorThread(std::this_thread::get_id()) {}

    std::atomic<int> active{0};
    std::atomic<int> produced{0};
    std::atomic<int> calls{0};
    std::atomic<int> enteredStage{0};

    void open(int stage) {
        {
            std::lock_guard<std::mutex> lock(mGateMutex);
            mOpenStage = std::max(mOpenStage, stage);
        }
        mGateCv.notify_all();
    }

    void readFrame() override {
        check(std::this_thread::get_id() != mReactorThread,
              "readFrame executed on Reactor thread");
        if (active.fetch_add(1) != 0) std::terminate();
        struct Guard {
            std::atomic<int>& n;
            ~Guard() { --n; }
        } guard{active};
        ++calls;
        int index = produced.load();

        if (index == 0) waitGate(1);
        if (index == mStallAt && mStallAt > 0) waitGate(2);
        if (index == mFailAt) throw std::runtime_error("injected read error");
        if (index == mFramesToProduce) {
            markEof();
            return;
        }

        AVFrame* frame = nullptr;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            check(!mInputQueue.empty(), "read without a free frame");
            frame = mInputQueue.front();
            mInputQueue.pop();
        }
        frame->mBuffer[0] = static_cast<uint8_t>(index);
        frame->mFrameSize = 1;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mOutputQueue.push(frame);
            ++produced;
        }
    }

private:
    void waitGate(int stage) {
        enteredStage.store(stage);
        std::unique_lock<std::mutex> lock(mGateMutex);
        if (!mGateCv.wait_for(lock, 5s, [&] { return mOpenStage >= stage; }))
            throw std::runtime_error("test read gate timed out");
    }
    const int mFramesToProduce;
    const int mStallAt;
    const int mFailAt;
    const std::thread::id mReactorThread;
    std::mutex mGateMutex;
    std::condition_variable mGateCv;
    int mOpenStage = 0;
};

// Declare after the sink: on a failed assertion, unblock before sink destruction.
struct OpenOnExit {
    ControlledSource& source;
    ~OpenOnExit() { source.open(2); }
};

class ProbeSink final : public RtpSink {
public:
    ProbeSink(UsageEnvironment* env, MediaSource* source,
              uint32_t rate = 90000, uint32_t step = 3600)
        : RtpSink(env, source, 96), mRate(rate), mStep(step) {}

    std::vector<Clock::time_point> times;
    size_t count() const { return times.size(); }
    std::string getMediaDescription(uint16_t port) const override {
        return "m=video " + std::to_string(port) + " RTP/AVP 96\r\n";
    }
    std::string getAttribute() const override {
        return "a=rtpmap:96 H264/90000\r\n";
    }
    uint32_t getClockRate() const override { return mRate; }

protected:
    void handleFrame(const AVFrame& frame) override {
        check(frame.mFrameSize == 1, "bad frame size");
        check(frame.mBuffer[0] == count(), "lost/duplicated/reordered frame");
        check(sendPacket(frame.mBuffer.data(), frame.mFrameSize, true),
              "RTP packet generation failed");
        times.push_back(Clock::now());
        mTimestamp += mStep;
    }

private:
    uint32_t mRate;
    uint32_t mStep;
};

void discardPacket(void*, const RtpPacketPtr&) {}

bool hasSenderTime(ProbeSink& sink) {
    uint64_t ntp = 0;
    uint32_t rtp = 0;
    return sink.getSenderTime(ntp, rtp);
}

// Real loopback RTSP TCP client, advanced by the same Reactor test thread.
// Requests in this test have no response body. Binary interleaved frames are
// consumed independently from RTSP headers.
class Client {
public:
    explicit Client(EventScheduler& scheduler) : mScheduler(scheduler) {
        mFd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (mFd < 0) throw std::system_error(errno, std::generic_category(), "socket");
        try {
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(PORT);
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if (::connect(mFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0)
                throw std::system_error(errno, std::generic_category(), "connect test server");
            timeval tv{1, 0};
            if (::setsockopt(mFd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) < 0)
                throw std::system_error(errno, std::generic_category(), "SO_SNDTIMEO");
        } catch (...) { closeSocket(); throw; }
    }
    ~Client() { closeSocket(); }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    void closeSocket() {
        if (mFd >= 0) { ::close(mFd); mFd = -1; }
    }
    size_t rtpCount = 0;

    std::string request(const std::string& method, const std::string& path = "",
                        const std::string& headers = "") {
        const int cseq = ++mCseq;
        const std::string message = method + " rtsp://127.0.0.1:" +
            std::to_string(PORT) + "/test" + path + " RTSP/1.0\r\nCSeq: " +
            std::to_string(cseq) + "\r\n" + headers + "\r\n";
        const auto end = Clock::now() + 800ms;
        size_t sent = 0;
        while (sent < message.size()) {
            const ssize_t n = ::send(mFd, message.data() + sent,
                                     message.size() - sent, MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) continue;
            check(n > 0, "RTSP request send failed");
            sent += static_cast<size_t>(n);
        }
        for (;;) {
            check(Clock::now() < end, "RTSP control response exceeded 800ms");
            char buf[4096];
            ssize_t n;
            do { n = ::recv(mFd, buf, sizeof(buf), MSG_DONTWAIT); }
            while (n < 0 && errno == EINTR);
            if (n > 0) mBuffer.append(buf, static_cast<size_t>(n));
            else if (n == 0) throw std::runtime_error("RTSP connection closed");
            else if (errno != EAGAIN && errno != EWOULDBLOCK)
                throw std::system_error(errno, std::generic_category(), "RTSP recv");
            while (!mBuffer.empty()) {
                if (mBuffer[0] == '$') {
                    if (mBuffer.size() < 4) break;
                    const unsigned channel = static_cast<unsigned char>(mBuffer[1]);
                    const size_t length = (size_t(static_cast<unsigned char>(mBuffer[2])) << 8) |
                                          static_cast<unsigned char>(mBuffer[3]);
                    if (mBuffer.size() < 4 + length) break;
                    check(channel == 6 || channel == 7, "wrong TCP interleaved channel");
                    if (channel == 6) {
                        check(length == 13, "unexpected RTP packet size");
                        check((static_cast<unsigned char>(mBuffer[5]) & 0x7f) == 96,
                              "unexpected RTP payload type");
                        ++rtpCount;
                    }
                    mBuffer.erase(0, 4 + length);
                    continue;
                }
                const auto endHeader = mBuffer.find("\r\n\r\n");
                if (endHeader == std::string::npos) break;
                std::string response = mBuffer.substr(0, endHeader + 4);
                mBuffer.erase(0, endHeader + 4);
                check(response.rfind("RTSP/1.0 200 ", 0) == 0, response.c_str());
                check(response.find("\r\nCSeq: " + std::to_string(cseq) + "\r\n") != std::string::npos,
                      "wrong response CSeq");
                const auto contentLength = response.find("\r\nContent-Length:");
                check(contentLength == std::string::npos ||
                      response.find("\r\nContent-Length: 0\r\n") != std::string::npos,
                      "unexpected RTSP response body");
                return response;
            }
            pump(mScheduler);
        }
    }

    std::string setup() {
        const auto response = request("SETUP", "/track0",
             "Transport: RTP/AVP/TCP;unicast;interleaved=6-7\r\n");
        const std::string field = "\r\nSession: ";
        auto start = response.find(field);
        check(start != std::string::npos, "missing Session response header");
        start += field.size();
        auto end = response.find("\r\n", start);
        check(end != std::string::npos && end > start, "invalid Session response header");
        return "Session: " + response.substr(start, end - start) + "\r\n";
    }
private:
    EventScheduler& mScheduler;
    int mFd = -1;
    int mCseq = 0;
    std::string mBuffer;
};

void testVideoRtsp() {
    EventScheduler scheduler;
    ThreadPool pool(2);
    UsageEnvironment env(&scheduler, &pool);
    ControlledSource source(&env, 12);
    ProbeSink sink(&env, &source);
    OpenOnExit guard{source};
    MediaSession session("test");
    check(session.addRtpSink(MediaSession::TrackId0, &sink), "add test sink failed");
    MediaSessionManager manager;
    check(manager.addMediaSession(&session), "add test session failed");
    Ipv4Address addr("127.0.0.1", PORT);
    RtspServer server(&env, &manager, addr);
    server.start();
    Client client(scheduler);

    auto sessionHeader = client.setup();
    client.request("PLAY", "", sessionHeader);
    until(scheduler, [&] { return source.enteredStage == 1; }, 1s, "first read did not start");
    pumpFor(scheduler, 100ms);
    check(sink.isRunning() && sink.count() == 0 && !hasSenderTime(sink),
          "video did not enter Waiting");
    check(!sink.start(40), "duplicate start allowed during Waiting");
    const auto begin = Clock::now();
    client.request("OPTIONS");
    check(source.active == 1 && source.produced == 0, "read gate not held during OPTIONS");
    const auto optionsMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count();
    std::cout << "[PASS] real RTSP OPTIONS while read blocked: " << optionsMs << "ms\n";

    client.request("PLAY", "", sessionHeader); // same playing session, still Waiting
    client.request("TEARDOWN", "", sessionHeader);
    check(!sink.isRunning() && source.active == 1, "TEARDOWN blocked or sink still running");
    sessionHeader = client.setup();
    client.request("PLAY", "", sessionHeader);
    pumpFor(scheduler, 100ms);
    check(sink.isRunning() && sink.count() == 0 && !hasSenderTime(sink),
          "SETUP/PLAY did not restore Waiting state");
    source.open(1);
    until(scheduler, [&] { return !sink.isRunning(); }, 3s, "video did not resume/finish");
    check(sink.count() == 12, "video frame count after resume/EOF");
    check(sink.times.back() - sink.times.front() >= 350ms,
          "video frames sent too fast (duplicate or burst timer)");
    pumpFor(scheduler, 100ms);
    check(sink.count() == 12 && !sink.isRunning(), "video timer remained after EOF");
    client.request("TEARDOWN", "", sessionHeader);
    check(client.rtpCount == 12, "TCP client did not receive all video RTP packets");
    client.closeSocket();
    pumpFor(scheduler, 80ms); // process deferred connection deletion before server destruction
    std::cout << "[PASS] TEARDOWN during read, new PLAY, eventfd recovery, video pacing and EOF\n";
}

void testPrecise() {
    EventScheduler scheduler;
    ThreadPool pool(2);
    UsageEnvironment env(&scheduler, &pool);
    ControlledSource source(&env, 12, 5);
    ProbeSink sink(&env, &source, 44100, 1024);
    OpenOnExit guard{source};
    sink.setSendPacketCallback(discardPacket, nullptr);
    check(sink.startPrecise(1024, 44100), "AAC start failed");
    until(scheduler, [&] { return source.enteredStage == 1; }, 1s, "AAC read did not start");
    pumpFor(scheduler, 80ms);
    check(sink.isRunning() && sink.count() == 0 && !hasSenderTime(sink),
          "AAC did not enter initial Waiting");
    check(!sink.startPrecise(1024, 44100), "duplicate precise start during Waiting");
    source.open(1);
    until(scheduler, [&] { return sink.count() >= 2; }, 2s, "AAC did not resume from first gate");
    check(sink.isRunning() && hasSenderTime(sink), "AAC sender time did not resume");
    until(scheduler, [&] {
        return source.enteredStage == 2 && sink.count() == 5 &&
               sink.isRunning() && !hasSenderTime(sink);
    }, 2s, "AAC did not enter mid-stream Waiting");
    pumpFor(scheduler, 80ms);
    check(sink.count() == 5 && source.active == 1, "AAC changed state while second read blocked");
    source.open(2);
    until(scheduler, [&] { return !sink.isRunning(); }, 3s, "AAC did not resume/finish");
    check(sink.count() == 12, "AAC frame count after resume/EOF");
    check(sink.times.back() - sink.times[5] >= 110ms, "AAC burst after missing frame");
    std::cout << "[PASS] precise 44100Hz path: initial/mid-stream Waiting, recovery, no catch-up burst, EOF\n";
}

void testTerminal(bool fail) {
    EventScheduler scheduler;
    ThreadPool pool(1);
    UsageEnvironment env(&scheduler, &pool);
    ControlledSource source(&env, 0, -1, fail ? 0 : -1);
    ProbeSink sink(&env, &source);
    OpenOnExit guard{source};
    sink.setSendPacketCallback(discardPacket, nullptr);
    check(sink.start(40), "terminal test start failed");
    until(scheduler, [&] { return source.enteredStage == 1; }, 1s, "terminal read did not start");
    pumpFor(scheduler, 80ms);
    check(sink.isRunning() && !hasSenderTime(sink), "terminal test not Waiting");
    source.open(1);
    until(scheduler, [&] { return !sink.isRunning(); }, 2s, "terminal event failed to wake sink");
    check(sink.count() == 0, "unexpected media for terminal event");
    check(static_cast<bool>(source.getReadError()) == fail, "incorrect error/EOF state");
    pumpFor(scheduler, 80ms);
    check(source.calls == 1, "unexpected read resubmission after terminal event");
    std::cout << (fail ? "[PASS] read exception wakes Waiting sink and stops\n"
                       : "[PASS] EOF without a frame wakes Waiting sink and stops\n");
}

void testDestruction() {
    EventScheduler scheduler;
    ThreadPool pool(2);
    UsageEnvironment env(&scheduler, &pool);
    int fd = -1;
    {
        ControlledSource source(&env, 12);
        fd = source.getNotifyFd();
        auto sink = std::make_unique<ProbeSink>(&env, &source);
        OpenOnExit guard{source};
        sink->setSendPacketCallback(discardPacket, nullptr);
        check(sink->start(40), "destruction test start failed");
        until(scheduler, [&] { return source.active == 1 && source.enteredStage == 1; },
              1s, "no read in flight");
        std::thread release([&] {
            std::this_thread::sleep_for(100ms);
            source.open(1);
        });
        sink.reset();
        const bool waited = source.active == 0;
        release.join();
        check(waited, "sink destructor returned with a read in flight");
        const int calls = source.calls.load();
        // The notification may already be readable; its IOEvent must be gone.
        pumpFor(scheduler, 100ms);
        check(source.active == 0 && source.calls == calls, "read resubmitted after destruction");
        check(::fcntl(fd, F_GETFD) >= 0, "sink closed source-owned eventfd");
    }
    errno = 0;
    check(::fcntl(fd, F_GETFD) == -1 && errno == EBADF, "source eventfd not closed");
    std::cout << "[PASS] in-flight destructor waits, notification deregistered, eventfd closed by source\n";
}
} // namespace

int main() {
    try {
        testVideoRtsp();
        testPrecise();
        testTerminal(false);
        testTerminal(true);
        testDestruction();
        std::cout << "ALL ASYNC MEDIA TESTS PASSED\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] " << e.what() << '\n';
        return 1;
    }
}
