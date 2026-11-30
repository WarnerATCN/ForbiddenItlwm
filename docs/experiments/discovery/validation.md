# Validation of this fork snapshot

The table below records the initial saved snapshot (`e4844a6`) on2026-11-30.
The completion-group follow-up is described in [ack-groups.md](ack-groups.md);
its builds and host checks passed, and its first real boot has been verified.
Actual concurrent-command group confirmation remains pending. The initial table
does not identify the follow-up binary.

| Check | Result |
| --- | --- |
| `python3 tools/test_awdl.py` | Passed, including all existing host checks and registered new policy/parser/receiver fixtures. |
| Actual-source USB wrapper fixture | Passed under ASan/UBSan: immutable owned copy, exact callback owner/parameter/status/count, sync/async/inline/rejection paths, unsent failure cases. |
| Receiver guard generation/ABI/rollback |758byte generated header reproduced;10000 mapped fixture paths and14 transaction fault points passed.|
| `python3 tools/build_receiver_payload.py --identity-payload` |807byte header reproduced; compact Foundation/UUID/Data fixtures and30000 mapped returns passed.|
| BTLEAdvFixup Tahoe build |Passed. After normal local ad-hoc signing, UUID and SHA256 exactly match the installed hardware candidate.|
| BTLEAdvFixup Sequoia build |Passed, cross-compilation only.|
| BTLEAdvFixup Sonoma build |Passed, cross-compilation only.|
| Signature of locally rebuilt Tahoe Kext |Strict verification passed. No Kext is committed.|
| Diff whitespace |`git diff --check` passed.|

Signed Tahoe identity: `A34A8450-0F1D-33AD-85BC-381E86178867`, SHA256
`22eca6b544c79f2b34a641cd1900c0a030803502ded51cd54e5f2c2f24860822`.
Generated receiver payload SHA256:
`8c02fadf6bbe5d6b8eb1c3a809814d9d1d002073c89462a7a5d7f9d988b33e33`.
Guard payload SHA256:
`a094fc4a78996a9d0c79bec6e980e3bb006b6a5025e6f74204ba2d55f7a1f254`.

The Wi-Fi source is unchanged from the alpha.4 baseline. This fork save does not
claim fresh full Wi-Fi cross-builds or a new AWDL vtable audit; the vtable tool
checks a Wi-Fi subclass that this branch does not change. No live Sequoia/Sonoma
Bluetooth test or independent advertiser-only hardware test was done. Full
upstream contribution checks and a next-release rebase/split remain prerequisites
for a future upstream PR. See README.md for the combined hardware evidence and
unresolved startup limitation.

## next-release draft port

The draft proposal is based on `11a7a84880cb08f5905e82d5b2987307fc649ca0`.
Conflicts were resolved while retaining upstream's advertising logger and early
APFS-symbol lookup. On this exact review tree, the full host suite, actual-source
USB fixture, guard/identity payload fixtures, and Wi-Fi plus BTLEAdvFixup builds
for Tahoe, Sequoia and Sonoma passed. No Wi-Fi source or framework-facing class
was changed relative to the review baseline. No new vtable audit is claimed.
The port is not installed on hardware; the earlier hardware evidence belongs to
the saved alpha.4-based candidates. No built artifacts are included in the PR.
