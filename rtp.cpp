#include"rtp.h"

#include<arpa/inet.h>
#include<cstring>

bool RtpPacket::setHeader(uint8_t payloadType,bool marker,uint16_t seq,uint32_t timestamp,uint32_t ssrc){

    if(payloadType > 127){
        return false;
    }

    mBuffer[0]=0x80;
    mBuffer[1]=(marker ? 0x80 : 0)|payloadType;

    uint16_t netSeq=htons(seq);
    uint32_t netTimestamp=htonl(timestamp);
    uint32_t netSsrc=htonl(ssrc);

    std::memcpy(mBuffer.data()+2,&netSeq,sizeof(netSeq));
    std::memcpy(mBuffer.data()+4,&netTimestamp,sizeof(netTimestamp));
    std::memcpy(mBuffer.data()+8,&netSsrc,sizeof(netSsrc));

    return true;
}

bool RtpPacket::setPayload(const uint8_t* data,size_t size){

    if(size > MAX_PAYLOAD_SIZE || (size!=0 && !data)){
        return false;
    }

    if(size!=0){
        std::memmove(mBuffer.data()+HEADER_SIZE,data,size);
    }

    mPayloadSize=size;
    return true;


}

const uint8_t* RtpPacket::data()const{

    return mBuffer.data();

}
size_t RtpPacket::size()const{

    return HEADER_SIZE+mPayloadSize;

}