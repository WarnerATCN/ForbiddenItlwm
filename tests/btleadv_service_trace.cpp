// SPDX-License-Identifier: GPL-3.0-only
#include "../BTLEAdvFixup/BTLEAdvServiceTrace.hpp"
#include <array>
#include <cassert>
#include <cstdio>
using Page=std::array<uint8_t,4096>;
static Page page(){Page p;p.fill(0xa5);return p;}
static void scenario(uint64_t base,unsigned expectedMode){
    using namespace BTLEAdv;
    ServicePageTrace s;newServiceFileEpoch(s);
    Page cave=page();for(unsigned i=0xce0;i<0xed0;++i)cave[i]=0;
    recordServicePage(s,cave.data(),4096,base+0x3000,true,1);
    assert(!s.caveZero&&!s.offsetModes); // unconfirmed padding cannot certify a layout
    Page tail=page();for(unsigned i=0x8d0;i<0xac0;++i)tail[i]=0;
    recordServicePage(s,tail.data(),4096,base+0x769000,true,1);
    assert(!s.tailZero&&!s.tailFirstNs);
    Page header=page();const uint8_t uuid[]={0x1b,0,0,0,24,0,0,0,0x2d,0x79,0xdb,0xe0,0x3e,0x36,0x33,0x9e,0x8a,0xed,0,0xf9,0x56,0x67,0xb1,0x7d};
    memcpy(header.data()+0x130,uuid,sizeof(uuid));const Page unchanged=header;
    recordServicePage(s,header.data(),4096,base+0x1000,false,2);assert(!s.uuid&&s.unverified==1);
    recordServicePage(s,header.data(),4096,base+0x1000,true,3);assert(s.uuid&&s.offsetModes==expectedMode&&s.uuidFirstNs==3);
    assert(header==unchanged);
    recordServicePage(s,cave.data(),4096,base+0x3000,true,4);assert(s.caveZero&&s.caveFirstNs==4);
    const Page originalTail=tail;
    recordServicePage(s,tail.data(),4096,base+0x769000,false,4);assert(!s.tailZero);
    tail[0xabf]=1;recordServicePage(s,tail.data(),4096,base+0x769000,true,4);assert(!s.tailZero);
    tail[0xabf]=0;recordServicePage(s,tail.data(),4096,base+0x769000,true,4);
    assert(s.tailZero&&s.tailFirstNs==4&&tail==originalTail);
    Page entry=page();const uint8_t prologue[]={0x55,0x48,0x89,0xe5,0x41,0x57};memcpy(entry.data()+0xf60,prologue,6);
    recordServicePage(s,entry.data(),4096,base+0x49e000,true,5);assert(s.keyEntry);
    Page outer=page();const uint8_t call[]={0xe8,0x7d,0xf3,7,0};memcpy(outer.data()+0xbde,call,5);
    recordServicePage(s,outer.data(),4096,base+0x41f000,true,6);assert(s.outer);
    Page approved=page();const uint8_t insert[]={0xe8,0xf8,0x57,7,0};memcpy(approved.data()+0x763,insert,5);
    approved[0x764]^=1;recordServicePage(s,approved.data(),4096,base+0x429000,true,7);assert(!s.approved);
    approved[0x764]^=1;recordServicePage(s,approved.data(),4096,base+0x429000,true,8);assert(s.approved);
    recordServicePage(s,nullptr,4096,base+0x1000,true,1);assert(s.lastNs==8&&s.unverified==3);
    newServiceFileEpoch(s);assert(s.epochs==2&&!s.uuid&&!s.caveZero&&!s.outer&&!s.approved&&!s.keyEntry&&!s.offsetModes);
    assert(!s.tailZero&&!s.tailFirstNs);
}
int main(){
    using namespace BTLEAdv;
    assert(isSharingdPath(kSharingdPath,sizeof(kSharingdPath)-1));
    assert(!isSharingdPath(nullptr,sizeof(kSharingdPath)-1));
    assert(!isSharingdPath(kSharingdPath,sizeof(kSharingdPath)-2));
    assert(!isSharingdPath("/usr/libexec/sharingd-extra",27));
    scenario(0x4000,1);scenario(0,2);
    puts("service page observer: both offset modes, UUID gating, exact anchors, validation failures, immutable inputs and epoch reset passed");
}
