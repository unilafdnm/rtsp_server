#pragma once

#include"TcpConnection.h"
#include<string>
#include<cstdint>
#include <algorithm>
#include <cctype>
#include <cstdio>

class RtspServer;


class RtspConnection:public TcpConnection{

public:
    enum Method{
        OPTIONS,
        DESCRIBE,
        SETUP,
        PLAY,
        TEARDOWN,
        NONE
    };

    static RtspConnection* createNew(RtspServer* rtspServer,int clientFd);

    RtspConnection(RtspServer* rtspServer,int clientFd);

    virtual ~RtspConnection();

protected:
    void handleReadBytes()override;

private:
    bool parseRequest();
    bool parseRequest1(const char* begin,const char* end);
    bool parseRequest2(const char* begin,const char* end);

    bool parseCseq(std::string& message);
    bool handleCmdOption();
    bool handleCmdDescribe();

    int sendMessage(void* buf,int size);
    int sendMessage();



private:

    RtspServer* mRtspServer;
    std::string mPeerIp;

    Method mMethod;

    std::string mUrl;
    std::string mSuffix;


    uint32_t mCSeq;
};

