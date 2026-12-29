#pragma once

#include "MediaSource.h"
#include "Rtp.h"
#include "TimerEvent.h"
#include"Rtcp.h"

class RtpSink{

public:
    using SendPacketCallback =void(*)(void*, const RtpPacketPtr&);
    using FrameDoneCallback = void (*)(void*,bool);

    virtual ~RtpSink();

    RtpSink(const RtpSink&)=delete;
    RtpSink& operator=(const RtpSink&)=delete;

    void setSendPacketCallback(SendPacketCallback cb,void* arg);

    bool start(Timer::TimeInterval intervalMs);

    bool startPrecise(uint32_t samplePerFrame,uint32_t clockRate);

    void stop();

    bool isRunning()const{
        return mRunning;
    }

    uint16_t getNextSeq()const{
        return mSeq;
    }

    uint32_t getNextTimestamp()const{
        return mTimestamp;
    }

    uint32_t getSsrc()const{
        return mSsrc;
    }
    bool getSenderTime(uint64_t& ntpTimestamp,uint32_t& rtpTimestamp)const;

    virtual std::string getMediaDescription(uint16_t port)const=0;

    virtual std::string getAttribute()const =0;

    virtual uint32_t getClockRate()const=0;


    static void cbFrameReady(void* arg);

    void handleFrameReady();

    void processFrame();

    void cancelFrameTimer();

    void scheduleFollowingFrame();

    void setFrameDoneCallback(FrameDoneCallback cb,void* arg);


protected:
    RtpSink(UsageEnvironment* env,MediaSource* source,uint8_t payloadType);

    virtual void handleFrame(const AVFrame& frame)=0;

    bool sendPacket(const uint8_t* data,size_t size,bool market);

    uint8_t getPayloadType()const;

    uint32_t mTimestamp;

private:
    static void cbTimeout(void* arg);

    bool handleTimeout();

    bool sheduleNextFrame();
    bool mPrecise=false;
    Timer::TimeStamp mStartTime=0;
    uint64_t mFrameIndex=0;
    uint32_t mSamplesPerFrame=0;
    uint32_t mClockRate=0;

private:
    UsageEnvironment* mEnv;
    MediaSource* mSource;

    uint8_t mPayloadType;
    uint16_t mSeq;
    uint32_t mSsrc;


    TimerEvent mTimerEvent;
    Timer::TimerId mTimerId=0;

    Timer::TimeStamp mRtcpBaseTime=0;
    uint32_t mRtcpBaseTimestamp=0;

    bool mFinished=false;

    bool mWaitingFrame=false;
    

    SendPacketCallback mSendCallback=nullptr;
    void* mSendArg=nullptr;

    bool mRunning = false;
    Timer::TimeInterval mIntervalMs = 0;
    std::unique_ptr<IOEvent> mNotifyIoEvent;

    FrameDoneCallback mFrameDoneCallback = nullptr;
    void* mFrameDoneArg = nullptr;

};