#include"RtspConnection.h"
#include"SocketsOps.h"
#include "RtspServer.h"
#include"MediaSession.h"
#include"MediaSessionManager.h"
#include"RtpSink.h"
#include<sstream>
#include<stdio.h>
#include<random>
#include<system_error>
#include<cerrno>
#include<utility>
#include <arpa/inet.h>
#include <sys/socket.h>
#include<limits>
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
    
    releaseMediaSession();

}

void RtspConnection::handleReadBytes(){

    while(mInputBuffer.readableBytes() > 0){

        if(mInputBuffer.peek()[0] == '$'){
            if(!handleRtpOverTcp())
                return;
            continue;
        }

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
        case SETUP:
            if(!handleCmdSetup()){
                handleDisConnect();
                return;
            }
            break;

        case PLAY:
            if(!handleCmdPlay()){
                handleDisConnect();
                return ;
            }
            break;
        case TEARDOWN:
            if(!handleCmdTeardown()){
                handleDisConnect();
                return ;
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

    std::string parsedTransport;
    std::string parsedSession;
    std::string parsedRange;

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
        if(iequals(key,"Transport")){
            if(!parsedTransport.empty() || value.empty()){
                return false;
            }
            parsedTransport=value;
        }
        if(iequals(key,"Session")){
            if(!parsedSession.empty() || value.empty()){
                return false;
            }
            parsedSession=value;
        }
        if(iequals(key,"Range")){
            if(!parsedRange.empty() || value.empty()){
                return false;
            }
            parsedRange=value;
        }

    }

    if(!existCSeq) return false;

    mCSeq=parsedCSeq;
    mRequestSession=parsedSession;
    mTransport=parsedTransport;
    mRequestRange=parsedRange;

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
        "Public: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN\r\n"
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

            response="RTSP/1.0 200 OK\r\n";
            response+="CSeq: "+std::to_string(mCSeq)+"\r\n";

            response+="Content-type: application/sdp\r\n";
            response+="Content-Base: "+base+"\r\n";
            response+="Content-Length: "+std::to_string(sdp.size())+"\r\n";
            response+="\r\n"; 
            response+=sdp;
            return sendMessage(response.data(),static_cast<int>(response.size())) == static_cast<int>(response.size());
        }

        response="RTSP/1.0 500 Internal Server Error\r\n";

    }

    response+="CSeq: "+std::to_string(mCSeq)+"\r\n";

    response+="Content-Length: 0\r\n\r\n";


    return sendMessage(response.data(),static_cast<int>(response.size())) == static_cast<int>(response.size());

}

bool RtspConnection::parseTransport(bool& isTcp,uint16_t& rtpValue,uint16_t& rtcpValue){

    std::istringstream stream(mTransport);

    std::string token;
    if(!std::getline(stream,token,';')){
        return false;
    }

    token = trim(token);

    if(iequals(token,"RTP/AVP/TCP")){
        isTcp=true;
    }else if(iequals(token,"RTP/AVP") || iequals(token,"RTP/AVP/UDP")){
        isTcp=false;
    }else{
        return false;
    }
//Transport: RTP/AVP;unicast;client_port=5000-5001
    bool unicast=false;
    bool hasPort=false;

    const char* pairKey=isTcp?"interleaved":"client_port";

    while(std::getline(stream,token,';')){
        token=trim(token);

        if(iequals(token,"unicast")){
            unicast=true;
            continue;
        }

        auto pos=token.find("=");

        if(pos == std::string::npos){
            return false;
        }

        std::string key= trim(token.substr(0,pos));
        std::string value= trim(token.substr(pos+1));

        if(iequals(key,pairKey)){
            if(hasPort) return false;

            auto dash=value.find("-");
            if(dash == std::string::npos){
                return false;
            }

            std::string p1=value.substr(0,dash);
            std::string p2=value.substr(dash+1);

            uint32_t first=0;
            uint32_t second=0;

            if(!ctou(p1,first) || !ctou(p2,second)){
                return false;
            }

            if(isTcp){
                if(first > 255 || second > 255 || first == second){
                    return false;
                }
            }else{
                if(first ==0 || first >=65535 || second != first +1){
                    return false;
                }
            }

            rtpValue=static_cast<uint16_t>(first);
            rtcpValue=static_cast<uint16_t>(second);
            hasPort=true;
        }else if(iequals(key,"mode")){
            if(!iequals(value,"PLAY") && !iequals(value,"\"PLAY\"")){
                return false;    
            }
        }else{
            return false;
        }

    }

    return unicast && hasPort;

}

