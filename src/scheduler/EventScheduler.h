#pragma once

#include"Poller.h"
#include"TriggerEvent.h"
#include"Timer.h"
#include<vector>
#include <functional>
#include <mutex>
#include <utility>
#include<atomic>

class TimerManager;

class EventScheduler{

public:
    using Task = std::function<void()>;

    bool post(Task task);

    EventScheduler();
    ~EventScheduler();

    bool addIoEvent(IOEvent* event);
    bool updateIoEvent(IOEvent* event);
    bool removeIOEvent(IOEvent* event);

    void loop();

    bool addTriggerEvent(TriggerEvent* event);
    void handleTriggerEvent();
    Poller* getPoller();


    //定时任务接口

    Timer::TimerId addTimedEventRunAfter(TimerEvent* event,Timer::TimeInterval delay);
    Timer::TimerId addTimedEventRunAt(TimerEvent* event,Timer::TimeStamp when);

    Timer::TimerId addTimedEventRunEvery(TimerEvent* event,Timer::TimeInterval interval);

    bool removeTimedVent(Timer::TimerId timerId);


    void quit() noexcept;

    void removeTriggerEvent(TriggerEvent* event);


private:

    void cleanup() noexcept;

    static constexpr size_t MAX_PENDING_TASKS = 4096;

    std::mutex mTaskMutex;
    std::vector<Task> mPendingTasks;
    
    void handlePendingTasks();

    std::atomic<bool> mQuit{false};
    Poller* mPoller{nullptr};

    std::vector<TriggerEvent*> mTriggerEvents;

    TimerManager* mTimerManager{nullptr};

    //跨线程通知
    int mWakeupFd = -1;
    IOEvent* mWakeupEvent = nullptr;
    void wakeup();
    void handlewakeup();
    static void wakeupCallback(void* arg);



};