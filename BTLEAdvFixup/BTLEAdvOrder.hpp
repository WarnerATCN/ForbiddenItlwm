// SPDX-License-Identifier: GPL-3.0-only
// Invalidate asynchronous dependent commands when their original intent is superseded.
#pragma once
#include "BTLEAdvHci.hpp"
namespace BTLEAdv {
struct OrderState {
    uint64_t epoch, general, sets[32], mask;
};
struct OrderToken {
    uint64_t epoch, general, revision;
    uint8_t handle;
    bool address;
};
inline void invalidateOrder(OrderState &s) { ++s.epoch; }
inline void noteOrderCommand(OrderState &s, const uint8_t *hci, size_t length) {
    if (!hci || length < 3 || size_t(hci[2]) + 3 > length) return;
    const uint16_t op = uint16_t(hci[0] | hci[1] << 8);
    if ((op == kOpReset && hci[2] == 0) || (op == kOpClearSets && hci[2] == 0))
        invalidateOrder(s);
    else if (op == kOpLeRandomAddress && hci[2] == 6)
        ++s.general;
    else if (((op == kOpSetRandomAddress && hci[2] == 7) ||
              (op == kOpExtAdvParams && hci[2] == 25) ||
              (op == kOpRemoveSet && hci[2] == 1)) && hci[3] < 32)
        ++s.sets[hci[3]];
    else if (op == kOpLeEventMask && hci[2] == 8)
        ++s.mask;
}
inline OrderToken orderToken(const OrderState &s, const Action &action) {
    const bool address = action.sendSetAddress;
    const uint8_t handle = address ? action.output[3] : 0;
    return {s.epoch, s.general, address ? (handle < 32 ? s.sets[handle] : 0) : s.mask, handle, address};
}
inline bool orderCurrent(const OrderState &s, const OrderToken &token) {
    return s.epoch == token.epoch &&
        (token.address ? (token.handle < 32 && s.general == token.general &&
                          s.sets[token.handle] == token.revision) : s.mask == token.revision);
}
}
