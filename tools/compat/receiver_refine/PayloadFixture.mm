// SPDX-License-Identifier: MIT
#import <Foundation/Foundation.h>
#import <objc/message.h>
#include "ScopedFactory.cpp"
#include <cassert>
#include <cstdio>
#include <sys/mman.h>
#include <fstream>
#include <vector>
#ifndef RECEIVER_PAYLOAD_BASE
#define RECEIVER_PAYLOAD_BASE 0x3ce0
#endif
extern "C" __attribute__((swiftcall)) ScopedKey::Pair EmbeddedFixtureData(const void*,intptr_t);
extern "C" __attribute__((swiftcall)) bool EmbeddedFixtureCheck(ScopedKey::Pair,const void*,intptr_t);
extern "C" __attribute__((swiftcall)) void EmbeddedFixtureConsume(ScopedKey::Pair);
extern "C" __attribute__((swiftcall)) ScopedKey::Pair EmbeddedFixtureBridge(void*);
@interface EmbeddedDevice:NSObject
@property(strong) id identifier;
@end
@implementation EmbeddedDevice
@end
static bool kindOfClass(void*p,void*c){return [(id)p isKindOfClass:(Class)c];}
static void *allocate(void*c){return [(Class)c alloc];}
static void releaseOwned(void*p){[(id)p release];}

