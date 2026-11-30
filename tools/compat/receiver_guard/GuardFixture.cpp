// SPDX-License-Identifier: MIT
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>
#include <sys/mman.h>
#include "BTLEAdvReceiverGuardTrace.hpp"
extern "C" void InvokeGuardFixture(void*,int,void*);
static std::vector<unsigned char> load(const char*path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static unsigned calls;static unsigned seen[5];
extern "C" void GuardLog(void *base,void *log,unsigned type,const char *format,const uint8_t *buffer,unsigned size){
 assert(base&&log==reinterpret_cast<void*>(1)&&type==0&&format&&size==12);
 uint32_t kind;memcpy(&kind,buffer,4);assert(kind==0x08220102);
 const char*text;memcpy(&text,buffer+4,8);
 const char*names[]={"screen_or_discovery","wireless","bluetooth","presence_empty","address_nil"};
 bool matched=false;for(unsigned i=0;i<5;++i)if(strstr(text,names[i])){++seen[i];matched=true;break;}
 assert(matched);++calls;
 // Deliberately clobber vector state like a real external logger may do.
 asm volatile("pxor %%xmm0,%%xmm0;pxor %%xmm7,%%xmm7;pxor %%xmm15,%%xmm15":::"xmm0","xmm7","xmm15");
}
int main(int argc,char**argv){
 assert(argc==3);auto payload=load(argv[1]),spec=load(argv[2]);assert(spec.size()==5*sizeof(BTLEAdv::ReceiverGuardSite));
 BTLEAdv::ReceiverGuardSite sites[5];memcpy(sites,spec.data(),spec.size());
 auto *map=static_cast<uint8_t*>(mmap(nullptr,0x840000,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0));assert(map!=MAP_FAILED);
 const uint64_t base=reinterpret_cast<uint64_t>(map);unsigned starts[5]={0x417607,0x41761e,0x417635,0x417664,0x41768a};
 for(unsigned i=0;i<4;++i){
  // Owned mock guard: balanced callee-save, original condition and branch bytes.
  const uint8_t prefix[]={0x31,0xc0,0x41,0x56,0x85,0xff,0x90,0x90};
  memcpy(map+starts[i]-8,prefix,sizeof(prefix));memcpy(map+starts[i],sites[i].before,sites[i].length);
  if(i<3){const uint8_t accepted[]={0xb8,1,0,0,0,0x41,0x5e,0xc3};memcpy(map+starts[i]+6,accepted,sizeof(accepted));}
 }
 const uint8_t common[]={0x31,0xc0,0x90,0x41,0x5e,0xc3};memcpy(map+0x4176c2,common,sizeof(common));
 const uint8_t accepted[]={0x4c,0x89,0xf0,0x41,0x5e,0xc3};memcpy(map+0x417670,accepted,sizeof(accepted));
 // Owned nil/nonnull address branch; mock the original Data bridge output.
 const uint8_t addressPrefix[]={0x31,0xc0,0x41,0x56,0x85,0xff,0x90,0x90};memcpy(map+0x417682,addressPrefix,sizeof(addressPrefix));memcpy(map+0x41768a,sites[4].before,sites[4].length);
 const uint8_t nilReturn[]={0x31,0xc0,0x41,0x5e,0xc3};memcpy(map+0x4176b4,nilReturn,sizeof(nilReturn));
 const uint8_t addressReturn[]={0x41,0x5e,0xc3};memcpy(map+0x417697,addressReturn,sizeof(addressReturn));
 const uint8_t bridge[]={0x48,0xb8,0x34,0x12,0,0,0,0,0,0,0x48,0xba,0x78,0x56,0,0,0,0,0,0,0xc3};memcpy(map+0x6331cc,bridge,sizeof(bridge));
 assert(mprotect(map+0x633000,4096,PROT_READ|PROT_EXEC)==0);
 // Existing private receiver payload remains untouched by the guard transaction.
 memset(map+0x7698d0,0xa5,0x400);
 const uint64_t log=1,impl=reinterpret_cast<uint64_t>(&GuardLog);memcpy(map+0x76f640,&log,8);memcpy(map+0x76f658,&impl,8);
 strcpy(reinterpret_cast<char*>(map+0x6e04c7),"%{public}s");
 assert(mprotect(map+0x417000,4096,PROT_READ|PROT_EXEC)==0);assert(mprotect(map+0x769000,4096,PROT_READ|PROT_EXEC)==0);
 uint8_t baseline[5][2][336]={};
 for(unsigned i=0;i<5;++i)for(unsigned mode=0;mode<2;++mode)InvokeGuardFixture(map+starts[i]-8,mode,baseline[i][mode]);
 assert(calls==0);
 BTLEAdv::PrivateScratch scratch{};
 auto read=[](uint64_t a,void*b,size_t n){memcpy(b,reinterpret_cast<void*>(a),n);return 0;};
 auto write=[](uint64_t a,const void*b,size_t n){memcpy(reinterpret_cast<void*>(a),b,n);return 0;};
 auto protect=[](uint64_t a,unsigned p){assert(p==19||p==5);return mprotect(reinterpret_cast<void*>(a),4096,int(p&7));};
 auto rx=[](uint64_t){return true;}; // Full kernel protections are tested separately; these are owned mmap pages.
 auto result=BTLEAdv::installReceiverGuardTrace(base,scratch,payload.data(),payload.size(),sites,5,read,write,protect,rx);
 assert(result==BTLEAdv::PrivateResult::Installed);
 for(unsigned iteration=0;iteration<1000;++iteration)for(unsigned i=0;i<5;++i)for(unsigned mode=0;mode<2;++mode){
  uint8_t after[336]={};InvokeGuardFixture(map+starts[i]-8,mode,after);
  // RFLAGS reserved bits are unchanged in this harness; compare all captured GP/vector values.
  assert(!memcmp(after,baseline[i][mode],sizeof(after)));
 }
 assert(calls==5000);for(unsigned n:seen)assert(n==1000);
 assert(BTLEAdv::installReceiverGuardTrace(base,scratch,payload.data(),payload.size(),sites,5,read,write,protect,rx)==BTLEAdv::PrivateResult::AlreadyInstalled);
 for(unsigned i=0;i<0x400;++i)assert(map[0x7698d0+i]==0xa5);
 assert(munmap(map,0x840000)==0);
 puts("Owned mapped guard:10000 paths; all captured GP/XMM/flags and accept/reject results preserved;5000 correct rejection logs incl.address_nil, original Data bridge replay; existing payload untouched");
}
