#pragma once

#include"MediaSession.h"
#include<map>
#include<string>

class MediaSessionManager{

public:
    static MediaSessionManager* createNew();

    MediaSessionManager()=default;
    ~MediaSessionManager()=default;

    bool addMediaSession(MediaSession* session);

    bool removeMediaSession(const std::string& name);

    MediaSession* lookupMediaSession(const std::string& name)const;

private:
    std::map<std::string,MediaSession*> mSessions;
};