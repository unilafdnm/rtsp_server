#pragma once

#include "UsageEnvironment.h"

#include <cstddef>
#include <cstdint>
#include <vector>
#include <queue>
#include <mutex>
#include <array>

struct AVFrame
{
    std::vector<uint8_t> mBuffer;
    size_t mFrameSize=0;
};

class MediaSource{

public:

    enum class FrameState{
        Ready,
        Waiting,
        End,
        Error
    };


    virtual ~MediaSource();
    virtual void readFrame()=0;

    AVFrame* getFrame();

    FrameState tryGetFrame(AVFrame*& frame);


    void putFrame(AVFrame* frame);

    int getFps()const;

    bool startPrefetch();
    void stopPrefetch();

    std::exception_ptr getReadError();

    int getNotifyFd()const noexcept{
        return mNotifyFd;
    }


protected:
    MediaSource(UsageEnvironment* env,int fps);

    static void cbReadFrame(void* arg);

    void markEof();

protected:
    UsageEnvironment* mEnv;
    int mFps;

    static constexpr size_t FRAME_NUM=4;
    static constexpr size_t FRAME_SIZE=1024*1024;

    std::array<AVFrame,FRAME_NUM> mFrames;

    std::queue<AVFrame*> mInputQueue;
    std::queue<AVFrame*> mOutputQueue;

    std::mutex mMutex;

    ThreadPool::Task mTask;

private:
    void scheduleReadLocked();
    
    void notifyReaderLocked() noexcept;

    std::condition_variable mReadCv;

    bool mPrefetchEnabled = false;
    bool mReadPending = false;

    bool mEof=false;

    std::exception_ptr mReadError;

    int mNotifyFd=-1;



};
