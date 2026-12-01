#include"MediaSession.h"

MediaSession* MediaSession::createNew(const std::string& name){
    return new MediaSession(name);
}

MediaSession::MediaSession(const std::string& name)
    :mName(name)
{

}

const std::string& MediaSession::getName()const{
    return mName;
}

bool MediaSession::addRtpSink(TrackId trackId,RtpSink* sink){

    if(trackId<0 || trackId > TrackIdMax){
        return false;
    }

    if(!sink || mRtpSinks[trackId]){
        return false;
    }

    mRtpSinks[trackId]=sink;
    return true;

}

RtpSink* MediaSession::getRtpSink(TrackId trackId)const{

    if(trackId<0 || trackId > TrackIdMax){
        return nullptr;
    }

    return mRtpSinks[trackId];

}