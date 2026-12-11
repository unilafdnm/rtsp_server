#include "EventScheduler.h"
#include "ThreadPool.h"
#include "UsageEnvironment.h"
#include "InetAddress.h"
#include "RtspServer.h"

#include "H264FileMediaSource.h"
#include "H264FileSink.h"

#include "AACFileMediaSource.h"
#include "AACFileSink.h"

#include "MediaSession.h"
#include "MediaSessionManager.h"

#include <iostream>
#include <memory>
#include <exception>

int main(int argc, char* argv[])
{
    if (argc != 3 && argc != 4) {

        std::cerr
            << "Usage: ./rtsp_server "
            << "<h264_file> <profile_level_id> "
            << "[aac_file]\n";

        return 1;
    }

    try {

        EventScheduler scheduler;

        ThreadPool threadPool(1);

        UsageEnvironment env(
            &scheduler, &threadPool
        );

        // 视频媒体源及 Sink
        H264FileMediaSource videoSource(
            &env, argv[1], 25
        );

        H264FileSink videoSink(
            &env, &videoSource, 96, argv[2]
        );

        // 可选的音频媒体源及 Sink
        std::unique_ptr<AACFileMediaSource>
            audioSource;

        std::unique_ptr<AACFileSink>
            audioSink;

        if (argc == 4) {

            audioSource =
                std::make_unique<AACFileMediaSource>(
                    &env, argv[3]
                );

            audioSink =
                std::make_unique<AACFileSink>(
                    &env, audioSource.get(), 97
                );
        }

        // 创建媒体会话
        MediaSession session("test");

        if (!session.addRtpSink(
                MediaSession::TrackId0,
                &videoSink)) {

            return 1;
        }

        if (audioSink &&
            !session.addRtpSink(
                MediaSession::TrackId1,
                audioSink.get())) {

            return 1;
        }

        MediaSessionManager sessionManager;

        if (!sessionManager.addMediaSession(&session))
            return 1;

        Ipv4Address addr("127.0.0.1", 8554);

        std::unique_ptr<RtspServer> server(
            RtspServer::createNew(
                &env, &sessionManager, addr
            )
        );

        if (!server)
            return 1;

        server->start();

        std::cout
            << "RTSP Server started: "
            << "rtsp://127.0.0.1:8554/test"
            << std::endl;

        scheduler.loop();

        return 0;

    } catch (const std::exception& e) {

        std::cerr << e.what() << '\n';

        return 1;
    }
}