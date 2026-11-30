// SPDX-License-Identifier: GPL-3.0-only
// Bounded startup reads only. No process writes, validation or protection changes.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
namespace BTLEAdv {
enum class StartupReadResult : uint32_t {
    HeaderRead, HeaderMismatch, UUIDRead, UUIDMismatch, TailRead, TailNotZero, Ready, Range,
    EntryRead, EntryMismatch
};
// The reader must copy from the target map using the original VM read routine.
// All destination buffers are local. Never reinterpret a target pointer locally.
template<class Read>
StartupReadResult readReceiverStartup(uint64_t base,Read read,const uint8_t*expected=nullptr,size_t expectedSize=0){
    if((expected==nullptr)!=(expectedSize==0)||expectedSize>496)return StartupReadResult::Range;
    if(!base||base>UINT64_MAX-0x769ac0)return StartupReadResult::Range;
    uint32_t header[8]{};
    if(read(base,header,sizeof(header)))return StartupReadResult::HeaderRead;
    // Exact target layout and UUID, not process name alone, gate the tail read.
    if(header[0]!=0xfeedfacf||header[1]!=0x01000007||header[3]!=2||
       header[4]!=134||header[5]!=0x3cc0)return StartupReadResult::HeaderMismatch;
    static constexpr uint8_t uuid[]={0x1b,0,0,0,24,0,0,0,0x2d,0x79,0xdb,0xe0,0x3e,0x36,0x33,0x9e,0x8a,0xed,0,0xf9,0x56,0x67,0xb1,0x7d};
    uint8_t identity[sizeof(uuid)]{};
    if(read(base+0x1130,identity,sizeof(identity)))return StartupReadResult::UUIDRead;
    if(memcmp(identity,uuid,sizeof(uuid)))return StartupReadResult::UUIDMismatch;
    uint8_t tail[496]{};
    if(read(base+0x7698d0,tail,sizeof(tail)))return StartupReadResult::TailRead;
    for(size_t i=0;i<sizeof(tail);++i)
        if(tail[i]!=(i<expectedSize?expected[i]:0))return StartupReadResult::TailNotZero;
    if(expected){
        // Repair mode confirms payload bytes before faulting/checking the helper.
        // The reader itself still writes only to these local output buffers.
        uint8_t entry[6]{};
        if(read(base+0x49ef60,entry,sizeof(entry)))return StartupReadResult::EntryRead;
        const int32_t delta=int32_t(0x7698d0)-int32_t(0x49ef60+5);
        uint8_t jump[]={0xe9,0,0,0,0,0x90};memcpy(jump+1,&delta,4);
        if(memcmp(entry,jump,sizeof(entry)))return StartupReadResult::EntryMismatch;
    }
    return StartupReadResult::Ready;
}
}
