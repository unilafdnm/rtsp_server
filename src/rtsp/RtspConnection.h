#pragma once

#include"TcpConnection.h"
#include"RtpInstance.h"
#include<string>
#include<cstdint>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include<memory>

class RtspServer;
class MediaSession;

class RtspConnection:public TcpConnection{

public:
    enum Method{
        OPTIONS,
        DESCRIBE,
        SETUP,
        PLAY,
        TEARDOWN,
        NONE
    };

    static RtspConnection* createNew(RtspServer* rtspServer,int clientFd);

    RtspConnection(RtspServer* rtspServer,int clientFd);

    virtual ~RtspConnection();

protected:
    void handleReadBytes()override;

private:
    bool parseRequest();
    bool parseRequest1(const char* begin,const char* end);
    bool parseRequest2(const char* begin,const char* end);

    bool parseCseq(std::string& message);
    
    bool handleCmdOption();
    bool handleCmdDescribe();
    
    bool parseTransport(uint16_t& rtpPort,uint16_t& rtcpPort);
    bool handleCmdSetup();

    bool handleCmdPlay();

    bool handleCmdTeardown();
    void releaseMediaSession();

    bool replyStatus(const char* status,const std::string& extraHeaders="");



    int sendMessage(void* buf,int size);
    int sendMessage();



private:

    RtspServer* mRtspServer;
    std::string mPeerIp;

    Method mMethod;

    std::string mUrl;
    std::string mSuffix;
    uint32_t mCSeq;

    std::string mTransport;
    std::string mRequestSession;
    
    std::string mSessionId;

    MediaSession* mMediaSession=nullptr;

    std::unique_ptr<RtpInstance> mRtpInstance;

    int mRtcpFd=-1;

    bool mPlaying=false;

    std::string mRequestRange;

    uint16_t mPeerRtcpPort=0;

};

