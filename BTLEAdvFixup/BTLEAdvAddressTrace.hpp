// SPDX-License-Identifier: GPL-3.0-only
// Read-only observations of bluetoothd's address commands, not controller acknowledgements.
#pragma once
#include "BTLEAdvHci.hpp"

namespace BTLEAdv {
struct AddressTrace {
    uint8_t general[6], sets[32][6];
    bool haveGeneral;
    uint32_t knownSets;
    uint64_t sequence, generalWrites, setWrites, assignments, changes, repeats;
    uint64_t resets, removals, clears, controllers, lastChangeNs;
};
inline void forgetTraceAddresses(AddressTrace &s) {
    s.haveGeneral = false;
    s.knownSets = 0;
    // Unknown slots are never compared. Counters survive resets and controller replacement.
}
inline void traceControllerChanged(AddressTrace &s) {
    forgetTraceAddresses(s);
    ++s.controllers;
    ++s.sequence;
}
inline bool traceAddressCommand(AddressTrace &s, const uint8_t *hci, size_t length, uint64_t nowNs) {
    if (!hci || length < 3 || size_t(hci[2]) + 3 > length)
        return false;
    const uint16_t op = uint16_t(hci[0] | hci[1] << 8);
    uint8_t *previous = nullptr;
    const uint8_t *address = nullptr;
    bool known = false;
    if (op == kOpLeRandomAddress && hci[2] == 6) {
        if (same(hci + 3, kFixedPatcherAddress)) return false;
        previous = s.general; address = hci + 3; known = s.haveGeneral;
        s.haveGeneral = true;
        ++s.generalWrites;
    } else if (op == kOpSetRandomAddress && hci[2] == 7 && hci[3] < 32) {
        if (same(hci + 4, kFixedPatcherAddress)) return false;
        previous = s.sets[hci[3]]; address = hci + 4;
        known = (s.knownSets & (1U << hci[3])) != 0;
        s.knownSets |= 1U << hci[3];
        ++s.setWrites;
    } else if (op == kOpReset && hci[2] == 0) {
        forgetTraceAddresses(s); ++s.resets;
    } else if (op == kOpRemoveSet && hci[2] == 1 && hci[3] < 32) {
        s.knownSets &= ~(1U << hci[3]); ++s.removals;
    } else if (op == kOpClearSets && hci[2] == 0) {
        s.knownSets = 0; ++s.clears;
    } else {
        return false;
    }
    if (address) {
        if (!known) ++s.assignments;
        else if (same(previous, address)) ++s.repeats;
        else { ++s.changes; s.lastChangeNs = nowNs; }
        for (unsigned i = 0; i < 6; ++i) previous[i] = address[i];
    }
    ++s.sequence;
    return true;
}
}
