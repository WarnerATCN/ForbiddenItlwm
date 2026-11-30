// SPDX-License-Identifier: GPL-3.0-only
#include <BTLEAdvWithdrawalProbe.hpp>
#include <cassert>
#include <cstdio>
#include <vector>
using namespace BTLEAdv;
using Bytes=std::vector<uint8_t>;
static const Bytes drop={2,1,6,23,0xff,0x4c,0,5,18,0x40,1,2,3,0,0,0,0,3,1,2,3,4,5,6,7,8,0};
static const Bytes source={2,1,6,2,0x0a,7,21,0xff,0x4c,0,9,8,0x12,2,192,168,1,1,0x1b,0x58,0x10,6,0xaa,0xab,0xac,0xad,0xae,0xaf};
static Bytes command(unsigned h,const Bytes&ad){Bytes b={0x37,0x20,uint8_t(ad.size()+4),uint8_t(h),3,1,uint8_t(ad.size())};b.insert(b.end(),ad.begin(),ad.end());return b;}
static void parameters(WithdrawalProbe&s,unsigned h,uint64_t t){uint8_t b[28]={0x36,0x20,25,uint8_t(h),0x12};b[13]=1;noteWithdrawalIntent(s,b,28,28,t);}
static void enable(WithdrawalProbe&s,unsigned h,bool on,uint64_t t){uint8_t b[]={0x39,0x20,6,uint8_t(on),1,uint8_t(h),0,0,0};noteWithdrawalIntent(s,b,9,9,t);}
static void refreshSource(WithdrawalProbe&s,uint64_t t,const Bytes&v=source){auto b=command(0,v);WithdrawalPlan p{};assert(!planWithdrawal(s,b.data(),b.size(),b.size(),t,p));}
static WithdrawalProbe ready(){WithdrawalProbe s{};s.carrierMode=s.windowEnabled=true;parameters(s,2,1);auto b=command(2,drop);WithdrawalPlan p{};assert(!planWithdrawal(s,b.data(),b.size(),b.size(),10,p));enable(s,2,true,11);parameters(s,0,20);refreshSource(s,39000000000ULL);enable(s,0,true,39000000001ULL);return s;}
static bool plan(WithdrawalProbe&s,WithdrawalPlan&p,uint64_t t){auto b=command(2,drop);return planWithdrawal(s,b.data(),b.size(),b.size(),t,p);}
constexpr uint64_t start=40000000000ULL;
static void begin(WithdrawalProbe&s){WithdrawalPlan p{};assert(armWithdrawal(s,start));assert(plan(s,p,start+1));assert(!p.continuation);assert(commitWithdrawal(s,p,start+2));completeWithdrawal(s,true,0,p.length);}
int main(){
 // Captured hardware order: original was overwritten at8.971ms, then5/10/15s.
 // Those exact repeated OS writes now retain the same retirement bytes. No
 // command is fabricated and a changed OS byte terminates the campaign.
 auto s=ready();begin(s);WithdrawalPlan p{};const auto original=command(2,drop);
 for(auto delta:{8971075ULL,5001971000ULL,10004000000ULL,15005000000ULL}){
  const auto t=start+delta;refreshSource(s,t-3000000);enable(s,2,false,t-2000000);enable(s,2,true,t-1000000);
  assert(plan(s,p,t));assert(p.continuation);assert(!memcmp(p.original,original.data(),original.size()));assert(commitWithdrawal(s,p,t+1));completeWithdrawal(s,true,0,p.length);
  assert(p.length==original.size()&&!memcmp(p.replacement,p.original,7));
  const uint8_t expected[]={2,1,6,13,0xff,0x4c,0,9,8,0x12,2,192,168,1,1,0x1b,0x58};
  assert(!memcmp(p.replacement+7,expected,sizeof expected));
  for(size_t i=7+sizeof expected;i<p.length;++i)assert(!p.replacement[i]);
 }
 assert(s.summary.committed==5&&s.summary.usbCompleted==5&&!armWithdrawal(s,start+16000000000ULL));
 refreshSource(s,start+20000000000ULL);assert(!plan(s,p,start+20000000002ULL));assert(!s.window.active);
 // A window is not an authorization to invent or periodically submit I/O.
 s=ready();begin(s);assert(s.summary.committed==1);withdrawalArmed(s,start+25000000000ULL);assert(!s.window.active&&s.summary.committed==1);
 // Strict8-copy budget, including the first packet; no rearm after exhaustion.
 s=ready();begin(s);for(unsigned i=1;i<8;++i){assert(plan(s,p,start+1000*i));assert(commitWithdrawal(s,p,start+1000*i+1));}
 assert(s.summary.committed==8&&!s.window.active&&!plan(s,p,start+9000));
 // Independent disarm, real failure and controller lifetime changes stop reuse.
 for(unsigned why=0;why<7;++why){s=ready();begin(s);assert(plan(s,p,start+1000));
  if(why==0)disarmWithdrawal(s);
  if(why==1)invalidateWithdrawal(s);
  if(why==2)completeWithdrawal(s,false,1,0);
  if(why==3){uint8_t addr[]={0x35,0x20,7,2,1,2,3,4,5,0x40};noteWithdrawalIntent(s,addr,sizeof addr,sizeof addr,start+1001);}
  if(why==4){auto v=source;v[12]^=1;refreshSource(s,start+1001,v);}
  if(why==5)enable(s,2,false,start+1001);
  assert(!commitWithdrawal(s,p,why==6?start+20000000002ULL:start+1002));assert(s.summary.committed==1);
 }
 // Changed target data must pass untouched, and cannot later resume the window.
 s=ready();begin(s);auto changed=original;changed[20]^=1;assert(!planWithdrawal(s,changed.data(),changed.size(),changed.size(),start+1000,p));assert(!s.window.active);assert(!plan(s,p,start+2000));
 // Lack of a fresh, same active OS source ends continuation permanently.
 s=ready();begin(s);assert(!plan(s,p,start+11000000000ULL));assert(!s.window.active);refreshSource(s,start+11000000001ULL);assert(!plan(s,p,start+11000000002ULL));
 puts("Bounded withdrawal window: captured9ms/5s overwrite order, immutable original I/O,20s/8-copy bounds, disarm/reset/failure/address/content/source invalidation passed; no hardware I/O");
}
