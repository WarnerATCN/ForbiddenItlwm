// SPDX-License-Identifier: GPL-3.0-only
// Experimental carrier from THIS controller's original OS advertising data.
// Never derives or invents authentication, flags, addresses or account hashes.
#pragma once
#include "BTLEAdvAirDropRetirement.hpp"
namespace BTLEAdv {
struct RetirementCarrier { uint8_t block[10]{};uint64_t capturedNs{};uint8_t length{}; };
// AirPlay Target type09 consists of capability/IPv4/port bytes. Copy a complete
// original block; do not copy NearbyInfo authentication fields from another set.
inline bool captureRetirementCarrier(const uint8_t*data,size_t length,uint64_t now,RetirementCarrier&out){
    if(!data||!length||length>kRetirementMaxData)return false;
    RetirementCarrier candidate{};unsigned matches=0;bool airDrop=false;
    for(size_t at=0;at<length;){
        size_t count=data[at];if(!count){for(size_t i=at;i<length;++i)if(data[i])return false;break;}
        if(count>length-at-1)return false;size_t end=at+count+1;
        if(count>=3&&data[at+1]==0xff&&data[at+2]==0x4c&&data[at+3]==0){
            for(size_t sub=at+4;sub<end;){
                if(end-sub<2)return false;size_t n=data[sub+1];if(n>end-sub-2)return false;
                if(data[sub]==5)airDrop=true;
                if(data[sub]==9){if(n!=8||++matches!=1)return false;memcpy(candidate.block,data+sub,10);candidate.length=10;}
                sub+=n+2;
            }
        }
        at=end;
    }
    if(airDrop||matches!=1)return false;
    candidate.capturedNs=now;out=candidate;return true;
}
// Retain the retiring packet's own AD fields and Apple manufacturer envelope,
// replace its AirDrop subtype with exact source-owned type09 bytes, and preserve
// all unsupported/refusal paths. This builder sends nothing.
inline RetirementDataResult buildRetirementWithCarrier(const uint8_t*data,size_t length,
    const RetirementCarrier&carrier,uint8_t*out,size_t capacity,size_t&written){
    if(carrier.length!=10||carrier.block[0]!=9||carrier.block[1]!=8)return RetirementDataResult::Unsupported;
    RetirementData removed{};size_t n=0;
    auto status=buildAirDropRetirement(data,length,removed.bytes,sizeof(removed.bytes),n);
    if(status!=RetirementDataResult::Ready)return status;
    RetirementData result{};bool inserted=false;
    for(size_t at=0;at<n;){
        size_t count=removed.bytes[at];
        if(!count){for(size_t i=at;i<n;++i)if(removed.bytes[i])return RetirementDataResult::Invalid;break;}
        if(count>n-at-1)return RetirementDataResult::Invalid;const size_t end=at+count+1;
        bool apple=count>=3&&removed.bytes[at+1]==0xff&&removed.bytes[at+2]==0x4c&&removed.bytes[at+3]==0;
        if(result.length+count+1+(apple?carrier.length:0)>sizeof result.bytes)return RetirementDataResult::Capacity;
        if(apple){
            if(inserted||count+carrier.length>255)return RetirementDataResult::Unsupported;
            // Existing type09 in the retiring packet would be ambiguous.
            for(size_t sub=at+4;sub<end;){if(end-sub<2||removed.bytes[sub+1]>end-sub-2)return RetirementDataResult::Invalid;if(removed.bytes[sub]==9)return RetirementDataResult::Unsupported;sub+=2+removed.bytes[sub+1];}
            result.bytes[result.length++]=uint8_t(count+carrier.length);
            memcpy(result.bytes+result.length,removed.bytes+at+1,count);result.length+=count;
            memcpy(result.bytes+result.length,carrier.block,carrier.length);result.length+=carrier.length;inserted=true;
        }else{memcpy(result.bytes+result.length,removed.bytes+at,count+1);result.length+=count+1;}
        at=end;
    }
    if(!inserted)return RetirementDataResult::Unsupported;
    if(!out||result.length>capacity)return RetirementDataResult::Capacity;
    memcpy(out,result.bytes,result.length);written=result.length;return RetirementDataResult::Ready;
}
}
