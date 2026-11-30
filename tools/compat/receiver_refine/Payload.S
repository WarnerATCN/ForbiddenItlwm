// SPDX-License-Identifier: MIT
// Exact-build x86_64 experimental payload. Fixtures and Kext header share bytes.
.text
#ifndef RECEIVER_PAYLOAD_BASE
#define RECEIVER_PAYLOAD_BASE 0x3ce0
#endif
.globl _EmbeddedEntry
_EmbeddedEntry:
    pushq %rbp
    movq %rsp,%rbp
    pushq %rbx
    pushq %r12
    pushq %r14
    pushq %r15
    subq $96,%rsp
    movq 8(%rbp),%r14
    leaq _EmbeddedEntry(%rip),%rbx
    callq Loriginal
    movq %rax,%r12
    movq %rdx,%r15
    subq %rbx,%r14
    cmpq $(0x41fbe3-RECEIVER_PAYLOAD_BASE),%r14
    je Louter
    cmpq $(0x429768-RECEIVER_PAYLOAD_BASE),%r14
    jne Lpreserve
    cmpl $0x0757f8e8,-5(%rbx,%r14)
    jne Lpreserve
    jmp LlastByte
Louter:
    cmpl $0x07f37de8,-5(%rbx,%r14)
    jne Lpreserve
LlastByte:
    cmpb $0,-1(%rbx,%r14)
    jne Lpreserve
Lrefine:
    leaq Limports(%rip),%rsi
    movq %rsp,%rdi
    movl $12,%ecx
Lresolve:
    movslq (%rsi),%rax
    addq %rbx,%rax
    movq (%rax),%rax
    stosq
    addq $4,%rsi
    loop Lresolve
    movq %rsp,%rdi
    movq %r13,%rsi
    movq %r12,%rdx
    movq %r15,%rcx
    callq Lfactory
#if RECEIVER_MEMBERSHIP_TRACE
    // Public fixed strings only. Preserve the owned Swift pair across logging.
    movq %rax,0(%rsp)
    movq %rdx,8(%rsp)
    leaq LouterNo(%rip),%rcx
    cmpq $(0x41fbe3-RECEIVER_PAYLOAD_BASE),%r14
    je LtraceSite
    leaq LeligibleNo(%rip),%rcx
LtraceSite:
    cmpq %r12,%rax
    jne LtraceScoped
    cmpq %r15,%rdx
    je LtraceCall
LtraceScoped:
    leaq LouterYes(%rip),%rcx
    cmpq $(0x41fbe3-RECEIVER_PAYLOAD_BASE),%r14
    je LtraceCall
    leaq LeligibleYes(%rip),%rcx
LtraceCall:
    movq %rbx,%rdi
    subq $RECEIVER_PAYLOAD_BASE,%rdi
    movq (0x76f640-RECEIVER_PAYLOAD_BASE)(%rbx),%rsi
    xorl %edx,%edx
    movl $0x08220102,16(%rsp) // one public C-string argument
    movq %rcx,20(%rsp)
    leaq (0x6e04c7-RECEIVER_PAYLOAD_BASE)(%rbx),%rcx // original __oslogstring %{public}s
    leaq 16(%rsp),%r8
    movl $12,%r9d
    movq (0x76f658-RECEIVER_PAYLOAD_BASE)(%rbx),%r11
    callq *%r11
    movq 0(%rsp),%rax
    movq 8(%rsp),%rdx
#endif
    jmp Ldone
Lpreserve:
    movq %r12,%rax
    movq %r15,%rdx
Ldone:
    addq $96,%rsp
    popq %r15
    popq %r14
    popq %r12
    popq %rbx
    popq %rbp
    retq
Loriginal:
    .byte 0x55,0x48,0x89,0xe5,0x41,0x57
    .byte 0xe9
    .long (0x49ef66-RECEIVER_PAYLOAD_BASE)-(. - _EmbeddedEntry)-4
Limports:
    .long 0x76f448-RECEIVER_PAYLOAD_BASE // bound objc_msgSend GOT
    .long 0x76f488-RECEIVER_PAYLOAD_BASE // bound objc_release GOT
    .long 0x76b8f0-RECEIVER_PAYLOAD_BASE // bound Foundation.Data bridge GOT
    .long 0x76be80-RECEIVER_PAYLOAD_BASE // NSString class GOT
    .long 0x76be98-RECEIVER_PAYLOAD_BASE // NSUUID class GOT
    .long 0x770238-RECEIVER_PAYLOAD_BASE // NSData class GOT
    .long 0x80cc60-RECEIVER_PAYLOAD_BASE // identifier selector reference
    .long 0x76f468-RECEIVER_PAYLOAD_BASE // objc_opt_isKindOfClass GOT
    .long 0x76f3b0-RECEIVER_PAYLOAD_BASE // objc_alloc GOT
    .long 0x80cc78-RECEIVER_PAYLOAD_BASE // initWithUUIDString: selector reference
    .long 0x80e458-RECEIVER_PAYLOAD_BASE // getUUIDBytes: selector reference
    .long 0x813de8-RECEIVER_PAYLOAD_BASE // initWithBytes:length: selector reference
Lfactory:
    .incbin "compact-factory.bin"

#if RECEIVER_MEMBERSHIP_TRACE
LouterNo: .asciz "CodexAirDropPrivate_v1 site=outer scoped=0"
LouterYes: .asciz "CodexAirDropPrivate_v1 site=outer scoped=1"
LeligibleNo: .asciz "CodexAirDropPrivate_v1 site=eligible scoped=0"
LeligibleYes: .asciz "CodexAirDropPrivate_v1 site=eligible scoped=1"
#endif
