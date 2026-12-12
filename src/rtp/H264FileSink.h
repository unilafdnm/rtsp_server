#pragma once

#include"RtpSink.h"

#include<string>

class H264FileSink:public RtpSink{

public:
    H264FileSink(UsageEnvironment* env,MediaSource* sourece,uint8_t payloadType=96,const std::string& profileLevelId="");

    std::string getMediaDescription(uint16_t port) const override;
    std::string getAttribute()const override;

    uint32_t getClockRate()const override{
        return 90000;
    }

protected:
    void handleFrame(const AVFrame& frame)override;

private:
    static size_t findStartCode(const uint8_t* data,size_t size,size_t from,size_t& prefixLen);

    void sendNal(const uint8_t* data,size_t size,bool lastNal);


private:
    uint32_t mTimestampStep;
    std::string mProfileLevelId;

};