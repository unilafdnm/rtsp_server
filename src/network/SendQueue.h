#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>
#include<sys/uio.h>

#include "Rtp.h"

struct SendItem{

    bool isRtp() const noexcept;
    size_t totalSize() const noexcept;
    size_t remaining() const noexcept;

    size_t buildIov(struct iovec* iov,size_t maxBytes) const noexcept;

    std::array<uint8_t,4> header{};
    
    RtpPacketPtr packet;
    std::vector<uint8_t> buffer;

    size_t offset = 0;
};





class SendQueue{

public:
    size_t buildIov(struct iovec* iov,size_t maxIov,size_t maxBytes) const noexcept;


    bool empty() const noexcept;

    size_t readableBytes()const noexcept;

    void append(const void* data,size_t size);

    void appendRtp(uint8_t channel,const RtpPacketPtr& packet);

    void retrieve(size_t size);

    const SendItem& front()const;

private:
    std::deque<SendItem> mQueue;
    size_t mPendingBytes = 0;

};