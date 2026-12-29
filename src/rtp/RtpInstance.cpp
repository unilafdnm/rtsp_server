#include "RtpInstance.h"
#include "SocketsOps.h"

#include <array>
#include <cstring>
#include <cerrno>
#include <stdexcept>
#include <system_error>

RtpInstance::RtpInstance(const std::string& peerIp,uint16_t peerPort,uint16_t loaclPort)
{

    in_addr addr{};

    if(peerPort == 0 || ::inet_pton(AF_INET,peerIp.c_str(),&addr) !=1){
        throw std::invalid_argument("invalid RTP peer address");
    }

    mPeerAddr.setAddr(peerIp,peerPort);

    mFd=::sockets::createUdpSocket();

    if(mFd < 0){
        throw std::system_error(errno,std::generic_category(),"create UDP socket");
    }

    try{
        if(!sockets::bind(mFd,"0.0.0.0",loaclPort)){
            throw std::system_error(errno,std::generic_category(),"bind UDP socket");
        }

        sockaddr_in localAddr{};
        socklen_t len=sizeof(localAddr);

        if(::getsockname(mFd,reinterpret_cast<sockaddr*>(&localAddr),&len)){
            throw std::system_error(errno,std::generic_category(),"getsockname");
        }

        mLocalPort=ntohs(localAddr.sin_port);


    }catch(...){
        sockets::close(mFd);
        mFd=-1;
        throw;
    }

}

RtpInstance::RtpInstance(uint8_t channel,TcpSendCallback cb,void* arg)
    :mChannel(channel),mTcpSendCallback(cb),mTcpSendArg(arg)
{
    if(!cb){
        throw std::invalid_argument("invalid TCP send callback");
    }

}


RtpInstance::~RtpInstance(){

    if(mFd >=0 ){
        sockets::close(mFd);
    }

}


bool RtpInstance::sendPacket(const RtpPacketPtr& packet){


    size_t len=packet->size();
    if(len < RtpPacket::HEADER_SIZE){
        return false;
    }
    bool sent=false;


    if(mTcpSendCallback){        
        sent=mTcpSendCallback(mTcpSendArg,mChannel,packet->data(),len);

    }else{
        int ret;
        do{
            ret=sockets::sendto(mFd,packet->data(),static_cast<size_t>(packet->size()),mPeerAddr.getAddr());
        }while(ret<0 && errno == EINTR);

        sent= ret == static_cast<int>(packet->size());
    }

    if(sent){

        ++mPacketCount;
        mOctetCount+=static_cast<uint32_t>(len-RtpPacket::HEADER_SIZE);

    }
    return sent;
}

void RtpInstance::setFrameFlushCallback(FrameFlushCallback cb){
    mFrameFlushCallback = cb;
}

size_t RtpInstance::flushFrame(size_t byteBudget){

    if(!mFrameFlushCallback){
        return 0;
    }

    return mFrameFlushCallback(mTcpSendArg,byteBudget);

}



uint16_t RtpInstance::getLocalPort()const{

    return mLocalPort;

}
