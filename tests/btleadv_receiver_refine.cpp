// SPDX-License-Identifier: GPL-3.0-only
#include "../BTLEAdvFixup/BTLEAdvReceiverRefine.hpp"
#include "../BTLEAdvFixup/BTLEAdvVerify.hpp"
#include <array>
#include <cassert>
#include <cstdio>
using Page=std::array<uint8_t,4096>;
static Page header(){Page p{};const uint8_t uuid[]={0x1b,0,0,0,24,0,0,0,0x2d,0x79,0xdb,0xe0,0x3e,0x36,0x33,0x9e,0x8a,0xed,0,0xf9,0x56,0x67,0xb1,0x7d};memcpy(p.data()+0x130,uuid,sizeof(uuid));return p;}
static Page entry(){Page p{};p.fill(0x90);const uint8_t orig[]={0x55,0x48,0x89,0xe5,0x41,0x57};memcpy(p.data()+0xf60,orig,6);return p;}
int main(){using namespace BTLEAdv;
    ReceiverRefine s;Page h=header(),c{},e=entry(),original=e;
    assert(!refineReceiverPage(s,c.data(),4096,kReceiverPayloadPage,true,true));assert(!s.payload);
    assert(!refineReceiverPage(s,h.data(),4096,kReceiverHeaderPage,false,true));assert(!s.uuid);
    assert(!refineReceiverPage(s,h.data(),4096,kReceiverHeaderPage,true,false));assert(!s.uuid);
    assert(!refineReceiverPage(s,h.data(),4096,kReceiverHeaderPage,true,true));assert(s.uuid);
    // The complete initial-loader range, including the withdrawn header cave,
    // is never modified, even after UUID confirmation.
    for(uint64_t at=0x4000;at<0x8000;at+=4096){
        Page initial=at==kReceiverHeaderPage?header():Page{};const Page copy=initial;
        assert(!refineReceiverPage(s,initial.data(),4096,at,true,true));assert(initial==copy);
    }
    assert(!refineReceiverPage(s,e.data(),4096,kReceiverEntryPage,true,true));assert(e==original);
    c[0x8d0]=1;const Page bad=c;
    assert(!refineReceiverPage(s,c.data(),4096,kReceiverPayloadPage,true,true));assert(c==bad&&!s.payload);
    c[0x8d0]=0;const Page beforeC=c;
    assert(refineReceiverPage(s,c.data(),4096,kReceiverPayloadPage,true,true));assert(s.payload);
    assert(!memcmp(c.data()+0x8d0,kReceiverTailPayload,sizeof(kReceiverTailPayload)));
    for(size_t i=0;i<c.size();++i)if(i<0x8d0||i>=0x8d0+sizeof(kReceiverTailPayload))assert(c[i]==beforeC[i]);
    e[0xf60]^=1;const Page badE=e;
    assert(!refineReceiverPage(s,e.data(),4096,kReceiverEntryPage,true,true));assert(e==badE&&!s.entry);
    e=entry();assert(refineReceiverPage(s,e.data(),4096,kReceiverEntryPage,true,true));assert(s.entry);
    assert(e[0xf60]==0xe9&&e[0xf65]==0x90);int32_t delta;memcpy(&delta,e.data()+0xf61,4);
    assert(int64_t(0x49ef60+5)+delta==0x7698d0);
    for(size_t i=0;i<e.size();++i)if(i<0xf60||i>=0xf66)assert(e[i]==original[i]);
    // Both modified pages must be recoverable for code and compressed-block checks.
    PatchedPages pages{};
    assert(recordPatchedPage(pages,kReceiverPayloadPage,beforeC.data(),c.data()));
    assert(recordPatchedPage(pages,kReceiverEntryPage,original.data(),e.data()));
    assert(patchedPageAt(pages,kReceiverPayloadPage,c.data()));
    Page restored=c;assert(restoreOriginalBytes(pages,kReceiverPayloadPage,restored.data(),4096)==1);assert(restored==beforeC);
    restored=e;assert(restoreOriginalBytes(pages,kReceiverEntryPage,restored.data(),4096)==1);assert(restored==original);
    // Model original validation on a revalidation, then restoration of exact patch.
    const auto *again=patchedPageAt(pages,kReceiverEntryPage,e.data());assert(again);
    Page check=e;memcpy(check.data(),again->original,4096);assert(check==original);
    memcpy(check.data(),again->patched,4096);assert(check==e);
    // Epoch reset cannot reuse a prior file's readiness.
    s={};e=entry();assert(!refineReceiverPage(s,e.data(),4096,kReceiverEntryPage,true,true));assert(e==original);
    h=header();h[0x13f]^=1;refineReceiverPage(s,h.data(),4096,kReceiverHeaderPage,true,true);assert(!s.uuid);
    c={};assert(!refineReceiverPage(s,c.data(),4096,kReceiverPayloadPage,true,true));

    // Exercise the actual kernel wrapper's prepare/finish functions, including a
    // failed original validation and exhausted-record rollback.
    s={};PatchedPages pipeline{};Page scratch{};h=header();c={};e=entry();
    auto validate=[&](Page&live,uint64_t at,bool valid){
        const auto *previous=prepareReceiverValidation(pipeline,at,live.data(),scratch.data());
        if(previous)assert(!memcmp(live.data(),previous->original,4096));
        return finishReceiverValidation(s,pipeline,at,live.data(),scratch.data(),previous,valid,true);
    };
    assert(!validate(h,kReceiverHeaderPage,true)&&s.uuid);
    assert(!validate(c,kReceiverPayloadPage,false)&&!s.payload);
    assert(validate(c,kReceiverPayloadPage,true));const Page patchedC=c;
    assert(validate(e,kReceiverEntryPage,true));const Page patchedE=e;
    for(unsigned i=0;i<1000;++i){assert(validate(c,kReceiverPayloadPage,true));assert(c==patchedC);
        assert(validate(e,kReceiverEntryPage,true));assert(e==patchedE);}
    assert(pipeline.count==2);
    assert(!validate(e,kReceiverEntryPage,false));assert(e==entry()); // failed validation sees/keeps ORIGINAL
    assert(validate(e,kReceiverEntryPage,true)&&e==patchedE);
    // A full cache refuses a new patch and restores its original input.
    pipeline={};pipeline.count=kMaxPatchedPages;s={};s.uuid=true;c={};
    assert(!validate(c,kReceiverPayloadPage,true));assert(!s.payload&&c==Page{});
    // Wrong/unaligned offset and missing validator outputs leave bytes alone.
    s={};h=header();refineReceiverPage(s,h.data(),4096,kReceiverHeaderPage,true,true);e=entry();
    assert(!refineReceiverPage(s,e.data(),4096,kReceiverEntryPage+1,true,true));assert(e==entry());
    puts("receiver refinement: exact UUID, validated input, integrity prerequisite, payload-before-entry, byte guards, confined writes, epoch reset and original-byte recovery passed");
}
