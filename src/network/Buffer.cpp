#include"Buffer.h"

#include<sys/socket.h>
#include<unistd.h>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <new>
#include<cerrno>

const int Buffer::initialiSize = 1024;
const char* Buffer::KCRLF = "\r\n";


Buffer::Buffer()
    :mBufferSize(initialiSize),mReadIndex(0),mWriteIndexl(0)
{
    mBuffer=static_cast<char*>(malloc(mBufferSize));

    if(!mBuffer){
        throw std::bad_alloc();
    }

}
Buffer::~Buffer(){

    free(mBuffer);

}

int Buffer::readableBytes()const{
    return mWriteIndexl-mReadIndex;
}
int Buffer::writeableBytes()const{
    return mBufferSize-mWriteIndexl;
}
int Buffer::prependableBytes()const{
    return mReadIndex;
}

char* Buffer::peek(){
    return begin()+mReadIndex;
}
const char* Buffer::peek()const{
    return begin()+mReadIndex;
}

const char* Buffer::findCRLF()const{

    auto result=std::search(peek(),beginWrite(),KCRLF,KCRLF+2);

    return result == beginWrite() ? nullptr : result;

}
const char* Buffer::findCRLF(const char* start)const{

    auto result=std::search(start,beginWrite(),KCRLF,KCRLF+2);

    return result == beginWrite() ? nullptr : result;
}
const char* Buffer::findLastCrlf()const{

    auto result=std::find_end(peek(),beginWrite(),KCRLF,KCRLF+2);

    return result == beginWrite() ? nullptr : result;
}



void Buffer::retrieveReadZero(){

    mReadIndex=0;

}
void Buffer::retrieve(int len){

    if(len<readableBytes()){
        mReadIndex+=len;
    }else{
        retrieveAll();
    }

}
void Buffer::retrieveUntil(const char* end){

    retrieve(static_cast<int>(end -peek()));

}
void Buffer::retrieveAll(){

    mReadIndex=0;
    mWriteIndexl=0;

}

char* Buffer::beginWrite(){
    return begin()+mWriteIndexl;
}
const char* Buffer::beginWrite()const{
    return begin()+mWriteIndexl;
}

void Buffer::unwrite(int len){
    mWriteIndexl-=len;
}
void Buffer::ensureWriteableBytes(int len){
    if(writeableBytes() < len){
        makeSpace(len);
    }
}
void Buffer::makeSpace(int len){

    int readable = readableBytes();

    if(len < 0 || len > std::numeric_limits<int>::max() - readable){
        throw std::length_error("buffer size overflow");
    }

    //压缩未压缩的数据
    if(mReadIndex > 0){
        std::memmove(begin(),peek(),readable);
        mReadIndex=0;
        mWriteIndexl = readable;
    }

    if(writeableBytes() >= len){
        return;
    }

    int newSize = readable + len;

    char* newBuffer=static_cast<char*>(std::realloc(mBuffer,newSize));

    if(!newBuffer){
        throw std::bad_alloc();
    }

    mBuffer = newBuffer;
    mBufferSize = newSize;

}

void Buffer::append(const char* data,int len){

    ensureWriteableBytes(len);

    std::copy(data,data+len,beginWrite());

    mWriteIndexl+=len;
}
void Buffer::append(const void* data,int len){

   append(static_cast<const char*>(data), len);
}

void Buffer::appendTwo(const void* first,int firstLen,const void* second,int secondLen){

    if(firstLen <0 || secondLen < 0 || (firstLen > 0 && !first) || (secondLen > 0 && !second)
    || firstLen > std::numeric_limits<int>::max() - secondLen){
        throw std::invalid_argument("invalid buffer segment");    
    }

    const int total=firstLen + secondLen;

    ensureWriteableBytes(total);

    char* dst = beginWrite();

    if(firstLen > 0){
        std::memcpy(dst,first,firstLen);
    }

    if(secondLen > 0){
        std::memcpy(dst + firstLen ,second,secondLen);
    }

    mWriteIndexl +=total;

}


char* Buffer::begin(){
    return mBuffer;
}
const char* Buffer::begin()const{
    return mBuffer;
}


int Buffer::read(int fd,int maxBytes){

    if(maxBytes <= 0){
        errno = ENOBUFS;
        return -1;
    }

    char extrabuf[65536];

    int capacity = std::min(maxBytes,static_cast<int>(sizeof(extrabuf)));


    ssize_t n=::recv(fd,extrabuf,capacity,0);

    if(n <=0){
        return static_cast<int>(n);
    }

    append(extrabuf,static_cast<int>(n));

    return static_cast<int>(n);


}
int Buffer::write(int fd){
    return static_cast<int>(::write(fd,peek(),readableBytes()));
}