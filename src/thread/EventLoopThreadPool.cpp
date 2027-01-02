#include"EventLoopThreadPool.h"

#include<cstddef>
#include<errno.h>
#include<cstddef>
#include<stdexcept>
EventLoopThreadPool::EventLoopThreadPool(size_t threadCount,ThreadPool* threadPool){

    if(threadCount == 0){
        throw std::invalid_argument("threadCount must be positive");
    }

    mThreads.reserve(threadCount);

    for(size_t i=0;i<threadCount;i++){
        mThreads.emplace_back(std::make_unique<EventLoopThread>(threadPool));
    }
 
}

void EventLoopThreadPool::start(){

    if(mStarted!=State::Created){
        return;
    }

    try{
        for(auto& eventThread:mThreads){
            eventThread->start();
        }

        mStarted = State::Running;

    }catch(...){
        for(auto& eventThread:mThreads){
            eventThread->stop();
        }

        for(auto& eventThread:mThreads){
            eventThread->join();
        }
        mStarted = State::Stopped;
        throw;
    }




}

void EventLoopThreadPool::stop(){

    if(mStarted != State::Running){
        return;
    }

    for(auto& eventThread:mThreads){
        eventThread->stop();
    }

    for(auto& eventThread:mThreads){
        eventThread->join();
    }

    mStarted = State::Stopped;

}


size_t EventLoopThreadPool::size() const noexcept
{
    return mThreads.size();
}

EventLoopThreadPool::~EventLoopThreadPool()
{
    stop();
}


EventLoopThread* EventLoopThreadPool::getThread(size_t index) noexcept{

    if(index >= mThreads.size()){
        return nullptr;
    }

    return mThreads[index].get();

}

EventLoopThread* EventLoopThreadPool::selectThread(){

    if(mStarted != State::Running){
        return nullptr;
    }
    
    EventLoopThread* result = mThreads[0].get();

    for(size_t i=1;i<mThreads.size();i++){
        if(result->connectionCount() > mThreads[i]->connectionCount()){
            result = mThreads[i].get();
        }
    }

    return result;

}

size_t EventLoopThreadPool::totalConnectionCount() const noexcept{

    size_t total = 0;

    for(auto& temp:mThreads){
        total += temp->connectionCount();
    }

    return total;

}