#include"EventLoopThread.h"

EventLoopThread::EventLoopThread(ThreadPool* threadPool)
    :mEnv(&mScheduler,threadPool)
{

}

void EventLoopThread::threadFunc(){
    mScheduler.loop();
}

void EventLoopThread::start(){

    if(mStart){
        return;
    }

    mThread = std::thread(&EventLoopThread::threadFunc,this);

    mStart = true;

}


void EventLoopThread::stop(){
    mScheduler.quit();
}

void EventLoopThread::join(){

    if(!mThread.joinable()){
        return;
    }

    mThread.join();

}

EventLoopThread::~EventLoopThread(){

    stop();
    join();

}


bool EventLoopThread::post(Task task){
    return mScheduler.post(std::move(task));
}

size_t EventLoopThread::connectionCount() const noexcept{

    return mConnectionCount;

}

void EventLoopThread::addConnection() noexcept{

    mConnectionCount++;

}

void EventLoopThread::removeConnection() noexcept{

    mConnectionCount--;

}

EventScheduler* EventLoopThread::scheduler() noexcept{

    return &mScheduler;
}
UsageEnvironment* EventLoopThread::env() noexcept{

    return &mEnv;

}