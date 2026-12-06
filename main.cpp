#include "EventScheduler.h"
#include "ThreadPool.h"
#include "UsageEnvironment.h"
#include "InetAddress.h"
#include "RtspServer.h"
#include "H264FileMediaSource.h"
#include "H264FileSink.h"
#include "MediaSession.h"
#include "MediaSessionManager.h"

#include <iostream>
#include <memory>

int main(int argc, char* argv[])
{
    if (argc != 3) {
        std::cerr << "Usage: ./rtsp_server "
                  << "<h264_file> <profile_level_id>\n";
        return 1;
    }

    EventScheduler scheduler;

    ThreadPool threadPool(1);

    UsageEnvironment env(&scheduler, &threadPool);

    H264FileMediaSource source(&env, argv[1], 25);

    H264FileSink sink(&env, &source, 96, argv[2]);

    MediaSession session("test");

    if (!session.addRtpSink(
            MediaSession::TrackId0, &sink))
        return 1;

    MediaSessionManager sessionManager;

    if (!sessionManager.addMediaSession(&session))
        return 1;

    Ipv4Address addr("127.0.0.1", 8554);

    std::unique_ptr<RtspServer> server(
        RtspServer::createNew(
            &env, &sessionManager, addr));

    server->start();

    std::cout << "RTSP Server started: "
              << "rtsp://127.0.0.1:8554/test"
              << std::endl;

    scheduler.loop();

    return 0;
}