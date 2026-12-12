#include "Rtcp.h"

#include <arpa/inet.h>
#include <cstring>
#include<string>
#include <algorithm>

namespace{

    void write32(uint8_t* data,uint32_t value){

        uint32_t netValue=htonl(value);

        std::memcpy(data,&netValue,sizeof(netValue));


    }

    uint32_t read32(const uint8_t* p){
        return (uint32_t(p[0])<<24)|(uint32_t(p[1])<<16)
                |(uint32_t(p[2]<<8))|(uint32_t(p[3]));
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



bool rtcp::parseReceiverReports(const uint8_t* data,size_t size,std::vector<ReceiverReport>& reports){

    if(!data || size < 8 || size% 4 != 0){
        return false;
    }

    std::vector<ReceiverReport> parsed;
    size_t offset = 0;

    //遍历Compound RTCP
    while(offset < size){

        size_t remaining = size - offset;

        if(remaining < 4){
            return false;
        }

        const uint8_t* p =data+offset;

        //1.解析RTCP公共头
        if((p[0] >> 6) != 2){
            return false;
        }
        
        bool padded=(p[0] & 0x20)!=0;
        uint8_t count = p[0] & 0x1f;
        uint8_t type=p[1];
        
        size_t length=(size_t(p[2])<<8)|p[3];

        size_t packetSize=(length + 1)*4;

        if(packetSize > remaining){
            return false;
        }
        // 首个子报文必须是 SR 或 RR
        if(offset == 0 && (padded || (type!=200 && type != 201))){
            return false;
        }

        //2.处理RTCP Padding
        size_t contentSize= packetSize;

        if(padded){
            if(packetSize != remaining)
                return false;
            
            size_t pad = p[packetSize -1];
            if(pad == 0 || pad%4 !=0 || pad > packetSize - 4){
                return false;
            }
            contentSize-=pad;
        }
        // 3. 解析 SR/RR 中的 Reception Report Block
        if(type == 200 || type == 201){

            size_t blockOffset = type == 200 ? 28 :8;

            if(contentSize < blockOffset + size_t(count) * 24){
                return false;
            }

            uint32_t reporterSsrc=read32(p+4);

            for(size_t i=0;i<count;i++){
                const uint8_t* b=p+blockOffset+i*24;

                ReceiverReport report;
                report.reporterSsrc=reporterSsrc;
                report.sourceSsrc=read32(b);
                report.fractionLast=b[4];

                //解析有符号24 bit 累计丢包数
                int32_t lost=(int32_t(b[5])<<16) | (int32_t(b[6])<<8) |(b[7]);

                if(lost & 0x800000){
                    lost -=0x10000000;
                }

                report.cumulativeLost=lost;
                report.extendedHighestSeq=read32(b+8);
                report.jitter = read32(b + 12);

                report.lsr = read32(b + 16);

                report.dlsr = read32(b + 20);

                parsed.push_back(report);
            }

        }
        
        offset+=packetSize;

    }
    reports.swap(parsed);
    return true;

}
bool rtcp::calculateRttMs(uint64_t arrivalNtp,const ReceiverReport& report,double& rttMs){


    if(report.lsr == 0){
        return false;
    }

    uint32_t elapsed=ntpMiddle32(arrivalNtp) - report.lsr;
    if (elapsed >= 0x80000000u ||elapsed < report.dlsr) {
        return false;
    }

    uint32_t rtt=elapsed - report.dlsr;
    rttMs=rtt*1000.0/65536.0;
    return true;

}

uint32_t rtcp::ntpMiddle32(uint64_t ntp){
    
    return static_cast<uint32_t>(ntp>>16);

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