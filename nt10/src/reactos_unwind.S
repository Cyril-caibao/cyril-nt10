/* reactos_unwind.S — RtlCaptureContext for the ReactOS unwind port.
 * Captures the Windows x64 CONTEXT layout (0x4d0 bytes); the unwind core only
 * needs GPRs + Rsp/Rip + EFlags in this no-SSE kernel. */
.text
.globl RtlCaptureContext
.p2align 4
RtlCaptureContext:
    movq %rax, 0x78(%rcx)
    movq %rcx, 0x80(%rcx)
    movq %rdx, 0x88(%rcx)
    movq %rbx, 0x90(%rcx)
    leaq 8(%rsp), %rax
    movq %rax, 0x98(%rcx)
    movq %rbp, 0xa0(%rcx)
    movq %rsi, 0xa8(%rcx)
    movq %rdi, 0xb0(%rcx)
    movq %r8,  0xb8(%rcx)
    movq %r9,  0xc0(%rcx)
    movq %r10, 0xc8(%rcx)
    movq %r11, 0xd0(%rcx)
    movq %r12, 0xd8(%rcx)
    movq %r13, 0xe0(%rcx)
    movq %r14, 0xe8(%rcx)
    movq %r15, 0xf0(%rcx)
    movq (%rsp), %rax
    movq %rax, 0xf8(%rcx)
    movl $0x0010000f, 0x30(%rcx)
    movl $0x00001f80, 0x34(%rcx)
    pushfq
    popq %rax
    movl %eax, 0x44(%rcx)
    ret
.section .drectve,"yn"
.ascii " /EXPORT:RtlCaptureContext"
