#pragma once

#include"EventScheduler.h"

#include<thread>
#include<atomic>
#include<cstddef>

class EventLoopThread{

public:
    using Task = EventScheduler::Task;

    EventLoopThread() = default;
    ~EventLoopThread();

    EventLoopThread(const EventLoopThread&) = delete;
    EventLoopThread& operator=(const EventLoopThread&) = delete;

    void start();
    void stop();
    void join();

    bool post(Task task);

    size_t connectionCount() const noexcept;

    void addConnection() noexcept;

    void removeConnection() noexcept;

    EventScheduler* scheduler() noexcept;

private:
    void threadFunc();

private:
    EventScheduler mScheduler;

    std::thread mThread;

    std::atomic<size_t> mConnectionCount{0};

    bool mStart = false;


};