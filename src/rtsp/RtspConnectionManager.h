#pragma once

#include"UsageEnvironment.h"
#include"TriggerEvent.h"
#include"TimerEvent.h"

#include<map>
#include<memory>
#include<vector>

class RtspServer;
class RtspConnection;
class EventLoopThread;

class RtspConnectionManager{

public:
    RtspConnectionManager(RtspServer* server,EventLoopThread* thread);

    ~RtspConnectionManager();

    RtspConnectionManager(const RtspConnectionManager&) = delete;
    RtspConnectionManager& operator=(const RtspConnectionManager&) = delete;

    void start();

    void stop();

    void addConnection(int clientFd);

    size_t size() const noexcept;

private:
    static void cbDisConnect(void* arg,int clientFd);

    void handleDisConnection(int clientFd);

    static void cbCloseConnect(void* arg);

    void handleCloseConnection();

    static void cbCheckTimeout(void* arg);

    void handleCheckTimeout();



private:
    RtspServer* mServer;

    UsageEnvironment* mEnv;

    std::map<int,std::unique_ptr<RtspConnection>> mConnMap;

    std::vector<int> mDisConList;

    TriggerEvent mCloseTriggerEvent;

    TimerEvent mCheckTimerEvent;

    Timer::TimerId mCheckTimerId =0;

    EventLoopThread* mThread;

};