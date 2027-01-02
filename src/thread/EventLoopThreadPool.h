#pragma once

#include"EventLoopThread.h"

#include<vector>
#include<memory>
#include<cstddef>

class EventLoopThreadPool{

public:
    explicit EventLoopThreadPool(size_t threadCount,ThreadPool* threadpool);

    ~EventLoopThreadPool();

    EventLoopThreadPool& operator=(const EventLoopThreadPool&) = delete;
    EventLoopThreadPool(const EventLoopThreadPool&) = delete;

    void start();

    void stop();

    EventLoopThread* selectThread();

    size_t size() const noexcept;

    EventLoopThread* getThread(size_t index) noexcept;

    size_t totalConnectionCount() const noexcept;

private:
    enum class State{
        Created,
        Running,
        Stopped
    };

    std::vector<std::unique_ptr<EventLoopThread>> mThreads;
    State mStarted = State::Created;


};