#include "EventScheduler.h"
#include "ThreadPool.h"
#include "UsageEnvironment.h"
#include "H264FileMediaSource.h"
#include "H264FileSink.h"
#include "MediaSession.h"
#include "RtpInstance.h"

#include <chrono>
#include <exception>
#include <iostream>
#include <stdexcept>

int main(int argc, char* argv[])
{
    if (argc != 2) {
        std::cerr << "Usage: ./test_media media_test.h264\n";
        return 1;
    }

    try {
        EventScheduler scheduler;
        ThreadPool pool(1);
        UsageEnvironment env(&scheduler, &pool);

        H264FileMediaSource source(&env, argv[1], 25);
        H264FileSink sink(&env, &source);

        RtpInstance clientA("127.0.0.1", 5004);
        RtpInstance clientB("127.0.0.1", 5006);
        MediaSession session("test");

        if (!session.addRtpSink(MediaSession::TrackId0, &sink) ||
            !session.addRtpInstance(MediaSession::TrackId0, &clientA) ||
            !session.addRtpInstance(MediaSession::TrackId0, &clientB) ||
            !sink.start(40)) {
            throw std::runtime_error("media setup failed");
        }

        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            scheduler.getPoller()->handleEvent(100);
        }

        sink.stop();
        session.removeRtpInstance(MediaSession::TrackId0, &clientA);
        session.removeRtpInstance(MediaSession::TrackId0, &clientB);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
