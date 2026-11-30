// SPDX-License-Identifier: GPL-3.0-only
// Experimental one-shot data substitution planner; no I/O, addresses or events are generated.
// State describes outgoing intent only, never controller acceptance or on-air delivery.
// Autonomous advertising needs no periodic host refresh; age follows data/enable lifecycle.
#pragma once
#include "BTLEAdvAirDropRetirement.hpp"
#include "BTLEAdvRetirementCarrier.hpp"
namespace BTLEAdv {
constexpr size_t kWithdrawalCommandMax=258;
constexpr uint64_t kWithdrawalStableNs=30000000000ULL,kWithdrawalLeaseNs=15000000000ULL;
struct WithdrawalPeer {
    RetirementCarrier carrier{};
    uint8_t command[kWithdrawalCommandMax]{};
    uint16_t length{};uint64_t generation{},firstNs{},lastNs{},lastDisableNs{};
    uint64_t enabledSinceNs{};uint32_t hits{};
    uint8_t parameterBytes[28]{},adTypes[32]{},adTypeCount{};uint16_t dataBytes{};
    bool profileKnown{},hasAirDrop{},typesTruncated{},parameters{},legacyRandom{},enabled{},everEnabled{},unlimitedEnable{};
};
struct WithdrawalSummary {
    uint64_t epoch{},observed{},eligible{},committed{},expired{},stale{},usbCompleted{},usbFailed{},lastFireNs{},armUntilNs{};
    uint32_t lastStatus{},lastBytes{};uint16_t lastLength{},lastPadding{};
    uint8_t lastHandle{255};bool armed{},consumed{};
};
// One explicitly armed campaign may cover identical native follower writes.
// It never submits a command itself, changes identity, or invents source data.
constexpr uint64_t kWithdrawalWindowNs=20000000000ULL;
constexpr uint8_t kWithdrawalWindowCopies=8;
struct WithdrawalWindow {
    uint8_t original[kWithdrawalCommandMax]{},replacement[kWithdrawalCommandMax]{};
    uint64_t epoch{},firstNs{},untilNs{},lastRepeatNs{};
    uint16_t length{},padding{};uint8_t handle{255},remaining{};bool active{};
};
struct WithdrawalProbe { WithdrawalSummary summary{};WithdrawalPeer peers[32]{};WithdrawalWindow window{};bool carrierMode{},windowEnabled{}; };
struct WithdrawalPlan {
    uint8_t original[kWithdrawalCommandMax]{},replacement[kWithdrawalCommandMax]{};
    uint64_t epoch{},generation{};uint16_t length{},padding{};uint8_t handle{255};bool continuation{};
};
// Caller holds the controller lock. A conflicting live OS source is ambiguous.
inline const RetirementCarrier*selectRetirementCarrier(const WithdrawalProbe&s,uint8_t target,uint64_t now){
    const RetirementCarrier*chosen=nullptr;
    for(unsigned handle=0;handle<32;++handle){const auto&p=s.peers[handle];
        if(handle==target||p.carrier.length!=10||p.hasAirDrop||!p.profileKnown||!p.parameters||!p.legacyRandom||!p.enabled||!p.unlimitedEnable||now<p.carrier.capturedNs||now-p.carrier.capturedNs>10000000000ULL)continue;
        if(chosen&&memcmp(chosen->block,p.carrier.block,10)!=0)return nullptr;
        chosen=&p.carrier;
    }
    return chosen;
}
inline void invalidateWithdrawalPeer(WithdrawalPeer&p){const auto g=p.generation+1;p={};p.generation=g;}
inline void invalidateWithdrawal(WithdrawalProbe&s){
    if(s.summary.armed){++s.summary.stale;s.summary.armed=false;s.summary.armUntilNs=0;}
    s.window.active=false;++s.summary.epoch;for(auto&p:s.peers)invalidateWithdrawalPeer(p);
    // Reset/re-enumeration never re-arms a consumed one-shot.
}
inline bool armWithdrawal(WithdrawalProbe&s,uint64_t now){
    if(s.summary.consumed||s.summary.armed||now>UINT64_MAX-kWithdrawalLeaseNs)return false;
    s.summary.armed=true;s.summary.armUntilNs=now+kWithdrawalLeaseNs;return true;
}
inline void disarmWithdrawal(WithdrawalProbe&s){s.summary.armed=false;s.summary.armUntilNs=0;s.window.active=false;}
inline void clearWithdrawalProfile(WithdrawalProbe&s,uint8_t handle,bool verifiedNoAirDrop=false){
    const bool unrelated=verifiedNoAirDrop&&handle<32&&!s.peers[handle].hasAirDrop&&!s.peers[handle].length;
    if(!unrelated)s.window.active=false;
    if(s.summary.armed&&!unrelated){++s.summary.stale;disarmWithdrawal(s);}
    if(handle<32){auto&p=s.peers[handle];p.carrier={};++p.generation;p.length=0;p.firstNs=p.lastNs=0;p.hits=0;p.profileKnown=false;p.hasAirDrop=false;p.dataBytes=0;p.adTypeCount=0;p.typesTruncated=false;}
    else invalidateWithdrawal(s);
}
// Public readiness reports outgoing intent only and never asserts HCI acceptance.
inline uint32_t withdrawalReadiness(const WithdrawalPeer&p,uint64_t now){
    uint32_t reasons=0;
    if(!p.parameters||!p.legacyRandom)reasons|=1;
    if(!p.profileKnown||!p.hasAirDrop||!p.length)reasons|=2;
    if(!p.everEnabled||(!p.enabled&&(now<p.lastDisableNs||now-p.lastDisableNs>1000000000ULL)))reasons|=4;
    // Address/parameter changes invalidate firstNs and the complete-byte profile.
    // A normal disable/enable cycle of the SAME identity does not invalidate
    // receiver exposure history; requiring another30s after every enable made
    // the real5s follower writes ineligible despite minutes of identical data.
    if(now<p.firstNs||now-p.firstNs<kWithdrawalStableNs)reasons|=8;
    if(!p.unlimitedEnable)reasons|=16;
    return reasons;
}
inline void describeWithdrawalData(WithdrawalPeer&p,const uint8_t*b,size_t n,bool airDrop){
    p.profileKnown=true;p.hasAirDrop=airDrop;p.dataBytes=uint16_t(n);p.adTypeCount=0;p.typesTruncated=false;
    for(size_t at=0;at<n&&b[at];at+=size_t(b[at])+1){
        if(size_t(b[at])+1>n-at){p.profileKnown=false;break;}
        if(p.adTypeCount<sizeof(p.adTypes))p.adTypes[p.adTypeCount++]=b[at+1];else p.typesTruncated=true;
    }
}
inline bool withdrawalArmed(WithdrawalProbe&s,uint64_t now){
    if(s.window.active&&now>=s.window.untilNs)s.window.active=false;
    if(s.summary.armed&&now>=s.summary.armUntilNs){disarmWithdrawal(s);++s.summary.expired;}
    return s.summary.armed&&!s.summary.consumed;
}
inline void noteWithdrawalIntent(WithdrawalProbe&s,const uint8_t*b,size_t captured,size_t transport,uint64_t now){
    if(!b||captured<3||transport<3||transport>kWithdrawalCommandMax||captured>transport||size_t(b[2])+3!=transport)return;
    const uint16_t op=uint16_t(b[0]|b[1]<<8);
    if((op==0x2036||op==0x2039||op==0x2035||op==0x203c)&&captured!=transport){invalidateWithdrawal(s);return;}
    if((op==0x0c03||op==0x203d)&&transport==3){invalidateWithdrawal(s);return;}
    if(op==0x2005&&transport==9){invalidateWithdrawal(s);return;}
    if(op==0x2035&&transport==10&&captured>=4&&b[3]<32){s.window.active=false;if(s.summary.armed){++s.summary.stale;disarmWithdrawal(s);}invalidateWithdrawalPeer(s.peers[b[3]]);return;}
    if(op==0x203c&&transport==4&&captured==4&&b[3]<32){s.window.active=false;if(s.summary.armed){++s.summary.stale;disarmWithdrawal(s);}invalidateWithdrawalPeer(s.peers[b[3]]);return;}
    if(op==0x2037&&captured>=7&&(b[3]>=32||b[4]!=3||b[5]>1||size_t(b[6])+7!=transport)){clearWithdrawalProfile(s,b[3]);return;}
    if(op==0x2036&&transport==28&&captured==28&&b[3]<32){
        auto&p=s.peers[b[3]];const uint16_t properties=uint16_t(b[4]|b[5]<<8);
        const bool safe=(properties==0x10||properties==0x12||properties==0x13)&&b[13]==1;
        if(p.parameters&&memcmp(p.parameterBytes,b,28)!=0){if(s.summary.armed&&(p.hasAirDrop||p.length)){++s.summary.stale;disarmWithdrawal(s);}invalidateWithdrawalPeer(p);}
        memcpy(p.parameterBytes,b,28);p.parameters=true;p.legacyRandom=safe;return;
    }
    if((op==0x2036&&transport!=28)||(op==0x2035&&transport!=10)||(op==0x203c&&transport!=4)||(op==0x2039&&transport<5)){invalidateWithdrawal(s);return;}
    if(op==0x2039&&captured==transport&&transport>=5){
        const size_t n=b[4];if(b[3]>1||n>32||transport!=5+4*n||(b[3]&&!n)){invalidateWithdrawal(s);return;}
        for(size_t i=0;i<n;++i)if(b[5+4*i]>=32){invalidateWithdrawal(s);return;}
        if(!b[3]&&!n){for(auto&p:s.peers){if(p.enabled)++p.generation;p.enabled=false;p.lastDisableNs=now;}return;}
        for(size_t i=0;i<n;++i){auto&p=s.peers[b[5+4*i]];const bool enable=b[3]!=0;
            const bool unlimited=!b[6+4*i]&&!b[7+4*i]&&!b[8+4*i];
            if(enable!=p.enabled||(enable&&unlimited!=p.unlimitedEnable))++p.generation;
            if(enable&&!p.enabled)p.enabledSinceNs=now;
            p.enabled=enable;if(p.enabled){p.everEnabled=true;p.unlimitedEnable=unlimited;}else p.lastDisableNs=now;
        }
    }
}
inline bool planWithdrawal(WithdrawalProbe&s,const uint8_t*b,size_t captured,size_t transport,uint64_t now,WithdrawalPlan&out){
    withdrawalArmed(s,now);
    if(!b||captured!=transport||captured<7||captured>kWithdrawalCommandMax||b[0]!=0x37||b[1]!=0x20||size_t(b[2])+3!=captured||b[3]>=32||b[4]!=3||b[5]>1||size_t(b[6])+7!=captured)return false;
    uint8_t retired[kRetirementMaxData]{};size_t written=0;
    auto resultKind=buildAirDropRetirement(b+7,b[6],retired,sizeof(retired),written);
    if(resultKind!=RetirementDataResult::Ready){
        clearWithdrawalProfile(s,b[3],resultKind==RetirementDataResult::NoAirDrop);
        if(resultKind==RetirementDataResult::NoAirDrop){
            describeWithdrawalData(s.peers[b[3]],b+7,b[6],false);
            if(s.carrierMode)captureRetirementCarrier(b+7,b[6],now,s.peers[b[3]].carrier);
        }
        return false;
    }
    auto&p=s.peers[b[3]];p.carrier={};describeWithdrawalData(p,b+7,b[6],true);++s.summary.observed;
    if(p.length!=captured||memcmp(p.command,b,captured)!=0||now<p.lastNs){
        s.window.active=false;
        if(s.summary.armed){++s.summary.stale;disarmWithdrawal(s);}
        ++p.generation;p.length=uint16_t(captured);memset(p.command,0,sizeof(p.command));memcpy(p.command,b,captured);p.firstNs=p.lastNs=now;p.hits=1;return false;
    }
    p.lastNs=now;
    if(p.hits!=UINT32_MAX)++p.hits;
    const bool continuation=s.summary.consumed&&s.window.active;
    if(continuation){
        const auto&w=s.window;
        if(!s.windowEnabled||!s.carrierMode||!w.remaining||now>=w.untilNs||w.epoch!=s.summary.epoch||
           w.handle!=b[3]||w.firstNs!=p.firstNs||w.length!=captured||memcmp(w.original,b,captured)||withdrawalReadiness(p,now)){
            s.window.active=false;return false;
        }
    }else if(!withdrawalArmed(s,now)||withdrawalReadiness(p,now))return false;
    if(s.carrierMode){
        const auto*source=selectRetirementCarrier(s,b[3],now);
        if(!source){if(continuation)s.window.active=false;return false;}
        resultKind=buildRetirementWithCarrier(b+7,b[6],*source,retired,sizeof retired,written);
        if(resultKind!=RetirementDataResult::Ready||written>b[6])return false;
    }
    WithdrawalPlan result{};result.epoch=s.summary.epoch;result.generation=p.generation;result.handle=b[3];result.length=uint16_t(captured);result.padding=uint16_t(b[6]-written);
    memcpy(result.original,b,captured);memcpy(result.replacement,b,captured);
    // Keep HCI command/parameter/data lengths unchanged. A zero-length AD item
    // terminates the list; all space freed by removing type 05 is zero padding.
    memset(result.replacement+7,0,b[6]);memcpy(result.replacement+7,retired,written);
    result.continuation=continuation;
    if(continuation&&memcmp(result.replacement,s.window.replacement,captured)){
        s.window.active=false;return false;
    }
    out=result;++s.summary.eligible;return true;
}
inline bool commitWithdrawal(WithdrawalProbe&s,const WithdrawalPlan&p,uint64_t now){
    withdrawalArmed(s,now);
    if(p.handle>=32||p.length<7||p.length>kWithdrawalCommandMax)return false;
    if(p.continuation){
        const auto&w=s.window;
        if(!s.windowEnabled||!s.carrierMode||!s.summary.consumed||!w.active||!w.remaining||now>=w.untilNs||
           w.epoch!=s.summary.epoch||w.handle!=p.handle||w.firstNs!=s.peers[p.handle].firstNs||
           w.length!=p.length||memcmp(w.original,p.original,p.length)||memcmp(w.replacement,p.replacement,p.length))return false;
    }else if(!withdrawalArmed(s,now))return false;
    auto&peer=s.peers[p.handle];
    if(withdrawalReadiness(peer,now)||p.epoch!=s.summary.epoch||p.generation!=peer.generation||p.length!=peer.length||memcmp(p.original,peer.command,p.length)!=0){if(p.continuation)s.window.active=false;++s.summary.stale;return false;}
    if(s.carrierMode){
        const auto*source=selectRetirementCarrier(s,p.handle,now);
        uint8_t data[kRetirementMaxData]{};size_t n=0;bool match=false;
        if(source&&buildRetirementWithCarrier(p.original+7,p.original[6],*source,data,sizeof data,n)==RetirementDataResult::Ready&&n<=p.original[6]){
            match=memcmp(p.replacement+7,data,n)==0;
            for(size_t i=n;i<p.original[6];++i)match&=p.replacement[7+i]==0;
        }
        if(!match){s.window.active=false;++s.summary.stale;return false;}
    }
    if(p.continuation){
        --s.window.remaining;s.window.lastRepeatNs=now;
        if(!s.window.remaining)s.window.active=false;
        ++s.summary.committed;return true;
    }
    if(s.windowEnabled&&s.carrierMode&&now<=UINT64_MAX-kWithdrawalWindowNs){
        auto&w=s.window;w={};w.active=true;w.epoch=s.summary.epoch;w.firstNs=peer.firstNs;
        w.untilNs=now+kWithdrawalWindowNs;w.handle=p.handle;w.length=p.length;w.padding=p.padding;w.remaining=kWithdrawalWindowCopies-1;
        memcpy(w.original,p.original,p.length);memcpy(w.replacement,p.replacement,p.length);
    }
    s.summary.armed=false;s.summary.consumed=true;++s.summary.committed;s.summary.lastFireNs=now;s.summary.lastLength=p.length;s.summary.lastPadding=p.padding;s.summary.lastHandle=p.handle;return true;
}
inline void completeWithdrawal(WithdrawalProbe&s,bool success,uint32_t status,uint32_t bytes){
    ++s.summary.usbCompleted;if(!success){++s.summary.usbFailed;s.window.active=false;}s.summary.lastStatus=status;s.summary.lastBytes=bytes;
}
}
