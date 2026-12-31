#include"EventLoopThreadPool.h"

#include<cstddef>
#include<errno.h>
#include<cstddef>
EventLoopThreadPool::EventLoopThreadPool(size_t threadCount){

    if(threadCount == 0){
        return;
    }

    mThreads.reserve(threadCount);

    for(int i=0;i<threadCount;i++){
        mThreads.emplace_back(std::make_unique<EventLoopThread>());
    }

}

void EventLoopThreadPool::start(){

    if(mStarted){
        return;
    }


    for(auto& eventThread:mThreads){
        eventThread->start();
    }

    mStarted = true;

}

void EventLoopThreadPool::stop(){

    if(!mStarted){
        return;
    }

    for(auto& eventThread:mThreads){
        eventThread->stop();
    }

    for(auto& eventThread:mThreads){
        eventThread->join();
    }

}

EventLoopThread* EventLoopThreadPool::selectThread(){

    if(!mStarted){
        return;
    }
    
    EventLoopThread* result = mThreads[0].get();

    for(int i=1;i<mThreads.size();i++){
        if(result->connectionCount() > mThreads[i]->connectionCount()){
            result = mThreads[i].get();
        }
    }

    return result;

}