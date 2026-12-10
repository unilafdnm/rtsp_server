#include "EventScheduler.h"
#include "ThreadPool.h"
#include "UsageEnvironment.h"
#include "AACFileMediaSource.h"
#include "AACFileSink.h"
#include "MediaSession.h"
#include "RtpInstance.h"

#include <chrono>
#include <iostream>
#include <stdexcept>

int main(int argc, char* argv[])
{
    if (argc != 2)
        return 1;

    try {
        EventScheduler scheduler;

        ThreadPool pool(1);

        UsageEnvironment env(&scheduler, &pool);

        AACFileMediaSource source(&env, argv[1]);

        AACFileSink sink(&env, &source, 97);

        RtpInstance client("127.0.0.1", 5008);

        MediaSession session("audio");

        if (source.getSampleRate() != 44100 ||
            source.getChannels() != 2 ||
            source.getAudioObjectType() != 2) {
            throw std::runtime_error(
                "incorrect AAC configuration"
            );
        }

        if (!session.addRtpSink(
                MediaSession::TrackId1, &sink) ||
            !session.addRtpInstance(
                MediaSession::TrackId1, &client)) {

            throw std::runtime_error(
                "media setup failed"
            );
        }

        std::cout << session.generateSDP("127.0.0.1");

        if (!sink.startPrecise(1024,source.getSampleRate()))
            throw std::runtime_error("start failed");

        const auto deadline =
            std::chrono::steady_clock::now() +
            std::chrono::seconds(15);

        while (sink.isRunning() &&
               std::chrono::steady_clock::now() < deadline) {

            scheduler.getPoller()->handleEvent(100);
        }

        bool finished = !sink.isRunning();

        sink.stop();

        session.removeRtpInstance(
            MediaSession::TrackId1, &client
        );

        return finished ? 0 : 1;

    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}