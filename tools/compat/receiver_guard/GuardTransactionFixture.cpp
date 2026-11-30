// SPDX-License-Identifier: MIT
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>
#include "BTLEAdvReceiverGuardTrace.hpp"
static std::vector<uint8_t> load(const char*p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
struct Mock {
 uint8_t before[2][4096]{},page[2][4096]{};unsigned protection[2]{5,5};
 unsigned operation=0,failAt=0;bool consumed=false,fatal=false;uint64_t base=0x100000000;
 int which(uint64_t a){assert(a>=base);return a-base>=0x769000?0:1;}
 size_t offset(uint64_t a){return size_t(a&4095);}
 bool fail(){++operation;if(!consumed&&operation==failAt){consumed=true;return true;}return false;}
 void reset(const BTLEAdv::ReceiverGuardSite*s){
  memset(before,0,sizeof(before));memset(before[0]+0x8d0,0xa5,0x400);
  for(unsigned i=0;i<5;++i)memcpy(before[1]+s[i].offset,s[i].before,s[i].length);
  memcpy(page,before,sizeof(page));protection[0]=protection[1]=5;operation=0;consumed=false;
 }
 auto run(const std::vector<uint8_t>&payload,const BTLEAdv::ReceiverGuardSite*sites){
  BTLEAdv::PrivateScratch scratch{};
  auto read=[&](uint64_t a,void*b,size_t n){if(fail())return 1;memcpy(b,page[which(a)]+offset(a),n);return 0;};
  auto write=[&](uint64_t a,const void*b,size_t n){unsigned i=which(a);assert(protection[i]==3);if(fatal&&consumed)return 1;if(fail()){memcpy(page[i]+offset(a),b,n/2);return 1;}memcpy(page[i]+offset(a),b,n);return 0;};
  auto protect=[&](uint64_t a,unsigned p){assert(p==19||p==5);unsigned i=which(a);if(fatal&&consumed)return 1;protection[i]=p&7;if(fail())return 1;return 0;};
  auto rx=[&](uint64_t a){return protection[which(a)]==5;};
  return BTLEAdv::installReceiverGuardTrace(base,scratch,payload.data(),payload.size(),sites,5,read,write,protect,rx);
 }
};
int main(int argc,char**argv){
 assert(argc==3);auto payload=load(argv[1]),spec=load(argv[2]);BTLEAdv::ReceiverGuardSite sites[5];assert(spec.size()==sizeof(sites));memcpy(sites,spec.data(),sizeof(sites));
 Mock mock;mock.reset(sites);assert(mock.run(payload,sites)==BTLEAdv::PrivateResult::Installed);unsigned steps=mock.operation;assert(steps>10);
 for(unsigned f=1;f<=steps;++f){mock.failAt=f;mock.fatal=false;mock.reset(sites);auto r=mock.run(payload,sites);assert(mock.consumed);assert(r==BTLEAdv::PrivateResult::ReadError||r==BTLEAdv::PrivateResult::RolledBack||r==BTLEAdv::PrivateResult::ProtectionRefused);assert(!memcmp(mock.before,mock.page,sizeof(mock.page)));assert(mock.protection[0]==5&&mock.protection[1]==5);}
 // Failed rollback is distinguishable from safe refusal/rollback; never success.
 mock.failAt=4;mock.fatal=true;mock.reset(sites);assert(mock.run(payload,sites)==BTLEAdv::PrivateResult::Fatal);
 mock.failAt=0;mock.fatal=false;mock.reset(sites);sites[1].offset=sites[0].offset;assert(mock.run(payload,sites)==BTLEAdv::PrivateResult::Rejected);assert(mock.operation==0);
 printf("Guard transaction:%u single-fault points incl.partial writes restore exact original pages/RX; failed rollback fatal; overlapping sites rejected\n",steps);
}
