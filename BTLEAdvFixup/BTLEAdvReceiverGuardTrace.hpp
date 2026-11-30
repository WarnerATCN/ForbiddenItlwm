// SPDX-License-Identifier: GPL-3.0-only
// Original rejection branches retain their targets. The short presence branch
// uses an exact MOVABS replay on its accepted path. No decision is overridden.
#pragma once
#include "BTLEAdvReceiverPrivate.hpp"
namespace BTLEAdv {
struct ReceiverGuardSite { uint16_t offset; uint8_t length,before[16],after[16]; };
template<class Read,class Write,class Protect,class IsRX>
PrivateResult installReceiverGuardTrace(uint64_t base,PrivateScratch&s,
        const uint8_t*payload,size_t size,const ReceiverGuardSite*sites,size_t count,
        Read read,Write write,Protect protect,IsRX rx) {
    constexpr size_t at=0xd00,capacity=0x300;
    if(!base||base>UINT64_MAX-0x76a000||!payload||!size||size>capacity||!sites||count!=5)
        return PrivateResult::Rejected;
    const uint64_t a=base+0x769000,b=base+0x417000;
    if((a&4095)||(b&4095)||!rx(a)||!rx(b))return PrivateResult::Rejected;
    for(size_t i=0;i<count;++i) {
        if(!sites[i].length||sites[i].length>16||sites[i].offset>4096-sites[i].length)return PrivateResult::Rejected;
        for(size_t j=0;j<i;++j)
            if(sites[i].offset<sites[j].offset+sites[j].length&&sites[j].offset<sites[i].offset+sites[i].length)
                return PrivateResult::Rejected;
    }
    if(read(a,s.payload,4096)||read(b,s.entry,4096))return PrivateResult::ReadError;
    bool zero=true,installed=!memcmp(s.payload+at,payload,size),original=true;
    for(size_t i=0;i<capacity;++i)zero&=s.payload[at+i]==0;
    for(size_t i=size;i<capacity;++i)installed&=s.payload[at+i]==0;
    for(size_t i=0;i<count;++i) {
        installed&=!memcmp(s.entry+sites[i].offset,sites[i].after,sites[i].length);
        original&=!memcmp(s.entry+sites[i].offset,sites[i].before,sites[i].length);
    }
    if(installed)return PrivateResult::AlreadyInstalled;
    if(!zero||!original)return PrivateResult::Rejected;
    auto unchanged=[&](uint64_t address,const uint8_t*before){
        return rx(address)&&!read(address,s.check,4096)&&!memcmp(s.check,before,4096);
    };
    auto restore=[&](uint64_t address,const uint8_t*before){
        if(unchanged(address,before))return true;
        return !protect(address,19)&&!write(address,before,4096)&&!protect(address,5)&&unchanged(address,before);
    };
    auto rollback=[&](){
        const bool guardOK=restore(b,s.entry),payloadOK=restore(a,s.payload);
        return guardOK&&payloadOK?PrivateResult::RolledBack:PrivateResult::Fatal;
    };
    auto payloadMatches=[&](){
        if(!rx(a)||read(a,s.check,4096))return false;
        for(size_t i=0;i<4096;++i)
            if(s.check[i]!=(i>=at&&i-at<size?payload[i-at]:s.payload[i]))return false;
        return true;
    };
    auto guardMatches=[&](){
        if(!rx(b)||read(b,s.check,4096))return false;
        for(size_t i=0;i<4096;++i) {
            uint8_t expected=s.entry[i];
            for(size_t j=0;j<count;++j)
                if(i>=sites[j].offset&&i-sites[j].offset<sites[j].length)expected=sites[j].after[i-sites[j].offset];
            if(s.check[i]!=expected)return false;
        }
        return true;
    };
    if(protect(a,19))return unchanged(a,s.payload)&&unchanged(b,s.entry)?PrivateResult::ProtectionRefused:rollback();
    if(write(a+at,payload,size)||protect(a,5)||!payloadMatches())return rollback();
    if(protect(b,19))return rollback();
    for(size_t i=0;i<count;++i)
        if(write(b+sites[i].offset,sites[i].after,sites[i].length))return rollback();
    if(protect(b,5)||!guardMatches())return rollback();
    return PrivateResult::Installed;
}
}
