#pragma once

#include"MediaSource.h"
#include<fstream>
#include<string>
#include<vector>

class H264FileMediaSource : public MediaSource{

public:
    H264FileMediaSource(UsageEnvironment* env,const std::string& fileName,int fps);

    void readFrame() override;

private:
    static size_t startCodeLength(const uint8_t* data,size_t size,size_t pos);

    static size_t findAud(const uint8_t* data,size_t size, size_t from);

    size_t readAccessUnit(AVFrame& frame);

private:
    std::ifstream mFile;
    std::vector<uint8_t> mReadBuffer;
};