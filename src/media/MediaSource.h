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
    virtual ~MediaSource()=default;
    virtual void readFrame()=0;

    AVFrame* getFrame();

    void putFrame(AVFrame* frame);

    int getFps()const;

protected:
    MediaSource(UsageEnvironment* env,int fps);

    static void cbReadFrame(void* arg);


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

};
