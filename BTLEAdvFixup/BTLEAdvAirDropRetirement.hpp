// SPDX-License-Identifier: GPL-3.0-only
// Offline-only compatibility research. This builder never sends HCI commands,
// changes an address, edits the replacement advertisement, or overrides eligibility.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
namespace BTLEAdv {
constexpr size_t kRetirementMaxData=251;
enum class RetirementDataResult:uint8_t { Ready,NoAirDrop,Unsupported,Invalid,Capacity };
struct RetirementData { uint8_t bytes[kRetirementMaxData];size_t length; };
// Produce an old-identity *withdrawal*: remove precisely one supported Apple
// Continuity AirDrop block from a complete AD list, preserving every other AD /
// Continuity block. The caller's data and output remain untouched on refusal.
// This does not decide whether a withdrawal is supported/appropriate on hardware.
inline RetirementDataResult buildAirDropRetirement(const uint8_t*data,size_t length,
                                                   uint8_t*out,size_t capacity,size_t&written){
    if(!data||!out||!length||length>kRetirementMaxData)return RetirementDataResult::Invalid;
    RetirementData result{};unsigned removed=0;
    for(size_t at=0;at<length;){
        const size_t count=data[at];
        if(!count){
            for(size_t i=at;i<length;++i)if(data[i])return RetirementDataResult::Invalid;
            memcpy(result.bytes+result.length,data+at,length-at);result.length+=length-at;break;
        }
        if(count>length-at-1)return RetirementDataResult::Invalid;
        const size_t end=at+1+count;
        if(count>=3&&data[at+1]==0xff&&data[at+2]==0x4c&&data[at+3]==0){
            const size_t before=result.length;
            result.bytes[result.length++]=0;result.bytes[result.length++]=0xff;
            result.bytes[result.length++]=0x4c;result.bytes[result.length++]=0;
            for(size_t pos=at+4;pos<end;){
                if(end-pos<2)return RetirementDataResult::Invalid;
                const size_t n=data[pos+1];
                if(n>end-pos-2)return RetirementDataResult::Invalid;
                if(data[pos]==5){
                    if(n!=18)return RetirementDataResult::Unsupported;
                    if(++removed!=1)return RetirementDataResult::Unsupported;
                }else{memcpy(result.bytes+result.length,data+pos,n+2);result.length+=n+2;}
                pos+=n+2;
            }
            // Keep the SOURCE Apple company envelope when its last subtype
            // was removed:03 ff4c00, with no fabricated subtype/auth fields.
            // This makes field absence visible to an Apple manufacturer parser;
            // actual receiver retirement still requires hardware verification.
            result.bytes[before]=uint8_t(result.length-before-1);
        }else{memcpy(result.bytes+result.length,data+at,count+1);result.length+=count+1;}
        at=end;
    }
    if(!removed)return RetirementDataResult::NoAirDrop;
    if(result.length>capacity)return RetirementDataResult::Capacity;
    // Separate scratch supports an aliasing output without corrupting validation.
    memcpy(out,result.bytes,result.length);written=result.length;
    return RetirementDataResult::Ready;
}
}
