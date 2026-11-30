// SPDX-License-Identifier: MIT
// Exact-build diagnostic. Only taken rejection branches arrive here; each
// continuation goes to its original rejection target, never a success path.
.text
.globl _GuardTraceEntry
_GuardTraceEntry:
    .long Lscreen-_GuardTraceEntry
    .long Lwireless-_GuardTraceEntry
    .long Lbluetooth-_GuardTraceEntry
    .long Lpresence-_GuardTraceEntry
    .long LpresenceAccepted-_GuardTraceEntry
    .long LaddressNil-_GuardTraceEntry
    .long LaddressAccepted-_GuardTraceEntry
#define GUARD_BASE 0x769d00
.macro reject name, ordinal, target
\name:
    pushq $\ordinal
    callq Llog
    leaq 8(%rsp),%rsp
    .byte 0xe9
    .long (\target-GUARD_BASE)-(. - _GuardTraceEntry)-4
.endm
reject Lscreen, 0, 0x4176c2
reject Lwireless, 1, 0x4176c2
reject Lbluetooth, 2, 0x4176c2
reject Lpresence, 3, 0x4176c5
// Widening the original two-byte presence branch needs an accepted-path
// continuation. Replay its single MOVABS instruction; do not log or call out.
LpresenceAccepted:
    movabsq $0xff00000000000000,%r14
    .byte 0xe9
    .long (0x417670-GUARD_BASE)-(. - _GuardTraceEntry)-4
reject LaddressNil, 4, 0x4176b4
LaddressAccepted:
    movq %rax,%r12
    movq %rax,%rdi
    .byte 0xe8
    .long (0x6331cc-GUARD_BASE)-(. - _GuardTraceEntry)-4
    .byte 0xe9
    .long (0x417697-GUARD_BASE)-(. - _GuardTraceEntry)-4
Llog:
    pushfq
    pushq %rax
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    subq $288,%rsp
    movdqu %xmm0,0(%rsp)
    movdqu %xmm1,16(%rsp)
    movdqu %xmm2,32(%rsp)
    movdqu %xmm3,48(%rsp)
    movdqu %xmm4,64(%rsp)
    movdqu %xmm5,80(%rsp)
    movdqu %xmm6,96(%rsp)
    movdqu %xmm7,112(%rsp)
    movdqu %xmm8,128(%rsp)
    movdqu %xmm9,144(%rsp)
    movdqu %xmm10,160(%rsp)
    movdqu %xmm11,176(%rsp)
    movdqu %xmm12,192(%rsp)
    movdqu %xmm13,208(%rsp)
    movdqu %xmm14,224(%rsp)
    movdqu %xmm15,240(%rsp)
    movq 376(%rsp),%rax
    leaq Lmessages(%rip),%rcx
    movslq (%rcx,%rax,4),%rax
    addq %rax,%rcx
    movl $0x08220102,256(%rsp)
    movq %rcx,260(%rsp)
    leaq _GuardTraceEntry(%rip),%rdi
    subq $GUARD_BASE,%rdi
    movq 0x76f640(%rdi),%rsi
    xorl %edx,%edx
    leaq 0x6e04c7(%rdi),%rcx
    leaq 256(%rsp),%r8
    movl $12,%r9d
    callq *0x76f658(%rdi)
    movdqu 0(%rsp),%xmm0
    movdqu 16(%rsp),%xmm1
    movdqu 32(%rsp),%xmm2
    movdqu 48(%rsp),%xmm3
    movdqu 64(%rsp),%xmm4
    movdqu 80(%rsp),%xmm5
    movdqu 96(%rsp),%xmm6
    movdqu 112(%rsp),%xmm7
    movdqu 128(%rsp),%xmm8
    movdqu 144(%rsp),%xmm9
    movdqu 160(%rsp),%xmm10
    movdqu 176(%rsp),%xmm11
    movdqu 192(%rsp),%xmm12
    movdqu 208(%rsp),%xmm13
    movdqu 224(%rsp),%xmm14
    movdqu 240(%rsp),%xmm15
    addq $288,%rsp
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rax
    popfq
    retq
Lmessages:
    .long LmsgScreen-Lmessages
    .long LmsgWireless-Lmessages
    .long LmsgBluetooth-Lmessages
    .long LmsgPresence-Lmessages
    .long LmsgAddressNil-Lmessages
LmsgScreen: .asciz "CodexAirDropGuard_v1 reject=screen_or_discovery"
LmsgWireless: .asciz "CodexAirDropGuard_v1 reject=wireless"
LmsgBluetooth: .asciz "CodexAirDropGuard_v1 reject=bluetooth"
LmsgPresence: .asciz "CodexAirDropGuard_v1 reject=presence_empty"

LmsgAddressNil: .asciz "CodexAirDropGuard_v1 reject=address_nil"
