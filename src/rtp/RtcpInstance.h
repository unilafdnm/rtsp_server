#pragma once

#include "Rtcp.h"
#include "InetAddress.h"

#include <string>
#include <sys/types.h>

class RtcpInstance {
public:
    using TcpSendCallback =
        bool (*)(void*, const uint8_t*, size_t);

    // UDP 模式
    RtcpInstance(const std::string& peerIp,uint16_t peerPort,uint16_t localPort = 0);

    // TCP 模式
    RtcpInstance(uint8_t channel,TcpSendCallback cb,void* arg);

    ~RtcpInstance();

    RtcpInstance(const RtcpInstance&) = delete;

    RtcpInstance& operator=(const RtcpInstance&) = delete;

    bool sendPacket(const RtcpPacket& packet);

    ssize_t recvPacket(uint8_t* data,size_t capacity);

    int getFd() const {
        return mFd;
    }

    uint16_t getLocalPort() const {
        return mLocalPort;
    }

private:
    // UDP 相关
    int mFd = -1;
    Ipv4Address mPeerAddr;
    uint16_t mLocalPort = 0;

    // TCP 相关
    uint8_t mChannel = 0;
    TcpSendCallback mTcpSendCallback = nullptr;
    void* mTcpSendArg = nullptr;
};