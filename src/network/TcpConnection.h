#pragma once

#include"UsageEnvironment.h"
#include"io_event.h"
#include"Buffer.h"
#include"Timer.h"
#include"SendQueue.h"

#include <cstddef>
#include<sys/types.h>

class TcpConnection{

public:
    using DisConnectCallback=void(*)(void*,int);

    TcpConnection(UsageEnvironment* env,int clientFd);
    virtual ~TcpConnection();

    void setDisConnectCallback(DisConnectCallback cb,void* arg);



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

    size_t tryFlushMedia(size_t byteBudget);

private:
    static constexpr size_t MAX_IOV_COUNT = 64;
    static void readCallback(void* arg);
    static void writeCallback(void* arg);
    static void errorCallback(void* arg);
    
    ssize_t sendPendingOnce(size_t byteBudget);

    bool mClosing=false;

    Timer::TimeStamp mLastActivity = 0;


protected:
    UsageEnvironment* mEnv;
    int mClientFd;
    IOEvent* mClientIOEvent;

    DisConnectCallback mDisConnectCallback;
    void* mArg;

    Buffer mInputBuffer;
    SendQueue mSendQueue;

    char mBuffer[2048];


};