bool RtspConnection::handleCmdSetup(){
    
    auto replyError=[this](const char* status){
        std::string response=std::string("RTSP/1.0 ")+status+"\r\n"
        +"CSeq: "+std::to_string(mCSeq)+"\r\n"
        +"Content-Length: 0\r\n\r\n";

        return sendMessage(response.data(),static_cast<int>(response.size()))==static_cast<int>(response.size());
    };

    auto pos=mSuffix.rfind('/');

    if(pos == std::string::npos)    return false;

    std::string name=mSuffix.substr(0,pos);
    std::string track=mSuffix.substr(pos+1);

    if(track != "track0")
        return replyError("404 Not found");
    
    auto* manager=mRtspServer->mSessMgr;
    if(!manager)
        return replyError("500 Internal Server Error");

    auto* session=manager->lookupMediaSession(name);
    if(!session || !session->getRtpSink(MediaSession::TrackId0))
        return replyError("404 Not Found");

    if(!mRequestSession.empty() && mRequestSession != mSessionId)
        return replyError("454 Session Not Found");
    
    if(mRtpInstance)
        return replyError("455 Method Not Valid in This State");
    
    //解析Transport
    bool isTcp=false;
    uint16_t rtpValue=0;
    uint16_t rtcpValue=0;

    if(!parseTransport(isTcp,rtpValue,rtcpValue))
        return replyError("461 Unsupported Transport");


    try{

        if(isTcp){
            mRtpInstance=std::make_unique<RtpInstance>(static_cast<uint8_t>(rtpValue),cbSendRtpPacket,this);
            mRtcpChannel=rtcpValue;
        }else{
            if(mPeerIp == "0.0.0.0")
                return replyError("500 Internal Server Error");

            for(uint16_t port=10000;port <10200;port+=2){

                std::unique_ptr<RtpInstance> instance;

                try{
                    instance=std::make_unique<RtpInstance>(mPeerIp,rtpValue,port);
                }catch(const std::system_error& e){
                    if(e.code().value() == EADDRINUSE)
                        continue;
                    throw;
                }

                mRtcpFd=sockets::createUdpSocket();

                if(mRtcpFd<0){
                    throw std::system_error(errno,std::generic_category(),"create RTCP socket");
                }

                if(sockets::bind(mRtcpFd,"0.0.0.0",port+1)){
                    mRtpInstance=std::move(instance);
                    break;
                }

                int error=errno;
                sockets::close(mRtcpFd);
                mRtcpFd=-1;

                if(error != EADDRINUSE){
                    throw std::system_error(error,std::generic_category(),"bind RTCP socket");
                }
            }
            mPeerRtcpPort=rtcpValue;
        }

        if(!mRtpInstance)
            return replyError("500 Internal Server Error");

        std::random_device rd{};
        uint64_t id=static_cast<uint32_t>(rd());
        id<<=32;
        id|=static_cast<uint32_t>(rd());

        mSessionId=std::to_string(id);
        mMediaSession=session;
    }catch(const std::exception&){

        if(mRtcpFd >= 0){
            sockets::close(mRtcpFd);
            mRtcpFd=-1;
        }

        mRtpInstance.reset();
        mMediaSession=nullptr;
        mSessionId.clear();
        mPeerRtcpPort=0;
        mRtcpChannel=-1;
        return replyError("500 Internal Server Error");


    }

    uint16_t localPort=mRtpInstance->getLocalPort();

    std::string response="RTSP/1.0 200 OK\r\n";
    response+="CSeq: "+std::to_string(mCSeq)+"\r\n";

    response+="Session: "+mSessionId+"\r\n";



    if(isTcp){
        response+="Transport: RTP/AVP/TCP;unicast;";
        response+="interleaved="+std::to_string(rtpValue)+"-"+std::to_string(rtcpValue)+"\r\n";
    }
    else{
        response+="Transport: RTP/AVP;unicast;";
        response+="client_port="+std::to_string(rtpValue)+"-"+std::to_string(rtcpValue);
        response+=";server_port="+std::to_string(localPort)+"-"+std::to_string(localPort+1)+"\r\n";    

    }

    
    response+="Content-Length: 0\r\n\r\n";

    return sendMessage(response.data(),static_cast<int>(response.size()))==static_cast<int>(response.size());

}

