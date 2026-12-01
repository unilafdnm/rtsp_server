#include"MediaSessionManager.h"

MediaSessionManager* MediaSessionManager::createNew(){

    return new MediaSessionManager();
}


bool MediaSessionManager::addMediaSession(MediaSession* session){

    if(!session || session->getName().empty()){
        return false;
    }

    return mSessions.emplace(session->getName(),session).second;

}

bool MediaSessionManager::removeMediaSession(const std::string& name){

    return mSessions.erase(name) > 0;

}

MediaSession* MediaSessionManager::lookupMediaSession(const std::string& name)const{

    auto it =mSessions.find(name);
    if(it == mSessions.end()){
        return nullptr;
    }

    return it->second;

}