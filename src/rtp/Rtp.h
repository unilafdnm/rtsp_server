#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include<memory>


class RtpPacket{

public:


    static constexpr size_t HEADER_SIZE=12;
    static constexpr size_t MAX_PAYLOAD_SIZE=1400;

    bool setHeader(uint8_t payloadType,bool marker,uint16_t seq,uint32_t timestamp,uint32_t ssrc);

    bool setPayload(const uint8_t* data,size_t size);

    const uint8_t* data()const;
    size_t size()const;


private:
    std::array<uint8_t,HEADER_SIZE+MAX_PAYLOAD_SIZE> mBuffer{0x80};
    size_t mPayloadSize=0;
};

using RtpPacketPtr = std::shared_ptr<const RtpPacket>;