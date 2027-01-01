/* reactos_unwind.S — AMD64 CONTEXT capture/restore and SEH call thunks for NT10.
 * RtlCaptureContext / RtlpExecuteHandlerForUnwind / RtlRaiseException adapted
 * from ReactOS sdk/lib/rtl/amd64/except_asm.S and unwind-asm.s (MIT,
 * Copyright 2010-2026 Timo Kreuzer); RtlpRestoreContextInternal uses an
 * iretq frame so kernel/user contexts restore atomically. NT10: no SSE save
 * (kernel is built -mno-sse); GPRs + EFLAGS + CS/SS are restored. */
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
    movw %cs, 0x38(%rcx)
    movw %ds, 0x3a(%rcx)
    movw %es, 0x3c(%rcx)
    movw %fs, 0x3e(%rcx)
    movw %gs, 0x40(%rcx)
    movw %ss, 0x42(%rcx)
    pushfq
    popq %rax
    movl %eax, 0x44(%rcx)
    ret

/* VOID RtlpRestoreContextInternal(CONTEXT *ContextRecord) — noreturn */
.globl RtlpRestoreContextInternal
.p2align 4
RtlpRestoreContextInternal:
    movq %rcx, %r10
    movq 0x98(%r10), %rax          /* target Rsp */
    subq $0x28, %rax               /* iretq frame at target Rsp - 0x28 */
    movq 0xf8(%r10), %rcx          /* target Rip */
    movq %rcx, 0x00(%rax)
    movzwl 0x38(%r10), %ecx        /* target Cs */
    testl %ecx, %ecx
    jnz 1f
    movl $0x08, %ecx
1:  movq %rcx, 0x08(%rax)
    movl 0x44(%r10), %ecx          /* target EFlags */
    movq %rcx, 0x10(%rax)
    movq 0x98(%r10), %rcx          /* target Rsp */
    movq %rcx, 0x18(%rax)
    movzwl 0x42(%r10), %ecx        /* target Ss */
    testl %ecx, %ecx
    jnz 2f
    movl $0x10, %ecx
2:  movq %rcx, 0x20(%rax)

    movq 0x90(%r10), %rbx
    movq 0xa0(%r10), %rbp
    movq 0xa8(%r10), %rsi
    movq 0xb0(%r10), %rdi
    movq 0xb8(%r10), %r8
    movq 0xc0(%r10), %r9
    movq 0xd8(%r10), %r12
    movq 0xe0(%r10), %r13
    movq 0xe8(%r10), %r14
    movq 0xf0(%r10), %r15
    movq 0x88(%r10), %rdx
    movq 0xd0(%r10), %r11
    movq %rax, %rsp                /* switch to iretq frame */
    movq 0x78(%r10), %rax
    movq 0x80(%r10), %rcx
    movq 0xc8(%r10), %r10
    iretq

/* EXCEPTION_DISPOSITION RtlpExecuteHandlerForUnwind(rec, frame, ctx, disp) */
.globl RtlpExecuteHandlerForUnwind
.p2align 4
RtlpExecuteHandlerForUnwind:
    subq $0x28, %rsp
    call *0x30(%r9)                /* DISPATCHER_CONTEXT.LanguageHandler */
    addq $0x28, %rsp
    ret
.globl RtlpExecuteHandlerForUnwind_end
RtlpExecuteHandlerForUnwind_end:

/* VOID RtlRaiseException(PEXCEPTION_RECORD ExceptionRecord) */
.globl RtlRaiseException
.p2align 4
RtlRaiseException:
    subq $0x4d8, %rsp              /* CONTEXT (0x4d0) + 8-byte alignment */
    movq %rcx, 0x4e0(%rsp)         /* caller home slot for arg1 */
    movq 0x4d8(%rsp), %rdx         /* caller return address */
    movq %rdx, 0x10(%rcx)          /* ExceptionRecord->ExceptionAddress */
    movq %rsp, %rcx
    call RtlCaptureContext
    movq 0x4d8(%rsp), %rax         /* Context.Rip = caller return address */
    movq %rax, 0xf8(%rsp)
    leaq 0x4e0(%rsp), %rax         /* Context.Rsp = caller Rsp after return */
    movq %rax, 0x98(%rsp)
    movq 0x4e0(%rsp), %rcx
    movq %rsp, %rdx
    call RtlDispatchException
    testb %al, %al
    jz 3f
    movq %rsp, %rcx
    call RtlpRestoreContextInternal
    ud2
3:  movq 0x4e0(%rsp), %rcx
    movq %rsp, %rdx
    call nt10_unhandled_kexception
    ud2
.globl RtlRaiseException_end
RtlRaiseException_end:
.section .drectve,"yn"
.ascii " /EXPORT:RtlCaptureContext"
.ascii " /EXPORT:RtlpRestoreContextInternal"
.ascii " /EXPORT:RtlpExecuteHandlerForUnwind"
.ascii " /EXPORT:RtlRaiseException"

.text
/* Test helpers for kernel SEH selftests (plain asm functions have no .pdata,
 * so the tests register them through RtlInstallFunctionTableCallback). */
.globl rp_seh_test_func
rp_seh_test_func:
    subq $0x28, %rsp
    call RtlRaiseException
    movl $-1, %eax
    addq $0x28, %rsp
    ret
.globl rp_seh_test_recovery
rp_seh_test_recovery:
    addq $0x28, %rsp
    ret
.globl rp_seh_test_func_end
rp_seh_test_func_end:
.globl rp_veh_test_func
rp_veh_test_func:
    subq $0x28, %rsp
    call RtlRaiseException
    movl $-1, %eax
    addq $0x28, %rsp
    ret
.globl rp_veh_test_recovery
rp_veh_test_recovery:
    addq $0x28, %rsp
    movq $0x2468, %rax
    ret
.globl rp_veh_test_func_end
rp_veh_test_func_end:
