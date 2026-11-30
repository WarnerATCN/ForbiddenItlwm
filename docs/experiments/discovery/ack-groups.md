# Closed metadata completion groups

A follow-up to the first saved snapshot. The new build has been installed and
loaded on a real boot; both Mac device lists showed the peer after normal page
preparation. Bluetooth power, the unchanged Wi-Fi binary, original service-file
hash, strict signature and process signing flags were verified. No wireless or
service reset was used. Actual concurrent-group confirmation is still pending;
startup visibility alone does not exercise that rule. The earlier hardware
table applies to the A34A8450 build.

A retained physical-command trace showed two system0x2035 writes to different
sets before either completion. Relative to the first write:

| Time | Actual event |
| --- | --- |
|0ms|0x2035, handle0 submitted|
|0.154076ms|0x2035, handle2 submitted|
|1.081526ms|First real CommandComplete, status0, no returned handle|
|2.064330ms|Second real CommandComplete, status0, no returned handle|

The old observer correctly refused individual FIFO attribution, but then marked
both addresses unknown. The presence snapshot changed from two known sets to
zero while retaining one mapped set. A synthetic reconstruction of this shape
fails against the saved policy and passes with this change. Retained RF history
for that exact interval is incomplete; the native server stop seen earlier in
the log precedes these commands. This is not proof that this ambiguity caused
that stop or the earlier startup failure.

The new rule confirms a *set of effects*, not a handle for each completion. For
0x2035 or0x2036 only, all members must have distinct handles, all must be fully
tracked in the same state epoch and generations, membership must close before
results begin, and every actual CommandComplete must succeed within the existing
deadline. Under the normal HCI contract of one completion per submitted command,
all-success results prove all commuting distinct-handle effects regardless of
completion order. One completion does not establish either member individually.
There are no fabricated events or additional commands.

Same-handle writes, nonzero status, CommandStatus, timeouts, late members,
generation changes, removal/reset and capacity loss cannot confirm the group.
Unsolicited extra events remain invalid. The original unique-command path and
original data/USB callback behavior remain. Pre-confirmation data limitations and
conservative backoff after failed groups still apply; this is not a general
transport scheduler or a repair for controller errors.

`ackGroups`, `ackGroupCommands` and `ackGroupsRejected` describe resolved groups.
`unresolvedMetadata` includes all effects still awaiting group proof, even when
some individual completion events have arrived; it is not a physical USB queue
length. `unresolvedGroups` counts those open proofs. These are metadata counters,
not RF or UI success indicators.

The new sanitizer regression covers the positive group, distinct values, a
three-member group, parameter groups, failure/CommandStatus/timeout, same handle,
late membership, generation change, accepted removal, reset and capacity loss.
Existing policy and actual-source USB fixtures still pass. Full host tests and
Tahoe/Sequoia/Sonoma builds passed. The807-byte receiver and758-byte guard sources
are unchanged. This follow-up changes no sharingd compatibility behavior.

## First real boot and bounded observation

The follow-up build loaded with the same Wi-Fi binary and configuration. Both
Mac lists showed the peer at startup and at the middle check. The original
service file hash, strict signature and process signing flags remained intact;
no wireless or service reset was performed.

Near the end of the bounded windows, two actual system0x2035 commands updated
different handles. The first command completed successfully before the second
was submitted, so this exercised the existing unique-command path, not the new
concurrent-group rule. Metadata stayed known for both sets. Two modified USB
writes completed, without a new failure. Actual native RF reports matched the
host's original address, authentication tag, hash multiset and version, with a
different ordered key for the replacement identity. The replacement appeared
29.293 seconds before the old identity was lost. No native Bonjour-server stop
was recorded adjacent to that loss, and the native UI still showed the host
after the handoff.

The group counters remained zero. This is a successful ordinary natural-handoff
observation on the follow-up build, not hardware validation of the new group
rule, proof of advertiser-only repair, or proof that all intermittent discovery
failures are fixed. No new file-transfer result is claimed for this round.
