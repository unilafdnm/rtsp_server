#include "Rtcp.h"

#include <cassert>
#include <cstring>
#include <iostream>

int main()
{
    assert(
        rtcp::unixMsToNtp(0) ==
        0x83AA7E8000000000ULL
    );

    assert(
        rtcp::unixMsToNtp(1500) ==
        0x83AA7E8180000000ULL
    );

    assert(
        rtcp::rtpTimestampAfter(
            900000, 500, 90000
        ) == 945000
    );

    assert(
        rtcp::rtpTimestampAfter(
            441000, 500, 44100
        ) == 463050
    );

    // RTP Timestamp 回绕
    assert(
        rtcp::rtpTimestampAfter(
            0xFFFFFF00u, 1000, 90000
        ) == 89744
    );

    std::cout
        << "[PASS] NTP and RTP clock conversion\n";

    RtcpPacket packet;

    assert(packet.setSenderReport(
        0x12345678,
        0x0102030405060708ULL,
        90000,
        100,
        10000
    ));

    assert(packet.appendSdesCname("test"));

    const uint8_t expected[] = {
        // Sender Report
        0x80, 0xC8, 0, 6,
        0x12, 0x34, 0x56, 0x78,

        1, 2, 3, 4,
        5, 6, 7, 8,

        0, 1, 0x5F, 0x90,

        0, 0, 0, 0x64,

        0, 0, 0x27, 0x10,

        // SDES
        0x81, 0xCA, 0, 3,

        0x12, 0x34, 0x56, 0x78,

        1, 4, 't', 'e',
        's', 't', 0, 0
    };

    assert(packet.size() == sizeof(expected));

    assert(std::memcmp(
        packet.data(),
        expected,
        sizeof(expected)
    ) == 0);

    assert(!packet.appendSdesCname("again"));

    std::cout
        << "[PASS] compound SR + SDES\n";

    assert(packet.setSenderReport(
        1, 0, 0, 0, 0
    ));

    assert(!packet.appendSdesCname(""));

    assert(!packet.appendSdesCname(
        std::string(256, 'x')
    ));

    assert(packet.appendSdesCname(
        std::string(255, 'x')
    ));

    assert(packet.size() == RtcpPacket::MAX_SIZE);

    std::cout
        << "[PASS] CNAME length boundary\n";
}