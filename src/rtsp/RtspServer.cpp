#include"RtspServer.h"
#include"SocketsOps.h"
#include"RtspConnection.h"

#include<stdexcept>
RtspServer* RtspServer::createNew(UsageEnvironment* env,MediaSessionManager* sessMgr,Ipv4Address& addr){

    return new RtspServer(env,sessMgr,addr);
}

RtspServer::RtspServer(UsageEnvironment* env,MediaSessionManager* sessMgr,Ipv4Address& addr)
    :mEnv(env),mSessMgr(sessMgr),mAddr(addr),mListen(false)
    ,mFd(-1),mAcceptIOEvent(nullptr),mCloseTriggerEvent(nullptr)
{
    mFd=sockets::createTcpSocket();
    sockets::setReuseAddr(mFd,1);
    if(!sockets::bind(mFd,mAddr.getIp(),mAddr.getPort())){
        return;
    }

    mAcceptIOEvent=new IOEvent(mFd,this);
    mAcceptIOEvent->setReadCallback(readCallback);
    mAcceptIOEvent->enableReadHandling();

    mCloseTriggerEvent=new TriggerEvent(this);
    mCloseTriggerEvent->setTriggerCallback(cbCloseConnect);


}

RtspServer::~RtspServer(){

    if(mListen){
        mEnv->scheduler()->removeIOEvent(mAcceptIOEvent);
    }


    delete mAcceptIOEvent;
    delete mCloseTriggerEvent;

    sockets::close(mFd);

}

void RtspServer::start(){
    if (mListen) {
        return;
    }

    if (!sockets::listen(mFd, 60)) {
        throw std::runtime_error("listen failed");
    }

    if (!mEnv->scheduler()->addIoEvent(mAcceptIOEvent)) {
        throw std::runtime_error("addIoEvent failed");
    }

    mListen = true;
}


void RtspServer::readCallback(void* arg){

    auto* server=static_cast<RtspServer*>(arg);
    server->handleRead();

}
void RtspServer::handleRead(){
    int clientFd=sockets::accept(mFd);

    if(clientFd<0){
        return;
    }
    RtspConnection* conn=RtspConnection::createNew(this,clientFd);

    conn->setDisConnectCallback(RtspServer::cbDisConnect,this);

    mConnMap.insert({clientFd,conn});


}

void RtspServer::cbDisConnect(void* arg,int clientFd){
    auto* server=static_cast<RtspServer*>(arg);
    server->handleDisConnect(clientFd);
}
void RtspServer::handleDisConnect(int clientFd){

    std::lock_guard<std::mutex> lock(mMtx);
    mDisConnList.push_back(clientFd);

    mEnv->scheduler()->addTriggerEvent(mCloseTriggerEvent);

}

void RtspServer::cbCloseConnect(void* arg){
    auto* server=static_cast<RtspServer*>(arg);
    server->handleCloseConnect();
}
void RtspServer::handleCloseConnect(){

     std::lock_guard<std::mutex> lock(mMtx);

     for(int clientFd:mDisConnList){

        auto it=mConnMap.find(clientFd);
        if(it == mConnMap.end()){
            continue;
        }

        delete it->second;
        mConnMap.erase(it);
     }

     mDisConnList.clear();

}