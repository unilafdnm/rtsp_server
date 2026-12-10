#pragma once

#include"MediaSource.h"

#include<fstream>
#include<string>

class AACFileMediaSource : public MediaSource{

public:
    AACFileMediaSource(UsageEnvironment* env,const std::string& fileName);

    void readFrame()override;

    int getSampleRate()const;
    int getChannels()const;
    int getAudioObjectType()const ;

private:

    struct AdtsHeader
    {
        bool protectionAbsent=true;
        uint8_t profile=0;
        uint8_t samplingFreqIndex=0;
        uint8_t channelCfg=0;
        
        size_t aacFrameLength=0;
        uint8_t numberOfRawDataBlocks=0;
        /* data */
    };

    static bool parseAdtsHeader(const uint8_t* data,AdtsHeader& header);

    size_t readAacFrame(AVFrame& frame);
    


private:
    std::ifstream mFile;

    int mSampleRate=0;
    int mChannels=0;
    int mAudioObjectType=0;

};