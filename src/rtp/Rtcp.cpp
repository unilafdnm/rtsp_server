#include "Rtcp.h"

#include <arpa/inet.h>
#include <cstring>
#include<string>


namespace{

    void write32(uint8_t* data,uint32_t value){

        uint32_t netValue=htonl(value);

        std::memcpy(data,&netValue,sizeof(netValue));


    }
}


uint64_t rtcp::unixMsToNtp(uint64_t unixMs){

    uint32_t seconds=static_cast<uint32_t>(unixMs/1000 + 2208988800ULL);

    uint64_t fraction=(unixMs%1000)*(1ULL << 32)/1000;

    return (static_cast<uint64_t>(seconds)<<32) | fraction;
    
}

uint32_t rtcp::rtpTimestampAfter(uint32_t base,uint64_t elapsedMs,uint64_t clockRate){
    
    uint64_t ticks =(elapsedMs / 1000) * clockRate +(elapsedMs % 1000) * clockRate / 1000;

    return base + static_cast<uint32_t>(ticks);

}

bool RtcpPacket::setSenderReport(uint32_t ssrc,uint64_t ntpTimestamp,uint32_t rtpTimestamp,uint32_t packetCount,uint32_t octetCount){

    //Version=2,padding=0,Reception Report Count=0
    mBuffer[0]=0x80;

    //packet type=sender report
    mBuffer[1]=200;

    //length=28/4-1=6
    mBuffer[2]=0x00;
    mBuffer[3]=0x06;

    //sender SSRC
    write32(mBuffer.data()+4,ssrc);

    //NTP Timestamp高32位

    write32(mBuffer.data()+8,static_cast<uint32_t>(ntpTimestamp>>32));

    //NTP Timestamp低32位
    write32(mBuffer.data()+12,static_cast<uint32_t>(ntpTimestamp));
    // RTP Timestamp
    write32(mBuffer.data() + 16,rtpTimestamp);
    // Sender Packet Count
    write32(mBuffer.data()+20,packetCount);
    // Sender Octet Count
    write32(mBuffer.data()+24,octetCount);

    mSize=SR_SIZE;

    return true;

}

bool RtcpPacket::appendSdesCname(const std::string& cname){

    if(mSize != SR_SIZE || cname.empty() || cname.size() > 255){
        return false;
    }

    //计算SDES长度，按照四字节对齐
    size_t size=(11 + cname.size() +3) & ~size_t(3);
    uint8_t* p=mBuffer.data() + mSize;

    std::fill_n(p,size,uint8_t(0));
   
    // Version = 2
    // Padding = 0
    // Source Count = 1
    p[0] = 0x81;

    //Packet Type=SDES
    p[1]=202;

    uint16_t length=static_cast<uint16_t>(size/4 -1);

    p[2]=static_cast<uint8_t>(length>>8);
    p[3]=static_cast<uint8_t>(length);

    // SDES SSRC 与前面的 SR 保持一致
    std::memcpy(
        p + 4,
        mBuffer.data() + 4,
        4
    );

    p[8]=1;
    p[9]=static_cast<uint8_t>(cname.size());

    std::memcpy(p+10,cname.data(),cname.size());
    mSize+=size;

    return true;

}

const uint8_t* RtcpPacket::data() const
{
    return mBuffer.data();
}

size_t RtcpPacket::size() const
{
    return mSize;
}