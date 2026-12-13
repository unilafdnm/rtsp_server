#include"H264FileMediaSource.h"
#include <algorithm>
#include <stdexcept>

H264FileMediaSource::H264FileMediaSource(UsageEnvironment* env,const std::string& fileName,int fps)
    :MediaSource(env,fps),mFile(fileName,std::ios_base::binary)
    ,mReadBuffer(FRAME_SIZE+5)
{

    if(!mFile){
        throw std::runtime_error("cannot open H264 file");
    }

}

void H264FileMediaSource::readFrame(){

    AVFrame* frame;

    {
        std::lock_guard<std::mutex> lock(mMutex);
        if(mInputQueue.empty()){
            return ;
        }

        frame=mInputQueue.front();
        mInputQueue.pop();
    }

    try{
        frame->mFrameSize=readAccessUnit(*frame);
        if(frame->mFrameSize==0){
            markEof();
            putFrame(frame);
            return;
        }

        std::lock_guard<std::mutex> lock(mMutex);
        mOutputQueue.push(frame);


    }catch(...){
        putFrame(frame);
        throw;
    }

}

size_t H264FileMediaSource::startCodeLength(const uint8_t* data,size_t size,size_t pos){

    if(pos >= size){
        return 0;
    }

    if(size-pos>=4 && data[pos]==0 && data[pos+1]==0 && data[pos+2]==0 && data[pos+3]==1){
        return 4;
    }
    if(size-pos>=3 && data[pos]==0 && data[pos+1]==0 && data[pos+2]==1){
        return 3;
    }

    return 0;

}

size_t H264FileMediaSource::findAud(const uint8_t* data,size_t size, size_t from){

    for(size_t i=from;i<size;i++){
        size_t prefix=startCodeLength(data,size,i);

        if(prefix!=0 && prefix < size-i && ((data[i+prefix]&0x1f) == 9)){
            return i;
        }

    }

    return size;

}

size_t H264FileMediaSource::readAccessUnit(AVFrame& frame){

    if(mFile.eof()){
        return 0;
    }

    auto start=mFile.tellg();

    if(start == std::streampos(-1)){
        return 0;
    }
    mFile.read(reinterpret_cast<char*>(mReadBuffer.data()),static_cast<std::streamsize>(mReadBuffer.size()));

    size_t size=static_cast<size_t>(mFile.gcount());

    if(mFile.bad() || (mFile.fail() && !mFile.eof())){
        throw std::runtime_error("file read failed");
    }

    if(size == 0){
        return 0;
    }

    const uint8_t* data=mReadBuffer.data();

    size_t prefix=startCodeLength(data,size,0);

    size_t next=findAud(data,size,prefix+1);

    if(next > frame.mBuffer.size()){
        throw std::runtime_error("AU too large");
    }

    if(next < size){
        mFile.clear();
        mFile.seekg(start + static_cast<std::streamoff>(next));

        if(!mFile)
            throw std::runtime_error("seek failed");

    }

    std::copy_n(data,next,frame.mBuffer.data());

    return next;
}