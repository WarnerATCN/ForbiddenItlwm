// SPDX-License-Identifier: GPL-2.0-only
#include "../include/AWDLReceiveReply.hpp"
#include "../include/AWDLPeerSchedule.hpp"
#include <cassert>
#include <cstdio>
int main(){
    using namespace ItlAWDL;
    ReceiveReplyHint h;
    assert(!h.active(100,1,2,3,true));
    assert(!h.note(100,1,2,3,false,true)); // discovery/ACK/small/multicast/not local
    assert(!h.note(100,1,2,3,true,false)); // observation from another channel
    assert(!h.note(0,1,2,3,true,true));
    assert(!h.active(100,1,2,3,true));
    assert(h.note(100,1,2,3,true,true));
    assert(!h.active(100,1,2,3,false));
    assert(h.active(100,1,2,3,true));assert(h.active(100+kReceiveReplyWindowUS-1,1,2,3,true));
    assert(!h.active(99,1,2,3,true));assert(!h.active(100+kReceiveReplyWindowUS,1,2,3,true));
    assert(!h.active(100,9,2,3,true));assert(!h.active(100,1,9,3,true));assert(!h.active(100,1,2,9,true));
    assert(!h.note(1000,1,2,3,false,true));assert(h.lastUS==100); // unrelated packets cannot extend it
    assert(!h.note(99,1,2,3,true,true));assert(h.lastUS==100);
    h.clear();assert(!h.active(100,1,2,3,true));
    assert(h.note(UINT64_MAX-10,1,2,3,true,true));assert(!h.active(1,1,2,3,true));
    // The schedule remains unchanged; the candidate is a bounded, opt-in gate
    // decision, not an advertised availability or regulatory channel rewrite.
    PeerSchedule p{};p.assumeZero=true;p.valid=true;p.heardUS=1000000;
    p.anchorEndUS=1065536;p.eawUS=65536;p.ourChannel=149;
    for(auto &c:p.channels)c=6;
    assert(p.sendGate(1020000,false,4000)==PeerSchedule::SendGate::Away);
    h.clear();assert(h.note(1020000,1,2,3,true,true));
    assert(h.active(1020001,1,2,3,true));
    assert(p.sendGate(1020001,false,4000)==PeerSchedule::SendGate::Away);
    assert(!h.active(1120000,1,2,3,true));
    puts("receive reply hint: local/home-channel qualification, 100 ms bound, listener/generation/epoch isolation, non-extension, clock reversal, reset and unchanged schedule passed");
}
