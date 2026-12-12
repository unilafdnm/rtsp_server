
#include "RtcpInstance.h"
#include "SocketsOps.h"

#include <array>
#include <cstring>
#include <cerrno>
#include <stdexcept>
#include <system_error>

RtcpInstance::RtcpInstance(const std::string& peerIp,uint16_t peerPort,uint16_t localPort)
{
    in_addr addr{};

    if (peerPort == 0 ||::inet_pton(AF_INET, peerIp.c_str(), &addr) != 1) {
        throw std::invalid_argument("invalid RTCP peer");
    }

    mPeerAddr.setAddr(peerIp, peerPort);

    mFd = sockets::createUdpSocket();

    if (mFd < 0) {
        throw std::system_error(errno, std::generic_category(),"create RTCP socket"
        );
    }

    try {
        if (!sockets::bind(mFd, "0.0.0.0", localPort)) {
            throw std::system_error(errno, std::generic_category(),"bind RTCP socket");
        }

        sockaddr_in localAddr{};
        socklen_t len = sizeof(localAddr);

        if (::getsockname(mFd,reinterpret_cast<sockaddr*>(&localAddr),&len) < 0) {
            throw std::system_error(errno, std::generic_category(),"getsockname");
        }

        mLocalPort = ntohs(localAddr.sin_port);

    } catch (...) {
        sockets::close(mFd);
        mFd = -1;
        throw;
    }
}

RtcpInstance::RtcpInstance(uint8_t channel,TcpSendCallback cb,void* arg)
    : mChannel(channel),mTcpSendCallback(cb),mTcpSendArg(arg)
{
    if (!cb) {
        throw std::invalid_argument(
            "invalid TCP send callback"
        );
    }
}

RtcpInstance::~RtcpInstance()
{
    if (mFd >= 0) {
        sockets::close(mFd);
    }
}

bool RtcpInstance::sendPacket(const RtcpPacket& packet)
{
    size_t len = packet.size();

    if (len < 4 || len > RtcpPacket::MAX_SIZE) {
        return false;
    }

    if (mTcpSendCallback) {
        constexpr size_t headerSize = 4;

        std::array<uint8_t,headerSize + RtcpPacket::MAX_SIZE> frame{};

        frame[0] = 0x24;
        frame[1] = mChannel;
        frame[2] = static_cast<uint8_t>(len >> 8);
        frame[3] = static_cast<uint8_t>(len);

        std::memcpy(frame.data() + headerSize,packet.data(),len);

        return mTcpSendCallback(mTcpSendArg,frame.data(),headerSize + len);
    }

    int ret;

    do {
        ret = sockets::sendto(mFd,packet.data(),static_cast<int>(len),mPeerAddr.getAddr());
    } while (ret < 0 && errno == EINTR);

    return ret == static_cast<int>(len);
}

ssize_t RtcpInstance::recvPacket(uint8_t* data,size_t capacity)
{
    if (mFd < 0) {
        errno = EOPNOTSUPP;
        return -1;
    }

    if (!data || capacity == 0) {
        errno = EINVAL;
        return -1;
    }

    sockaddr_in from{};
    socklen_t fromLen;
    ssize_t n;

    do {
        fromLen = sizeof(from);

        n = ::recvfrom(mFd,data,capacity,MSG_TRUNC,reinterpret_cast<sockaddr*>(&from),&fromLen);

    } while (n < 0 && errno == EINTR);

    if (n < 0) {
        return -1;
    }

    const auto* peer =reinterpret_cast<const sockaddr_in*>(mPeerAddr.getAddr());

    if (fromLen < sizeof(from) ||from.sin_family != AF_INET ||
        from.sin_addr.s_addr != peer->sin_addr.s_addr ||from.sin_port != peer->sin_port) {
        return 0;
    }

    if (static_cast<size_t>(n) > capacity) {
        errno = EMSGSIZE;
        return -1;
    }

    return n;
}
