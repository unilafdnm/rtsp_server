#pragma once

#include"RtpSink.h"
#include"AACFileMediaSource.h"

#include<string>

class AACFileSink : public RtpSink{

public:
    AACFileSink(UsageEnvironment* env,AACFileMediaSource* source,uint8_t payloadType=97);

    std::string getMediaDescription(uint16_t port)const override;

    std::string getAttribute()const override;

    int getSampleRate()const{
        return mSampleRate;
    }

    uint32_t getClockRate()const override{
        return static_cast<uint32_t>(mSampleRate);
    }


protected:
    void handleFrame(const AVFrame& frame)override;

private:
    int mSampleRate;
    int mChannles;
    int mAudioObjectType;

};