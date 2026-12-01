#include "EventScheduler.h"
#include "ThreadPool.h"
#include "UsageEnvironment.h"
#include "InetAddress.h"
#include "RtspServer.h"

#include <iostream>
#include <memory>

int main()
{
    EventScheduler scheduler;

    ThreadPool threadPool(1);

    UsageEnvironment env(&scheduler, &threadPool);

    Ipv4Address addr("127.0.0.1", 8554);

    std::unique_ptr<RtspServer> server(
        RtspServer::createNew(&env, nullptr, addr)
    );

    server->start();

    std::cout << "RTSP Server started: "
              << "rtsp://127.0.0.1:8554/test"
              << std::endl;

    scheduler.loop();

    return 0;
}