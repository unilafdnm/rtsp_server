#pragma once
#include<string>
#include<array>

class RtpSink;

class MediaSession{

public:
    enum TrackId{
        TrackId0=0,
        TrackId0=1,
        TrackIdMax=2
    };

    static MediaSession* createNew(const std::string& name);

    explicit MediaSession(const std::string& name);
    ~MediaSession()=default;

    const std::string& getName()const;

    bool addRtpSink(TrackId trackId,RtpSink* sink);

    RtpSink* getRtpSink(TrackId trackId)const;


private:
    std::string mName;

    std::array<RtpSink*,TrackIdMax> mRtpSinks{};

};