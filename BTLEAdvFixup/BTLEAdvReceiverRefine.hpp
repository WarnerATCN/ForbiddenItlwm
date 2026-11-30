// SPDX-License-Identifier: GPL-3.0-only
// Exact-build, opt-in receiver presence key refinement. Kernel-independent policy.
#pragma once
#include "BTLEAdvServiceTrace.hpp"
#include "BTLEAdvReceiverTailPayload.hpp"
#include "BTLEAdvVerify.hpp"
namespace BTLEAdv {
struct ReceiverRefine {
    bool uuid=false,payload=false,entry=false;
    uint64_t payloadWrites=0,entryWrites=0,rejected=0;
};
static constexpr uint64_t kReceiverHeaderPage=0x5000;
static constexpr uint64_t kReceiverPayloadPage=0x76d000;
static constexpr uint64_t kReceiverEntryPage=0x4a2000;
static_assert(kReceiverPayloadPage>=0x8000,"Initial loader header range must remain immutable");
static_assert(sizeof(kReceiverTailPayload)<=496,"Tail payload exceeds audited padding");
// The page must already have passed the ORIGINAL validator. The caller preserves
// originals and revalidation/APFS integrity semantics; no validation bypass here.
inline bool refineReceiverPage(ReceiverRefine&s,uint8_t*data,size_t size,uint64_t offset,
                               bool valid,bool integrityReady){
    if(!valid||!data||size!=4096||(offset&4095)||!integrityReady)return false;
    if(offset==kReceiverHeaderPage){
        static constexpr uint8_t uuid[]={0x1b,0,0,0,24,0,0,0,0x2d,0x79,0xdb,0xe0,0x3e,0x36,0x33,0x9e,0x8a,0xed,0,0xf9,0x56,0x67,0xb1,0x7d};
        s.uuid=serviceWindow(data,size,offset,0x5130,uuid,sizeof(uuid));
        return false;
    }
    if(!s.uuid)return false;
    if(offset==kReceiverPayloadPage){
        if(!serviceWindow(data,size,offset,0x76d8d0,nullptr,496)){++s.rejected;return false;}
        memcpy(data+0x8d0,kReceiverTailPayload,sizeof(kReceiverTailPayload));
        s.payload=true;++s.payloadWrites;return true;
    }
    if(offset==kReceiverEntryPage){
        // A published payload is mandatory BEFORE redirecting any helper call.
        if(!s.payload)return false;
        static constexpr uint8_t original[]={0x55,0x48,0x89,0xe5,0x41,0x57};
        if(memcmp(data+0xf60,original,sizeof(original))){++s.rejected;return false;}
        const int32_t delta=int32_t(0x7698d0)-int32_t(0x49ef60+5);
        uint8_t replacement[]={0xe9,0,0,0,0,0x90};memcpy(replacement+1,&delta,4);
        memcpy(data+0xf60,replacement,sizeof(replacement));
        s.entry=true;++s.entryWrites;return true;
    }
    return false;
}
// These are the prepare/finish operations used by the kernel wrapper. Its
// per-file mutex stays held through original validation between these calls.
inline const PatchedPage* prepareReceiverValidation(PatchedPages&pages,uint64_t offset,
                                                   uint8_t*data,uint8_t*before){
    const auto *again=patchedPageAt(pages,offset,data);
    if(again)memcpy(data,again->original,kVerifyPage);
    memcpy(before,data,kVerifyPage);
    return again;
}
inline bool finishReceiverValidation(ReceiverRefine&s,PatchedPages&pages,uint64_t offset,
                                    uint8_t*data,const uint8_t*before,const PatchedPage*again,
                                    bool valid,bool integrityReady){
    if(!valid)return false;
    bool changed=false;
    if(again){memcpy(data,again->patched,kVerifyPage);changed=true;}
    else changed=refineReceiverPage(s,data,kVerifyPage,offset,true,integrityReady);
    if(!changed)return false;
    if(recordPatchedPage(pages,offset,before,data))return true;
    // Resource failure never panics or leaves an unrecorded executable patch.
    memcpy(data,before,kVerifyPage);++s.rejected;
    if(offset==kReceiverPayloadPage)s.payload=false;
    if(offset==kReceiverEntryPage)s.entry=false;
    return false;
}

}
