#include <BTLEAdvAddressTrace.hpp>
#include <cassert>
#include <cstring>
#include <cstdio>
using namespace BTLEAdv;
int main() {
    AddressTrace s{};
    const uint8_t first[] = {5, 0x20, 6, 1, 2, 3, 4, 5, 0xc6};
    uint8_t changed[sizeof(first)]; memcpy(changed, first, sizeof(first)); changed[3] = 2;
    uint8_t set[] = {0x35, 0x20, 7, 31, 1, 2, 3, 4, 5, 0xc6};
    traceControllerChanged(s);
    assert(traceAddressCommand(s, first, sizeof(first), 10));
    assert(traceAddressCommand(s, first, sizeof(first), 20));
    assert(traceAddressCommand(s, changed, sizeof(changed), 30));
    assert(s.assignments == 1 && s.repeats == 1 && s.changes == 1 && s.lastChangeNs == 30);
    // Assignments to separate sets are not rotations of the general address or another set.
    assert(traceAddressCommand(s, set, sizeof(set), 40));
    set[3] = 0; assert(traceAddressCommand(s, set, sizeof(set), 50));
    set[4] = 9; assert(traceAddressCommand(s, set, sizeof(set), 60));
    assert(s.assignments == 3 && s.changes == 2 && s.lastChangeNs == 60);
    assert(traceAddressCommand(s, set, sizeof(set), 70));
    assert(s.repeats == 2 && s.lastChangeNs == 60);
    const uint8_t remove[] = {0x3c, 0x20, 1, 0}, clear[] = {0x3d, 0x20, 0}, reset[] = {3, 0x0c, 0};
    assert(traceAddressCommand(s, remove, sizeof(remove), 80));
    assert(traceAddressCommand(s, set, sizeof(set), 90));
    assert(s.assignments == 4 && s.removals == 1 && s.changes == 2);
    assert(traceAddressCommand(s, clear, sizeof(clear), 100));
    assert(!s.knownSets && s.haveGeneral);
    assert(traceAddressCommand(s, reset, sizeof(reset), 110));
    assert(!s.haveGeneral && s.resets == 1 && s.changes == 2);
    traceControllerChanged(s);
    assert(s.controllers == 2 && s.changes == 2 && !s.knownSets);
    // The scan workaround is not an advertising identity change.
    uint8_t fixed[] = {5, 0x20, 6, 0x94, 0x50, 0x64, 0xd0, 0x78, 0x6b};
    const auto before = s;
    assert(!traceAddressCommand(s, fixed, sizeof(fixed), 120));
    assert(!traceAddressCommand(s, nullptr, 0, 120));
    for (size_t length = 0; length < sizeof(first); ++length)
        assert(!traceAddressCommand(s, first, length, 120));
    for (size_t length = 0; length < sizeof(set); ++length)
        assert(!traceAddressCommand(s, set, length, 120));
    set[3] = 32; assert(!traceAddressCommand(s, set, sizeof(set), 120));
    uint8_t bad[] = {5, 0x20, 7, 1, 2, 3, 4, 5, 6, 7};
    assert(!traceAddressCommand(s, bad, sizeof(bad), 120));
    assert(!memcmp(&s, &before, sizeof(s)));
    // The observer must not change command bytes or production state/actions.
    State plain{}, traced{}; AddressTrace observation{};
    const uint8_t *commands[] = {first, first, changed, remove, clear, reset};
    const size_t sizes[] = {sizeof(first), sizeof(first), sizeof(changed), sizeof(remove), sizeof(clear), sizeof(reset)};
    for (unsigned i = 0; i < 6; ++i) {
        uint8_t copy[32]{}; memcpy(copy, commands[i], sizes[i]);
        const Action expected = onCommand(plain, commands[i], sizes[i], true);
        traceAddressCommand(observation, copy, sizes[i], i);
        const Action actual = onCommand(traced, copy, sizes[i], true);
        assert(!memcmp(copy, commands[i], sizes[i]));
        assert(!memcmp(&plain, &traced, sizeof(plain)));
        assert(expected.sendSetAddress == actual.sendSetAddress && expected.sendEventMask == actual.sendEventMask);
        assert(expected.outputLength == actual.outputLength && expected.beforeCount == actual.beforeCount);
        assert(!memcmp(expected.output, actual.output, expected.outputLength));
    }
    puts("Advertising address observation: rotation, replay, lifetime, bounds and non-mutation checks passed");
}
