// SPDX-License-Identifier: GPL-2.0-only
// Bounded evidence that this peer just sent local unicast payload on our channel.
// This affects reply timing only; it is not authentication or peer identity.
#pragma once
#include <stdint.h>
namespace ItlAWDL {
constexpr uint64_t kReceiveReplyWindowUS = 100000;
struct ReceiveReplyHint {
    uint64_t lastUS = 0;
    uint32_t generation = 0, listener = 0, epoch = 0;
    void clear() { *this = ReceiveReplyHint{}; }
    bool note(uint64_t now, uint32_t gen, uint32_t token, uint32_t ownerEpoch,
              bool localUnicastPayload, bool homeChannel) {
        if (!now || !localUnicastPayload || !homeChannel) return false;
        if (lastUS && generation == gen && listener == token && epoch == ownerEpoch && now < lastUS)
            return false; // a late observation cannot move this context's clock backwards
        generation = gen; listener = token; epoch = ownerEpoch; lastUS = now;
        return true;
    }
    bool active(uint64_t now, uint32_t gen, uint32_t token, uint32_t ownerEpoch, bool homeChannel) const {
        return homeChannel && lastUS && now >= lastUS && now - lastUS < kReceiveReplyWindowUS &&
            generation == gen && listener == token && epoch == ownerEpoch;
    }
};
}