extern "C" ScopedKey::Pair EmbeddedFixtureInvoke(void*,void*);
#if RECEIVER_MEMBERSHIP_TRACE
static void *traceBase;
static unsigned traceCalls=0,traceScoped=0;
static void traceLog(void*dso,void*log,unsigned char type,const char*format,const void*buffer,uint32_t size){
 assert(dso==traceBase&&log==(void*)1&&type==0&&size==12);
 assert(format==static_cast<char*>(traceBase)+0x6e04c7&&!strcmp(format,"%{public}s"));
 const auto *b=static_cast<const uint8_t*>(buffer);assert(b[0]==2&&b[1]==1&&b[2]==0x22&&b[3]==8);
 const char*message=nullptr;memcpy(&message,b+4,8);format=message;
 assert(!strcmp(format,"CodexAirDropPrivate_v1 site=outer scoped=0")||!strcmp(format,"CodexAirDropPrivate_v1 site=outer scoped=1")||
        !strcmp(format,"CodexAirDropPrivate_v1 site=eligible scoped=0")||!strcmp(format,"CodexAirDropPrivate_v1 site=eligible scoped=1"));
 ++traceCalls;if(strstr(format,"scoped=1"))++traceScoped;
}
#endif
static uint8_t originalBytes[128];
static unsigned originalCount=8, originalCalls=0;
extern "C" ScopedKey::Pair EmbeddedFixtureOriginal(){
    ++originalCalls;return EmbeddedFixtureData(originalBytes,originalCount);
}
static void put32(uint8_t*p,int32_t value){std::memcpy(p,&value,4);}
int main(int argc,char**argv){@autoreleasepool{
    assert(argc==2);
    std::ifstream f(argv[1],std::ios::binary);
    std::vector<uint8_t> payload{std::istreambuf_iterator<char>(f),{}};
    assert(!payload.empty()&&payload.size()<=1024);
    constexpr size_t total=0x900000,cave=RECEIVER_PAYLOAD_BASE;
    auto *base=static_cast<uint8_t*>(mmap(nullptr,total,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0));
    assert(base!=MAP_FAILED);std::memcpy(base+cave,payload.data(),payload.size());
#if RECEIVER_MEMBERSHIP_TRACE
    traceBase=base;void *log=(void*)1;auto fn=&traceLog;
    std::memcpy(base+0x6e04c7,"%{public}s",sizeof("%{public}s"));
    std::memcpy(base+0x76f640,&log,8);std::memcpy(base+0x76f658,&fn,8);
#endif
    Embedded::Imports i{reinterpret_cast<Embedded::Message>(objc_msgSend),releaseOwned,EmbeddedFixtureBridge,
      [NSString class],[NSUUID class],[NSData class],@selector(identifier),kindOfClass,
      allocate,@selector(initWithUUIDString:),@selector(getUUIDBytes:),@selector(initWithBytes:length:)};
    const size_t slots[]={0x76f448,0x76f488,0x76b8f0,0x76be80,0x76be98,0x770238,
        0x80cc60,0x76f468,0x76f3b0,0x80cc78,0x80e458,0x813de8};
    static_assert(sizeof(i)==12*8);
    for(unsigned n=0;n<12;++n)std::memcpy(base+slots[n],reinterpret_cast<uint8_t*>(&i)+n*8,8);
    // Model only the already audited original prologue and owned Data return.
    const uint8_t prologue[]={0x55,0x48,0x89,0xe5,0x41,0x57};
    std::memcpy(base+0x49ef60,prologue,6);
    uint8_t tail[]={0x48,0x83,0xec,8,0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xd0,
        0x48,0x83,0xc4,8,0x41,0x5f,0x5d,0xc3};
    auto callback=reinterpret_cast<uintptr_t>(&EmbeddedFixtureOriginal);std::memcpy(tail+6,&callback,8);
    std::memcpy(base+0x49ef66,tail,sizeof(tail));
    // Model the helper entry jump installed only in this anonymous test image.
    base[0x49ef60]=0xe9;put32(base+0x49ef61,int32_t(cave-(0x49ef60+5)));base[0x49ef65]=0x90;
    const size_t returns[]={0x41fbe3,0x429768,0x49f0ee,0x41fbe2};
    for(auto pc:returns){
        // Last adjacent negative caller would overlap the first; use it later.
        if(pc==0x41fbe2)continue;
        uint8_t caller[]={0x48,0x83,0xec,8,0xe8,0,0,0,0,0x48,0x83,0xc4,8,0xc3};
        put32(caller+5,int32_t(0x49ef60-pc));std::memcpy(base+pc-9,caller,sizeof(caller));
    }
    assert(mprotect(base,total,PROT_READ|PROT_EXEC)==0);
    EmbeddedDevice*d=[EmbeddedDevice new];d.identifier=@"00112233-4455-6677-8899-AABBCCDDEEFF";
    uint8_t expected[24];NSUUID* parsed=[[NSUUID alloc]initWithUUIDString:d.identifier];[parsed getUUIDBytes:expected];[parsed release];
    for(unsigned n=0;n<128;++n)originalBytes[n]=uint8_t(n*17+3);
    for(unsigned n=0;n<10000;++n){@autoreleasepool{
        originalBytes[0]=uint8_t(n);std::memcpy(expected+16,originalBytes,8);
        for(unsigned which=0;which<3;++which){
            auto result=EmbeddedFixtureInvoke(base+returns[which]-9,d);
            assert(EmbeddedFixtureCheck(result,which<2?expected:originalBytes,which<2?ScopedKey::presenceKeySize:8));
            EmbeddedFixtureConsume(result);
        }
    }}
    for(unsigned count=0;count<=128;++count){if(count==8)continue;originalCount=count;
        for(unsigned which=0;which<3;++which){
            auto result=EmbeddedFixtureInvoke(base+returns[which]-9,d);
            assert(EmbeddedFixtureCheck(result,originalBytes,count));EmbeddedFixtureConsume(result);
        }
    }
    originalCount=8;
    for(id bad in @[@"invalid",@42,[NSNull null]]){d.identifier=bad;
        auto result=EmbeddedFixtureInvoke(base+returns[0]-9,d);
        assert(EmbeddedFixtureCheck(result,originalBytes,8));EmbeddedFixtureConsume(result);
    }
    assert(originalCalls==30000+128*3+3);
#if RECEIVER_MEMBERSHIP_TRACE
    assert(traceCalls==20000+128*2+3&&traceScoped==20000);
#endif
    assert(munmap(base,total)==0);[d release];
    puts("Mapped compact payload: both presence callers refine, contact caller untouched, 30000 owned returns, unsupported lengths/IDs, original trampoline and runtime-relative imports passed");
}}
