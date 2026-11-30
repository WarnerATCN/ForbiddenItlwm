// SPDX-License-Identifier: GPL-3.0-only
#include <BTLEAdvWithdrawalProbe.hpp>
#include <vector>
#include <cassert>
#include <cstdio>
using namespace BTLEAdv;
using Bytes=std::vector<uint8_t>;
static const Bytes drop={2,1,6,23,0xff,0x4c,0,5,18,0x40,1,2,3,0,0,0,0,3,1,2,3,4,5,6,7,8,0};
static const Bytes source={2,1,6,2,0x0a,7,21,0xff,0x4c,0,9,8,0x12,2,192,168,1,1,0x1b,0x58,0x10,6,0xaa,0xab,0xac,0xad,0xae,0xaf};
static Bytes command(unsigned h,const Bytes&ad){Bytes b={0x37,0x20,uint8_t(ad.size()+4),uint8_t(h),3,1,uint8_t(ad.size())};b.insert(b.end(),ad.begin(),ad.end());return b;}
static void parameters(WithdrawalProbe&s,unsigned h,uint64_t t){uint8_t b[28]={0x36,0x20,25,uint8_t(h),0x12};b[13]=1;noteWithdrawalIntent(s,b,28,28,t);}
static void enable(WithdrawalProbe&s,unsigned h,bool value,uint64_t t){uint8_t b[]={0x39,0x20,6,uint8_t(value),1,uint8_t(h),0,0,0};noteWithdrawalIntent(s,b,9,9,t);}
static void capture(WithdrawalProbe&s,unsigned h,const Bytes&ad,uint64_t t){auto b=command(h,ad);WithdrawalPlan p{};assert(!planWithdrawal(s,b.data(),b.size(),b.size(),t,p));}
static WithdrawalProbe ready(){WithdrawalProbe s{};s.carrierMode=true;parameters(s,2,1);capture(s,2,drop,10);enable(s,2,true,11);parameters(s,0,39000000000ULL);capture(s,0,source,39000000001ULL);enable(s,0,true,39000000002ULL);return s;}
static bool plan(WithdrawalProbe&s,WithdrawalPlan&p,uint64_t t=40000000001ULL){auto b=command(2,drop);return planWithdrawal(s,b.data(),b.size(),b.size(),t,p);}
int main(){
 RetirementCarrier c{};assert(captureRetirementCarrier(source.data(),source.size(),3,c));assert(c.length==10);assert(!memcmp(c.block,source.data()+10,10));
 uint8_t out[251];memset(out,0xee,sizeof out);size_t n=123;assert(buildRetirementWithCarrier(drop.data(),drop.size(),c,out,sizeof out,n)==RetirementDataResult::Ready);
 const uint8_t expected[]={2,1,6,13,0xff,0x4c,0,9,8,0x12,2,192,168,1,1,0x1b,0x58};assert(n==sizeof expected&&!memcmp(out,expected,n));assert(out[n]==0xee);
 for(size_t cap=0;cap<n;++cap){uint8_t b[251];memset(b,0xee,sizeof b);size_t z=123;assert(buildRetirementWithCarrier(drop.data(),drop.size(),c,b,cap,z)==RetirementDataResult::Capacity);assert(z==123);for(auto v:b)assert(v==0xee);}
 auto s=ready();WithdrawalPlan p{};assert(armWithdrawal(s,40000000000ULL));assert(plan(s,p));auto original=command(2,drop);assert(!memcmp(p.original,original.data(),original.size()));assert(!memcmp(p.replacement,p.original,7));assert(!memcmp(p.replacement+7,expected,sizeof expected));for(size_t i=7+n;i<p.length;++i)assert(p.replacement[i]==0);assert(commitWithdrawal(s,p,40000000002ULL));assert(!armWithdrawal(s,41000000000ULL));
 // Source disappears/changes/ages between plan and commit: no borrowed payload.
 for(unsigned failure=0;failure<5;++failure){s=ready();assert(armWithdrawal(s,40000000000ULL));assert(plan(s,p));
  if(failure==0)enable(s,0,false,40000000002ULL);
  if(failure==1){uint8_t a[]={0x35,0x20,7,0,1,2,3,4,5,0x40};noteWithdrawalIntent(s,a,10,10,40000000002ULL);}
  if(failure==2){auto changed=source;changed[12]^=1;capture(s,0,changed,40000000002ULL);}
  if(failure==3)capture(s,0,Bytes{2,1,6},40000000002ULL);
  assert(!commitWithdrawal(s,p,failure==4?50000000002ULL:40000000003ULL));assert(!s.summary.consumed);
 }
 // A second conflicting OS source arriving after planning refuses commit too.
 s=ready();assert(armWithdrawal(s,40000000000ULL));assert(plan(s,p));parameters(s,1,40000000002ULL);auto other=source;other[12]^=1;capture(s,1,other,40000000003ULL);enable(s,1,true,40000000004ULL);assert(!commitWithdrawal(s,p,40000000005ULL));
 s=ready();enable(s,0,false,39000000003ULL);armWithdrawal(s,40000000000ULL);assert(!plan(s,p));
 s=ready();armWithdrawal(s,51000000000ULL);assert(!plan(s,p,51000000001ULL));
 // Never accept malformed source, another AirDrop packet, or duplicate type09.
 RetirementCarrier before=c;for(size_t i=0;i<source.size();++i){auto malformed=source;malformed[i]^=0xff;RetirementCarrier q=c;if(!captureRetirementCarrier(malformed.data(),malformed.size(),4,q))assert(!memcmp(&q,&before,sizeof q));}
 assert(!captureRetirementCarrier(drop.data(),drop.size(),4,c));assert(!memcmp(&c,&before,sizeof c));
 puts("Source-owned type09 carrier: byte preservation, no NearbyInfo auth copying, capacity refusal, source lifecycle/freshness/conflict revalidation, and one-shot planner passed; no radio I/O");
}
