#include"MediaSource.h"
#include <condition_variable>
#include <exception>

MediaSource::MediaSource(UsageEnvironment* env,int fps)
        :mEnv(env),mFps(fps)
{
    for(auto& frame:mFrames){
        frame.mBuffer.resize(FRAME_SIZE);

        mInputQueue.push(&frame);
    }

    mTask.setTaskCallback(cbReadFrame,this);

}

bool MediaSource::startPrefetch(){

    std::lock_guard<std::mutex> lock(mMutex);

    if(!mEnv || !mEnv->threadPool() || mReadError)
        return false;

    mPrefetchEnabled=true;
    scheduleReadLocked();

    return !mReadError;

}

void MediaSource::scheduleReadLocked(){

    if(!mPrefetchEnabled || mReadPending || mEof || mReadError || mInputQueue.empty())
        return;

    mReadPending=true;

    try{
        mEnv->threadPool()->addTask(mTask);
    }catch(...){
        mReadError = std::current_exception();
        mReadPending=false;
    }

}

void MediaSource::cbReadFrame(void* arg){

    MediaSource* source=static_cast<MediaSource*>(arg);

    //检查任务是否已经取消

    {
        std::lock_guard<std::mutex> lock(source->mMutex);
        if(!source->mPrefetchEnabled){
            source->mReadPending=false;
            source->mReadCv.notify_all();
            return;
        }
    }

    //文件读取过程中不持有外层队列

    std::exception_ptr error;

    try{
        source->readFrame();
    }catch(...){
        error = std::current_exception();
    }

    //更新任务状态
    std::lock_guard<std::mutex> lock(source->mMutex);
    if(error){
        source->mReadError=error;
    }

    source->mReadPending=false;

    //还有空闲帧时，继续提交读取任务
    source->scheduleReadLocked();

    source->mReadCv.notify_all();

}

void MediaSource::stopPrefetch(){

    std::unique_lock<std::mutex> lock(mMutex);

    mPrefetchEnabled = false;

    mReadCv.wait(lock,[this](){
        return !mReadPending;
    });

}

void MediaSource::markEof()
{
    std::lock_guard<std::mutex> lock(mMutex);

    mEof = true;
}

MediaSource::FrameState MediaSource::tryGetFrame(AVFrame*& frame){

    std::lock_guard<std::mutex> lock(mMutex);

    frame = nullptr;

    if(! mOutputQueue.empty()){
        frame = mOutputQueue.front();
        mOutputQueue.pop();

        return FrameState::Ready;
    }

    if(mReadError){
        return FrameState::Error;
    }

    if(mEof){
        return FrameState::End;
    }

    return FrameState::Waiting;

}


AVFrame* MediaSource::getFrame(){

    AVFrame* frame=nullptr;

    tryGetFrame(frame);

    return frame;

}

void MediaSource::putFrame(AVFrame* frame){

    if(!frame){
        return;
    }

    std::lock_guard<std::mutex> lock(mMutex);

    frame->mFrameSize=0;

    mInputQueue.push(frame);

    scheduleReadLocked();

}
std::exception_ptr MediaSource::getReadError()
{
    std::lock_guard<std::mutex> lock(mMutex);

    return mReadError;
}

int MediaSource::getFps()const{
    return mFps;
}

