#include"RtspConnection.h"
#include"SocketsOps.h"
#include "RtspServer.h"
#include"MediaSession.h"
#include"MediaSessionManager.h"
#include<sstream>
#include <arpa/inet.h>
#include <sys/socket.h>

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
        auto first = s.find_first_not_of(" \t\r\n");

        if (first == std::string::npos) {
            return "";
        }

        auto last = s.find_last_not_of(" \t\r\n");

        return s.substr(first, last - first + 1);

    }

    bool ctou(std::string& value,uint32_t& target){

        if (value.empty()) {
            return false;
        }

        uint32_t result = 0;

        for (unsigned char ch : value) {
            if (ch < '0' || ch > '9') {
                return false;
            }

            uint32_t digit = ch - '0';

            if (result > (UINT32_MAX - digit) / 10) {
                return false;
            }

            result = result * 10 + digit;
        }

        target = result;
        return true;
    }



}


RtspConnection* RtspConnection::createNew(RtspServer* rtspServer,int clientFd){
    return new RtspConnection(rtspServer,clientFd);
}

RtspConnection::RtspConnection(RtspServer* rtspServer,int clientFd)
    :TcpConnection(rtspServer->env(),clientFd)
    ,mRtspServer(rtspServer),mMethod(NONE)
    ,mCSeq(0)
{
    mPeerIp=sockets::getPeerIp(clientFd);
}

RtspConnection::~RtspConnection(){
     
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
            return ;
        }

        switch (mMethod)
        {
        case OPTIONS:
            if(!handleCmdOption()){
                handleDisConnect();
                return;
            }
            break;
        case DESCRIBE:
            if(!handleCmdDescribe()){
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

    const char* headerBegin=requesthangEnd+2;

    if(requesttouEnd < headerBegin){
        return false;
    }

    if(!parseRequest1(mInputBuffer.peek(),requesthangEnd)){
        return false;
    }

    if(!parseRequest2(headerBegin,requesttouEnd)){
        return false;
    }

    mInputBuffer.retrieve(requesttouEnd-mInputBuffer.peek()+4);
    return true;

}

bool RtspConnection::parseCseq(std::string& message){

    std::istringstream stream(message);

    std::string line;

    bool existCSeq=false;
    uint32_t parsedCSeq=0;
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
            if(existCSeq){
                return false;
            }
            existCSeq=true;

            if(!ctou(value,parsedCSeq)){
                return false;
            }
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

    mCSeq=parsedCSeq;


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
    else if(method == "TEARDOWN") mMethod=TEARDOWN;
    else mMethod=NONE;

    mUrl=url;

    if(url == ""){
        if(mMethod != OPTIONS){
            return false;
        }
        mSuffix.clear();
    }else{
        if(url.compare(0,7,"rtsp://") != 0){
            return false;
        }

        auto pathPos=url.find('/',7);

        auto authorityEnd=pathPos == std::string::npos?url.size() :pathPos;

        if(authorityEnd == 7){
            return false;
        }
        mSuffix=pathPos == std::string::npos ? "" :url.substr(pathPos+1);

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
        "Public: OPTIONS,DESCRIBE\r\n"
        "\r\n",

        mCSeq
    );

    if (len < 0 ||
        len >= static_cast<int>(sizeof(mBuffer))) {
        return false;
    }

    return sendMessage(mBuffer, len) == len; 

}

bool RtspConnection::handleCmdDescribe(){

    auto* manager=mRtspServer->mSessMgr;
    std::string name=mSuffix;

    if(!name.empty() && name.back() == '/'){
        name.pop_back();
    }

    MediaSession* session=manager ? manager->lookupMediaSession(name):nullptr;

    std::string response;

    if(!manager){
        response="RTSP/1.0 500 Internal Server Error\r\n";
    }else if(!session){
        response="RTSP/1.0 404 Not Found\r\n";
    }else{
        sockaddr_in addr{};
        socklen_t len=sizeof(addr);

        if(::getsockname(mClientFd,reinterpret_cast<sockaddr*>(&addr),&len) < 0){
            return false;
        }

        char ip[INET_ADDRSTRLEN]{};
        if(!::inet_ntop(AF_INET,&addr.sin_addr,ip,sizeof(ip)))  return false;

        std::string sdp=session->generateSDP(ip);

        if(!sdp.empty()){
            std::string base=mUrl;

            if(base.back() != '/')
                base+='/';

            response="RTSP/1.0 200 OK \r\n";
            response+="CSeq: "+std::to_string(mCSeq)+"\r\n";

            response+="Content-type: application/sdp\r\n";
            response+="Content-Base: "+base+" \r\n";
            response+="Content-Length: "+std::to_string(sdp.size())+"\r\n";
            response+="\r\n"; 

            return sendMessage(response.data(),static_cast<int>(response.size())) == static_cast<int>(response.size());
        }

        response="RTSP/1.0 500 Internal Server Error\r\n";

    }

    response+="CSeq: "+std::to_string(mCSeq)+"\r\n";

    response+="Content-Length: 0\r\n\r\n";


    return sendMessage(response.data(),static_cast<int>(response.size())) == static_cast<int>(response.size());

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