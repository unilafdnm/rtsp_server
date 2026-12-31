#include"EventScheduler.h"
#include"TimerManager.h"
#include"EpollPoller.h"
#include"io_event.h"
#include<unistd.h>
#include<cstdint>
#include<cerrno>
#include<stdexcept>
#include<algorithm>
#include<sys/eventfd.h>
EventScheduler::EventScheduler(){


    try{
        mPoller=new EpollPoller();
        mTimerManager=TimerManager::createNew(this);

        mWakeupFd = ::eventfd(0,EFD_NONBLOCK | EFD_CLOEXEC);
        if(mWakeupFd < 0){
            throw std::runtime_error("eventfd failed");
        }

        mWakeupEvent = new IOEvent(mWakeupFd,this);
        mWakeupEvent->enableReadHandling();
        mWakeupEvent->setReadCallback(wakeupCallback);

        if(!addIoEvent(mWakeupEvent)){
            throw std::runtime_error("Register eventfd failed");
        }
    }catch(...){
        cleanup();
        throw;
    }



}
EventScheduler::~EventScheduler(){


    cleanup();


}

void EventScheduler::cleanup() noexcept{

    if(mWakeupEvent){
        removeIOEvent(mWakeupEvent);
        delete mWakeupEvent;
        mWakeupEvent = nullptr;
    }


    

    if(mWakeupFd>=0){
        close(mWakeupFd);
    }

    if(mTimerManager){
        delete mTimerManager;
        mTimerManager=nullptr;
    }

    if(mPoller){
        delete mPoller;
        mPoller=nullptr;
    }


}


bool EventScheduler::post(Task task){

    if(!task){
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mTaskMutex);

        if(mQuit || mPendingTasks.size() >= MAX_PENDING_TASKS){
            return false;
        }

        mPendingTasks.push_back(std::move(task));
    }



    wakeup();

    return true;


}


bool EventScheduler::addIoEvent(IOEvent* event){

    return mPoller->addEvent(event);

}
bool EventScheduler::updateIoEvent(IOEvent* event){

    return mPoller->updateEvent(event);

}
bool EventScheduler::removeIOEvent(IOEvent* event){

    return mPoller->removeEvent(event);


}

bool EventScheduler::addTriggerEvent(TriggerEvent* event){

    if(!event){
        return false;
    }

    mTriggerEvents.push_back(event);
    return true;
}
void EventScheduler::handleTriggerEvent(){

    std::vector<TriggerEvent*> pending;
    pending.swap(mTriggerEvents);

    for (TriggerEvent* event : pending) {
        event->handleEvent();
    }

}


void EventScheduler::loop(){

    while(true){
        handleTriggerEvent();
        handlePendingTasks();

        if(mQuit){
            handleTriggerEvent();
            handlePendingTasks();

            break;
        }

        mPoller->handleEvent(-1);
    
    }

}

Poller* EventScheduler::getPoller(){
    return mPoller;
}

Timer::TimerId EventScheduler::addTimedEventRunAfter(TimerEvent* event,Timer::TimeInterval delay){

    auto timestamp=Timer::getCurTime();
    timestamp+=delay;

    return mTimerManager->addTimer(event,timestamp,0);

}

Timer::TimerId EventScheduler::addTimedEventRunAt(TimerEvent* event,Timer::TimeStamp when){

    return mTimerManager->addTimer(event,when,0);


}

Timer::TimerId EventScheduler::addTimedEventRunEvery(TimerEvent* event,Timer::TimeInterval interval){

    auto timestamp=Timer::getCurTime()+interval;
    
    return mTimerManager->addTimer(event,timestamp,interval);

}

bool EventScheduler::removeTimedVent(Timer::TimerId timerId){

    return mTimerManager->removeTimer(timerId);

}

void EventScheduler::quit() noexcept{

    {
        std::lock_guard<std::mutex> lock(mTaskMutex);
        mQuit=true;
    }

    wakeup();
}

void EventScheduler::removeTriggerEvent(TriggerEvent* event){

    mTriggerEvents.erase(std::remove(mTriggerEvents.begin(),mTriggerEvents.end(),event),mTriggerEvents.end());

}

void EventScheduler::handlePendingTasks(){

    std::vector<Task> pending;

    {
        std::lock_guard<std::mutex> lock(mTaskMutex);

        pending.swap(mPendingTasks);
    }

    for(auto& task:pending){
        task();
    }

}

void EventScheduler::wakeup(){

    uint64_t one = 1;
    ssize_t n=0;
    do{
        n=::write(mWakeupFd,&one,sizeof(one));
    }while (n<0 && errno == EINTR);
    


}
void EventScheduler::handlewakeup(){

    uint64_t value = 0;
    ssize_t n=0;
    do{
        n = ::read(mWakeupFd,&value,sizeof(value));
    }while(n<0 && errno == EINTR);

}

void EventScheduler::wakeupCallback(void* arg){

    auto env = static_cast<EventScheduler*>(arg);

    env->handlewakeup();

}