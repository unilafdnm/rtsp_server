#include "TcpConnection.h"
#include "SocketsOps.h"
#include <algorithm>
#include <exception>
#include <cerrno>
#include <stdexcept>
#include<memory>
TcpConnection::TcpConnection(UsageEnvironment* env,int clientFd)

    :mEnv(env),mClientFd(clientFd),mClientIOEvent(nullptr)
    ,mDisConnectCallback(nullptr),mArg(nullptr)
{

    try{
        mLastActivity = Timer::getCurTime();

        mClientIOEvent=new IOEvent(clientFd,this);
        mClientIOEvent->setReadCallback(readCallback);
        mClientIOEvent->setWriteCallback(writeCallback);
        mClientIOEvent->setErrorCallback(errorCallback);


        mClientIOEvent->enableReadHandling();

        if(!mEnv->scheduler()->addIoEvent(mClientIOEvent)){
            delete mClientIOEvent;
            sockets::close(mClientFd);
            throw std::runtime_error("addIoEvent failed");
        }

    }catch(...){
        sockets::close(clientFd);
        throw;
    }

}


TcpConnection::~TcpConnection(){

    if (mClientIOEvent) {

        if (!mEnv->scheduler()->removeIOEvent(mClientIOEvent)) {
            std::terminate();
        }

        delete mClientIOEvent;
    }

    sockets::close(mClientFd);

}

void TcpConnection::readCallback(void* arg){

    auto* conn=static_cast<TcpConnection*>(arg);
    conn->handleRead();

}

void TcpConnection::enableReadHandling(){

    if(mClientIOEvent->getEvent() & IOEvent::EVENT_READ){
        return;
    }

    mClientIOEvent->enableReadHandling();
    mEnv->scheduler()->updateIoEvent(mClientIOEvent);

}
void TcpConnection::enableWriteHandling(){

    if(mClosing || (mClientIOEvent->getEvent() & IOEvent::EVENT_WRITE)){
        return;
    }

    mClientIOEvent->enableWriteHandling();

    if(!mEnv->scheduler()->updateIoEvent(mClientIOEvent)){
        handleDisConnect();
    }
    

}

void TcpConnection::disableReadHandling(){

    if(mClosing || !(mClientIOEvent->getEvent() & IOEvent::EVENT_READ)){
        return;
    }

    mClientIOEvent->disableReadHandling();

    if(!mEnv->scheduler()->updateIoEvent(mClientIOEvent)){
        handleDisConnect();
    }

}
void TcpConnection::disableWriteHandling(){

    if(!(mClientIOEvent->getEvent() & IOEvent::EVENT_WRITE)){
        return;
    }

    mClientIOEvent->disableWriteHandling();
    if (!mEnv->scheduler()->updateIoEvent(mClientIOEvent)) {
        handleDisConnect();
    }

}
void TcpConnection::handleRead(){

    if(mClosing){
        return;
    }

    int remaining = MAX_PENDING_INPUT - mInputBuffer.readableBytes();

    if(remaining <= 0){
        handleDisConnect();
        return;
    }

    try{
       int ret=mInputBuffer.read(mClientFd,remaining);
        if(ret>0){
            handleReadBytes();
            if(!mClosing && mInputBuffer.readableBytes() >= MAX_PENDING_INPUT){
                handleDisConnect();
            }
            return;
        }else if(ret == 0){
            handleDisConnect();
            return; 
        }else if(errno == EAGAIN || errno == EWOULDBLOCK ||errno == EINTR){
            return;
        }
    }catch(const std::exception&){
        handleDisConnect();
        return;
    }
    
    handleDisConnect();
}


void TcpConnection::handleWrite(){

    if(mClosing){
        return;
    }

    int remaining = MAX_WRITE_PER_ENENT;

    while(mOutBuffer.readableBytes() > 0 && remaining > 0){

        int size = std::min(mOutBuffer.readableBytes(),remaining);

        ssize_t n=::send(mClientFd,mOutBuffer.peek(),size,MSG_NOSIGNAL);
        if(n > 0){
            mOutBuffer.retrieve(n);
            remaining -=static_cast<int>(n);
            continue;
        }else if(n <0 && errno==EINTR){
            continue;
        }else if(n <0 && (errno == EAGAIN || errno ==EWOULDBLOCK)){
            return;
        }

        handleDisConnect();
        return;

    }

    if(mOutBuffer.readableBytes() == 0){
        disableWriteHandling();
    }

}
void TcpConnection::handleError(){

    handleDisConnect();

}





void TcpConnection::handleReadBytes(){

    mInputBuffer.retrieveAll();

}

void TcpConnection::setDisConnectCallback(DisConnectCallback cb, void* arg)
{
    mDisConnectCallback = cb;
    mArg = arg;
}
void TcpConnection::handleDisConnect()
{

    if(mClosing){
        return;
    }

    mClosing=true;

    if (mDisConnectCallback) {
        mDisConnectCallback(mArg, mClientFd);
    }
}


void TcpConnection::writeCallback(void* arg){

    auto* conn=static_cast<TcpConnection*>(arg);
    conn->handleWrite();

}
void TcpConnection::errorCallback(void* arg){

    auto* conn=static_cast<TcpConnection*>(arg);
    conn->handleError();

}

void TcpConnection::touchActivity() noexcept{
    mLastActivity = Timer::getCurTime();
}
