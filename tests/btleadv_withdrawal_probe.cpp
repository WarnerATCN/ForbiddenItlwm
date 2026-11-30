#include <BTLEAdvWithdrawalProbe.hpp>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using namespace BTLEAdv;
static uint8_t data[]={0x37,0x20,28,2,3,1,24,23,0xff,0x4c,0,5,18,0x40,1,2,3,0,0,0,0,3,1,2,3,4,5,6,7,8,0};
static void ready(WithdrawalProbe&s){
 uint8_t params[28]={0x36,0x20,25,2,0x10};params[13]=1;noteWithdrawalIntent(s,params,28,28,1);
 uint8_t enable[]={0x39,0x20,6,1,1,2,0,0,0};noteWithdrawalIntent(s,enable,sizeof(enable),sizeof(enable),2);
 WithdrawalPlan p{};planWithdrawal(s,data,sizeof(data),sizeof(data),10,p);
}
int main(){
 WithdrawalProbe s{};ready(s);WithdrawalPlan p{},unchanged{};memset(&unchanged,0x35,sizeof(unchanged));memcpy(&p,&unchanged,sizeof(p));
 assert(!planWithdrawal(s,data,sizeof(data),sizeof(data),40000000000ULL,p));assert(!memcmp(&p,&unchanged,sizeof(p)));
 assert(armWithdrawal(s,40000000000ULL));assert(planWithdrawal(s,data,sizeof(data),sizeof(data),40000000001ULL,p));
 assert(!memcmp(p.original,data,sizeof(data)));assert(!memcmp(p.replacement,data,7));const uint8_t companyOnly[]={3,0xff,0x4c,0};assert(!memcmp(p.replacement+7,companyOnly,sizeof(companyOnly)));for(size_t i=11;i<sizeof(data);++i)assert(!p.replacement[i]);
 assert(commitWithdrawal(s,p,40000000002ULL));assert(!commitWithdrawal(s,p,40000000003ULL));invalidateWithdrawal(s);assert(!armWithdrawal(s,50000000000ULL));
 s={};ready(s);assert(armWithdrawal(s,40000000000ULL));assert(planWithdrawal(s,data,sizeof(data),sizeof(data),40000000001ULL,p));
 uint8_t addr[]={0x35,0x20,7,2,1,2,3,4,5,0x40};noteWithdrawalIntent(s,addr,sizeof(addr),sizeof(addr),40000000002ULL);assert(!commitWithdrawal(s,p,40000000003ULL));assert(!s.summary.consumed);
 s={};ready(s);assert(armWithdrawal(s,40000000000ULL));assert(planWithdrawal(s,data,sizeof(data),sizeof(data),40000000001ULL,p));assert(!commitWithdrawal(s,p,100000000000ULL));assert(s.summary.expired==1);
 s={};ready(s);assert(armWithdrawal(s,40000000000ULL));auto original=data[14];data[14]^=1;assert(!planWithdrawal(s,data,sizeof(data),sizeof(data),40000000001ULL,p));assert(!s.summary.armed);data[14]=original;
 for(size_t n=0;n<sizeof(data);++n){WithdrawalProbe q{};ready(q);armWithdrawal(q,40000000000ULL);memcpy(&p,&unchanged,sizeof(p));assert(!planWithdrawal(q,data,n,sizeof(data),40000000001ULL,p));assert(!memcmp(&p,&unchanged,sizeof(p)));}

 s={};ready(s);assert(armWithdrawal(s,40000000000ULL));uint8_t fragment[sizeof(data)];memcpy(fragment,data,sizeof(data));fragment[4]=1;noteWithdrawalIntent(s,fragment,sizeof(fragment),sizeof(fragment),40000000001ULL);assert(!s.summary.armed&&!s.peers[2].length);
 s={};ready(s);assert(armWithdrawal(s,50000000000ULL));assert(planWithdrawal(s,data,sizeof(data),sizeof(data),50000000001ULL,p));assert(s.summary.armed); // autonomous quiet advertising, no refresh requirement

 // Complete mixed AD list retains flags and Nearby Info while preserving HCI lengths.
 s={};ready(s);uint8_t mixed[42]={0x37,0x20,39,2,3,1,35,2,1,6,31,0xff,0x4c,0,5,18};
 for(unsigned i=0;i<18;++i)mixed[16+i]=uint8_t(i+1);mixed[34]=16;mixed[35]=6;for(unsigned i=0;i<6;++i)mixed[36+i]=uint8_t(100+i);
 uint8_t mixedBefore[42];memcpy(mixedBefore,mixed,42);
 planWithdrawal(s,mixed,42,42,50000000000ULL,p);
 assert(armWithdrawal(s,90000000000ULL));assert(planWithdrawal(s,mixed,42,42,90000000001ULL,p));assert(!memcmp(mixed,mixedBefore,42));assert(!memcmp(p.replacement,mixed,7));
 const uint8_t expected[]={2,1,6,11,0xff,0x4c,0,16,6,100,101,102,103,104,105};assert(!memcmp(p.replacement+7,expected,sizeof(expected)));for(unsigned i=7+sizeof(expected);i<42;++i)assert(!p.replacement[i]);assert(p.padding==20&&p.length==42);
 for(unsigned props:{0U,1U,4U,0x11U,0x1cU,0x20U}){s={};ready(s);uint8_t params[28]={0x36,0x20,25,2};params[4]=uint8_t(props);params[13]=1;noteWithdrawalIntent(s,params,28,28,40000000000ULL);assert(!s.peers[2].legacyRandom);}
 s={};assert(!armWithdrawal(s,UINT64_MAX-kWithdrawalLeaseNs+1));

 // Non-AirDrop overwrites must retire the previous profile even on the same handle.
 s={};ready(s);armWithdrawal(s,40000000000ULL);
 uint8_t flags[]={0x37,0x20,7,2,3,1,3,2,1,6};
 assert(!planWithdrawal(s,flags,sizeof(flags),sizeof(flags),40000000001ULL,p));
 assert(!s.summary.armed&&!s.peers[2].length);
 assert(!planWithdrawal(s,data,sizeof(data),sizeof(data),40000000002ULL,p));
 armWithdrawal(s,50000000000ULL);assert(!planWithdrawal(s,data,sizeof(data),sizeof(data),50000000001ULL,p));
 // Same-address, same-data normal re-enable retains exposure history. A new
 // data/address/parameter lifetime still has to mature independently.
 s={};ready(s);uint8_t disable[]={0x39,0x20,6,0,1,2,0,0,0};
 uint8_t enable[]={0x39,0x20,6,1,1,2,0,0,0};
 noteWithdrawalIntent(s,disable,9,9,39000000000ULL);
 noteWithdrawalIntent(s,enable,9,9,40000000000ULL);armWithdrawal(s,40000000000ULL);
 assert(planWithdrawal(s,data,sizeof(data),sizeof(data),40000000001ULL,p));
 disarmWithdrawal(s);armWithdrawal(s,71000000000ULL);
 assert(planWithdrawal(s,data,sizeof(data),sizeof(data),71000000001ULL,p));
 // A genuinely new address must mature even if its first data equals the old.
 {WithdrawalProbe fresh{};ready(fresh);uint8_t rotate[]={0x35,0x20,7,2,1,2,3,4,5,0x40};
 noteWithdrawalIntent(fresh,rotate,sizeof(rotate),sizeof(rotate),40000000000ULL);
 uint8_t restoreParams[28]={0x36,0x20,25,2,0x10};restoreParams[13]=1;noteWithdrawalIntent(fresh,restoreParams,28,28,40000000000ULL);
 planWithdrawal(fresh,data,sizeof(data),sizeof(data),40000000001ULL,p);
 noteWithdrawalIntent(fresh,enable,9,9,40000000002ULL);armWithdrawal(fresh,41000000000ULL);
 assert(!planWithdrawal(fresh,data,sizeof(data),sizeof(data),41000000001ULL,p));
 disarmWithdrawal(fresh);armWithdrawal(fresh,71000000000ULL);
 assert(planWithdrawal(fresh,data,sizeof(data),sizeof(data),71000000001ULL,p));}
 // Parameter changes invalidate even when both profiles use random legacy mode.
 uint8_t params[28]={0x36,0x20,25,2,0x12};params[13]=1;
 noteWithdrawalIntent(s,params,28,28,71000000002ULL);
 assert(!s.summary.armed&&!commitWithdrawal(s,p,71000000003ULL));
 // A different handle never borrows another set's stable history.
 s={};ready(s);armWithdrawal(s,40000000000ULL);uint8_t other[sizeof(data)];memcpy(other,data,sizeof(data));other[3]=3;
 assert(!planWithdrawal(s,other,sizeof(other),sizeof(other),40000000001ULL,p));
 // A bounded advertising enable may expire autonomously: never infer readiness.
 s={};ready(s);enable[6]=1;noteWithdrawalIntent(s,enable,9,9,100);armWithdrawal(s,40000000000ULL);
 assert(!planWithdrawal(s,data,sizeof(data),sizeof(data),40000000001ULL,p));assert(withdrawalReadiness(s.peers[2],40000000001ULL)&16);enable[6]=0;
 // Lifecycle changes between planning and commit invalidate the token.
 s={};ready(s);armWithdrawal(s,40000000000ULL);assert(planWithdrawal(s,data,sizeof(data),sizeof(data),40000000001ULL,p));
 noteWithdrawalIntent(s,disable,9,9,40000000002ULL);assert(!commitWithdrawal(s,p,40000000003ULL));
 // Metadata describes intent without publishing any payload content.
 assert(s.peers[2].profileKnown&&s.peers[2].dataBytes==24&&s.peers[2].adTypeCount==1&&s.peers[2].adTypes[0]==0xff);
 s={};ready(s);noteWithdrawalIntent(s,params,14,28,40000000000ULL);assert(!s.peers[2].parameters&&!s.peers[2].length);
 // Ordinary updates of a different, verified non-AirDrop set must not cancel
 // a lease or invalidate a token for the stable AirDrop set.
 s={};ready(s);armWithdrawal(s,40000000000ULL);
 uint8_t unrelated[]={0x37,0x20,7,0,3,1,3,2,1,6};
 assert(!planWithdrawal(s,unrelated,sizeof(unrelated),sizeof(unrelated),40000000001ULL,p));
 assert(s.summary.armed);
 uint8_t unrelatedParams[28]={0x36,0x20,25,0,0x10};unrelatedParams[13]=1;
 noteWithdrawalIntent(s,unrelatedParams,28,28,40000000002ULL);
 unrelatedParams[6]=1;noteWithdrawalIntent(s,unrelatedParams,28,28,40000000003ULL);
 assert(s.summary.armed);assert(planWithdrawal(s,data,sizeof(data),sizeof(data),40000000004ULL,p));
 assert(commitWithdrawal(s,p,40000000005ULL));
 // Unknown/malformed data on any set still cancels conservatively.
 s={};ready(s);armWithdrawal(s,40000000000ULL);unrelated[7]=20;
 assert(!planWithdrawal(s,unrelated,sizeof(unrelated),sizeof(unrelated),40000000001ULL,p));assert(!s.summary.armed);
 // A new AirDrop profile on another set cancels the lease as well.
 s={};ready(s);armWithdrawal(s,40000000000ULL);memcpy(other,data,sizeof(other));other[3]=3;
 assert(!planWithdrawal(s,other,sizeof(other),sizeof(other),40000000001ULL,p));assert(!s.summary.armed);
 uint32_t rand=3;for(unsigned trial=0;trial<20000;++trial){uint8_t b[258];for(auto&v:b){rand=rand*1664525+1013904223;v=uint8_t(rand>>24);}uint8_t before[258];memcpy(before,b,sizeof(b));WithdrawalProbe q{};ready(q);armWithdrawal(q,40000000000ULL);memcpy(&p,&unchanged,sizeof(p));const size_t n=trial%259;const bool ok=planWithdrawal(q,b,n,n,40000000001ULL,p);assert(!memcmp(before,b,sizeof(b)));if(!ok)assert(!memcmp(&p,&unchanged,sizeof(p)));}
 puts("Withdrawal planner: explicit lease, quiet per-set lifecycle, non-AirDrop overwrite and re-enable maturity, immutable full requests, unchanged HCI lengths, zero AD padding, stale intent refusal, one-shot across resets and 20000 malformed inputs passed; no I/O");
}
