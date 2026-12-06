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
}

void RtpSink::setSendPacketCallback(SendPacketCallback cb,void* arg){

    mSendCallback=cb;
    mSendArg=arg;

}


bool RtpSink::start(Timer::TimeInterval intervalMs){

    if(mTimerId != 0 || intervalMs == 0 || mFinished || !mSendCallback ){
        return false;
    }

    mTimerId=mEnv->scheduler()->addTimedEventRunEvery(&mTimerEvent,intervalMs);

    return mTimerId!=0;

}

void RtpSink::stop(){

    if(mTimerId!=0){
        mEnv->scheduler()->removeTimedVent(mTimerId);
        mTimerId=0;
    }

}

void RtpSink::cbTimeout(void* arg)
{
    auto* sink = static_cast<RtpSink*>(arg);

    try {
        sink->handleTimeout();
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

void RtpSink::handleTimeout(){

    AVFrame* frame=mSource->getFrame();

    if(!frame){
        mSource->readFrame();
        frame=mSource->getFrame();
    }

    if(!frame){
        mFinished=true;
        stop();
        return;
    }

    try{
        handleFrame(*frame);
    }catch(...){
        mSource->putFrame(frame);
        throw;
    }

    mSource->putFrame(frame);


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