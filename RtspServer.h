#pragma once

#include<mutex>
#include<map>
#include<vector>

#include"UsageEnvironment.h"
#include"TriggerEvent.h"
#include"io_event.h"
#include"InetAddress.h"

class MediaSessionManager;
class RtspConnection;

class RtspServer{

public:
    static RtspServer* createNew(UsageEnvironment* env,MediaSessionManager* sessMgr,Ipv4Address& addr);

    RtspServer(UsageEnvironment* env,MediaSessionManager* sessMgr,Ipv4Address& addr);

    ~RtspServer();

    MediaSessionManager* mSessMgr;

    void start();

    UsageEnvironment* env()const{
        return mEnv;
    }

private:
    static void readCallback(void* arg);
    void handleRead();

    static void cbDisConnect(void* arg,int clientFd);
    void handleDisConnect(int clientFd);

    static void cbCloseConnect(void* arg);
    void handleCloseConnect();


private:
    UsageEnvironment* mEnv;
    int mFd;
    Ipv4Address mAddr;

    bool mListen;

    IOEvent* mAcceptIOEvent;

    std::mutex mMtx;

    std::map<int,RtspConnection*> mConnMap;

    std::vector<int> mDisConnList;

    TriggerEvent* mCloseTriggerEvent;

};