// SPDX-License-Identifier: GPL-3.0-only
// Read-operation metadata only; never examines or changes a caller's buffer.
#pragma once
#include <stdint.h>
#include <stddef.h>
namespace BTLEAdv {
struct ServiceReadTrace {
    uint64_t calls=0,kernelReads=0,userReads=0,errors=0,invalid=0;
    uint64_t headerOverlap=0,kernelPayloadCovered=0,userPayloadCovered=0;
    uint64_t requestedBytes=0,completedBytes=0,lastOffset=0,lastRequested=0,lastCompleted=0,lastNs=0;
    uint32_t lastFlags=0,flagsSeen=0,lastVectors=0;
};
inline bool readRangeOverlaps(uint64_t off,uint64_t length,uint64_t start,uint64_t size){
    if(!length||!size||length>UINT64_MAX-off||size>UINT64_MAX-start)return false;
    return off<start+size&&start<off+length;
}
inline void recordServiceRead(ServiceReadTrace&s,int64_t offset,int64_t before,int64_t after,
                              bool kernel,bool reading,int vectors,uint32_t flags,int error,uint64_t now){
    ++s.calls;if(error)++s.errors;s.lastFlags=flags;s.flagsSeen|=flags;
    s.lastVectors=vectors>0?uint32_t(vectors):0;if(now>s.lastNs)s.lastNs=now;
    if(!reading||offset<0||before<0||after<0||after>before||vectors<0){++s.invalid;return;}
    const uint64_t n=uint64_t(before-after),off=uint64_t(offset);
    if(n>UINT64_MAX-off){++s.invalid;return;}
    kernel?++s.kernelReads:++s.userReads;
    s.lastOffset=off;s.lastRequested=uint64_t(before);s.lastCompleted=n;
    s.requestedBytes+=uint64_t(before);s.completedBytes+=n;
    if(readRangeOverlaps(off,n,0x4000,0x4000))++s.headerOverlap;
    // Vnode READ offsets are absolute. The old payload occupied file bytes
    // 0x7ce0..0x7e9b; this observes coverage only, with the writer disabled.
    if(n&&off<=0x7ce0&&n>=0x7e9c-off){
        if(kernel)++s.kernelPayloadCovered;else ++s.userPayloadCovered;
    }
}
}
