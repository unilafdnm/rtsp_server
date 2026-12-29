#include"RtspConnection.h"
#include"SocketsOps.h"
#include "RtspServer.h"
#include"MediaSession.h"
#include"MediaSessionManager.h"
#include"RtpSink.h"
#include"AACFileSink.h"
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
    mRtcpTimerEvent.setArg(this);
    mRtcpTimerEvent.setTimeoutCallback(cbRtcpTimeout);
}

RtspConnection::~RtspConnection(){
    
    releaseMediaSession();

}

void RtspConnection::handleReadBytes(){


    while(!isClosing() &&mInputBuffer.readableBytes() > 0){

        if(mInputBuffer.peek()[0] == '$'){
            if(!handleRtpOverTcp()){
                if(!isClosing()){
                    markIncomplete();
                }
                return;
            }

            mIncompleteSince = 0;

            continue;
        }

        const char* delimiter="\r\n\r\n";

        const char* end=std::search(mInputBuffer.peek(),mInputBuffer.beginWrite()
                ,delimiter,delimiter+4);

        if(end == mInputBuffer.beginWrite()){
            if(mInputBuffer.readableBytes() >= MAX_RTSP_HEADER){
                handleDisConnect();
                return ;
            }
            markIncomplete();
            return ;
        }

        int headerSize = static_cast<int>(end - mInputBuffer.peek()+4);
        if(headerSize > MAX_RTSP_HEADER){
            handleDisConnect();
            return;
        }

        if(!parseRequest()){
            handleDisConnect();
            return ;
        }

        mIncompleteSince = 0;

        touchActivity();

        bool success = false;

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

    if(mInputBuffer.readableBytes() == 0){
        mIncompleteSince = 0;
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
    
    auto pos=mSuffix.rfind('/');

    if(pos == std::string::npos){
        return replyStatus("404 Not Found");
    }

    std::string name=mSuffix.substr(0,pos);
    std::string trackname=mSuffix.substr(pos+1);

    MediaSession::TrackId trackId;
    
    if(trackname == "track0"){
        trackId=MediaSession::TrackId0;
    }else if(trackname == "track1"){
        trackId=MediaSession::TrackId1;
    }else{
        return replyStatus("404 Not Found");
    }

    auto& track=mTracks[trackId];
    
    auto* manager=mRtspServer->mSessMgr;
    if(!manager)
        return replyStatus("500 Internal Server Error");

    auto* session=manager->lookupMediaSession(name);
    if(!session || !session->getRtpSink(trackId))
        return replyStatus("404 Not Found");

    if(mRequestSession != mSessionId)
        return replyStatus("454 Session Not Found");
    if(mMediaSession && mMediaSession != session){
        return replyStatus("455 Method Not Valid in This State");
    }

    if(track.mRtpInstance)
        return replyStatus("455 Method Not Valid in This State");
    
    for(const auto& other : mTracks){

        if(other.mPlaying){
            return replyStatus("455 Method Not Valid in this State");
        }

    }

    //解析Transport Transport: RTP/AVP/TCP;unicast;interleaved=0-1
    bool isTcp=false;
    uint16_t rtpValue=0;
    uint16_t rtcpValue=0;

    if(!parseTransport(isTcp,rtpValue,rtcpValue))
        return replyStatus("461 Unsupported Transport");

    // 5. 检查 TCP 通道冲突
    if(isTcp){

        for(const auto& other:mTracks){
            if(rtpValue == other.mRtpChannel || rtpValue == other.mRtcpChannel || rtcpValue == other.mRtpChannel
                    || rtcpValue == other.mRtcpChannel)
            {
                return replyStatus("461 Unsupported Transport");
            }
        }
    }

    // 暂时保存本次 SETUP 创建的资源
    std::unique_ptr<RtpInstance> instance;
    std::unique_ptr<RtcpInstance> rtcpInstance;
    std::unique_ptr<IOEvent> rtcpEvent;

    std::string sessionId;
    std::string headers;



    try{

        if(isTcp){
            // 6. 创建 TCP RtpInstance
            instance=std::make_unique<RtpInstance>(static_cast<uint8_t>(rtpValue),cbSendRtpInterleaved,this);
            instance->setFrameFlushCallback(cbFlushRtpFrame);
            
            rtcpInstance=std::make_unique<RtcpInstance>(static_cast<uint8_t>(rtcpValue),cbSendRtpPacket,this);
        }else{

            // 7. 创建 UDP RTP 和 RTCP Socket
            if(mPeerIp == "0.0.0.0")
                return replyStatus("500 Internal Server Error");

            for(uint16_t port=10000;port <10200;port+=2){

                try{
                    auto rtp=std::make_unique<RtpInstance>(mPeerIp,rtpValue,port);
                    auto rtcp=std::make_unique<RtcpInstance>(mPeerIp,rtcpValue,port+1);

                    instance = std::move(rtp);
                    rtcpInstance = std::move(rtcp);
                    break;

                }catch(const std::system_error& e){
                    if(e.code().value() == EADDRINUSE)
                        continue;
                    throw;
                }

            }
            if(!instance || !rtcpInstance)
                return replyStatus("500 Internal Server Error");
        }
        // 8. 仅首次 SETUP 生成 Session ID
        sessionId=mSessionId;

        if(sessionId.empty()){
            std::random_device rd{};
            uint64_t id=static_cast<uint32_t>(rd());
            id<<=32;
            id|=static_cast<uint32_t>(rd());
            sessionId=std::to_string(id);
        }


        headers="Session: "+sessionId+"\r\n";

        if(isTcp){
            headers+="Transport: RTP/AVP/TCP;unicast;";
            headers+="interleaved="+std::to_string(rtpValue)+"-"+std::to_string(rtcpValue)+"\r\n";
        }else{
            uint16_t localPort=instance->getLocalPort();
            headers+="Transport: RTP/AVP;unicast;";
            headers+="client_port="+std::to_string(rtpValue)+"-"+std::to_string(rtcpValue);
            headers+=";server_port="+std::to_string(localPort)+"-"+std::to_string(localPort+1)+"\r\n";
        
            //创建UDP RTCP读事件
            rtcpEvent=std::make_unique<IOEvent>(rtcpInstance->getFd(),this);
            if (trackId == MediaSession::TrackId0) {
                rtcpEvent->setReadCallback(cbRtcpReadTrack0);
            } else {
                rtcpEvent->setReadCallback(cbRtcpReadTrack1);
            }
            rtcpEvent->setErrorCallback(cbRtcpError);
            rtcpEvent->enableReadHandling();

        }

        //--------------------------

    }catch(const std::exception&){

        return replyStatus("500 Internal Server Error");

    }


    //资源全部准备成功后，再注册UDP读事件
    if(rtcpEvent){
        if(!mEnv->scheduler()->addIoEvent(rtcpEvent.get())){
            return replyStatus("500 Internal Server Error");
        }
    }


    //提交本次SETUP资源
    track.mRtpInstance=std::move(instance);
    track.mRtcpInstance=std::move(rtcpInstance);
    track.mRtcpIOEvent=std::move(rtcpEvent);

    if(isTcp){
        track.mRtcpChannel=rtcpValue;
        track.mRtpChannel=rtpValue;
    }

    mMediaSession=session;
    mSessionId.swap(sessionId);
    
    return replyStatus("200 OK", headers);

}

bool RtspConnection::handleCmdPlay(){
    // 1. 检查 SETUP 是否完成及 Session 是否匹配
    if(!mMediaSession  || mSessionId.empty() || mRequestSession != mSessionId)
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

    std::array<RtpSink*,MediaSession::TrackIdMax> sinks{};

    uint32_t audioSampleRate = 0;

    std::string baseUrl=mUrl;

    if(baseUrl.back() != '/')
        baseUrl+='/';

    std::string headers="Session: "+mSessionId+"\r\n";
    headers+="RTP-Info: ";

    bool hasTrack=false;

    for(int i=0;i<MediaSession::TrackIdMax;i++){

        auto& track=mTracks[i];

        if(!track.mRtpInstance)
            continue;
        
        auto trackId=static_cast<MediaSession::TrackId>(i);
        auto* sink=mMediaSession->getRtpSink(trackId);

        if(!sink){
            return replyStatus("500 Internal Server Error");
        }

        if(track.mPlaying && !sink->isRunning()){
            return replyStatus("455 Method Not Valid in this State");
        }

        if(trackId == MediaSession::TrackId1){
            auto* audioSink=dynamic_cast<AACFileSink*>(sink);
            if(!audioSink){
                return replyStatus("500 Internal Server Error");
            }
            audioSampleRate=audioSink->getSampleRate();
        }

        sinks[i]=sink;
        // 生成当前轨道的 RTP-Info
        if(hasTrack)
            headers+=",";

        headers+="url="+baseUrl+"track"+std::to_string(i);
        headers+=";seq="+std::to_string(sink->getNextSeq());

        headers+=";rtptime="+std::to_string(sink->getNextTimestamp());

        hasTrack=true;

    }

    if(!hasTrack){
        return replyStatus("455 Method Not Valid in this State");
    }

    headers+="\r\n";

    std::array<bool,MediaSession::TrackIdMax> added{};

    const char* error=nullptr;

    try{
        // 5. 注册 RTP 实例并启动 Sink
        for(int i=0;i<MediaSession::TrackIdMax;i++){

            auto& track=mTracks[i];
            auto* sink=sinks[i];

            if(!sink || track.mPlaying)
                continue;

            auto trackId=static_cast<MediaSession::TrackId>(i);

            if(!mMediaSession->addRtpInstance(trackId,track.mRtpInstance.get())){
                error="500 Internal Server Error";
                break;
            }
            added[i]=true;

            track.mPlaying=true;

            if(sink->isRunning()){
                continue;
            }
            bool started=false;

            if(trackId == MediaSession::TrackId0){
                started=sink->startPrecise(3600,90000);
            }else{
                started=sink->startPrecise(1024,audioSampleRate);
            }

            if(!started){
                error="455 Method Not Valid in This State";
                break;
            }
        }
    }catch(const std::exception&){
        error = "500 Internal Server Error";
    }

    if (!error) {
        try {
            if (!startRtcpTimer()) {
                error = "500 Internal Server Error";
            }
        } catch (const std::exception&) {
            error = "500 Internal Server Error";
        }
    }

    // 6. PLAY 失败，撤销本次新增的分发关系
    if(error){

        for(int i=0;i<MediaSession::TrackIdMax;i++){
            if(!added[i]){
                continue;
            }
            auto& track=mTracks[i];
            mMediaSession->removeRtpInstance(static_cast<MediaSession::TrackId>(i),track.mRtpInstance.get());
            track.mPlaying=false;
        }
        return replyStatus(error);
    }

    return replyStatus("200 OK", headers);

}

void RtspConnection::releaseMediaSession(){
    stopRtcpTimer();
    for(int i=0;i<MediaSession::TrackIdMax;i++){

        auto& track=mTracks[i];
        auto trackId=static_cast<MediaSession::TrackId>(i);
        // 1. 从媒体分发列表中移除
        if(track.mPlaying && mMediaSession && track.mRtpInstance){
            mMediaSession->removeRtpInstance(trackId,track.mRtpInstance.get());
        }
        // 2. 销毁 RTP 实例
        track.mRtpInstance.reset();

        if(track.mRtcpIOEvent){
            if(!mEnv->scheduler()->removeIOEvent(track.mRtcpIOEvent.get())){
                    std::fprintf(stderr,"Failed to remove RTCP IOEvent\n");
                    std::terminate();
            }
            track.mRtcpIOEvent.reset();
        }

        track.mRtcpInstance.reset();
        track.mPlaying=false;
        track.mRtcpChannel=-1;
        track.mRtpChannel=-1;
        track.mSentSrHittory = {};
        track.mNextSrIndex = 0;

    }

    mMediaSession=nullptr;
    mSessionId.clear();

}

bool RtspConnection::handleCmdTeardown(){

    if(!mMediaSession  || mSessionId.empty() || mRequestSession!= mSessionId)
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

    int trackIndex=-1;

    for(int i=0;i<MediaSession::TrackIdMax;i++){
        if(mTracks[i].mRtpInstance && mTracks[i].mRtcpChannel == channel){
            trackIndex=i;
            break;
        }
    }


    if(trackIndex == -1 || rtcpSize < 4){
        handleDisConnect();
        return false;
    }

    if(mInputBuffer.readableBytes() < frameSize)
        return false;

    // 本节新增：处理 RTCP 负载
    handleRtcpPacket(static_cast<MediaSession::TrackId>(trackIndex),buf + 4,rtcpSize);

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
bool RtspConnection::cbSendRtpInterleaved(void* arg,uint8_t channel,const uint8_t* data,size_t size){
    //1.检查参数
    if(!arg || !data || size < RtpPacket::HEADER_SIZE || size > 0xffff){
        return false;
    }

    auto* conn = static_cast<RtspConnection*>(arg);

    if(conn->isClosing()){
        return false;
    }

    constexpr int headerSize = 4;

    const int incoming = headerSize + static_cast<int>(size);

    const int pending = conn->mOutBuffer.readableBytes();

    //检查发送队列上限
    if(pending > MAX_PENDING_OUTPUT || incoming > MAX_PENDING_OUTPUT - pending){
        std::fprintf(stderr,"[Backpressure] fd=%d pending=%d incoming=%d\n",conn->mClientFd,pending,incoming);

        conn->handleDisConnect();

        return false;

    }

    //构造TCP Interleaved Header
    const uint8_t header[headerSize]={
        0x24,
        channel,
        static_cast<uint8_t>(size>>8),
        static_cast<uint8_t>(size)
    };

    //交错头和RTP数据直接写入Buffer
    try{
        conn->mOutBuffer.appendTwo(header,headerSize,data,static_cast<int>(size));
    }
    catch(const std::exception& ){
        conn->handleDisConnect();
        return false;
    }

    return !conn->isClosing();


}


size_t RtspConnection::cbFlushRtpFrame(void* arg,size_t byteBudget){
    
    if(!arg){
        return 0;
    }

    auto* conn=static_cast<RtspConnection*>(arg);

    return conn->tryFlushMedia(byteBudget);

}


int RtspConnection::sendMessage(const void* buf, int size)
{
    if (isClosing() || !buf || size < 0) {
        return -1;
    }

    if (size == 0) {
        return 0;
    }

    int pending = mOutBuffer.readableBytes();

    if(pending > MAX_PENDING_OUTPUT || size > MAX_PENDING_OUTPUT - pending){
        std::fprintf(stderr,"[Backpressure] fd=%d ""pending=%d incoming=%d\n",mClientFd,pending,size);

        handleDisConnect();

        return -1;
    }

    try{
        mOutBuffer.append(buf,size);
    }catch(const std::exception&){
        handleDisConnect();
        return -1;
    }
    enableWriteHandling();
    if(isClosing()){
        return -1;
    }

    return size;
}

int RtspConnection::sendMessage(){

    if (isClosing()) {
        return -1;
    }

    int pending = mOutBuffer.readableBytes();

    if (pending > 0) {
        enableWriteHandling();

        if (isClosing()) {
            return -1;
        }
    }

    return pending;

}

void RtspConnection::handleRtcpPacket(MediaSession::TrackId trackId,const uint8_t* data,size_t size){

    //获取RR到达时间
    auto arrivalMs = Timer::getCurTimestamp();
    auto arrivalMono=Timer::getCurTime();

    if(arrivalMs < 0) return;

    uint64_t arrivalNtp=rtcp::unixMsToNtp(static_cast<uint64_t>(arrivalMs));

    // 2. 检查当前轨道状态
    auto& track = mTracks[trackId];
    if (!track.mPlaying ||!mMediaSession ||!track.mRtpInstance ||!track.mRtcpInstance) {
        return;
    }

    auto* sink =
    mMediaSession->getRtpSink(trackId);

    if (!sink)
        return;

    uint32_t clockRate = sink->getClockRate();

    if (clockRate == 0)
        return;

    std::vector<rtcp::ReceiverReport> reports;
    if(!rtcp::parseReceiverReports(data,size,reports)){
        return;
    }

    for(const auto& report : reports){

        if(report.sourceSsrc != sink->getSsrc()){
            continue;
        }

        touchActivity();

        double lossRate=report.fractionLast*100.0/256.0;

        double jitterMs=report.jitter*1000.0/clockRate;

        bool matched=false;

        if(report.lsr != 0){

            for(const auto& record : track.mSentSrHittory){
                if(record.lsr != report.lsr){
                    continue;
                }

                if(arrivalMono < record.sendTime) continue;

                auto elapsed=arrivalMono - record.sendTime;
                if(elapsed <= 20000){
                    matched = true;
                    break;
                }

            }
        }

        //计算RTT
        double rttMs=0.0;
        bool hasRtt=matched && rtcp::calculateRttMs(arrivalNtp,report,rttMs);

                // 7. 输出反馈统计
        std::printf(
            "[RTCP RR] track=%d "
            "reporter=%u "
            "loss=%.2f%% "
            "cumulativeLost=%d "
            "jitter=%.2fms ",
            static_cast<int>(trackId),
            report.reporterSsrc,
            lossRate,
            report.cumulativeLost,
            jitterMs
        );

        if (hasRtt) {
            std::printf("rtt=%.2fms\n",rttMs);
        } else {
            std::printf("rtt=N/A\n");
        }
    }

}

void RtspConnection::handleRtcpRead(MediaSession::TrackId trackId){

    auto& track=mTracks[trackId];
    if(!track.mRtcpInstance){
        return;
    }

    std::array<uint8_t,65536> buffer;

    ssize_t n =track.mRtcpInstance->recvPacket(buffer.data(),buffer.size());

    if(n > 0){
        handleRtcpPacket(trackId,buffer.data(),n);
        return;
    }

    if(n == 0){
        return ;
    }

    if(errno == EAGAIN || errno == EWOULDBLOCK || errno == EMSGSIZE){
        return;
    }
    handleDisConnect();

}

void RtspConnection::cbRtcpReadTrack0(void* arg)
{
    auto* conn = static_cast<RtspConnection*>(arg);

    conn->handleRtcpRead(MediaSession::TrackId0);
}

void RtspConnection::cbRtcpReadTrack1(void* arg)
{
    auto* conn = static_cast<RtspConnection*>(arg);

    conn->handleRtcpRead(MediaSession::TrackId1);
}

void RtspConnection::cbRtcpError(void* arg)
{
    auto* conn = static_cast<RtspConnection*>(arg);

    conn->handleDisConnect();
}


bool RtspConnection::startRtcpTimer(){

    if(mRtcpTimerId != 0){
        return true;
    }

    mRtcpTimerId=mEnv->scheduler()->addTimedEventRunEvery(&mRtcpTimerEvent,2000);

    return mRtcpTimerId != 0;

}

void RtspConnection::stopRtcpTimer(){


    if(mRtcpTimerId == 0){
        return;
    }

    if(!mEnv->scheduler()->removeTimedVent(mRtcpTimerId)){
        std::terminate();
    }

    mRtcpTimerId = 0;


}

void RtspConnection::cbRtcpTimeout(void* arg){

    auto* conn=static_cast<RtspConnection*>(arg);
    conn->handleRtcpTimeout();

}

void RtspConnection::handleRtcpTimeout(){

    if(!mMediaSession){
        return ;
    }

    for(int i=0;i<MediaSession::TrackIdMax;i++){

        auto& track=mTracks[i];
        if(!track.mPlaying || !track.mRtcpInstance || !track.mRtpInstance){
            continue;
        }

        auto trackId=static_cast<MediaSession::TrackId>(i);

        auto* sink=mMediaSession->getRtpSink(trackId);

        if(!sink){
            continue;
        }

        uint64_t ntpTimestamp=0;
        uint32_t rtpTimestamp=0;

        if(!sink->getSenderTime(ntpTimestamp,rtpTimestamp)){
            continue;
        }
        auto* rtp=track.mRtpInstance.get();

        RtcpPacket packet;

        if(!packet.setSenderReport(sink->getSsrc(),ntpTimestamp,rtpTimestamp,rtp->getPacketCount()
                ,rtp->getOctetCount())){
            continue;
        }

        if(!packet.appendSdesCname("rtsp-server@localhost")){
            continue;
        }

        if(!track.mRtcpInstance->sendPacket(packet)){
            continue;
        }

        auto& record = track.mSentSrHittory[track.mNextSrIndex];

        record.lsr=rtcp::ntpMiddle32(ntpTimestamp);
        record.sendTime = Timer::getCurTime();

        track.mNextSrIndex = (track.mNextSrIndex + 1) % track.mSentSrHittory.size();

    }



}

void RtspConnection::markIncomplete(){

    if(mIncompleteSince == 0){
        mIncompleteSince = Timer::getCurTime();
    }

}

bool RtspConnection::hasPlayingTrack()const noexcept{

    for(const auto& track:mTracks){
        if(track.mPlaying){
            return true;
        }
    }

    return false;

}

void RtspConnection::checkTimeout(Timer::TimeStamp now){

    if(isClosing()){
        return;
    }

    if(mIncompleteSince!=0 && now - mIncompleteSince >= INCOMPLETE_TIMEOUT){
        std::fprintf(stderr,"[Timeout] fd=%d incomplete message\n",mClientFd);
        handleDisConnect();
        return;
    }

    auto timeout = hasPlayingTrack() ? PLAY_TIMEOUT : IDLE_TIMEOUT;

    if(now - getLastActivity() >= timeout){
        std::fprintf(stderr,"[Timeout] fd=%d inactive connection\n",mClientFd);
        handleDisConnect();
    }


}