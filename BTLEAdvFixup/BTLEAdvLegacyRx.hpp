// SPDX-License-Identifier: GPL-3.0-only
// Conservative standard legacy representation of legacy PDUs carried in an
// Extended Advertising Report. Never merges addresses or changes advertising data.
#pragma once
#include <stdint.h>
#include <stddef.h>
namespace BTLEAdv {
enum class LegacyRxResult : uint8_t { NotTarget, Converted, Framing, NonLegacyOrPartial, Metadata, Buffer };
inline bool legacyReportType(uint16_t properties, uint8_t &type) {
    switch (properties) {
        case 0x10:type=3;return true; // ADV_NONCONN_IND
        case 0x12:type=2;return true; // ADV_SCAN_IND
        case 0x13:type=0;return true; // ADV_IND
        case 0x1a:case 0x1b:type=4;return true; // SCAN_RSP, either scannable source
        default:return false; // directed, non-legacy, partial or reserved: preserve original
    }
}
inline LegacyRxResult convertLegacyReport(const uint8_t *input, size_t size,
                                          uint8_t *output, size_t capacity, size_t &used) {
    used=0;
    if (!input || size<3) return LegacyRxResult::NotTarget;
    if (input[0]!=0x3e || input[2]!=0x0d) return LegacyRxResult::NotTarget;
    if (size<4 || size_t(input[1])+2!=size || !input[3]) return LegacyRxResult::Framing;
    const unsigned count=input[3];size_t at=4,needed=4;
    // Validate every report before touching output, so a mixed report packet is
    // forwarded entirely unchanged instead of losing its non-legacy metadata.
    for (unsigned i=0;i<count;++i) {
        if (size-at<24) return LegacyRxResult::Framing;
        const auto *r=input+at;const size_t n=r[23];
        if (n>size-at-24) return LegacyRxResult::Framing;
        uint8_t type;
        if (!legacyReportType(uint16_t(r[0]|uint16_t(r[1])<<8),type))
            return LegacyRxResult::NonLegacyOrPartial;
        // No SID, secondary PHY, periodic interval, directed target or known TX
        // power may be discarded. Only the fields implicit in a legacy report
        // can be represented this way. Address type (including resolved types),
        // address, PDU category, RSSI and the complete AD bytes are copied exactly.
        bool directed=false;for (unsigned j=17;j<23;++j) directed|=r[j]!=0;
        if (n>31 || r[2]>3 || r[9]!=1 || r[10]!=0 || r[11]!=0xff || r[12]!=0x7f ||
            r[14]!=0 || r[15]!=0 || (r[16]!=0 && r[16]!=0xff) || directed)
            return LegacyRxResult::Metadata;
        needed+=10+n;at+=24+n;
    }
    if (at!=size) return LegacyRxResult::Framing;
    if (!output || needed>capacity) return LegacyRxResult::Buffer;
    // Separate buffers are required: never mutate an input while validating or
    // copying it. Numeric range comparisons avoid undefined pointer ordering.
    const uintptr_t in=reinterpret_cast<uintptr_t>(input),out=reinterpret_cast<uintptr_t>(output);
    if ((out>=in && out-in<size) || (in>=out && in-out<needed)) return LegacyRxResult::Buffer;
    output[0]=0x3e;output[1]=uint8_t(needed-2);output[2]=2;output[3]=uint8_t(count);
    at=4;size_t dst=4;
    for (unsigned i=0;i<count;++i) {
        const auto *r=input+at;const size_t n=r[23];uint8_t type=0;
        legacyReportType(uint16_t(r[0]|uint16_t(r[1])<<8),type);
        output[dst]=type;output[dst+1]=r[2];
        for (unsigned j=0;j<6;++j) output[dst+2+j]=r[3+j];
        output[dst+8]=uint8_t(n);
        for (size_t j=0;j<n;++j) output[dst+9+j]=r[24+j];
        output[dst+9+n]=r[13]; // signed RSSI is an unchanged octet
        dst+=10+n;at+=24+n;
    }
    used=needed;return LegacyRxResult::Converted;
}
}
