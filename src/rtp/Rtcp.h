#pragma once

#include<array>
#include<cstdint>
#include<cstddef>
#include<string>

namespace rtcp{

    uint64_t unixMsToNtp(uint64_t unixMs);

    uint32_t rtpTimestampAfter(uint32_t base,uint64_t elapsedMs,uint64_t clockRate);

}

class RtcpPacket{

public:
    static constexpr size_t SR_SIZE=28;
    static constexpr size_t MAX_SIZE=SR_SIZE+268;

    bool setSenderReport(uint32_t ssrc,uint64_t ntpTimestamp,uint32_t rtpTimestamp,uint32_t packetCount,uint32_t octetCount);

    bool appendSdesCname(const std::string& cname);

    const uint8_t* data()const;

    size_t size()const;

private:
    std::array<uint8_t,SR_SIZE> mBuffer{};
    size_t mSize=0;

};