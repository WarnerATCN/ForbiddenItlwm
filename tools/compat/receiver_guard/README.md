# Exact-build receiver-start rejection observation

This diagnostic keeps the existing per-identity receiver fix and records which
original rejection branch is taken by the pinned x86_64 receiver predicate.
It does not force the predicate true, alter eligibility/contact checks, or start
servers itself. It is inactive without `-btleadvguardtrace`, the private receiver
mode, and existing private trace mode.

Fixed public messages identify screen/discovery, wireless, Bluetooth-enabled,
empty-presence, or nil-local-Bluetooth-address rejection. They contain no peer IDs or user data. The original
predicate also has a local Bluetooth-address/platform path after these conditions.
The nil-address branch is observed with its original rejected continuation. Its
accepted continuation replays both original register moves and the original
Foundation.Data bridge call, preserving outputs before returning to the original
next instruction. It never supplies an address. A repeated original
“Ignoring Bonjour Server Start” with no new rejection message
must first be checked against successful installation/current PID and complete
log capture; only then can the remaining address/platform path be investigated. Absence
of a diagnostic message alone is not a diagnosed condition.

Three six-byte conditional branches retain their opcodes and original taken /
untaken behavior. The presence branch is two bytes: its replacement inverts the
condition to choose between two continuations. The accepted continuation replays
exactly the original ten-byte MOVABS and returns to the original next instruction;
it makes no logger call. Every rejected continuation logs and returns to its
original rejection target. GP caller registers, XMM0–15 and flags are preserved.

`build_receiver_guard.py` builds the same assembly used by the Kext header and
runs owned mapped-code and transaction fixtures under ASan/UBSan before updating
the header. The mapped fixture compares10000 accepted/rejected paths against the
unmodified mock predicate and checks5000 public reason records. The transaction
fixture injects14 distinct failures, including partial writes; safe outcomes
restore both pages and RX, while failed rollback returns Fatal. Production
startup applies only after exact-layout/UUID checks and successful identity
installation. Fatal guard rollback uses the existing target termination/boot halt
path; safe refusals preserve original behavior.

The additional code is placed only in audited zero padding at slice0x769d00,
capacity768, after the existing receiver payload allocation. Only the target
process map is changed using the existing native COPY/RW→RX transaction. No
vnode/shared-file pages, validation results, signing flags, maximum protections,
or security settings are changed. Hardware loading, original-file/signature
checks and observed callback/log coverage remain required before any diagnosis.
