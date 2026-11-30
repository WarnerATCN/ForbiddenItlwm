// SPDX-License-Identifier: GPL-3.0-only
// Read-only HCI command/response observations. No packet bytes are retained.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "BTLEAdvAdvertisementShape.hpp"
namespace BTLEAdv {
enum class CommandOrigin:uint8_t { Unknown,System,Driver };
enum class CommandRecordKind:uint8_t { Sent,Complete,Status };
constexpr size_t kCommandTraceSlots=64;
struct CommandRecord {
    uint64_t sequence{},command{},atNs{};
    uint16_t opcode{};
    uint8_t kind{},origin{},handle{255},status{255},credits{255},aux{},adShape{};
};
struct CommandPending {
    uint64_t command{};uint16_t opcode{};uint8_t origin{},handle{255};bool active{},ambiguous{};
};
struct CommandTraceSummary {
    uint64_t epoch{},sequence{},commands{},completions{},statuses{},invalid{},unmatched{},ambiguous{},overflow{},stale{},lastAckNs{};
    uint32_t pending{};uint8_t credits{};bool creditsKnown{},uncertain{};
};
struct CommandTraceSnapshot { CommandTraceSummary summary{};CommandRecord records[kCommandTraceSlots]{};size_t count{}; };
struct CommandTrace {
    CommandTraceSummary summary{};CommandPending pending[kCommandTraceSlots]{};
    CommandRecord records[kCommandTraceSlots]{};size_t count{},head{};
};
inline void commandRecord(CommandTrace&s,CommandRecord r){
    r.sequence=++s.summary.sequence;s.records[s.head]=r;
    s.head=(s.head+1)%kCommandTraceSlots;if(s.count<kCommandTraceSlots)++s.count;
}
inline bool commandEpoch(CommandTrace&s,uint64_t epoch){
    if(epoch<s.summary.epoch){++s.summary.stale;return false;}
    if(epoch>s.summary.epoch){s=CommandTrace{};s.summary.epoch=epoch;}
    return true;
}
inline void noteCommandSent(CommandTrace&s,const uint8_t*p,size_t captured,size_t transport,
                             CommandOrigin origin,uint64_t epoch,uint64_t now){
    if(!commandEpoch(s,epoch))return;
    if(!p||captured<3||transport>258||transport<3||size_t(p[2])+3!=transport||captured>transport){++s.summary.invalid;return;}
    const uint16_t op=uint16_t(p[0]|p[1]<<8);uint8_t handle=255,aux=p[2];
    if((op==0x2035||op==0x2036||op==0x2037||op==0x2038||op==0x203c)&&captured>=4&&p[3]<32)handle=p[3];
    if(op==0x2039&&captured>=5){aux=p[3];if(p[4]==1&&captured>=6&&p[5]<32)handle=p[5];}
    const uint64_t cmd=++s.summary.commands;CommandPending*slot=nullptr;bool duplicate=false;
    for(auto&x:s.pending){if(!x.active&&!slot)slot=&x;if(x.active&&x.opcode==op){x.ambiguous=true;duplicate=true;}}
    if(slot){*slot={cmd,op,uint8_t(origin),handle,true,duplicate};++s.summary.pending;}
    else{++s.summary.overflow;s.summary.uncertain=true;for(auto&x:s.pending)if(x.active)x.ambiguous=true;}
    if(duplicate)s.summary.uncertain=true;
    CommandRecord r{};r.command=cmd;r.atNs=now;r.opcode=op;r.kind=uint8_t(CommandRecordKind::Sent);r.origin=uint8_t(origin);r.handle=handle;r.aux=aux;
    r.adShape=uint8_t(advertisementShape(p,captured,transport));commandRecord(s,r);
}
inline void noteCommandAck(CommandTrace&s,uint16_t opcode,uint8_t status,uint8_t credits,bool complete,uint64_t now){
    CommandPending*oldest=nullptr;unsigned matches=0;
    for(auto&x:s.pending)if(x.active&&x.opcode==opcode){++matches;if(!oldest||x.command<oldest->command)oldest=&x;}
    CommandRecord r{};r.atNs=now;r.opcode=opcode;r.kind=uint8_t(complete?CommandRecordKind::Complete:CommandRecordKind::Status);r.status=status;r.credits=credits;
    if(!oldest){++s.summary.unmatched;s.summary.uncertain=true;}
    else{
        if(matches==1&&!oldest->ambiguous){r.command=oldest->command;r.origin=oldest->origin;r.handle=oldest->handle;}
        else{++s.summary.ambiguous;s.summary.uncertain=true;for(auto&x:s.pending)if(x.active&&x.opcode==opcode)x.ambiguous=true;}
        oldest->active=false;--s.summary.pending;
    }
    s.summary.creditsKnown=true;s.summary.credits=credits;s.summary.lastAckNs=now;
    ++(complete?s.summary.completions:s.summary.statuses);commandRecord(s,r);
}
inline bool knownCommandStatus(uint16_t op){
    return op==0x0c03||op==0x2001||op==0x2005||op==0x2035||op==0x2036||op==0x2037||op==0x2038||op==0x2039||op==0x203c||op==0x203d;
}
inline void noteCommandEvents(CommandTrace&s,const uint8_t*p,size_t n,uint64_t epoch,uint64_t now){
    if(!commandEpoch(s,epoch))return;
    if(!p||n>512){++s.summary.invalid;return;}
    // Validate every event boundary before interpreting any completion.
    for(size_t at=0;at<n;){
        if(n-at<2||size_t(p[at+1])+2>n-at){++s.summary.invalid;s.summary.uncertain=true;return;}
        if((p[at]==0x0e&&p[at+1]<3)||(p[at]==0x0f&&p[at+1]!=4)){++s.summary.invalid;s.summary.uncertain=true;return;}
        if(p[at]==0x0e&&knownCommandStatus(uint16_t(p[at+3]|p[at+4]<<8))&&p[at+1]<4){++s.summary.invalid;s.summary.uncertain=true;return;}
        at+=size_t(p[at+1])+2;
    }
    for(size_t at=0;at<n;){
        const size_t size=size_t(p[at+1])+2;
        if(p[at]==0x0e){const uint16_t op=uint16_t(p[at+3]|p[at+4]<<8);noteCommandAck(s,op,size>5&&knownCommandStatus(op)?p[at+5]:255,p[at+2],true,now);}
        else if(p[at]==0x0f){const uint16_t op=uint16_t(p[at+4]|p[at+5]<<8);noteCommandAck(s,op,p[at+2],p[at+3],false,now);}
        at+=size;
    }
}
inline void snapshotCommands(const CommandTrace&s,CommandTraceSnapshot&out){
    out.summary=s.summary;out.count=s.count;
    for(size_t i=0;i<s.count;++i)out.records[i]=s.records[(s.head+kCommandTraceSlots-s.count+i)%kCommandTraceSlots];
}
}
