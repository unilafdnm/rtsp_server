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

void MediaSession::cbSendTrack0(void *arg,const RtpPacket& packet){
    
    auto* session=static_cast<MediaSession*>(arg);

    session->handleSendPacket(TrackId0,packet);

}

void MediaSession::cbSendTrack1(void *arg,const RtpPacket& packet){
    
    auto* session=static_cast<MediaSession*>(arg);
    session->handleSendPacket(TrackId1,packet);

}


RtpSink* MediaSession::getRtpSink(TrackId trackId)const{

    if(trackId<0 || trackId >= TrackIdMax){
        return nullptr;
    }

    return mRtpSinks[trackId];

}


void MediaSession::handleSendPacket(TrackId trackId,const RtpPacket& packet){

    for(auto& instance : mRtpInstance[trackId]){

        instance->sendPacket(packet);

    }

}