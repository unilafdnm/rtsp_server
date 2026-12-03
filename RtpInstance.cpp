#include "RtpInstance.h"
#include "SocketsOps.h"

#include <cerrno>
#include <stdexcept>
#include <system_error>

RtpInstance::RtpInstance(const std::string& peerIp,uint16_t peerPort,uint16_t loaclPort=0)
{

    in_addr addr{};

    if(peerPort == 0 || ::inet_pton(AF_INET,peerIp.c_str(),&addr) !=1){
        throw std::invalid_argument("invalid RTP peer address");
    }

    mPeerAddr.setAddr(peerIp,loaclPort);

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
RtpInstance::~RtpInstance(){

    if(mFd >=0 ){
        sockets::close(mFd);
    }

}



bool RtpInstance::sendPacket(const RtpPacket& packet){

    int ret;
    do{
        ret=sockets::sendto(mFd,packet.data(),static_cast<size_t>(packet.size()),mPeerAddr.getAddr());
    }while(ret<0 && errno == EINTR);

    return ret == static_cast<int>(packet.size());
    
}

uint16_t RtpInstance::getLocalPort()const{

    return mLocalPort;

}
