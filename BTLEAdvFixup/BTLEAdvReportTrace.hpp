// SPDX-License-Identifier: GPL-3.0-only
// Read-only complete HCI advertising-report observations. No identity rewriting.
#pragma once
#include <stddef.h>
#include <stdint.h>
namespace BTLEAdv {
constexpr unsigned kReportTraceSlots = 64;
constexpr uint64_t kReportRecentNs = 45000000000ULL;
struct ReportSummary {
    uint64_t sequence, reads, readFailures, oversize, epochs, staleReads;
    uint64_t events, legacy, extended, fragments, truncated, malformed, airdrop;
    uint64_t assignments, evictions, keyChanges, tagChanges, sidChanges, typeChanges;
    uint64_t sameKeyRecentNew, oldReportsAfterNew, lastPairNs, previousLastSeenAgeNs;
    uint64_t oldLabel, newLabel, lastOldReportNs;
    uint8_t oldType, newType, oldSID, newSID, sameTag;
};
struct ReportIdentity {
    uint8_t address[6], type, sid, key[8], tag[3];
    uint64_t label, firstNs, lastNs, firstOrder;
};
struct ReportTrace { ReportSummary summary; ReportIdentity identities[kReportTraceSlots]; uint64_t observedOrder; };
inline bool reportBytesEqual(const uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i=0;i<n;++i) if (a[i]!=b[i]) return false;
    return true;
}
inline void resetReportIdentities(ReportTrace &s) {
    for (auto &entry:s.identities) entry = {};
    s.summary.lastPairNs=s.summary.previousLastSeenAgeNs=s.summary.oldLabel=s.summary.newLabel=s.summary.lastOldReportNs=0;
    s.summary.oldType=s.summary.newType=s.summary.oldSID=s.summary.newSID=s.summary.sameTag=0;
    ++s.summary.epochs; ++s.summary.sequence;
}
// Apple manufacturer data is a sequence of type/length TLVs after the company ID.
// Only the complete version-2/3 AirDrop formats are interpreted. Their tag/hash
// layout is independently checked against CBDevice on both tested OS builds.
// 0=absent/unsupported, 1=found,
// -1=malformed/ambiguous. This deliberately does not reassemble fragments.
inline int reportAirDrop(const uint8_t *data, size_t size, uint8_t *key, uint8_t *tag) {
    bool found=false, seen=false;
    for (size_t at=0;at<size;) {
        const size_t n=data[at++];
        if (!n) break;
        if (n>size-at) return -1;
        if (data[at]==0xff && n>=3 && data[at+1]==0x4c && data[at+2]==0) {
            size_t p=at+3, end=at+n;
            while (p<end) {
                if (end-p<2) return -1;
                const uint8_t type=data[p++]; const size_t length=data[p++];
                if (length>end-p) return -1;
                if (type==5 && length==18 && (data[p]&0x40) && (data[p+8]==2||data[p+8]==3)) {
                    if (seen) return -1;
                    seen=true;
                    bool nonzero=false;
                    for (unsigned i=0;i<8;++i) {key[i]=data[p+9+i];nonzero|=key[i]!=0;}
                    for (unsigned i=0;i<3;++i) tag[i]=data[p+1+i];
                    found=nonzero;
                }
                p+=length;
            }
        }
        at+=n;
    }
    return found?1:0;
}
inline bool reportRecent(const ReportIdentity &entry, uint64_t now) {
    return entry.label && now>=entry.lastNs && now-entry.lastNs<=kReportRecentNs;
}
inline bool noteReportIdentity(ReportTrace &s, const uint8_t *address, uint8_t type, uint8_t sid,
                               const uint8_t *key, const uint8_t *tag, uint64_t now) {
    auto &out=s.summary;
    const uint64_t order=++s.observedOrder;
    ReportIdentity *entry=nullptr, *empty=nullptr, *oldest=&s.identities[0];
    for (auto &e:s.identities) {
        if (e.label && e.type==type && reportBytesEqual(e.address,address,6)) entry=&e;
        if (!e.label && !empty) empty=&e;
        if (e.lastNs<oldest->lastNs) oldest=&e;
    }
    const bool fresh=entry==nullptr;
    bool changed=fresh;
    if (fresh) {
        entry=empty?empty:oldest;
        if (entry->label) ++out.evictions;
        for (const auto &e:s.identities)
            if (e.label && e.type!=type && reportBytesEqual(e.address,address,6) && reportRecent(e,now))
                {++out.typeChanges;break;}
        *entry={}; entry->label=++out.assignments; entry->firstNs=now; entry->firstOrder=order;
        for (unsigned i=0;i<6;++i) entry->address[i]=address[i];
        entry->type=type; entry->sid=sid;
    } else {
        if (!reportBytesEqual(entry->key,key,8)) {++out.keyChanges;entry->firstNs=now; entry->firstOrder=order;changed=true;}
        if (!reportBytesEqual(entry->tag,tag,3)) {++out.tagChanges;changed=true;}
        if (entry->sid!=sid) {++out.sidChanges;changed=true;}
    }
    // 'Recent' means heard within the observation window, not simultaneously
    // advertising. oldReportsAfterNew is the separate evidence for that ordering.
    const ReportIdentity *previous=nullptr;
    bool oldReport=false;
    for (const auto &e:s.identities) {
        if (&e==entry || !reportRecent(e,now) || !reportBytesEqual(e.key,key,8)) continue;
        if (fresh && (!previous || e.lastNs>previous->lastNs)) previous=&e;
        if (!fresh && e.firstOrder>entry->firstOrder) oldReport=true;
    }
    if (previous) {
        ++out.sameKeyRecentNew;out.lastPairNs=now;out.previousLastSeenAgeNs=now-previous->lastNs;
        out.oldLabel=previous->label;out.newLabel=entry->label;
        out.oldType=previous->type;out.newType=type;out.oldSID=previous->sid;out.newSID=sid;
        out.sameTag=reportBytesEqual(previous->tag,tag,3)?1:0;changed=true;
    }
    if (oldReport) {++out.oldReportsAfterNew;out.lastOldReportNs=now;}
    for (unsigned i=0;i<8;++i) entry->key[i]=key[i];
    for (unsigned i=0;i<3;++i) entry->tag[i]=tag[i];
    entry->sid=sid; entry->lastNs=now;
    return changed;
}
inline bool traceAdvertisingEvent(ReportTrace &s, const uint8_t *event, size_t size, uint64_t now) {
    if (!event || size<2) {++s.summary.malformed;return true;}
    const size_t end=size_t(event[1])+2;
    if (end!=size) {++s.summary.malformed;return true;}
    if (event[0]!=0x3e || size<4 || (event[2]!=2 && event[2]!=0x0d)) return false;
    const bool extended=event[2]==0x0d;
    const size_t header=extended?24:9;
    const unsigned count=event[3];
    // Validate the entire event before recording any identities from it.
    size_t at=4;
    for (unsigned i=0;i<count;++i) {
        if (end-at<header) {++s.summary.malformed;return true;}
        const size_t length=event[at+header-1];
        const size_t bytes=header+length+(extended?0:1); // legacy RSSI follows data
        if (bytes>end-at) {++s.summary.malformed;return true;}
        at+=bytes;
    }
    if (!count || at!=end) {++s.summary.malformed;return true;}
    ++s.summary.events; at=4; bool changed=false;
    for (unsigned i=0;i<count;++i) {
        const uint8_t *r=event+at; const size_t length=r[header-1];
        if (extended) ++s.summary.extended; else ++s.summary.legacy;
        const unsigned status=extended?((r[0]>>5)&3):0;
        if (status) {
            if (status==1) ++s.summary.fragments;
            else if (status==2) ++s.summary.truncated;
            else ++s.summary.malformed;
        } else {
            uint8_t key[8]{},tag[3]{};
            const int parsed=reportAirDrop(r+header,length,key,tag);
            if (parsed<0) ++s.summary.malformed;
            if (parsed>0) {
                ++s.summary.airdrop;
                const uint8_t type=r[extended?2:1],sid=extended?r[11]:0xff;
                if (type<=3)
                    changed=noteReportIdentity(s,r+(extended?3:2),type,sid,key,tag,now)||changed;
            }
        }
        at+=header+length+(extended?0:1);
    }
    return changed;
}
// A USB completion can contain several HCI events. An incomplete/oversize read
// is counted; its tail is never interpreted as a complete advertising report.
inline bool traceReportRead(ReportTrace &s, const uint8_t *bytes, size_t size, uint64_t now) {
    ++s.summary.reads; ++s.summary.sequence;
    bool changed=false;
    for (size_t at=0;at<size;) {
        if (size-at<2) {++s.summary.malformed;return true;}
        const size_t length=size_t(bytes[at+1])+2;
        if (length>size-at) {++s.summary.malformed;return true;}
        changed=traceAdvertisingEvent(s,bytes+at,length,now)||changed;at+=length;
    }
    return changed || s.summary.reads%64==0;
}
}
