# BTLEAdvFixup

A Lilu plugin that lets macOS start Bluetooth LE advertising, which AirDrop needs, on an Intel Bluetooth controller.

- **Turn it on** with the boot flag `-btleadv`, and off with `-btleadvoff`. Without the flag it does nothing.
- **What it changes:** it patches `/usr/sbin/bluetoothd` in memory as its pages are validated, so `bluetoothd` takes its "extended advertising supported" path. It also adjusts some outgoing HCI commands, such as the random address of each advertising set, and does IntelBTPatcher's fix-up before the first scan. Nothing on disk changes.
- **One build per macOS version:** the Tahoe build's patterns match macOS 26.7.1 (25G241, also matching 26.7) and, from 0.8.1, 26.7.3 (25G342, also matching 26.7.4 beta 25G422) and 26.7.2 (25G332), which shares 26.7.3's bytes (from 0.9.1, 26.7.2 also gets its own pattern for one extended-connection site where its bytes differ); the Sequoia build's (`tools/build_btleadv.py --target sequoia`) match 15.8.3 (24H241) and, checked for 0.9.0, 15.8 (24H23) and 15.8.2 (24H232), and from 0.9.6 also 15.8.1 and, with a set of their own, 15.7.3, 15.7.8 and 15.7.9; the Sonoma build's (`--target sonoma`, from 0.9.0) match 14.8.9 (23J631), and from 0.9.6 14.8.8 and 14.8.7 (two sites of its own). From 0.8.3 each build tells Lilu its own macOS version; before that, Lilu never started the Sequoia build. On another build of the same macOS version they may or may not match: where its `bluetoothd` has the same bytes they're applied, and otherwise nothing is patched. A match alone doesn't mean the build was checked.
- **Keeps `bluetoothd` from crashing (#62, from 0.9.4):** it keeps the original bytes of every patched `bluetoothd` page, BlueToolFixup's too when it loads after BlueToolFixup, and gives APFS's integrity check a copy with those bytes, so a reloaded page no longer fails the check. `BTLEAdvVerifyHook` shows 1 when it's active, 2 when skipped via `-btleadvnoapfs`, and 3 if the symbol lookup failed and the hook was left out. From 0.9.8 a page macOS checks again while it still holds the patches gets its original bytes for the code-signature check too, and the patches back afterwards, so `bluetoothd` is no longer killed with "Code Signature Invalid". `BTLEAdvVerifyRevalidations` counts these.
- **APFS hook lookup (from 0.9.9, #121):** the hook's address is found in the boot kexts' symbol table when Lilu starts, since without `keepsyms=1` macOS frees that table about a second into boot (`BTLEAdvVerifyLookup`, and with `keepsyms=1` `BTLEAdvVerifyLookupMatch`).
- **`-btleadvnoapfs` (from 0.9.9, #121):** skips the APFS hook above, for a Mac where Lilu still panics at boot while looking it up. The patches still apply, but the #62 crash can come back after long uptimes. `BTLEAdvVerifyHook` is 2 with it.
- **Advertising log (`-btleadvlog`, from 0.9.9):** diagnostic flag (also turned on by `itlawdlsched=3` when `-btleadv` is set) that logs the Bluetooth LE advertising sets `bluetoothd` requests in `BTLEAdvAdvSets` and `BTLEAdvAdvLog`.
- **Duplicate filter (experimental):** with `-btleadvnodupfilter` it also turns off `bluetoothd`'s scan duplicate filter, so the Mac sees an iPhone's changed advertising at once instead of at the next scan restart.
- **Advertising addresses (#102, from 0.9.7):** an advertising set never gets another set's address, and a set whose address only this kext sent gets it once more just before it's first switched on, since the kext can't see whether the controller accepted it. `BTLEAdvSetAddresses` and `BTLEAdvEnableAddresses` count them.
- **Before a macOS update, boot without `-btleadv` and `-btleadvnodupfilter`.** The second is new in 0.9.5 and hasn't been tried with an update yet. While the kext is active, reading `bluetoothd` returns the patched pages, and an incremental update that checks the file can fail.
- **Disable IntelBTPatcher when you use BTLEAdvFixup.** Both hook the same function, and Lilu panics if two plugins do. BTLEAdvFixup takes over IntelBTPatcher's jobs: the fix-up before the first scan, and, from 0.9.1, the fix that lets new LE mice and keyboards finish pairing. If you don't use `-btleadv`, leave BTLEAdvFixup out and keep IntelBTPatcher (or IntelBTUnified) instead, as [docs/INSTALL.md](../docs/INSTALL.md) describes.

Build it with `tools/build_btleadv.py`, as described in [docs/INSTALL.md](../docs/INSTALL.md).

## Address command diagnostics

`-btleadvaddrtrace` enables read-only diagnostics for discovery investigations (#102).
Read `BTLEAdvAddressTrace` in the I/O Registry root. Its single snapshot reports
`general` and per-`set` address command counts, first `assignments`, `changes`
within an already known slot, identical `repeats`, resets, removals, clear commands,
controller replacements and `lastChangeNs` (monotonic time since boot).
These are **bluetoothd command observations**, not controller acknowledgements,
on-air addresses or peer callback counts. Commands added by this plugin are not
included. Removing/recreating a set starts a new assignment; it is not counted as
a rotation within the removed set. No addresses are published or written to logs.
Without this flag the observer does not run. It does not change command bytes,
advertising policy, scanning policy or macOS services.

## License

GPL-3.0-only. The HCI hook follows IntelBTPatcher (OpenIntelWireless/IntelBluetoothFirmware, GPL-3.0), and the page hook follows BlueToolFixup (acidanthera/BrcmPatchRAM). The full text is in [LICENSE](LICENSE).

### Experimental asynchronous dependency ordering

`-btleadvordered` changes the dependent address/event-mask send after an asynchronous USB request. An asynchronous submission's success only means queued; the dependent send now waits for the original USB completion. Both stages remain asynchronous, so the completion never waits synchronously on the USB workloop. The original caller receives its original status, byte count, owner and parameter after the dependent stage finishes. A failed or short original transfer sends no dependent command.

Pending commands retain their device/provider and own prepared output descriptor, are bounded to 16 contexts, and have a one-second maximum timeout for the extra transfer. Resets, removal, controller replacement and newer address/mask intents invalidate older pending work before the extra is submitted. A failed current address send rearms its enable-time retry. Allocation/limit fallback keeps the prior path and increments `BTLEAdvOrderFallbacks`. `BTLEAdvOrderQueued`, `BTLEAdvOrderCompleted`, `BTLEAdvOrderStale` and `BTLEAdvOrderFailures` expose outcomes without addresses.

This orders USB completion, not HCI Command Complete acceptance, and does not serialize all unrelated concurrent HCI commands. It preserves advertising addresses and privacy rotation. Without the flag, the existing path remains unchanged. It is a testable repair for the asynchronous dependency race, not a claim that AirDrop invisibility is cured.

### Read-only incoming report diagnostics

`-btleadvreporttrace` observes complete legacy/extended LE advertising reports on the Intel controller's interrupt IN pipe. It never rewrites bytes, addresses, SID, authentication tags or lengths. The existing HID fix runs independently and retains its own read/write preparation lifecycle. Diagnostic read failure cannot abort a HID fix round. At most 16 trace completions are retained; allocation/budget fallback leaves the original request available and increments `BTLEAdvReportWrapFailures`.

A fixed 64-slot kernel table compares complete version-2 and version-3 AirDrop manufacturer records. Raw addresses, ordered four-hash keys and authentication tags stay inside that table; `BTLEAdvReportTrace` publishes only counters, temporary numeric labels, address types, SID and monotonic times. `keyChanges`, `tagChanges`, `sidChanges` describe changes for one address/type. `sameKeyRecentNew` counts new address/type identities with another matching key heard within 45 seconds. That is a bounded observation window, **not proof of simultaneous transmitters**. `oldReportsAfterNew` separately counts reports under the same key from an older identity after a newer identity was observed. The recent-pair fields expose the prior report's age and whether the tags match, without publishing their values.

Fragmented/truncated extended reports, malformed framing, incomplete reads, oversize reads and table eviction are counted explicitly; fragments are not reassembled or treated as complete identities. Initial reports can precede login logging. Use `mach_absolute_time` and its timebase when correlating kernel nanoseconds; Python's process-relative monotonic epoch may differ. Counts are diagnostic evidence, not an identity/authentication decision or a visibility repair. Off by default.

### Experimental legacy receive representation

`-btleadvlegacyrx` requires `-btleadvreporttrace`. It tests a controller/host representation difference: complete legacy advertising PDUs carried in LE Extended Advertising Report events are presented to the host as standard LE Advertising Report events. The raw observer runs **before** conversion, so it continues to describe the controller's original reports. This is an experimental compatibility candidate, not an established cure for same-key receiver lifetime failures.

Only a single, completely validated event is converted, and every report in it must qualify. The input must use a supported undirected legacy PDU category, primary PHY 1M, no secondary PHY, SID unavailable, unknown TX power, no periodic interval or directed target, a supported address type and at most 31 bytes of advertising data. Addresses/types, AD bytes, RSSI, report order and legacy PDU category are copied unchanged. Scan responses use standard legacy type 4; its extended connectability flag has no separate legacy representation. Directed, partial, non-legacy, mixed, compound and extra-metadata events pass through intact. There is no address merging, privacy-address freezing, authentication rewrite or delayed queue.

`BTLEAdvLegacyRxEnabled` and the coherent `BTLEAdvLegacyRxTrace` expose converted/passed/skip counts and I/O failures. No raw identities or advertising payloads are published. Prepared descriptor holds are balanced. A partial output write is fully restored before the original length is forwarded; if restoration also fails, the completion reports failed I/O with zero bytes rather than corrupted success. Existing HID recovery runs separately and has equivalent test outputs with the experiment enabled. No wrapper fallback, I/O failure or dropped read is acceptable when judging the experiment. Without the flag the original event path remains unchanged.

### Read-only sharingd signature-page observation

`-btleadvservicetrace` requires `-btleadv`. It reuses the existing signature-page hook and only reads validated pages of `/usr/libexec/sharingd`. `BTLEAdvServicePageTrace` exports per-vnode-epoch validation counts, the known Mach-O UUID record and tiny call/prologue anchor observations, zero-padding observations, and first-confirmation monotonic times. `offsetModes` describes vnode-absolute or slice-relative interpretation. Anchors are counted only after the UUID record confirms that interpretation.

With only the observation flag, the sharingd branch calls the original validator first and returns without any replacement, process-memory write, entry-point change or protection change. It does not register Lilu process-load callbacks: those may implicitly alter loading before calling the observer. Registry publication is deferred outside the page-validation hook. Allocation failure leaves this optional observation off. UUID/anchor observations alone are not authorization for a future repair or proof of process-start order. The current diagnostic does not apply the receiver lifetime fix. Off by default.

### Experimental receiver presence-key refinement

This delivery path is currently withdrawn from hardware use: a controlled local
service restart failed with `OS_REASON_EXEC` while the page patch was enabled,
whereas the same binaries with `-btleadvreceiverrefine` removed restarted normally.
Zero revalidation/integrity error counters did not establish safe re-execution.
Keep the flag disabled until the executable-loading failure is understood and
the delivery lifecycle is corrected and tested. The scoped-key policy fixtures
do not validate the system loader. The exact failure mechanism remains unproven.

Both `-btleadvreceiverrefine` and `-btleadvreceivertail` are withdrawn and ignored.
The header path failed normal re-exec; the tail path restarted but changed the
shared executable read view and failed an original strict-signature check. Neither
shared-vnode delivery can be activated by this source. Historical policy and ABI
fixtures remain regression references.

### Private-map receiver candidate (experimental, off by default)

`-btleadvreceiverprivate` is a Tahoe-only replacement candidate for the same pinned
UUID. It requires `-btleadv`, service tracing and all native map-read/write,
protection and startup interfaces. It does not register a UserPatcher process
callback or change a process environment, signing flag or validation result.

The normal task-startup wrapper calls original QoS first, validates the process
name and exact mapped header/UUID, then uses native COPY protection to detach two
pages in that target map. It writes the compiled adapter to audited tail padding,
restores RX and verifies all bytes before modifying the helper page. No W+X or
maximum-protection change is requested. Both complete pages are checked against
original snapshots plus their exact patches; only those bytes may differ.

Any partial failure attempts to restore original bytes and RX. If restoration
cannot be verified, the target is terminated before user execution and further
attempts are disabled for this boot. Missing interfaces leave the candidate
inactive. The primitive never modifies a vnode page or substitutes a validation
buffer. Original disk/read-view hashes and strict signatures must remain valid.

The adapter retains the native helper result for contact/authentication callers.
Only two audited presence callers use `UUID16 || original key8`, preserving
original eligibility, distinct key groups and native cleanup/reset behavior.
`BTLEAdvReceiverPrivate` reports installation/refusal/rollback/fatal counters.
Native hardened owned fixtures cover COW, unchanged signing flags, independent
fresh execs/mappings and unchanged files. These do not prove system-target or
kernel delivery safety; hardware re-exec and lifecycle checks remain mandatory.

Complete payload sources are in `tools/compat/receiver_refine/`; the private-map
transaction is in `BTLEAdvReceiverPrivate.hpp`. No EFI installer runs in a build.

`-btleadvreceiveridentity` is a separate experimental policy and additionally
requires the private candidate and `-btleadvprivatetrace`. Its two presence callers
use the eligible device's UUID16 alone. This keeps one membership reference when
that same identifier updates its hash and lets its final Lost clear that reference.
The older UUID16-plus-hash8 policy can retain historical keys indefinitely.
Malformed/nil/all-zero identifiers and unsupported original Data forms fall back;
contact/authentication callers still receive the original helper's owned result.
Nothing in the outgoing advertisements, hashes or authentication tags changes.
`BTLEAdvReceiverPresenceKey` reports `original`, `uuid16-hash8` or `uuid16`.
The anonymous Swift/Foundation payload fixtures cover both policies, hash changes,
duplicate events, unknown Lost, distinct same-key IDs and complete departure.
The native COW delivery guards are unchanged and reject replacing an already
installed different policy. No on-device repair is established by these tests.
This only changes the local receiver; it cannot correct a peer's collection.

`-btleadvprivatetrace` selects a diagnostic payload only with the private candidate
enabled. It preserves the same result and emits fixed public strings reporting
`site=outer|eligible` and `scoped=0|1` after the original policy caller reaches
the adapter. It logs no ID, address, key bytes, file or user content. Contact
callers emit no diagnostic. Real Swift ownership fixtures verify returns across
the extra logging call, with exact event counts and unsupported-input cases.

The logger uses the pinned image's original public-C-string format at slice
`0x6e04c7`, plus its existing default-log and log-implementation imports. The
fixed diagnostic text is passed as public data, so logs do not depend on reading
the private payload's strings from the unchanged executable file. The diagnostic
uses 1024 audited padding bytes at most (the verified original zero tail is
larger); the normal private adapter remains 444 bytes. This trace reports calls
and return refinement, not the entire receiver-start guard state or a repair.

### Read-operation diagnostic (no receiver writes)

With `-btleadvservicetrace`, the optional APFS read observer publishes
`BTLEAdvServiceReadTrace`. It counts read offsets, requested/completed lengths,
kernel/user UIO classification, flags and errors for the vnode/vid whose exact
service UUID has already been verified. It never accesses caller buffer bytes,
advances the UIO, changes flags, or substitutes the original result. Counters
reset with the observed file epoch; a read crossing an epoch is discarded.

`hook=0` means observation is unavailable. Zero counters do not establish that
the executable loader made no reads: reads before UUID identification and paths
outside this vnode operation are not covered. Payload coverage counts only
completed reads spanning the old payload's full file range, not its contents or
integrity. This diagnostic does not enable `-btleadvreceiverrefine`, whose unsafe
re-execution path must remain disabled. No repair is claimed by these counters.

The page observer also reports `tailZero` and `tailFirstNs`: whether the exact
UUID's audited trailing-text padding has passed original page validation with
496 zero bytes. These are observation fields only. A late observation cannot
establish that a future payload would be ready before the helper entry is used;
no tail payload is installed by this diagnostic. The relocated adapter can be
checked separately with `tools/build_receiver_payload.py --text-tail-fixture`.

`-btleadvprefaulttrace` is an additional default-off Tahoe-only startup-read
experiment. It requires service tracing. The private-map candidate also enables startup reads before its separate
COW transaction. A standalone `_task_set_main_thread_qos` wrapper
calls the original first, then checks the task's process name, mapped Mach-O
layout and exact UUID before one bounded 496-byte read of the audited tail.
Reads use the original `_vm_map_read_user`; errors stop the attempt. It adds no
UserPatcher process callback, image restriction, environment override, VM write,
protection change or code-signing flag change. No lock is held across reads.

`BTLEAdvServiceStartupReadTrace` reports hook availability, attempts, ready/error
counts and the last result. Ready means only that the read completed with zero
bytes at the target range. It does not establish page-validation publication;
compare with `tailZero`/`tailFirstNs` in the separate page observer. Unavailable
symbols leave this experiment inactive. No payload is installed by these reads.

### Receiver startup rejection observation (experimental)

`-btleadvguardtrace` requires the existing private receiver and private trace
modes. It records fixed rejection categories while preserving the original
predicate result and original continuations. It does not force receiving on.
See `tools/compat/receiver_guard/README.md` for exact-build constraints, owned
fixtures and pending hardware checks.

### HCI command completion observation (experimental)

`-btleadvcommandtrace` requires `-btleadvreporttrace`. It observes existing
system and driver submission paths plus incoming Command Complete/Status
events. `BTLEAdvCommandFlow` and `BTLEAdvCommandFlowRecords` expose bounded
metadata: opcodes, advertising handles, origin, times, status and controller
credits. No addresses, advertising data, authentication tags or packet bytes
are published. Original USB requests, buffers, results and callbacks are
unchanged; the observer sends no commands and consumes no controller events.

The 64 pending entries represent observed submission attempts, not authoritative
controller queue occupancy. USB failures, read gaps, overflow or duplicate
opcodes can make attribution uncertain; ambiguity is retained until entries
drain. Acknowledgement metadata must not be used alone to arbitrate commands.

`BTLEAdvAirDropRetirement.hpp` is an offline-only candidate builder. It removes
one exact supported AirDrop field while retaining other advertising fields,
and rejects malformed or ambiguous inputs transactionally. It is not connected
to advertising or controller commands. Neither helper establishes a hardware
fix for privacy-identity handoff; address rotation and authentication remain
unchanged.

### Explicitly armed one-shot field-removal experiment

`-btleadvwithdrawprobe` adds an experimental, root-only local arming interface.
It requires report/command diagnostics and stays unarmed after boot. One original
advertising-data command may use an owned copy with its AirDrop field removed and
zero-padded, retaining request lengths and the original USB completion contract.
No additional HCI command/event is generated. Address rotation remains OS-owned.

This is a protocol experiment, not a discovery repair or daily-use mode. It needs
the bounded temporary restoration harness; see
`tools/compat/withdrawal_probe/README.md`. Acknowledgement and native peer
observations must be checked independently. No hardware success is claimed.

### `-btleadvpresenceorder` (experimental compatibility, off by default)

Limits ordering changes to the examined complete legacy advertising-data command
with one standard type05/18-byte AirDrop block, flag0x40, nonzero original tag,
version2/3 and zero reserved bytes. The four original16-bit short hashes may be
permuted; their multiset and every other command/authentication byte are preserved.
Unknown formats pass through. It adds no HCI commands, scanner or helper.

A unique successful real controller CommandComplete confirms the set address and
legacy random-address parameters before selecting a new order. USB completion or
outgoing intent is insufficient. One order is pinned per confirmed RPA/multiset;
recent retired keys are retained120seconds. Active keys survive arbitrary idle,
and history survives metadata resets. All-equal hashes, exhausted distinct orders
and capacity failures cannot provide distinct keys and are counted honestly.
The first pre-confirmation data write can remain original or retain its prior
pin; this mode does not guarantee a new order from the first on-air frame.

The existing report/command observation infrastructure is enabled automatically.
The mode stays disabled if `-btleadvwithdrawprobe` is present. Numerical intent,
metadata and transformed-USB counters appear in `BTLEAdvPresenceOrder`; they do
not prove RF delivery, contact validation, visibility or successful reception.
Owned transformed requests preserve actual callbacks/status/counts. Resource or
stale-plan failure returns an unsent error instead of silently sending a different
order after pinning. Policy and actual USB-wrapper sanitizer fixtures cover these
paths. The examined native ANY-short-hash lookup is only one contact path; full
contact/account and hardware regression remain required.

This is a candidate, not a verified daily-use discovery repair. A controlled
radio transition reached the native peer with the original hash multiset/tag and
changed order, and both file directions completed afterward. An earlier startup one-way
visibility failure remains unexplained; subsequent guarded cold-start checks and
natural handoffs passed. Restoring discovery by toggling Bluetooth is not repair evidence.
