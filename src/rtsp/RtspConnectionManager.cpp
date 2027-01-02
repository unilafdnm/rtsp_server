#include "RtspConnectionManager.h"
#include "RtspConnection.h"
#include "RtspServer.h"
#include "EventScheduler.h"
#include "SocketsOps.h"
#include"EventLoopThread.h"

#include<stdexcept>

RtspConnectionManager::RtspConnectionManager(RtspServer* server,EventLoopThread* thread)
    :mServer(server),mThread(thread),mEnv(thread->env())
{
    mCloseTriggerEvent.setArg(this);
    mCloseTriggerEvent.setTriggerCallback(cbCloseConnect);
    mCheckTimerEvent.setArg(this);
    mCheckTimerEvent.setTimeoutCallback(cbCheckTimeout);
}

void RtspConnectionManager::addConnection(int clientFd){

    std::unique_ptr<RtspConnection> conn(RtspConnection::createNew(mServer,mEnv,clientFd));

    conn->setDisConnectCallback(cbDisConnect,this);

    mConnMap.emplace(clientFd,std::move(conn));


}


void RtspConnectionManager::cbDisConnect(void* arg,int clientFd){
    auto* server=static_cast<RtspConnectionManager*>(arg);
    server->handleDisConnection(clientFd);
}
void RtspConnectionManager::handleDisConnection(int clientFd){

    mDisConList.push_back(clientFd);


    if(mDisConList.size() == 1){
        mEnv->scheduler()->addTriggerEvent(&mCloseTriggerEvent);
    }



}

void RtspConnectionManager::cbCloseConnect(void* arg){
    auto* server=static_cast<RtspConnectionManager*>(arg);
    server->handleCloseConnection();
}
void RtspConnectionManager::handleCloseConnection(){

     for(int clientFd:mDisConList){

        if(mConnMap.erase(clientFd) == 1){
            mThread->removeConnection();
        }
     }

     mDisConList.clear();

}

void RtspConnectionManager::start(){

    if(mCheckTimerId != 0){
        return ;
    }

    mCheckTimerId=mEnv->scheduler()->addTimedEventRunEvery(&mCheckTimerEvent,1000);
    if(mCheckTimerId == 0){
        throw std::runtime_error("register timeout timer failed");
    }
}

void RtspConnectionManager::cbCheckTimeout(void* arg){

    auto* manager=static_cast<RtspConnectionManager*>(arg);
    manager->handleCheckTimeout();

}

void RtspConnectionManager::handleCheckTimeout(){

    auto now = Timer::getCurTime();

    for(const auto& item : mConnMap){
        item.second->checkTimeout(now);
    }

}

void RtspConnectionManager::stop(){

    auto* scheduler = mEnv->scheduler();

    if(mCheckTimerId != 0){
        bool result=scheduler->removeTimedVent(mCheckTimerId);
        mCheckTimerId = 0;
    }

    scheduler->removeTriggerEvent(&mCloseTriggerEvent);


    mDisConList.clear();
    mConnMap.clear();

}




size_t RtspConnectionManager::size() const noexcept
{
    return mConnMap.size();
}

RtspConnectionManager::~RtspConnectionManager(){
    stop();
}