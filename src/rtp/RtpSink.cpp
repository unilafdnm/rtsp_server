#include"RtpSink.h"
#include <memory>
#include "io_event.h"
#include<errno.h>
#include<unistd.h>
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

    mNotifyIoEvent = std::make_unique<IOEvent>(mSource->getNotifyFd(),this);
    mNotifyIoEvent->setReadCallback(cbFrameReady);
    mNotifyIoEvent->enableReadHandling();

    if(!mEnv->scheduler()->addIoEvent(mNotifyIoEvent.get())){
        throw std::runtime_error("register media eventfd failed");
    }

}
RtpSink::~RtpSink(){
    stop();

    // 等待工作线程停止访问媒体源
    mSource->stopPrefetch();

    // 注销 eventfd 事件
    if (mNotifyIoEvent) {

        if (!mEnv->scheduler()->removeIOEvent(
                mNotifyIoEvent.get())) {
            std::terminate();
        }

        mNotifyIoEvent.reset();
    }

}

void RtpSink::setSendPacketCallback(SendPacketCallback cb,void* arg){

    mSendCallback=cb;
    mSendArg=arg;

}


bool RtpSink::start(Timer::TimeInterval intervalMs){

    if(mRunning|| intervalMs == 0 || mFinished || !mSendCallback ){
        return false;
    }

    if(!mSource->startPrefetch()){
        return false;
    }

    mPrecise=false;
    mWaitingFrame=false;
    mIntervalMs = intervalMs;

    // 建立 RTP 时钟基准
    mRtcpBaseTime=Timer::getCurTime();
    mRtcpBaseTimestamp=mTimestamp;

    mTimerId=mEnv->scheduler()->addTimedEventRunAfter(&mTimerEvent,intervalMs);

    mRunning = mTimerId != 0;


    return mRunning;

}

bool RtpSink::startPrecise(uint32_t samplesPerFrame,uint32_t clockRate){
    if(mRunning || mFinished || !mSendCallback || samplesPerFrame ==0 || clockRate == 0){
        return false;
    }

    if(static_cast<uint64_t>(samplesPerFrame)*1000 < clockRate){
        return false;
    }

    if(!mSource->startPrefetch()){
        return false;
    }

    mPrecise=true;
    mWaitingFrame=false;

    mSamplesPerFrame=samplesPerFrame;
    mClockRate=clockRate;

    mStartTime = Timer::getCurTime();
    mFrameIndex=1;


    mRtcpBaseTime=mStartTime;
    mRtcpBaseTimestamp=mTimestamp;


    mRunning = sheduleNextFrame();
    
    return mRunning;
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
    mRunning = false;

    cancelFrameTimer();

}

void RtpSink::cancelFrameTimer(){

    if(mTimerId != 0){
        mEnv->scheduler()->removeTimedVent(mTimerId);
        
        mTimerId=0;
    }

}

void RtpSink::scheduleFollowingFrame(){

    if(mPrecise){
        ++mFrameIndex;

        if(!sheduleNextFrame()){
            throw std::runtime_error("schedule AAC frame failed");
        }

    }else{
        mTimerId = mEnv->scheduler()->addTimedEventRunAfter(&mTimerEvent,mIntervalMs);
        if (mTimerId == 0) {
            throw std::runtime_error("schedule video frame failed");
        }
    }

}

void RtpSink::processFrame(){

    if(!mRunning)
        return ;

    try{
        bool consumed =handleTimeout();
        
        if(!mRunning){
            return;
        }

        if(!consumed){

            return;
        }

        scheduleFollowingFrame();
    }catch(const std::exception& e){
        std::cerr<< "RTP sink: "<< e.what()<< '\n';

        mFinished = true;
        stop();
    }catch (...) {

        std::cerr << "RTP sink: unknown error\n";

        mFinished = true;
        stop();
    }

}


void RtpSink::cbTimeout(void* arg)
{
    auto* sink = static_cast<RtpSink*>(arg);

    sink->mTimerId=0;
    sink->processFrame();
}

void RtpSink::cbFrameReady(void* arg){
    auto* sink=static_cast<RtpSink*>(arg);
    sink->handleFrameReady();
}

void RtpSink::setFrameDoneCallback(FrameDoneCallback cb,void* arg){
    mFrameDoneArg = arg;
    mFrameDoneCallback = cb;
}


void RtpSink::handleFrameReady(){

    uint64_t value = 0;

    ssize_t n;

    do{
        n = ::read(mSource->getNotifyFd(),&value,sizeof(value));
    }while(n<0 && errno == EINTR);

    if (n < 0 &&
        errno == EAGAIN) {
        return;
    }

    if (n != sizeof(value)) {
        std::cerr << "eventfd read failed\n";
        mFinished = true;
        stop();
        return;
    }

    if(!mRunning || !mWaitingFrame){
        return;
    }

    processFrame();

}


bool RtpSink::handleTimeout(){

    AVFrame* frame=nullptr;

    auto state=mSource->tryGetFrame(frame);

    switch (state)
    {
    case MediaSource::FrameState::Waiting:
        mWaitingFrame=true;
        return false;

    case MediaSource::FrameState::End:
        mFinished=true;
        stop();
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

        if(mFrameDoneCallback){
            mFrameDoneCallback(mFrameDoneArg,false);
        }

        throw;
    }

    mSource->putFrame(frame);

    if(mFrameDoneCallback){
        mFrameDoneCallback(mFrameDoneArg,true);
    }

    return true;


}

uint8_t RtpSink::getPayloadType()const{
    return mPayloadType;
}

bool RtpSink::sendPacket(const uint8_t* data,size_t size,bool market){

    if(!mSendCallback) return false;

    auto packet = std::make_shared<RtpPacket>();

    if(!packet->setHeader(mPayloadType,market,mSeq,mTimestamp,mSsrc) || 
            !packet->setPayload(data,size)){
        return false;
    }

    ++mSeq;

    RtpPacketPtr readonlyPacket = std::move(packet);

    mSendCallback(mSendArg,readonlyPacket);
    return true;


}