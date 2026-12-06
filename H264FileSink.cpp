#include"H264FileSink.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>
#include<string>

H264FileSink::H264FileSink(UsageEnvironment* env,MediaSource* source,uint8_t payloadType,const std::string& profileLevelId)
    :RtpSink(env,source,payloadType),mTimestampStep(0),mProfileLevelId(profileLevelId)
{

    if(!source)
        throw std::invalid_argument("null source");

    int fps=source->getFps();

    if(fps<=0 || 90000% fps!=0)
        throw std::invalid_argument("unsupportyed fps");

    mTimestampStep=90000/fps;
}


void H264FileSink::handleFrame(const AVFrame& frame){

    const uint8_t* data=frame.mBuffer.data();

    size_t size=frame.mFrameSize;

    if(size == 0 || size > frame.mBuffer.size())
        throw std::runtime_error("invalid AU size");
    
    struct NalUnit{
        const uint8_t* data;
        size_t size;
    };

    std::vector<NalUnit> nals;

    size_t prefix=0;
    size_t pos=findStartCode(data,size,0,prefix);

    if(pos!=0)
        throw std::runtime_error("expected start code");

    while(pos < size){

        size_t begin=pos+prefix;
        size_t nextPrefix=0;
        size_t next=findStartCode(data,size,begin,nextPrefix);

        size_t end=next;
        while(end > begin && data[end - 1] == 0)
            --end;

        if(end == begin)
            throw std::runtime_error("empty NALU");
        
        uint8_t header=data[begin];
        uint8_t type=header&0x1f;
        if ((header & 0x80) || type == 0 || type > 23)
            throw std::runtime_error("invalid NAL header");
            
        nals.push_back({data+begin,end-begin});
        pos=next;
        prefix=nextPrefix;

    }


    for(size_t i=0;i<nals.size();i++){

        bool lastNal= (i+1 == nals.size());

        sendNal(nals[i].data,nals[i].size,lastNal);

    }

    mTimestamp+=mTimestampStep;


}


size_t H264FileSink::findStartCode(const uint8_t* data,size_t size,size_t from,size_t& prefixLen){
    prefixLen=0;

    for(size_t i=from;i<size;i++){
        if(size-i >=4 && data[i]==0 && data[i+1]==0 && data[i+2]==0 && data[i+3]==1){
            prefixLen=4;
            return i;
        }
        if(size-i >=3 && data[i]==0 && data[i+1]==0 && data[i+2]==1){
            prefixLen=3;
            return i;
        }
    }

    return size;

}

void H264FileSink::sendNal(const uint8_t* data,size_t size,bool lastNal){

    constexpr size_t maxPayload=RtpPacket::MAX_PAYLOAD_SIZE;

    if(size <= maxPayload){

        if(!sendPacket(data,size,lastNal))
            throw std::runtime_error("send RTP failed");
        return;
    }

    //FU-A
    std::array<uint8_t,maxPayload> payload;

    uint8_t header=data[0];
    payload[0]=(header & 0xE0) | 28;

    size_t offset=1;

    while(offset < size){
        size_t n=std::min(maxPayload-2,size-offset);
        bool start= ( offset == 1);

        bool end= ( n == size - offset);

        payload[1]=(header&0x1f) | (start ? 0x80 : 0)| (end ? 0x40 :0);

        std::copy_n(data+offset,n,payload.data()+2);

        if(!sendPacket(payload.data(),n+2,lastNal && end))
            throw std::runtime_error("send FU-A failed");

        offset+=n;

    }


}


std::string H264FileSink::getMediaDescription(uint16_t port)const{

    return "m=video " + std::to_string(port) + " RTP/AVP " + std::to_string(getPayloadType()) +"\r\n";

}

std::string H264FileSink::getAttribute()const{

    if( mProfileLevelId.size() != 6 ||  
            mProfileLevelId.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos){
                return "";
    }

    std::string pt=std::to_string(getPayloadType());

    return "a=rtpmap:"+pt+" H264/90000\r\n"
            +"a=fmtp:"+pt
            +" packetization-mode=1;profile-level-id="
            +mProfileLevelId+"\r\n";


}
