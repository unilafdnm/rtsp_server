#include "RtspConnectionManager.h"
#include "RtspConnection.h"
#include "RtspServer.h"
#include "EventScheduler.h"
#include "SocketsOps.h"



RtspConnectionManager::RtspConnectionManager(RtspServer* server,UsageEnvironment* env)
    :mServer(server),mEnv(env)
{
    mCloseTriggerEvent.setArg(this);
    mCloseTriggerEvent.setTriggerCallback(cbCloseConnect);
    mCheckTimerEvent.setArg(this);
    mCheckTimerEvent.setTimeoutCallback(cbCheckTimeout);
}

void RtspConnectionManager::addConnection(int clientFd){

    auto* conn=RtspConnection::createNew(mServer,mEnv,clientFd);

    mConnMap.insert({clientFd,std::make_unique<RtspConnection>(std::move(conn))});

    mConnMap[clientFd]->setDisConnectCallback(cbDisConnect,this);


}


void RtspConnectionManager::cbDisConnect(void* arg,int clientFd){
    auto* server=static_cast<RtspConnectionManager*>(arg);
    server->handleDisConnection(clientFd);
}
void RtspConnectionManager::handleDisConnection(int clientFd){

    mDisConList.push_back(clientFd);

    mEnv->scheduler()->addTriggerEvent(&mCloseTriggerEvent);

}

void RtspConnectionManager::cbCloseConnect(void* arg){
    auto* server=static_cast<RtspConnectionManager*>(arg);
    server->handleCloseConnection();
}
void RtspConnectionManager::handleCloseConnection(){

     for(int clientFd:mDisConList){

        auto it=mConnMap.find(clientFd);
        if(it == mConnMap.end()){
            continue;
        }

        it->second.reset();
        mConnMap.erase(it);
     }

     mDisConList.clear();

}