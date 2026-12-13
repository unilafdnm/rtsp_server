#include"RtpSink.h"

#include<errno.h>
#include<stdexcept>
#include<random>
#include<iostream>

RtpSink::RtpSink(UsageEnvironment* env,MediaSource* source,uint8_t payloadType)
    :mEnv(env),mSource(source),mTimestamp(0),mPayloadType(payloadType),mSeq(0)
        ,mSsrc(0),mTimerEvent(this)
{

    if(!mEnv || !mEnv->scheduler() || !mSource || payloadType >127){
        throw std::invalid_argument("nvalid RTP sink");
    }

    std::random_device rd;

    mSeq=static_cast<uint16_t>(rd());
    mTimestamp=static_cast<uint32_t>(rd());
    mSsrc=static_cast<uint32_t>(rd());

    mTimerEvent.setTimeoutCallback(cbTimeout);
}
RtpSink::~RtpSink(){
    stop();

    mSource->stopPrefetch();

}

void RtpSink::setSendPacketCallback(SendPacketCallback cb,void* arg){

    mSendCallback=cb;
    mSendArg=arg;

}


bool RtpSink::start(Timer::TimeInterval intervalMs){

    if(mTimerId != 0 || intervalMs == 0 || mFinished || !mSendCallback ){
        return false;
    }

    if(!mSource->startPrefetch()){
        return false;
    }

    mPrecise=false;

    // 建立 RTP 时钟基准
    mRtcpBaseTime=Timer::getCurTime();
    mRtcpBaseTimestamp=mTimestamp;

    mTimerId=mEnv->scheduler()->addTimedEventRunEvery(&mTimerEvent,intervalMs);

    return mTimerId!=0;

}

bool RtpSink::startPrecise(uint32_t samplesPerFrame,uint32_t clockRate){
    if(mTimerId != 0 || mFinished || !mSendCallback || samplesPerFrame ==0 || clockRate == 0){
        return false;
    }

    if(static_cast<uint64_t>(samplesPerFrame)*1000 < clockRate){
        return false;
    }

    if(!mSource->startPrefetch()){
        return false;
    }

    mPrecise=true;

    mSamplesPerFrame=samplesPerFrame;
    mClockRate=clockRate;

    mStartTime = Timer::getCurTime();
    mFrameIndex=1;


    mRtcpBaseTime=mStartTime;
    mRtcpBaseTimestamp=mTimestamp;


    if(!sheduleNextFrame()){
        mPrecise=false;
        return false;
    }
    
    return true;
}

bool RtpSink::sheduleNextFrame(){

    uint64_t elapsed=mFrameIndex*mSamplesPerFrame*1000ULL/mClockRate;

    Timer::TimeStamp when=mStartTime+static_cast<Timer::TimeStamp>(elapsed);

    mTimerId=mEnv->scheduler()->addTimedEventRunAt(&mTimerEvent,when);

    return mTimerId != 0;
    
}

bool RtpSink::getSenderTime(uint64_t& ntpTimestamp,uint32_t& rtpTimestamp)const{

    if(!isRunning() || mWaitingFrame){
        return false;
    }

    auto now=Timer::getCurTime();
    auto unixMs=Timer::getCurTimestamp();

    if(now < mRtcpBaseTime || unixMs < 0){
        return false;
    }

    uint64_t elapsed=static_cast<uint64_t>(now - mRtcpBaseTime);

    ntpTimestamp=rtcp::unixMsToNtp(unixMs);
    rtpTimestamp=rtcp::rtpTimestampAfter(mRtcpBaseTimestamp,elapsed,getClockRate());

    return true;
}


void RtpSink::stop(){

    mPrecise=false;
    mWaitingFrame=false;

    if(mTimerId!=0){
        mEnv->scheduler()->removeTimedVent(mTimerId);
        mTimerId=0;
    }

}

void RtpSink::cbTimeout(void* arg)
{
    auto* sink = static_cast<RtpSink*>(arg);

    try {
        bool consumed=sink->handleTimeout();
        if (!sink->mPrecise ||sink->mFinished ||!sink->isRunning()) {
            return;
        }

        if(!consumed){

            sink->mTimerId = sink->mEnv->scheduler()->addTimedEventRunAfter(&sink->mTimerEvent,5);

            if(sink->mTimerId == 0){
                throw std::runtime_error("schedule retry failed");
            }
            return;

        }

        // 成功消费媒体帧后才推进帧序号
        ++sink->mFrameIndex;
        if (!sink->sheduleNextFrame()) {
            throw std::runtime_error(
                "schedule next frame failed"
            );
        }

    }
    catch (const std::exception& e) {
        std::cerr << "RTP sink: " << e.what() << '\n';
        sink->mFinished=true;
        sink->stop();
    }
    catch (...) {
        std::cerr << "RTP sink: unknown error\n";
        sink->mFinished=true;
        sink->stop();
    }
}

bool RtpSink::handleTimeout(){

    AVFrame* frame=nullptr;

    auto state=mSource->tryGetFrame(frame);

    switch (state)
    {
    case MediaSource::FrameState::Waiting:
        mWaitingFrame=true;
        stop();
        return false;

    case MediaSource::FrameState::End:
        mFinished=true;
        return false;

    case MediaSource::FrameState::Error:{
        auto error = mSource->getReadError();
        if (error) {
            std::rethrow_exception(error);
        }

        throw std::runtime_error(
            "media source read failed"
        );
    }

    case MediaSource::FrameState::Ready:
        break;
    }

     // 从暂时缺帧状态恢复
    if(mWaitingFrame){

        auto now=Timer::getCurTime();
        mRtcpBaseTime=now;
        mRtcpBaseTimestamp = mTimestamp;

        if(mPrecise){
            mStartTime = now;
            mFrameIndex = 0;
        }

        mWaitingFrame = false;

    }
    try {
        handleFrame(*frame);
    } catch (...) {
        mSource->putFrame(frame);
        throw;
    }

    mSource->putFrame(frame);

    return true;


}

uint8_t RtpSink::getPayloadType()const{
    return mPayloadType;
}

bool RtpSink::sendPacket(const uint8_t* data,size_t size,bool market){

    if(!mSendCallback) return false;

    RtpPacket packet;

    if(!packet.setHeader(mPayloadType,market,mSeq,mTimestamp,mSsrc) || 
            !packet.setPayload(data,size)){
        return false;
    }

    ++mSeq;

    mSendCallback(mSendArg,packet);
    return true;


}