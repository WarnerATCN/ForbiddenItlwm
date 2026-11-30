// SPDX-License-Identifier: GPL-3.0-only
#include <BTLEAdvReportTrace.hpp>
#include <cassert>
#include <vector>
#include <cstring>
#include <cstdio>
using namespace BTLEAdv;
using Bytes=std::vector<uint8_t>;
static Bytes advertisement(uint8_t tag=1,uint8_t key=1,uint8_t version=2) {
    return {23,0xff,0x4c,0,5,18,0x40,tag,2,3,0,0,0,0,version,key,1,2,3,4,5,6,7,0};
}
static Bytes legacy(uint8_t address=1,uint8_t tag=1,uint8_t key=1,uint8_t type=1) {
    const auto ad=advertisement(tag,key);
    Bytes b{0x3e,0,2,1,0,type,address,2,3,4,5,0xc0,uint8_t(ad.size())};
    b.insert(b.end(),ad.begin(),ad.end());b.push_back(0xc0);b[1]=uint8_t(b.size()-2);return b;
}
static Bytes extended(uint8_t address=1,uint8_t tag=1,uint8_t key=1,uint8_t sid=0xff,uint8_t status=0,uint8_t type=1) {
    const auto ad=advertisement(tag,key);
    Bytes b{0x3e,0,0x0d,1};const size_t at=b.size();b.resize(at+24);
    b[at]=uint8_t(0x10|(status<<5));b[at+2]=type;b[at+3]=address;
    b[at+4]=2;b[at+5]=3;b[at+6]=4;b[at+7]=5;b[at+8]=0xc0;
    b[at+9]=1;b[at+11]=sid;b[at+13]=0xc0;b[at+23]=uint8_t(ad.size());
    b.insert(b.end(),ad.begin(),ad.end());b[1]=uint8_t(b.size()-2);return b;
}
static void read(ReportTrace&s,const Bytes&bytes,uint64_t ns) {
    const Bytes copy=bytes;traceReportRead(s,bytes.data(),bytes.size(),ns);assert(bytes==copy);
}
int main() {
    ReportTrace s{};read(s,legacy(),1);assert(s.summary.legacy==1&&s.summary.airdrop==1&&s.summary.assignments==1);
    // Legacy and extended reports of the same address/type do not invent a new identity.
    read(s,extended(),2);assert(s.summary.extended==1&&s.summary.assignments==1&&!s.summary.sameKeyRecentNew);
    // Controller-level address changes under the same ordered key are counted.
    read(s,extended(2,2,1,3),3);assert(s.summary.assignments==2&&s.summary.sameKeyRecentNew==1);
    assert(s.summary.oldLabel==1&&s.summary.newLabel==2&&s.summary.previousLastSeenAgeNs==1&&!s.summary.sameTag);
    read(s,legacy(),4);assert(s.summary.oldReportsAfterNew==1&&s.summary.lastOldReportNs==4);
    // Reports in one completion can share a timestamp; observed order still
    // distinguishes an old address reporting again after a new address appeared.
    ReportTrace tied{};read(tied,legacy(),1);read(tied,legacy(2),1);read(tied,legacy(),1);
    assert(tied.summary.oldReportsAfterNew==1);
    resetReportIdentities(tied);assert(!tied.summary.oldLabel&&!tied.summary.newLabel&&!tied.summary.lastPairNs);
    // Same address, changed tag/key/SID: count metadata changes, never rewrite identity.
    read(s,extended(2,3,1,4),5);assert(s.summary.tagChanges==1&&s.summary.sidChanges==1&&s.summary.assignments==2);
    read(s,extended(2,3,9,4),6);assert(s.summary.keyChanges==1&&s.summary.assignments==2);
    // Address type differs: report identity distinction explicitly, not an inferred physical merge.
    read(s,extended(2,3,9,4,0,2),7);assert(s.summary.typeChanges==1&&s.summary.assignments==3);
    // Anonymous addresses and incomplete/truncated reports never enter identity tracking.
    ReportTrace incomplete{};
    read(incomplete,extended(1,1,1,0xff,1),1);read(incomplete,extended(1,1,1,0xff,2),2);
    read(incomplete,extended(1,1,1,0xff,3),3);read(incomplete,extended(1,1,1,0xff,0,0xff),4);
    assert(incomplete.summary.fragments==1&&incomplete.summary.truncated==1&&incomplete.summary.malformed==1);
    assert(!incomplete.summary.assignments);
    // Two legacy reports within one event, then two events within one read.
    Bytes a=legacy(),b=legacy(2);a.insert(a.end(),b.begin()+4,b.end());a[3]=2;a[1]=uint8_t(a.size()-2);
    ReportTrace multi{};read(multi,a,1);assert(multi.summary.legacy==2&&multi.summary.assignments==2);
    a=legacy();b=extended(2);a.insert(a.end(),b.begin(),b.end());read(multi,a,2);assert(multi.summary.events==3);
    // All truncation positions and declared-length corruption are bounded, without mutation.
    auto full=extended();
    for(size_t n=0;n<full.size();++n){ReportTrace shortRead{};Bytes part(full.begin(),full.begin()+n);read(shortRead,part,1);assert(!shortRead.summary.assignments);}
    for(size_t n=2;n<full.size();++n){ReportTrace bad{};Bytes part(full.begin(),full.begin()+n);part[1]=uint8_t(n-2);read(bad,part,1);assert(!bad.summary.assignments);}
    for(unsigned n=0;n<256;++n){ReportTrace bad{};auto event=legacy();event[12]=uint8_t(n);read(bad,event,1);if(n!=24)assert(!bad.summary.assignments);}
    // AD bounds, unrelated manufacturer data, zero keys, duplicate AirDrop TLVs.
    uint8_t key[8]{},tag[3]{};auto ad=advertisement();
    auto version3=advertisement(9,10,3);assert(reportAirDrop(version3.data(),version3.size(),key,tag)==1);
    assert(key[0]==10&&key[7]==7&&tag[0]==9&&tag[1]==2&&tag[2]==3);
    auto unknownVersion=advertisement(9,10,4);assert(reportAirDrop(unknownVersion.data(),unknownVersion.size(),key,tag)==0);
    auto event3=legacy();event3[13+14]=3;ReportTrace currentVersion{};read(currentVersion,event3,1);
    assert(currentVersion.summary.airdrop==1&&currentVersion.summary.assignments==1);
    for(size_t n=0;n<ad.size();++n)assert(reportAirDrop(ad.data(),n,key,tag)!=1);
    auto unrelated=ad;unrelated[2]=0;assert(reportAirDrop(unrelated.data(),unrelated.size(),key,tag)==0);
    auto zero=ad;for(unsigned i=15;i<23;++i)zero[i]=0;assert(reportAirDrop(zero.data(),zero.size(),key,tag)==0);
    auto duplicate=ad;duplicate.insert(duplicate.end(),ad.begin()+4,ad.end());duplicate[0]=uint8_t(duplicate.size()-1);
    assert(reportAirDrop(duplicate.data(),duplicate.size(),key,tag)==-1);
    // 'Recent' is bounded evidence, never a declaration two transmitters overlap on air.
    ReportTrace aged{};read(aged,legacy(),0);read(aged,legacy(2),kReportRecentNs+1);assert(!aged.summary.sameKeyRecentNew);
    ReportTrace backwards{};read(backwards,legacy(),100);read(backwards,legacy(2),99);assert(!backwards.summary.sameKeyRecentNew);
    // Reordered hash keys remain distinct, even if the multiset of hashes matches.
    ReportTrace ordered{};read(ordered,legacy(),1);auto permuted=legacy(2);
    auto index=13+15;uint8_t swap=permuted[index];permuted[index]=permuted[index+2];permuted[index+2]=swap;
    read(ordered,permuted,2);assert(!ordered.summary.sameKeyRecentNew);
    // Bounded table, explicit eviction and reset without reusing old kernel-only labels.
    ReportTrace bounded{};for(unsigned i=1;i<=kReportTraceSlots+1;++i)read(bounded,legacy(uint8_t(i),1,uint8_t(i)),i);
    assert(bounded.summary.assignments==kReportTraceSlots+1&&bounded.summary.evictions==1);
    resetReportIdentities(bounded);read(bounded,legacy(),100);assert(bounded.summary.assignments==kReportTraceSlots+2&&bounded.summary.epochs==1);
    // Random malformed buffers must remain read-only and memory-safe.
    uint32_t random=1234567;
    for(unsigned iteration=0;iteration<20000;++iteration){Bytes data(iteration%300);for(auto &v:data){random=random*1664525+1013904223;v=uint8_t(random>>24);}ReportTrace fuzz{};read(fuzz,data,iteration);}
    puts("read-only complete HCI reports: legacy/extended, identities, fragments, expiry, bounds and immutable-input fuzz passed");
}
