#pragma once


#include"Rtp.h"
#include"InetAddress.h"

#include<string>

class RtpInstance{

public:
    RtpInstance(const std::string& peerIp,uint16_t peerPort,uint16_t loaclPort=0);
    ~RtpInstance();

    RtpInstance(const RtpInstance&)=delete;
    RtpInstance& operator=(const RtpInstance&)=delete;

    bool sendPacket(const RtpPacket& packet);

    uint16_t getLocalPort()const;


private:
    int mFd=-1;

    Ipv4Address mPeerAddr;

    uint16_t mLocalPort=0;

};