#include "AACFileSink.h"

#include <array>
#include <cstring>
#include <cstdio>
#include <stdexcept>

namespace {

constexpr int AAC_SAMPLE_RATES[] = {
    96000, 88200, 64000, 48000,
    44100, 32000, 24000, 22050,
    16000, 12000, 11025, 8000,
    7350
};

}

AACFileSink::AACFileSink(UsageEnvironment* env,AACFileMediaSource* source,uint8_t payloadType)
    :RtpSink(env,source,payloadType),mSampleRate(source->getSampleRate()),mChannles(source->getChannels())
    ,mAudioObjectType(source->getAudioObjectType())
{
    if(mAudioObjectType != 2 || mSampleRate <=0 || mSampleRate > 48000 || mChannles <1 
            || mChannles >2)
    {
        throw std::invalid_argument("unsupported AAC configuration");
    }

}

void AACFileSink::handleFrame(const AVFrame& frame){

    constexpr size_t ADTS_HEADER_SIZE=7;
    constexpr size_t AU_HEADER_SIZE=4;
    constexpr size_t MAX_PAYLOAD_SIZE=RtpPacket::MAX_PAYLOAD_SIZE;

    //1.检查ADTS帧长度

    if(frame.mFrameSize <= ADTS_HEADER_SIZE || frame.mFrameSize > frame.mBuffer.size()){
        throw std::runtime_error("Invalid AAC frame size");
    }

    //2.去掉ADTS Header
    const uint8_t* data=frame.mBuffer.data() + ADTS_HEADER_SIZE;

    size_t size=frame.mFrameSize-ADTS_HEADER_SIZE;

    //当前采用一个AAC AU 对应一个RTP包

    if(size > 0x1FFFF || size > MAX_PAYLOAD_SIZE-AU_HEADER_SIZE){
        throw std::runtime_error("AAC AU too large");
    }

    std::array<uint8_t,MAX_PAYLOAD_SIZE> payload;

    //3.AU-Headers-Length=16bits
    payload[0]=0x00;
    payload[1]=0x10;

    payload[2]=static_cast<uint8_t>(size>>5) & 0xff;
    payload[3]=static_cast<uint8_t>(size&0x1f)<<3;

    std::memcpy(payload.data() + AU_HEADER_SIZE,data,size);

    if(!sendPacket(payload.data(),size+AU_HEADER_SIZE,true)){
        throw std::runtime_error("send AAC RTP failed");
    }
    //推进RTP时间戳
    mTimestamp+=1024;
}

std::string AACFileSink::getMediaDescription(uint16_t port)const{

    return "m=audio "+std::to_string(port)+" RTP/AVP "+std::to_string(getPayloadType())+"\r\n";

}

std::string AACFileSink::getAttribute()const{

    int index=-1;

    for(int i=0;i<13;i++){
        if(AAC_SAMPLE_RATES[i] == mSampleRate){
            index =i;
            break;
        }
    }

    if(index < 0){
        return "";
    }

    //构造AudioSpecifiConfig
    uint16_t config=(mAudioObjectType<<11)|(index<<7)|(mChannles<<3);

    char configStr[5];

    std::snprintf(configStr,sizeof(configStr),"%04X",static_cast<unsigned int>(config));

    std::string pt=std::to_string(getPayloadType());

        return "a=rtpmap:" + pt +
           " MPEG4-GENERIC/" +
           std::to_string(mSampleRate) + "/" +
           std::to_string(mChannles) + "\r\n" +

           "a=fmtp:" + pt +
           " streamtype=5;"
           "profile-level-id=41;"
           "mode=AAC-hbr;"
           "config=" + configStr +
           ";sizeLength=13;"
           "indexLength=3;"
           "indexDeltaLength=3;"
           "constantDuration=1024\r\n";

}