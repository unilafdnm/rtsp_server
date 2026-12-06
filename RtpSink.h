#pragma once

#include "MediaSource.h"
#include "Rtp.h"
#include "TimerEvent.h"

class RtpSink{

public:
    using SendPacketCallback =void(*)(void*, const RtpPacket&);

    virtual ~RtpSink();

    RtpSink(const RtpSink&)=delete;
    RtpSink& operator=(const RtpSink&)=delete;

    void setSendPacketCallback(SendPacketCallback cb,void* arg);

    bool start(Timer::TimeInterval intervalMs);

    void stop();

    bool isRunning()const{
        return mTimerId != 0;
    }

    uint16_t getNextSeq()const{
        return mSeq;
    }

    uint16_t getNextTimestamp()const{
        return mTimestamp;
    }

    virtual std::string getMediaDescription(uint16_t port)const=0;

    virtual std::string getAttribute()const =0;

protected:
    RtpSink(UsageEnvironment* env,MediaSource* source,uint8_t payloadType);

    virtual void handleFrame(const AVFrame& frame)=0;

    bool sendPacket(const uint8_t* data,size_t size,bool market);

    uint8_t getPayloadType()const;

    uint32_t mTimestamp;

private:
    static void cbTimeout(void* arg);

    void handleTimeout();


private:
    UsageEnvironment* mEnv;
    MediaSource* mSource;

    uint8_t mPayloadType;
    uint16_t mSeq;
    uint32_t mSsrc;


    TimerEvent mTimerEvent;
    Timer::TimerId mTimerId=0;

    bool mFinished=false;

    SendPacketCallback mSendCallback=nullptr;
    void* mSendArg=nullptr;

};