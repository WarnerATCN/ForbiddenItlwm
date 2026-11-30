# AirDrop discovery research snapshot (2026-11-30)

Release source overlay: this branch also includes the deployed Wi-Fi changes
for the [tested Tahoe binary package](release-20261130.md). Statements below
about unchanged Wi-Fi source describe the initial research snapshot (`e4844a6`),
not this release overlay. The release is separate from the next-release PR port.

Current follow-up: [closed completion groups](ack-groups.md). This refinement is
compiled and host-tested but not yet hardware-validated; the hardware results
below describe the first saved snapshot.

This fork branch preserves the Bluetooth candidate tested on hardware. It is an
experimental research snapshot, not an upstream-ready PR or a claim that every
intermittent discovery failure is repaired. The baseline is upstream commit
`34d344ef3254b4ec45634bce69b5eded669732ce` (0.7.0-alpha.4), rather than the fork's
existing Wi-Fi development branch. No Wi-Fi source change is included here.

## What is included

- Opt-in `-btleadvpresenceorder`: observe real, uniquely attributable successful
  controller completions for per-set random addresses and legacy parameters;
  pin an original short-hash order per confirmed RPA and preserve distinct orders
  across overlapping addresses. All four original values and every other command
  byte, including authentication data, are preserved. No additional HCI command,
  generated identity, address freeze, scanner or permanent helper is added.
- The previously tested exact-build receiver compatibility and diagnostics,
  including `-btleadvreceiverprivate -btleadvprivatetrace
  -btleadvreceiveridentity`, plus `-btleadvguardtrace`. These **do patch the host
  sharingd process at runtime**, although the system executable on disk and its
  checked signing flags stay unchanged. This is not a pure advertiser-only fix.
- A read-only `address_nil` guard observation. It preserves the original decision
  and original Foundation.Data bridge call. It has not yet observed the earlier
  startup failure and is not described as its repair.
- Historical opt-in diagnostics needed to reproduce this candidate. They are
  not all proposals for upstream. The old retirement probe stays disabled in
  the tested presence-order configuration.

`BTLEAdvPresenceOrder` publishes numerical intent/metadata/USB counters. Only real
peer RF observations establish transmission; a USB completion is not a controller
acknowledgement or proof of discovery. Original pre-confirmation data can remain
unchanged; all-equal hashes, finite permutations, unknown formats and capacity
limits cannot provide a universal workaround.

## Upstream issue boundary

[Issue102, maintainer reply](https://github.com/retropineaple/ForbiddenItlwm/issues/102#issuecomment-7256736440)
asks whether the isolated iPhone/native control has the same stale-alias shape,
and explicitly prefers not to patch sharingd in this project. That shape has now
been rechecked against the retained original logs: see
[pure-Apple-control.md](pure-Apple-control.md). No new Issue comment has been sent.

The receiver-runtime component above does not meet that upstream preference.
A possible future advertiser-only proposal would need to be separated, discussed
with the maintainer and independently tested without the host receiver patch.
The combined hardware results below must not be presented as sender-only proof.
An Apple Feedback report of the receiver lifetime defect is a separate next step.

## Hardware evidence and limits

Host: Intel AX211, macOS build25G342. Stock native peer: build24G720. The iPhone
and host share an Apple account; the native Mac uses a different account. The
hardware runs used an existing custom 0.7.0-alpha.4 Wi-Fi binary, UUID
`9544DE0B-ED85-3709-A2A5-3024F3E1D774`; this commit does not reproduce or change
that Wi-Fi binary. Do not infer that the unchanged stock Wi-Fi tree was the tested
binary. The anonymous report does not retain a PCI device ID.

The deployed Bluetooth binary was UUID`A34A8450-0F1D-33AD-85BC-381E86178867`,
SHA256`22eca6b544c79f2b34a641cd1900c0a030803502ded51cd54e5f2c2f24860822`.
No binary, EFI configuration, raw addresses, account hashes, device names or
private logs are included in this repository.

| Observation | Measured result | Limit |
| --- | --- | --- |
| 2026-11-30 natural host handoff, native clock17:36:03.685 →17:36:34.213 | Original OS order stayed the same; actual native RF showed a changed order with the same original hash multiset/tag. Old alias Lost30.528s later; native Bonjour remained up and native UI still listed the host. | Combined host receiver + advertiser candidate. Host UI after this particular handoff was not independently rechecked. |
| Earlier host natural handoff16:58:38.672 →16:58:53.994 | Different adjacent ordered keys, no receiver withdrawal; user confirmed mutual visibility. | Earlier candidate had the same outgoing policy and four-site guard. |
| Bidirectional approximately248MB file | Both actual receipts confirmed; mutual visibility remained. | No controlled MB/s benchmark; do not infer throughput. |
| iPhone normal receive mode: Contacts Only | Both photo directions actually received; phone→host immediate. | Host→phone took2–3clicks before starting; user unsure whether earlier click hit the target. Cause not established. |
| Warm user sharingd initialization | New PID received the runtime compatibility; receiver started normally; original file hash/strict signature/process flags preserved. | Diagnostic restart, not a repair. |
| Two cold-start observations, including native ready before host boot | Receiver started on ordinary discovery; current original file/signature checks passed and mutual visibility confirmed. | One earlier cold-start one-way failure remains unexplained; no `address_nil` rejection reproduced. |

The examined stock native contact lookup tests the same lookup against successive
short hashes and accepts any match. Original OS logs also contained different
orders for the same address/tag/hash multiset. This supports the experiment; it
is not a general authentication proof for unexamined formats or OS builds.

## Reproduce source checks

```sh
python3 tools/test_awdl.py
python3 tests/btleadv_presence_order_completion.py
python3 tools/build_receiver_guard.py
python3 tools/build_receiver_payload.py --identity-payload
python3 tools/build_btleadv.py --target tahoe --tree BUILD_DEPS --out build/btle-tahoe
python3 tools/build_btleadv.py --target sequoia --tree BUILD_DEPS --out build/btle-sequoia
python3 tools/build_btleadv.py --target sonoma --tree BUILD_DEPS --out build/btle-sonoma
```

`BUILD_DEPS` holds MacKernelSDK and a DEBUG Lilu.kext with SDK resources, as the
normal build tool expects. The committed USB fixture extracts the actual wrapper
from this checkout and needs no sibling worktree. Assembly fixtures exercise
owned mock pages; they do not execute or include a copied Apple binary.
Cross-compilation is not runtime validation on all three systems. Fresh actual
build/check results are recorded in `validation.md`.

AI assistance was used for implementation, analysis and documentation. The user
performed the reported hardware receipt/UI checks. Further review and independent
runtime validation are needed before an upstream merge proposal.
