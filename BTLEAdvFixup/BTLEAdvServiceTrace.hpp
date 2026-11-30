// SPDX-License-Identifier: GPL-3.0-only
// Only reads already-validated sharingd pages. Never writes process/page data.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
namespace BTLEAdv {
static constexpr const char kSharingdPath[]="/usr/libexec/sharingd";
struct ServicePageTrace {
    uint64_t epochs=0,pages=0,validated=0,unverified=0,lastNs=0;
    uint64_t uuidFirstNs=0,caveFirstNs=0,keyFirstNs=0,outerFirstNs=0,approvedFirstNs=0;
    uint64_t tailFirstNs=0;
    uint32_t offsetModes=0;
    bool uuid=false,caveZero=false,keyEntry=false,outer=false,approved=false,tailZero=false;
};
static inline bool isSharingdPath(const char*path,size_t length){
    return path&&length==sizeof(kSharingdPath)-1&&memcmp(path,kSharingdPath,length)==0;
}
static inline void newServiceFileEpoch(ServicePageTrace&s){
    const auto epochs=s.epochs+1;s={};s.epochs=epochs;
}
static inline bool serviceWindow(const uint8_t*data,size_t size,uint64_t offset,uint64_t target,
                                 const uint8_t*expected,size_t length){
    if(target<offset)return false;
    const uint64_t relative=target-offset;
    if(relative>size||length>size-static_cast<size_t>(relative))return false;
    if(expected)return memcmp(data+relative,expected,length)==0;
    for(size_t i=0;i<length;++i)if(data[relative+i])return false;
    return true;
}
static inline void recordServicePage(ServicePageTrace&s,const uint8_t*data,size_t size,
                                     uint64_t offset,bool valid,uint64_t now){
    ++s.pages;if(now>s.lastNs)s.lastNs=now;
    if(!valid||!data||size!=4096||(offset&4095)){++s.unverified;return;}
    ++s.validated;
    // Mach-O metadata and tiny call/prologue anchors; no proprietary code pages.
    static constexpr uint8_t uuidRecord[]={0x1b,0,0,0,24,0,0,0,0x2d,0x79,0xdb,0xe0,0x3e,0x36,0x33,0x9e,0x8a,0xed,0,0xf9,0x56,0x67,0xb1,0x7d};
    static constexpr uint8_t outer[]={0xe8,0x7d,0xf3,0x07,0x00};
    static constexpr uint8_t approved[]={0xe8,0xf8,0x57,0x07,0x00};
    static constexpr uint8_t entry[]={0x55,0x48,0x89,0xe5,0x41,0x57};
    for(unsigned mode=0;mode<2;++mode){
        const uint64_t base=mode?0:0x4000; // measured vnode-absolute vs slice-relative offset
        bool matched=false;
        if(serviceWindow(data,size,offset,base+0x1130,uuidRecord,sizeof(uuidRecord))){if(!s.uuid)s.uuidFirstNs=now;s.uuid=true;s.offsetModes|=1U<<mode;matched=true;}
        if(!(s.offsetModes&(1U<<mode)))continue; // only the UUID-confirmed offset interpretation
        if(serviceWindow(data,size,offset,base+0x3ce0,nullptr,496)){if(!s.caveZero)s.caveFirstNs=now;s.caveZero=true;matched=true;}
        // Read-only viability check for a future layout, not payload publication.
        // A zero tail observed after the helper entry is not startup readiness.
        if(serviceWindow(data,size,offset,base+0x7698d0,nullptr,496)){if(!s.tailZero)s.tailFirstNs=now;s.tailZero=true;matched=true;}
        if(serviceWindow(data,size,offset,base+0x41fbde,outer,sizeof(outer))){if(!s.outer)s.outerFirstNs=now;s.outer=true;matched=true;}
        if(serviceWindow(data,size,offset,base+0x429763,approved,sizeof(approved))){if(!s.approved)s.approvedFirstNs=now;s.approved=true;matched=true;}
        if(serviceWindow(data,size,offset,base+0x49ef60,entry,sizeof(entry))){if(!s.keyEntry)s.keyFirstNs=now;s.keyEntry=true;matched=true;}
        if(matched)s.offsetModes|=1U<<mode;
    }
}
}