bool RtspConnection::handleCmdPlay(){
    // 1. 检查 SETUP 是否完成及 Session 是否匹配
    if(!mMediaSession || !mRtpInstance || mSessionId.empty() || mRequestSession != mSessionId)
        return replyStatus("454 Session Not Found");
    // 2. 检查媒体资源名称
    std::string name=mSuffix;

    if(!name.empty() && name.back() == '/')
        name.pop_back();
    
    if(name != mMediaSession->getName()){
        return replyStatus("404 Not Found");
    }

    // 3. 当前只支持基本播放，不支持 seek
    if(!mRequestRange.empty() && mRequestRange !="npt=0-"
            && mRequestRange !="npt=0.000-" && mRequestRange != "npt=now-"){
        return replyStatus("457 Invalid Range");
    }

    auto* sink=mMediaSession->getRtpSink(MediaSession::TrackId0);

    if(!sink)
        return replyStatus("500 Internal Server Error");
    
    if(!mPlaying){
        if(!mMediaSession->addRtpInstance(MediaSession::TrackId0,mRtpInstance.get()))
            return replyStatus("500 Internal Server Error");
        
        if(!sink->isRunning()){
            if(!sink->start(40)){
                mMediaSession->removeRtpInstance(MediaSession::TrackId0,mRtpInstance.get());

                return replyStatus("455 Method Not Valid in This State");

            }
        }
        mPlaying=true;

    }else if(!sink->isRunning()){
        return replyStatus("455 Method Not Valid in This State");
    }

    std::string trackUrl=mUrl;

    if(trackUrl.back() != '/')
        trackUrl+='/';

    trackUrl +="track0";

    std::string headers;

    headers += "Session: "
        + mSessionId + "\r\n";

    headers += "RTP-Info: url="
        + trackUrl
        + ";seq=" + std::to_string(sink->getNextSeq())
        + ";rtptime="
        + std::to_string(sink->getNextTimestamp())
        + "\r\n";

    return replyStatus("200 OK", headers);

}

void RtspConnection::releaseMediaSession(){
    if (mPlaying &&
        mMediaSession &&
        mRtpInstance) {

        mMediaSession->removeRtpInstance(
            MediaSession::TrackId0,
            mRtpInstance.get());
    }

    mPlaying = false;

    mRtpInstance.reset();

    if (mRtcpFd >= 0) {
        sockets::close(mRtcpFd);
        mRtcpFd = -1;
    }

    mRtcpChannel=-1;
    mPeerRtcpPort = 0;
    mMediaSession = nullptr;
    mSessionId.clear();

}

bool RtspConnection::handleCmdTeardown(){

    if(!mMediaSession || !mRtpInstance || mSessionId.empty() || mRequestSession!= mSessionId)
        return replyStatus("454 Session Not Found");

    std::string name=mSuffix;

    if (!name.empty() && name.back() == '/')
        name.pop_back();

    if (name != mMediaSession->getName())
        return replyStatus("404 Not Found");

    std::string headers="Session: "+mSessionId+"\r\n";

    releaseMediaSession();
    return replyStatus("200 OK",headers);


}

bool RtspConnection::replyStatus(const char* status,const std::string& extraHeaders){

    std::string response=std::string("RTSP/1.0 ") +status+"\r\n";

    response+="CSeq: "+std::to_string(mCSeq)+"\r\n";

    response+=extraHeaders;

    response+="Content-Length: 0\r\n\r\n";

    return sendMessage(response.data(),static_cast<int>(response.size())) == static_cast<int>(response.size());



}

bool RtspConnection::handleRtpOverTcp(){

    if(mInputBuffer.readableBytes() < 4){
        return false;
    }

    const auto* buf=reinterpret_cast<const uint8_t*>(mInputBuffer.peek());
    uint8_t channel=buf[1];

    uint16_t rtcpSize=(static_cast<uint16_t>(buf[2])<<8)|buf[3];

    int frameSize=4+rtcpSize;

    if(mRtcpChannel < 0 || mRtcpChannel != channel || rtcpSize < 4){
        handleDisConnect();
        return false;
    }

    if(mInputBuffer.readableBytes() < frameSize)
        return false;

    mInputBuffer.retrieve(frameSize);

    return true;

}

bool RtspConnection::cbSendRtpPacket(void* arg,const uint8_t* data,size_t size){

    if(!arg || !data || size > static_cast<size_t>(std::numeric_limits<int>::max())){
        return false;
    }

    auto* conn=static_cast<RtspConnection*>(arg);

    int len=static_cast<int>(size);

    if(conn->sendMessage(data,len) != len){
        conn->handleDisConnect();
        return false;
    }

    return true;


}

int RtspConnection::sendMessage(const void* buf, int size)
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