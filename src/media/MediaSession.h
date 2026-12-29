#pragma once

#include"RtpInstance.h"

#include<string>
#include<array>
#include<vector>
#include<cstdint>

class RtpSink;
class RtpInstance;
class RtpPacket;


class MediaSession{

public:
    enum TrackId{
        TrackId0=0,
        TrackId1=1,
        TrackIdMax=2
    };

    static constexpr size_t MAX_DIRECT_CONNECTIONS = 256;
    static constexpr size_t MAX_DIRECT_BYTES = 4*1024*1024;



    static MediaSession* createNew(const std::string& name);

    explicit MediaSession(const std::string& name);
    ~MediaSession();

    std::string generateSDP(const std::string& localIp) const;

    MediaSession(const MediaSession&)=delete;
    MediaSession& operator=(const MediaSession&)=delete;

    const std::string& getName()const;

    bool addRtpSink(TrackId trackId,RtpSink* sink);

    RtpSink* getRtpSink(TrackId trackId)const;

    bool addRtpInstance(TrackId trackId,RtpInstance* instance);

    bool removeRtpInstance(TrackId trackId,RtpInstance* instance);

private:
    static void cbSendTrack0(void* arg,const RtpPacketPtr& packet);
    static void cbSendTrack1(void* arg,const RtpPacketPtr& packet);

    static void cbFrameDoneTrack0(void* arg,bool complete);
    static void cbFrameDoneTrack1(void* arg,bool complete);
    

    void handleFrameDone(TrackId trackId,bool complete);



    void handleSendPacket(TrackId trackId,const RtpPacketPtr& packet);


private:
    std::string mName;

    std::array<RtpSink*,TrackIdMax> mRtpSinks{};

    std::array<std::vector<RtpInstance*>,TrackIdMax> mRtpInstance;

    uint64_t mSdpSessionId;

    std::array<size_t,TrackIdMax> mFlushCursor{};

};