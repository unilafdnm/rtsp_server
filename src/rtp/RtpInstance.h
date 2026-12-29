#pragma once


#include"Rtp.h"
#include"InetAddress.h"

#include<string>

class RtpInstance{

public:

    using TcpSendCallback=bool (*)(void*,uint8_t,const uint8_t*,size_t);

    using FrameFlushCallback = size_t (*)(void*,size_t);


    //UDP模式
    RtpInstance(const std::string& peerIp,uint16_t peerPort,uint16_t loaclPort=0);
    
    //TCP模式
    RtpInstance(uint8_t channel,TcpSendCallback cb,void* arg);
    
    ~RtpInstance();

    RtpInstance(const RtpInstance&)=delete;
    RtpInstance& operator=(const RtpInstance&)=delete;

    int getFd()const{
        return mFd;
    }

    bool sendPacket(const RtpPacketPtr& packet);

    void setFrameFlushCallback(FrameFlushCallback cb);
    size_t flushFrame(size_t byteBudget);


    uint16_t getLocalPort()const;

    uint32_t getPacketCount()const{
        return mPacketCount;
    }

    uint32_t getOctetCount()const{
        return mOctetCount;
    }




private:
    //UDP相关
    int mFd=-1;
    Ipv4Address mPeerAddr;
    uint16_t mLocalPort=0;

    //TCP相关
    uint8_t mChannel=0;
    TcpSendCallback mTcpSendCallback=nullptr;
    void* mTcpSendArg=nullptr;

    uint32_t mPacketCount=0;
    uint32_t mOctetCount=0;

    FrameFlushCallback mFrameFlushCallback = nullptr;


};