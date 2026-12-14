#include "MediaSource.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace std::chrono_literals;

class SlowSource : public MediaSource {
public:
    explicit SlowSource(UsageEnvironment* env, int failAt = -1)
        : MediaSource(env, 25), mFailAt(failAt) {}
    std::atomic<int> produced{0};
    std::atomic<int> active{0};
    void readFrame() override {
        if (active.fetch_add(1) != 0)
            std::terminate();
        struct Guard { std::atomic<int>& n; ~Guard(){ --n; } } guard{active};
        AVFrame* frame;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            if (mInputQueue.empty()) return;
            frame = mInputQueue.front();
            mInputQueue.pop();
        }
        std::this_thread::sleep_for(40ms);
        if (produced.load() == mFailAt) {
            putFrame(frame);
            throw std::runtime_error("simulated read error");
        }
        if (produced.load() == 12) {
            markEof();
            putFrame(frame);
            return;
        }
        frame->mBuffer[0] = static_cast<uint8_t>(produced.load());
        frame->mFrameSize = 1;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mOutputQueue.push(frame);
            ++produced;
        }
    }
private:
    int mFailAt;
};

struct PrefetchGuard {
    MediaSource& source;
    ~PrefetchGuard() { source.stopPrefetch(); }
};

void check(bool ok, const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}

int main() {
    using State = MediaSource::FrameState;
    ThreadPool pool(2);
    UsageEnvironment env(nullptr, &pool);
    try {
        SlowSource source(&env);
        PrefetchGuard guard{source};
        check(source.startPrefetch(), "start failed");
        auto deadline = std::chrono::steady_clock::now() + 3s;
        while (source.produced.load() < 4 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(2ms);
        std::this_thread::sleep_for(100ms);
        check(source.produced.load() == 4, "buffer not bounded");
        std::cout << "[PASS] bounded prefetch\n";
        source.stopPrefetch();
        check(source.active.load() == 0, "read still running");
        check(source.startPrefetch(), "restart failed");
        int expected = 0;
        deadline = std::chrono::steady_clock::now() + 4s;
        while (std::chrono::steady_clock::now() < deadline) {
            AVFrame* frame = nullptr;
            auto state = source.tryGetFrame(frame);
            if (state == State::Ready) {
                check(frame->mFrameSize == 1 && frame->mBuffer[0] == expected, "frame order");
                ++expected;
                source.putFrame(frame);
            } else if (state == State::End) {
                break;
            } else if (state == State::Error) {
                std::rethrow_exception(source.getReadError());
            } else {
                std::this_thread::sleep_for(2ms);
            }
        }
        AVFrame* frame = nullptr;
        check(expected == 12 && source.tryGetFrame(frame) == State::End, "EOF/frame count");
        source.stopPrefetch();
        std::cout << "[PASS] serial reads, ordered frames, stop/restart, EOF\n";
        SlowSource bad(&env, 2);
        PrefetchGuard badGuard{bad};
        check(bad.startPrefetch(), "start bad source failed");
        int count = 0;
        deadline = std::chrono::steady_clock::now() + 3s;
        bool error = false;
        while (std::chrono::steady_clock::now() < deadline) {
            auto state = bad.tryGetFrame(frame);
            if (state == State::Ready) { ++count; bad.putFrame(frame); }
            else if (state == State::Error) { error = true; break; }
            else if (state == State::End) { break; }
            else std::this_thread::sleep_for(2ms);
        }
        check(error && count == 2 && bad.getReadError(), "read error not propagated");
        bad.stopPrefetch();
        std::cout << "[PASS] worker error propagated\n";
        SlowSource interrupted(&env);
        PrefetchGuard interruptedGuard{interrupted};
        check(interrupted.startPrefetch(), "start interrupted source failed");
        deadline = std::chrono::steady_clock::now() + 2s;
        while (interrupted.active.load() == 0 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        check(interrupted.active.load() == 1, "read did not start");
        interrupted.stopPrefetch();
        check(interrupted.active.load() == 0, "stop did not wait");
        int stopped = interrupted.produced.load();
        std::this_thread::sleep_for(100ms);
        check(interrupted.produced.load() == stopped, "resubmitted after stop");
        std::cout << "[PASS] in-flight shutdown\nALL PREFETCH TESTS PASSED\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
