#include"RtspServer.h"
#include"SocketsOps.h"
#include"RtspConnection.h"
#include "TimerEvent.h"
#include "Timer.h"
#include <cstdio>
#include <cstddef>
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

    mCheckTimerEvent.setArg(this);
    mCheckTimerEvent.setTimeoutCallback(cbCheckTimeout);

    mAcceptIOEvent=new IOEvent(mFd,this);
    mAcceptIOEvent->setReadCallback(readCallback);
    mAcceptIOEvent->enableReadHandling();

    mCloseTriggerEvent=new TriggerEvent(this);
    mCloseTriggerEvent->setTriggerCallback(cbCloseConnect);


}

RtspServer::~RtspServer(){

    stop();

    delete mAcceptIOEvent;
    delete mCloseTriggerEvent;

    mAcceptIOEvent = nullptr;
    mCloseTriggerEvent = nullptr;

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

    try{
        mCheckTimerId = mEnv->scheduler()->addTimedEventRunEvery(&mCheckTimerEvent,1000);
        if(mCheckTimerId == 0){

            throw std::runtime_error("register timeout timer failed");

        }
    }catch(...){
        if(!mEnv->scheduler()->removeIOEvent(mAcceptIOEvent)){
            std::terminate();
        }
        mListen = false;
        throw;
    }


}

void RtspServer::stop(){

    auto* scheduler = mEnv->scheduler();

    if(mCheckTimerId != 0){
        if(!scheduler->removeTimedVent(mCheckTimerId)){
            mCheckTimerId = 0;
        }
    }

    if(mListen){
        if (!scheduler->removeIOEvent(mAcceptIOEvent)) {
            std::terminate();
        }

        mListen = false;
    }

    if(mFd >= 0){
        sockets::close(mFd);
        mFd=-1;
    }

    if(mCloseTriggerEvent){
        scheduler->removeTriggerEvent(mCloseTriggerEvent);
    }

    mDisConnList.clear();

    for(auto& item : mConnMap){
        delete item.second;
    }

    mConnMap.clear();


}

void RtspServer::cbCheckTimeout(void* arg){
    auto* server = static_cast<RtspServer*>(arg);
    server->handleCheckTimeout();
}

void RtspServer::handleCheckTimeout(){

    auto now=Timer::getCurTime();

    for(const auto& item : mConnMap){
        RtspConnection* conn = item.second;
        conn->checkTimeout(now);
    }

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

    if(mConnMap.size() >= MAX_CONNECTIONS){
        std::fprintf(stderr,"[Server] connection limit reached\n");

        sockets::close(clientFd);

        return;
    }

    RtspConnection* conn=RtspConnection::createNew(this,mEnv,clientFd);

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

void RtspServer::initIoThreads(){

    mIoThreadPool = std::make_unique<EventLoopThreadPool>(IO_THREAD_COPUNT,mEnv->threadPool());


    for(size_t i =0;  i < mIoThreadPool->size();i++){

        auto* thread = mIoThreadPool->getThread(i);
        auto connectManager=std::make_unique<RtspConnectionManager>(this,thread->env());
        connectManager->start();
        mManagers.emplace(thread,std::move(connectManager));
    }

    mIoThreadPool->start();

}
void RtspServer::stopIoThreads(){

    if(!mIoThreadPool){
        return;
    }

    mIoThreadPool->stop();
    mManagers.clear();
    mIoThreadPool.reset();


}