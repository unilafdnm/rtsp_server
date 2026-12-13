#include"AACFileMediaSource.h"

#include<stdexcept>

namespace{

    constexpr int AAC_SAMPLE_RATES[]={
        96000,88200,64000,48000,44100,
        32000,24000,22050,16000,12000,
        11025,8000,7350
    };

}

bool AACFileMediaSource::parseAdtsHeader(const uint8_t* data,AdtsHeader& header){
 
    //Syncword+Layer
    if(data[0] != 0xff || (data[1] & 0xf6) != 0xf0)
        return false;

    header.protectionAbsent=data[1]&0x01;

    header.profile=(data[2]>>6) & 0x03;


    header.samplingFreqIndex=(data[2]>>2)&0x0f;
    header.channelCfg=((data[2]&0x01)<<2) | ((data[3]>>6)&0x03);
    header.aacFrameLength=((data[3]&0x03)<<11) | (data[4]<<3) | ((data[5]>>5)&0x07);


    header.numberOfRawDataBlocks=data[6]&0x03;

    if(header.profile != 1) return false;

    if(header.samplingFreqIndex >= 13) return false;

    if(header.channelCfg <1 || header.channelCfg > 2) return false;

    if(!header.protectionAbsent || header.numberOfRawDataBlocks !=0)
        return false;

    return header.aacFrameLength > 7;

}

AACFileMediaSource::AACFileMediaSource(UsageEnvironment* env,const std::string& fileName)
    :MediaSource(env,0),mFile(fileName,std::ios_base::binary)
{
    if(!mFile){
        throw std::runtime_error("cannot open AAC file");
    }

    uint8_t data[7];

    mFile.read(reinterpret_cast<char*>(data),sizeof(data));

    if(mFile.gcount() != sizeof(data)){
        throw std::runtime_error("incomplete ADTS header");
    }

    AdtsHeader header;

    if(!parseAdtsHeader(data,header)){
        throw std::runtime_error("unsupported ADTS header");
    }

    mSampleRate=AAC_SAMPLE_RATES[header.samplingFreqIndex];

    mAudioObjectType=header.profile+1;

    mFps=mSampleRate / 1024;
    mAudioObjectType=header.profile+1;
    mChannels=header.channelCfg;

    mFile.clear();
    mFile.seekg(0,std::ios::beg);

    if(!mFile){
        throw std::runtime_error("AAC seek failed");
    }
    

}

size_t AACFileMediaSource::readAacFrame(AVFrame& frame){

    constexpr size_t HEADER_SIZE=7;
    uint8_t* data=frame.mBuffer.data();


    mFile.read(reinterpret_cast<char*>(data),HEADER_SIZE);

    if(mFile.bad()){
        throw std::runtime_error("AAC file read failed");
    }

    if(mFile.gcount()==0 && mFile.eof()){
        return 0;
    }

    if(mFile.gcount() != HEADER_SIZE){
        throw std::runtime_error("truncated ADTS header");
    }

    AdtsHeader header;
    if(!parseAdtsHeader(data,header)){
        throw std::runtime_error("invalid ADTS header");
    }

    //当前媒体会话不允许中途改变音频配置
    if(AAC_SAMPLE_RATES[header.samplingFreqIndex] != mSampleRate
            || header.channelCfg != mChannels || header.profile+1 != mAudioObjectType){
        throw std::runtime_error("AAC configuration changed");
    }

    if(header.aacFrameLength > frame.mBuffer.size()){
        throw std::runtime_error("AAC frame too large");
    }

    size_t remaining=header.aacFrameLength-HEADER_SIZE;

    mFile.read(reinterpret_cast<char*>(data+HEADER_SIZE),remaining);

    if(!mFile || mFile.gcount() != static_cast<std::streamsize>(remaining)){
        throw std::runtime_error("truncated AAC frame");
    }

    return header.aacFrameLength;
}

void AACFileMediaSource::readFrame(){

    AVFrame* frame;
    {
        std::lock_guard<std::mutex> lock(mMutex);

        if(mInputQueue.empty()) return;
        frame=mInputQueue.front();
        mInputQueue.pop();
    }

    try{
        frame->mFrameSize=readAacFrame(*frame);

        if(frame->mFrameSize == 0){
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

int AACFileMediaSource::getSampleRate() const
{
    return mSampleRate;
}

int AACFileMediaSource::getChannels() const
{
    return mChannels;
}

int AACFileMediaSource::getAudioObjectType() const
{
    return mAudioObjectType;
}