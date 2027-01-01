#pragma once

#include"TcpConnection.h"
#include"RtpInstance.h"
#include"RtcpInstance.h"
#include "TimerEvent.h"
#include "Timer.h"
#include<MediaSession.h>
#include<array>
#include<string>
#include<cstdint>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include<memory>

class RtspServer;
class MediaSession;

struct TrackTransport{

    struct SentSr{
        uint32_t lsr=0;
        Timer::TimeStamp sendTime=0;
    };

    std::array<SentSr,8> mSentSrHittory{};

    size_t mNextSrIndex = 0;


    std::unique_ptr<RtpInstance> mRtpInstance;
    std::unique_ptr<RtcpInstance> mRtcpInstance;

    std::unique_ptr<IOEvent> mRtcpIOEvent;

    int mRtpChannel=-1;
    int mRtcpChannel=-1;

    bool mPlaying=false;

};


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

    static RtspConnection* createNew(RtspServer* rtspServer,UsageEnvironment* env,int clientFd);

    RtspConnection(RtspServer* rtspServer,UsageEnvironment* env,int clientFd);

    virtual ~RtspConnection();

    void checkTimeout(Timer::TimeStamp now);

protected:
    void handleReadBytes()override;

private:
    bool parseRequest();
    bool parseRequest1(const char* begin,const char* end);
    bool parseRequest2(const char* begin,const char* end);

    bool parseCseq(std::string& message);
    
    bool handleCmdOption();
    bool handleCmdDescribe();
    
    bool parseTransport(bool& isTcp,uint16_t& rtpPort,uint16_t& rtcpPort);
    bool handleCmdSetup();

    bool handleCmdPlay();

    bool handleCmdTeardown();
    void releaseMediaSession();

    bool replyStatus(const char* status,const std::string& extraHeaders="");


    bool handleRtpOverTcp();

    static bool cbSendRtpPacket(void* arg,const uint8_t* data,size_t size);
    static bool cbSendRtpInterleaved(void* arg,uint8_t channel,const RtpPacketPtr& packet);
    static size_t cbFlushRtpFrame(void* arg,size_t byteBudget);

    int sendMessage(const void* buf,int size);
    int sendMessage();


    static void cbRtcpReadTrack0(void* arg);
    static void cbRtcpReadTrack1(void* arg);
    static void cbRtcpError(void* arg);

    void handleRtcpRead(MediaSession::TrackId trackId);

    void handleRtcpPacket(MediaSession::TrackId trackId,const uint8_t* data,size_t size);


    bool startRtcpTimer();
    void stopRtcpTimer();

    static void cbRtcpTimeout(void* arg);
    void handleRtcpTimeout();


private:

    static constexpr int MAX_RTSP_HEADER =16 *1024;
    static constexpr Timer::TimeInterval INCOMPLETE_TIMEOUT = 10000;
    static constexpr Timer::TimeInterval IDLE_TIMEOUT = 60000;
    static constexpr Timer::TimeInterval PLAY_TIMEOUT = 120000;
    Timer::TimeStamp mIncompleteSince = 0;
    void markIncomplete();

    bool hasPlayingTrack()const noexcept;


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


    std::string mRequestRange;

    uint16_t mPeerRtcpPort=0;

    std::array<TrackTransport,MediaSession::TrackIdMax> mTracks;

    TimerEvent mRtcpTimerEvent;

    Timer::TimerId mRtcpTimerId = 0;


};

