#pragma once

#include"UsageEnvironment.h"
#include"io_event.h"
#include"Buffer.h"
#include"Timer.h"


class TcpConnection{

public:
    using DisConnectCallback=void(*)(void*,int);

    TcpConnection(UsageEnvironment* env,int clientFd);
    virtual ~TcpConnection();

    void setDisConnectCallback(DisConnectCallback cb,void* arg);

    void checkTimeout(Timer::TimeStamp now);

protected:

    bool isClosing()const noexcept{
        return mClosing;
    }
    static constexpr int MAX_PENDING_OUTPUT=1024*1024;
    static constexpr int MAX_WRITE_PER_ENENT=64*1024;

    static constexpr int MAX_PENDING_INPUT = 128 * 1024;

    void touchActivity() noexcept;
    Timer::TimeStamp getLastActivity()const noexcept{
        return mLastActivity;
    }

    void enableReadHandling();
    void enableWriteHandling();

    void disableReadHandling();
    void disableWriteHandling();

    void handleRead();

    virtual void handleReadBytes();
    virtual void handleWrite();
    virtual void handleError();

    void handleDisConnect();

private:
    static void readCallback(void* arg);
    static void writeCallback(void* arg);
    static void errorCallback(void* arg);
    
    bool mClosing=false;

    Timer::TimeStamp mLastActivity = 0;

    static constexpr int MAX_RTSP_HEADER =16 *1024;
    static constexpr Timer::TimeInterval IDLE_TIMEOUT = 60000;
    static constexpr Timer::TimeInterval PLAY_TIMEOUT = 120000;
    Timer::TimeStamp mIncompleteSince = 0;
    void markIncomplete();

    void hasPlayingTrack()const noexcept;

protected:
    UsageEnvironment* mEnv;
    int mClientFd;
    IOEvent* mClientIOEvent;

    DisConnectCallback mDisConnectCallback;
    void* mArg;

    Buffer mInputBuffer;
    Buffer mOutBuffer;

    char mBuffer[2048];


};