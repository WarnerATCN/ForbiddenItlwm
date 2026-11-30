// SPDX-License-Identifier: GPL-3.0-only
#include <BTLEAdvCommandTrace.hpp>
#include <cassert>
#include <cstring>
#include <cstdio>
using namespace BTLEAdv;
int main(){
 CommandTrace s{};const uint8_t command[]={0x35,0x20,7,2,11,12,13,14,15,16};const auto before=command[4];
 noteCommandSent(s,command,sizeof(command),sizeof(command),CommandOrigin::System,2,100);
 const uint8_t reply[]={0x0e,4,1,0x35,0x20,0};noteCommandEvents(s,reply,sizeof(reply),2,110);
 assert(command[4]==before&&s.summary.pending==0&&s.summary.completions==1&&s.summary.creditsKnown&&s.summary.credits==1&&!s.summary.uncertain);
 CommandTraceSnapshot snap{};snapshotCommands(s,snap);assert(snap.count==2&&snap.records[1].command==1&&snap.records[1].origin==uint8_t(CommandOrigin::System)&&snap.records[1].handle==2);
 noteCommandSent(s,command,sizeof(command),sizeof(command),CommandOrigin::System,2,120);noteCommandSent(s,command,sizeof(command),sizeof(command),CommandOrigin::Driver,2,121);
 noteCommandEvents(s,reply,sizeof(reply),2,130);noteCommandEvents(s,reply,sizeof(reply),2,131);snapshotCommands(s,snap);
 assert(s.summary.ambiguous==2&&s.summary.pending==0&&snap.records[snap.count-1].origin==0&&snap.records[snap.count-2].origin==0);
 // A truncated metadata prefix still identifies a large outgoing command; never read its body.
 uint8_t prefix[4]={0x37,0x20,100,3};noteCommandSent(s,prefix,sizeof(prefix),103,CommandOrigin::System,2,140);assert(s.summary.pending==1);
 // Malformed trailing event refuses the entire read and leaves pending ownership intact.
 const uint8_t bad[]={0x0e,4,1,0x37,0x20,0,0xff};const auto completions=s.summary.completions;noteCommandEvents(s,bad,sizeof(bad),2,150);assert(s.summary.completions==completions&&s.summary.pending==1);
 const uint8_t status[]={0x0f,4,0,1,0x37,0x20};noteCommandEvents(s,status,sizeof(status),2,151);assert(s.summary.statuses==1&&s.summary.pending==0);
 noteCommandEvents(s,reply,sizeof(reply),1,155);assert(s.summary.stale==1);
 // New controller epoch clears pending/history; an unobserved completion is unknown.
 noteCommandEvents(s,reply,sizeof(reply),3,160);assert(s.summary.epoch==3&&s.summary.pending==0&&s.summary.unmatched==1);
 for(unsigned i=0;i<100;++i)noteCommandSent(s,command,sizeof(command),sizeof(command),CommandOrigin::Driver,3,170+i);
 assert(s.summary.pending==64&&s.summary.overflow==36&&s.summary.uncertain);snapshotCommands(s,snap);assert(snap.count==64&&snap.records[0].sequence<snap.records[63].sequence);
 // Targeted completions require their status; unknown/vendor return layouts are not guessed.
 const uint8_t shortAck[]={0x0e,3,1,0x35,0x20};const auto priorComplete=s.summary.completions;
 noteCommandEvents(s,shortAck,sizeof(shortAck),3,290);assert(s.summary.completions==priorComplete);
 const uint8_t vendorAck[]={0x0e,4,1,0x01,0xfc,0x42};noteCommandEvents(s,vendorAck,sizeof(vendorAck),3,291);snapshotCommands(s,snap);assert(snap.records[snap.count-1].status==255);
 // Random read buffers remain byte-for-byte unchanged, bounded and sanitizer-clean.
 uint32_t seed=42;uint8_t data[512],copy[512];
 for(unsigned trial=0;trial<20000;++trial){seed=seed*1664525+1013904223;size_t n=seed%513;for(size_t i=0;i<n;++i){seed=seed*1664525+1013904223;data[i]=uint8_t(seed>>24);}memcpy(copy,data,n);noteCommandEvents(s,data,n,3,300+trial);assert(!memcmp(copy,data,n));}
 puts("HCI command trace: origin/credits, ambiguous duplicate ownership, bounded history/pending, epochs, whole-read refusal,20000 immutable input buffers passed; no events consumed/rewritten");
}
