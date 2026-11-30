#include"RtspConnection.h"
#include"SocketsOps.h"

#include<sstream>

namespace{

    bool iequals(const std::string& a,const std::string& b){

        if(a.size() != b.size()) return false;

        for(size_t i=0;i<a.size();i++){

            if(std::tolower(static_cast<unsigned char>(a[i])) !=
                std::tolower(static_cast<unsigned char>(b[i]))){
                    return false;
                }

        }
        return true;
    }

    std::string trim(const std::string& s){
        auto start=s.begin();

        while(start != s.end()){
            if(std::isspace(static_cast<unsigned char>(*start))){
                start++;
            }else{
                break;
            }
        }

        auto end=s.end();

        do{
            --end;
            if(!std::isspace(static_cast<unsigned char>(*end))){
                break;
            }
        }while(end != start);

        return std::string(start,end+1);


    }

    bool ctou(std::string& value,uint32_t& target){

        for(auto ch:value){
            if(!std::isdigit(static_cast<unsigned char>(ch))){
                return false;
            }
        }

        uint64_t tmp=0;
        for(char ch:value){
            tmp=tmp*10+(ch-'0');

            if(tmp > UINT32_MAX){
                return false;
            }
        }
        target=static_cast<uint32_t>(tmp);
        return true;
    }



}


RtspConnection* RtspConnection::createNew(RtspServer* rtspServer,int clientFd){
    return new RtspConnection(rtspServer,clientFd);
}

RtspConnection::RtspConnection(RtspServer* rtspServer,int clientFd)
    :TcpConnection(RtspServer->env(),clientFd)
    ,mRtspServer(rtspServer),mMethod(NONE)
    ,mCSeq(0)
{
    mPeerIp=sockets::getPeerIp(clientFd);
}

void RtspConnection::handleReadBytes(){

    while(mInputBuffer.readableBytes() > 0){
        const char* delimiter="\r\n\r\n";

        const char* end=std::search(mInputBuffer.peek(),mInputBuffer.beginWrite()
                ,delimiter,delimiter+4);

        if(end == mInputBuffer.beginWrite()){
            return ;
        }

        if(!parseRequest()){
            handleDisConnect();
        }

        switch (mMethod)
        {
        case OPTIONS:
            if(!handleCmdOption()){
                handleDisConnect();
                return;
            }
            break;
        
        default:
            handleDisConnect();
            return;
        }

    }


}

bool RtspConnection::parseRequest(){

    const char* delimiter="\r\n\r\n";
    const char* crlf="\r\n";

    const char* requesthangEnd=std::search(mInputBuffer.peek(),mInputBuffer.beginWrite()
                        ,crlf,crlf+2);

    const char* requesttouEnd=std::search(mInputBuffer.peek(),mInputBuffer.beginWrite()
                        ,delimiter,delimiter+4);
    
    int ret1=parseRequest1(mInputBuffer.peek(),requesthangEnd);
    int ret2=parseRequest2(requesthangEnd+2,requesttouEnd);

    if(!ret1 || !ret2){
        return false;
    }

    mInputBuffer.retrieve(requesttouEnd-mInputBuffer.peek()+4);
    return true;



}

bool RtspConnection::parseCseq(std::string& message){

    std::istringstream stream(message);

    std::string line;

    bool existCSeq=false;
    uint32_t cseq=0;
    while(std::getline(stream,line)){

        if(!line.empty() && line.back() == '\r'){
            line.pop_back();
        }

        auto pos=line.find(':');

        if(pos == std::string::npos){
            return false;
        }

        std::string key=line.substr(0,pos);
        std::string value=line.substr(pos+1);

        value=::trim(value);

        if(iequals(key,"cseq")){
            existCSeq=true;
            uint32_t val=0;

            if(!ctou(value,val)){
                return false;
            }
            if(val == mCSeq){
                return false;
            }
            mCSeq=val;
        }
        if(iequals(key,"Content-Length")){
            uint32_t val=0;
            if(!ctou(value,val)){
                return false;
            }
            if(val != 0){
                return false;
            }
        }

    }

    if(!existCSeq) return false;


    return true;



}

bool RtspConnection::parseRequest1(const char* begin,const char* end){

    std::string message(begin,end);

    std::istringstream stream(message);

    std::string method;
    std::string url;
    std::string version;

    if(! (stream >> method >> url >> version)){
        return false;
    }

    if(version != "RTSP/1.0"){
        return false;
    }

    if(method == "OPTIONS") mMethod=OPTIONS;
    else if(method == "DESCRIBE") mMethod=DESCRIBE;
    else if(method == "SETUP" ) mMethod=SETUP;
    else if(method == "PLAY") mMethod=PLAY;
    else if(method == "TEARDOWMN") mMethod=TEARDOWN;
    else mMethod=NONE;

    auto pos=url.find('/');
    if(pos == std::string::npos){
        mSuffix="";
    }else{
        mSuffix=url.substr(pos+1);
    }


    return true;


}
bool RtspConnection::parseRequest2(const char* begin,const char* end){

    std::string message(begin,end);
    if(!parseCseq(message)){
        return false;
    }

    return true;
}

bool RtspConnection::handleCmdOption(){

    int len = snprintf(
        mBuffer,
        sizeof(mBuffer),

        "RTSP/1.0 200 OK\r\n"
        "CSeq: %u\r\n"
        "Public: OPTIONS\r\n"
        "\r\n",

        mCSeq
    );

    if (len < 0 ||
        len >= static_cast<int>(sizeof(mBuffer))) {
        return false;
    }

    return sendMessage(mBuffer, len) == len; 

}

int RtspConnection::sendMessage(void* buf, int size)
{
    if (!buf || size < 0) {
        return -1;
    }

    if (size == 0) {
        return 0;
    }

    mOutBuffer.append(buf, size);

    enableWriteHandling();

    return size;
}

int RtspConnection::sendMessage(){

    if(mOutBuffer.readableBytes() > 0){
        enableWriteHandling();
        return mOutBuffer.readableBytes();
    }

    return 0;

}