#include"SendQueue.h"

#include<utility>


bool SendItem::isRtp() const noexcept{

    return packet != nullptr;

}
size_t SendItem::totalSize() const noexcept{

    if(isRtp()){
        return header.size() + packet->size();
    }else{
        return buffer.size();
    }

}
size_t SendItem::remaining() const noexcept{

    return totalSize() - offset;

}


bool SendQueue::empty() const noexcept{

    return mQueue.empty();

}

size_t SendQueue::readableBytes()const noexcept{

    return mPendingBytes;

}

void SendQueue::append(const void* data,size_t size){

    if(!data || size == 0){
        return;
    }

    SendItem item;

    const auto* ptr = static_cast<const uint8_t*>(data);


    item.buffer.assign(ptr,ptr+size);
    item.offset = 0;

    mQueue.push_back(std::move(item));

    mPendingBytes += size;

}

const SendItem& SendQueue::front()const{

    return mQueue.front();

}
void SendQueue::appendRtp(uint8_t channel,const RtpPacketPtr& packet){

    if(!packet || packet->size() < RtpPacket::HEADER_SIZE || packet->size() > 0xffff){
        return;
    }

    size_t size = packet->size();
    SendItem item;

    item.header={0x24,channel,static_cast<uint8_t>(size >> 8),static_cast<uint8_t>(size)};
    item.packet = packet;

    mQueue.push_back(std::move(item));

    mPendingBytes += 4 + size;
}

void SendQueue::retrieve(size_t size){

    if(size > mPendingBytes){
        return;
    }


    while(size > 0){

        auto& item = mQueue.front();
        size_t remaining = item.remaining();

        if(size >= remaining){
            size -=remaining;
            mPendingBytes -= remaining;
            mQueue.pop_front();
        }else{

            item.offset += size;
            mPendingBytes -= size;
            break;

        }

    }


}

