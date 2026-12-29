#include"MediaSession.h"
#include"RtpSink.h"

#include<algorithm>

MediaSession* MediaSession::createNew(const std::string& name){
    return new MediaSession(name);
}

MediaSession::MediaSession(const std::string& name)
    :mName(name)
{

    static uint64_t nextId=static_cast<uint64_t>(Timer::getCurTimestamp());
    mSdpSessionId = ++nextId;

}

MediaSession::~MediaSession(){

    for(auto* sink : mRtpSinks){

        if(sink){
            sink->stop();
            sink->setSendPacketCallback(nullptr,nullptr);
            sink->setFrameDoneCallback(nullptr,nullptr);
        }

    }

}
std::string MediaSession::generateSDP(const std::string& localIp) const{

    std::string sdp;

    sdp+="v=0\r\n";
    sdp+="o=- "+std::to_string(mSdpSessionId)+" 1 IN IP4 "+localIp+"\r\n";
    sdp+="s="+mName+"\r\n";

    sdp+="c=IN IP4 0.0.0.0\r\n";
    sdp+="t=0 0 \r\n";
    sdp+="a=control:*\r\n";

    bool hasMedia=false;

    for(size_t i=0;i<mRtpSinks.size();i++){

        auto* sink=mRtpSinks[i];

        if(!sink) continue;

        std::string attribute=sink->getAttribute();
        if(attribute.empty()){
            return "";
        }

        sdp+=sink->getMediaDescription(0);
        sdp+=attribute;
        sdp+="a=control:track" + std::to_string(i)+"\r\n";

        hasMedia=true;

    }

    return hasMedia ? sdp: "";

}


const std::string& MediaSession::getName()const{
    return mName;
}

bool MediaSession::addRtpSink(TrackId trackId,RtpSink* sink){

    if(trackId<0 || trackId >= TrackIdMax){
        return false;
    }

    if(!sink || mRtpSinks[trackId]){
        return false;
    }


    if(std::find(mRtpSinks.begin(),mRtpSinks.end(),sink) != mRtpSinks.end()){
        return false;
    }

    mRtpSinks[trackId]=sink;

    sink->setSendPacketCallback(trackId == TrackId0 ? cbSendTrack0 : cbSendTrack1
        ,this);

    sink->setFrameDoneCallback(trackId == TrackId0?cbFrameDoneTrack0:cbFrameDoneTrack1,this);

    return true;

}

bool MediaSession::addRtpInstance(TrackId trackId,RtpInstance* instance){

    if(!getRtpSink(trackId) || !instance)
        return false;
    
    auto& instances=mRtpInstance[trackId];

    if(std::find(instances.begin(),instances.end(),instance) != instances.end()){
        return false;
    }

    instances.push_back(instance);
    return true;

}


bool MediaSession::removeRtpInstance(TrackId trackId,RtpInstance* instance){

    auto* sink=getRtpSink(trackId);

    if(!sink || !instance){
        return false;
    }

    auto& instances=mRtpInstance[trackId];

    auto it=std::find(instances.begin(),instances.end(),instance);

    if( it == instances.end()){
        return false;
    }

    instances.erase(it);

    if(instances.empty())
        sink->stop();

    return true;
}

void MediaSession::cbSendTrack0(void *arg,const RtpPacketPtr& packet){
    
    auto* session=static_cast<MediaSession*>(arg);

    session->handleSendPacket(TrackId0,packet);

}

void MediaSession::cbSendTrack1(void *arg,const RtpPacketPtr& packet){
    
    auto* session=static_cast<MediaSession*>(arg);
    session->handleSendPacket(TrackId1,packet);

}


RtpSink* MediaSession::getRtpSink(TrackId trackId)const{

    if(trackId<0 || trackId >= TrackIdMax){
        return nullptr;
    }

    return mRtpSinks[trackId];

}


void MediaSession::handleSendPacket(TrackId trackId,const RtpPacketPtr& packet){

    for(auto& instance : mRtpInstance[trackId]){

        instance->sendPacket(packet);

    }

}

void MediaSession::cbFrameDoneTrack0(void* arg,bool complete){
    auto* session = static_cast<MediaSession*>(arg);
    session->handleFrameDone(TrackId0,complete);
}

void MediaSession::cbFrameDoneTrack1(void* arg,bool complete){
    auto* session = static_cast<MediaSession*>(arg);
    session->handleFrameDone(TrackId1,complete);
}

void MediaSession::handleFrameDone(TrackId trackId,bool complete){

    auto& instances = mRtpInstance[trackId];

    const size_t count = instances.size();

    if(count == 0){
        mFlushCursor[trackId] = 0;
        return ;
    }

    //异常帧不执行主动发送，只进行写事件回退
    size_t byteBudget = complete ? MAX_DIRECT_BYTES : 0;

    const size_t directCount = complete ? std::min(count,MAX_DIRECT_CONNECTIONS) : 0;

    const size_t start = mFlushCursor[trackId] % count;

    size_t index = start;

    for(size_t i =0 ; i < count;i++){
        auto* instance = instances[index];
        const size_t budget = i < directCount ? byteBudget : 0;

        const size_t written = instance->flushFrame(budget);
        byteBudget -=written;

        ++index;

        if(index == count){
            index =0;
        }

    }

    mFlushCursor[trackId] = (start +directCount)%count;

}