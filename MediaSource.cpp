#include"MediaSource.h"



AVFrame* MediaSource::getFrame(){
    std::lock_guard<std::mutex> lock(mMutex);

    if(mOutputQueue.empty()){
        return nullptr;
    }

    auto* frame=mOutputQueue.front();

    mOutputQueue.pop();
    return frame;

}

void MediaSource::putFrame(AVFrame* frame){

    if(!frame){
        return;
    }

    std::lock_guard<std::mutex> lock(mMutex);

    frame->mFrameSize=0;

    mInputQueue.push(frame);

}

int MediaSource::getFps()const{
    return mFps;
}


MediaSource::MediaSource(UsageEnvironment* env,int fps)
        :mEnv(env),mFps(fps)
{
    for(auto& frame:mFrames){
        frame.mBuffer.resize(FRAME_SIZE);

        mInputQueue.push(&frame);
    }

    mTask.setTaskCallback(cbReadFrame,this);

}

void MediaSource::cbReadFrame(void* arg){

    MediaSource* source=static_cast<MediaSource*>(arg);
    source->readFrame();

}