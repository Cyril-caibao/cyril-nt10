/* arch.S — NT10 x86-64 low-level entry, GDT/IDT load, exception/IRQ stubs */
.text

/* void arch_switch_context(u64 *old_rsp [RCX], u64 new_rsp [RDX])
 * Windows x64 ABI callee-saved context switch. Saves RBX/RBP/RDI/RSI/R12-R15
 * on the current kernel stack, stores RSP, loads new RSP and returns into the
 * resumed/new thread. Callers run with interrupts disabled; new threads enable
 * interrupts in thread_trampoline(). */
.globl arch_switch_context
arch_switch_context:
    pushq %rbx
    pushq %rbp
    pushq %rdi
    pushq %rsi
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, (%rcx)
    movq %rdx, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rsi
    popq %rdi
    popq %rbp
    popq %rbx
    ret

/* CFG helpers referenced by LoadConfig GuardCFCheckFunctionPointer /
 * GuardCFDispatchFunctionPointer.
 *
 * Windows x64 conventions (PE/COFF spec):
 *  - GuardCFCheckFunctionPointer is called like a function with the target in
 *    the first integer argument register (RCX); it must preserve all registers
 *    used by the eventual call (arguments + RAX/R10/R11) and abort on invalid.
 *  - GuardCFDispatchFunctionPointer receives target in RAX, preserves R10/R11
 *    and all integer argument registers, validates then tail-jumps to RAX.
 *  - Checker/validator is real: nt10_cfg_is_valid_target() does a binary search
 *    of the sorted GFIDS table (RVA list built by pe10ify). Invalid target -> #UD. */
.globl nt10_guard_check_icall
nt10_guard_check_icall:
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
    subq $0x28, %rsp
    call nt10_cfg_is_valid_target      /* RCX already holds target; returns eax=0/1 */
    testl %eax, %eax
    jz 1f
    addq $0x28, %rsp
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
    ret
1:
    /* Restore the interrupted call state, then raise #UD (CFG violation). */
    addq $0x28, %rsp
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
    ud2

.globl nt10_guard_dispatch_icall
nt10_guard_dispatch_icall:
    pushq %rcx                         /* preserve caller's arg1 across check */
    subq $0x20, %rsp                   /* shadow space; keeps 16-byte alignment */
    movq %rax, %rcx                    /* checker takes target in RCX */
    call nt10_guard_check_icall
    addq $0x20, %rsp
    popq %rcx                          /* restore arg1 for the final target */
    jmp *%rax

/* u64 nt10_cfg_dispatch_call_test(void *fn [RCX], u64 arg [RDX])
 * Test bridge for Windows' RAX-target drop-indirect ABI: place fn in RAX,
 * put arg in RCX, call the relocated LoadConfig dispatch pointer. */
.globl nt10_cfg_dispatch_call_test
nt10_cfg_dispatch_call_test:
    movq %rcx, %rax
    movq %rdx, %rcx
    subq $0x28, %rsp
    call *g_nt10_guard_dispatch_fptr(%rip)
    addq $0x28, %rsp
    ret

/* void nt10_stack_entry(NT10_BOOT_INFO *bi)
 * Loader jumps here via PE entry point (RCX = boot_info). We switch to a
 * static kernel stack, call the C startup routine, then halt if it returns. */
.globl nt10_stack_entry
nt10_stack_entry:
    movq %rcx, %rax
    lea g_kstack_top(%rip), %rsp
    andq $-16, %rsp
    xorl %ebp, %ebp
    subq $0x20, %rsp
    movq %rax, %rcx
    call KiSystemStartup
    addq $0x20, %rsp
1:
    cli
    hlt
    jmp 1b

/* void nt10_lgdt(const void *gdtr)  (Windows x64 ABI: RCX) */
.globl nt10_lgdt
nt10_lgdt:
    lgdt (%rcx)
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs
    lea 1f(%rip), %rax
    pushq $0x08
    pushq %rax
    lretq
1:
    ret

/* void nt10_lidt(const void *idtr) */
.globl nt10_lidt
nt10_lidt:
    lidt (%rcx)
    ret

/* void nt10_ltr(u16 sel) */
.globl nt10_ltr
nt10_ltr:
    movw %cx, %ax
    ltr %ax
    ret


/* Fault-probe helpers: the C test sets g_test_recover_rip to the *_recover
 * symbol, triggers the fault, and the ISR redirects RIP here; ret returns
 * to the C caller with the original return address still on the stack. */
.globl nt10_probe_div0
nt10_probe_div0:
    xorl %edx, %edx
    xorl %eax, %eax
    xorl %ecx, %ecx
    divl %ecx
.globl nt10_probe_div0_recover
nt10_probe_div0_recover:
    ret

.globl nt10_probe_ud2
nt10_probe_ud2:
    ud2
.globl nt10_probe_ud2_recover
nt10_probe_ud2_recover:
    ret

.globl nt10_probe_gp
nt10_probe_gp:
    movw $0x30, %ax
    movw %ax, %ds
.globl nt10_probe_gp_recover
nt10_probe_gp_recover:
    ret

.globl nt10_probe_pf
nt10_probe_pf:
    movabsq $0x0000700000000000, %rax
    movq (%rax), %rcx
.globl nt10_probe_pf_recover
nt10_probe_pf_recover:
    ret

.globl nt10_probe_int3
nt10_probe_int3:
    int3
    ret


/* void nt10_enter_ring3(u64 entry RCX, u64 user_rsp RDX, u64 teb_va R8)
 * Enter ring3 on the current thread context (used by the bootstrap/main thread
 * and ring3 selftest). Also seeds the per-thread user context used by syscalls. */
.globl nt10_enter_ring3
nt10_enter_ring3:
    cli
    movq %rcx, %r9       /* entry RIP */
    movq %rdx, %r10      /* user RSP */
    movq %r8, %r11       /* TEB VA */
    movq g_syscall_ctx_cur(%rip), %rax
    testq %rax, %rax
    jz 1f
    movq %r10, 0x00(%rax)
    movq %r9, 0x08(%rax)
    movq $0x202, 0x10(%rax)
    movq %r11, 0x60(%rax)
    movq $0, 0x68(%rax)
    movl $0, 0x70(%rax)
    movl $1, 0x74(%rax)
1:
    movq %r10, g_syscall_user_rsp(%rip)
    movq %r9, g_syscall_user_rip(%rip)
    movq $0x202, g_syscall_user_rflags(%rip)
    movq %r11, %r8
    movw $0x1B, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    /* IA32_GS_BASE = user TEB; IA32_KERNEL_GS_BASE = 0 */
    movl $0xC0000101, %ecx
    movq %r8, %rax
    xorl %edx, %edx
    wrmsr
    movl $0xC0000102, %ecx
    xorl %eax, %eax
    xorl %edx, %edx
    wrmsr
    pushq $0x1B          /* SS */
    pushq %r10           /* RSP */
    pushq $0x202         /* RFLAGS (IF=1) */
    pushq $0x23          /* CS (user 64-bit code) */
    pushq %r9            /* RIP */
    iretq

/* void nt10_start_user_thread(u64 rip RCX, u64 rsp RDX, u64 teb R8,
 *                              u64 arg1 R9, u64 arg2 [rsp+0x28])
 * Start a freshly scheduled ring3 thread directly at RIP (RtlUserThreadStart)
 * with Windows x64 args RCX=arg1, RDX=arg2. Mirrors nt10_enter_ring3 but
 * seeds a new user context and loads the initial argument registers. */
.globl nt10_start_user_thread
nt10_start_user_thread:
    cli
    movq %rcx, %r11      /* entry RIP */
    movq %rdx, %r10      /* user RSP */
    movq 0x28(%rsp), %r12 /* arg2 (5th C arg) */
    movq g_syscall_ctx_cur(%rip), %rax
    testq %rax, %rax
    jz 1f
    movq %r10, 0x00(%rax)
    movq %r11, 0x08(%rax)
    movq $0x202, 0x10(%rax)
    movq %r8, 0x60(%rax)
    movq $0, 0x68(%rax)
    movl $0, 0x70(%rax)
    movl $1, 0x74(%rax)
1:
    movq %r10, g_syscall_user_rsp(%rip)
    movq %r11, g_syscall_user_rip(%rip)
    movq $0x202, g_syscall_user_rflags(%rip)
    /* Load the 64-bit data selectors FIRST: mov to %gs resets the GS base
     * to the descriptor base (0), so the wrmsr that installs the TEB GS base
     * must come afterwards. */
    movw $0x1B, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movl $0xC0000101, %ecx
    movq %r8, %rax
    xorl %edx, %edx
    wrmsr
    movl $0xC0000102, %ecx
    xorl %eax, %eax
    xorl %edx, %edx
    wrmsr
    movq %r9, %rcx       /* arg1 = StartRoutine */
    movq %r12, %rdx      /* arg2 = StartContext */
    pushq $0x1B
    pushq %r10
    pushq $0x202
    pushq $0x23
    pushq %r11
    iretq

/* FXSAVE/FXRSTOR per user thread (512-byte, 16-byte aligned buffers). */
.globl nt10_fpu_save
nt10_fpu_save:
    fxsave64 (%rcx)
    ret
.globl nt10_fpu_restore
nt10_fpu_restore:
    fxrstor64 (%rcx)
    ret

/* Windows x64 syscall entry: RAX=nr, R10=a1, RDX=a2, R8=a3, R9=a4;
 * user args 5/6/7 at [user_rsp+0x28/+0x30/+0x38]. SYSCALL saved user RIP in
 * RCX and RFLAGS in R11. Per-thread state lives in g_syscall_ctx_cur so
 * multiple ring3 threads can block in syscalls independently. Returns via
 * SYSRETQ. */
.globl nt10_syscall_entry
nt10_syscall_entry:
    swapgs                    /* GS -> kernel GS base while in kernel */
    movq %r11, g_syscall_user_rflags(%rip)
    movq %rcx, g_syscall_user_rip(%rip)
    movq %rsp, g_syscall_user_rsp(%rip)
    movq g_syscall_ctx_cur(%rip), %r11
    movq %rsp, 0x00(%r11)
    movq %rcx, 0x08(%r11)
    movq g_syscall_user_rflags(%rip), %rcx
    movq %rcx, 0x10(%r11)
    movq %rbx, 0x18(%r11)
    movq %rbp, 0x20(%r11)
    movq %rdi, 0x28(%r11)
    movq %rsi, 0x30(%r11)
    movq %r12, 0x38(%r11)
    movq %r13, 0x40(%r11)
    movq %r14, 0x48(%r11)
    movq %r15, 0x50(%r11)
    movl $1, 0x70(%r11)       /* in_syscall = 1 */
    movq 0x58(%r11), %rsp     /* per-thread kernel stack top */
    andq $-16, %rsp
    subq $0x50, %rsp          /* shadow + a4..a7 stack slots */
    movq 0x00(%r11), %rcx     /* saved user rsp */
    movq 0x38(%rcx), %rdi     /* user arg7 */
    movq %rdi, 0x68(%r11)
    movq %rdi, g_syscall_arg7(%rip)
    movq %rdi, 0x38(%rsp)
    movq 0x28(%rcx), %rdi     /* user arg5 */
    movq %rdi, 0x28(%rsp)
    movq 0x30(%rcx), %rdi     /* user arg6 */
    movq %rdi, 0x30(%rsp)
    movq %r9, 0x20(%rsp)      /* syscall arg4 -> C arg4 */
    movq %r8, %r9             /* arg3 -> C arg3 */
    movq %rdx, %r8            /* arg2 -> C arg2 */
    movq %r10, %rdx           /* arg1 -> C arg1 */
    movl %eax, %ecx           /* nr -> C arg0 */
    call KiSystemService
    cmpl $0, g_user_ret_pending(%rip)
    jne nt10_user_ret_restore
    movq g_syscall_ctx_cur(%rip), %rdi
    movq 0x18(%rdi), %rbx
    movq 0x20(%rdi), %rbp
    movq 0x30(%rdi), %rsi
    movq 0x38(%rdi), %r12
    movq 0x40(%rdi), %r13
    movq 0x48(%rdi), %r14
    movq 0x50(%rdi), %r15
    movq 0x08(%rdi), %rcx
    movq 0x10(%rdi), %r11
    movq 0x00(%rdi), %rsp
    cli
    swapgs                    /* restore user GS (TEB) before ring3 return */
    movl $0, 0x70(%rdi)       /* in_syscall = 0 */
    movq 0x28(%rdi), %rdi
    sysretq

/* Full CONTEXT restore from a kernel-side copy (NtContinue / RtlRestoreContext).
 * g_user_ret_ctx holds a Windows x64 CONTEXT (0x4d0 bytes) captured/copied
 * while still in kernel; build a user iret frame and load all GPRs + FXSAVE
 * state, so RAX/RCX/RDX/R8-R11/XMM are genuinely restored (unlike SYSRET). */
nt10_user_ret_restore:
    movl $0, g_user_ret_pending(%rip)
    movq g_syscall_ctx_cur(%rip), %rdi
    movl $0, 0x70(%rdi)       /* in_syscall = 0 */
    movabsq $g_user_ret_ctx, %rax
    fxrstor64 0x100(%rax)
    pushq $0x1B               /* SS */
    pushq 0x98(%rax)          /* user RSP from CONTEXT.Rsp */
    movl 0x44(%rax), %r10d    /* CONTEXT.EFlags */
    pushq %r10
    pushq $0x23               /* CS */
    pushq 0xf8(%rax)          /* CONTEXT.Rip */
    movq 0x90(%rax), %rbx
    movq 0xa0(%rax), %rbp
    movq 0xa8(%rax), %rsi
    movq 0xb0(%rax), %rdi
    movq 0xb8(%rax), %r8
    movq 0xc0(%rax), %r9
    movq 0xc8(%rax), %r10
    movq 0xd0(%rax), %r11
    movq 0xd8(%rax), %r12
    movq 0xe0(%rax), %r13
    movq 0xe8(%rax), %r14
    movq 0xf0(%rax), %r15
    movq 0x80(%rax), %rcx
    movq 0x88(%rax), %rdx
    cli
    swapgs
    movq 0x78(%rax), %rax
    iretq

/* ---- Exception / IRQ entry stubs ---- */
.macro ISR_NOERR n
.globl isr_stub_\n
isr_stub_\n:
    pushq $0
    pushq $\n
    jmp isr_common
.endm

.macro ISR_ERR n
.globl isr_stub_\n
isr_stub_\n:
    pushq $\n
    jmp isr_common
.endm

/* vectors 0..31: CPU exceptions */
ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR   21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR   29
ISR_ERR   30
ISR_NOERR 31

/* vectors 32..47: 8259 PIC IRQs 0..15 */
ISR_NOERR 32
ISR_NOERR 33
ISR_NOERR 34
ISR_NOERR 35
ISR_NOERR 36
ISR_NOERR 37
ISR_NOERR 38
ISR_NOERR 39
ISR_NOERR 40
ISR_NOERR 41
ISR_NOERR 42
ISR_NOERR 43
ISR_NOERR 44
ISR_NOERR 45
ISR_NOERR 46
ISR_NOERR 47

/* fallback for any other vector */
.globl isr_stub_default
isr_stub_default:
    pushq $0
    pushq $255
    jmp isr_common

isr_common:
    pushq %rax
    pushq %rcx
    pushq %rdx
    pushq %rbx
    pushq %rbp
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rbp
    movq %rsp, %rcx
    andq $-16, %rsp
    subq $0x20, %rsp
    call isr_dispatch
    movq %rbp, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rdi
    popq %rsi
    popq %rbp
    popq %rbx
    popq %rdx
    popq %rcx
    popq %rax
    addq $16, %rsp
    iretq

.section .rdata
.align 8
.globl g_isr_stub_table
g_isr_stub_table:
    .quad isr_stub_0, isr_stub_1, isr_stub_2, isr_stub_3
    .quad isr_stub_4, isr_stub_5, isr_stub_6, isr_stub_7
    .quad isr_stub_8, isr_stub_9, isr_stub_10, isr_stub_11
    .quad isr_stub_12, isr_stub_13, isr_stub_14, isr_stub_15
    .quad isr_stub_16, isr_stub_17, isr_stub_18, isr_stub_19
    .quad isr_stub_20, isr_stub_21, isr_stub_22, isr_stub_23
    .quad isr_stub_24, isr_stub_25, isr_stub_26, isr_stub_27
    .quad isr_stub_28, isr_stub_29, isr_stub_30, isr_stub_31
    .quad isr_stub_32, isr_stub_33, isr_stub_34, isr_stub_35
    .quad isr_stub_36, isr_stub_37, isr_stub_38, isr_stub_39
    .quad isr_stub_40, isr_stub_41, isr_stub_42, isr_stub_43
    .quad isr_stub_44, isr_stub_45, isr_stub_46, isr_stub_47

.bss
.align 16
.globl g_kstack_bottom
g_kstack_bottom:
    .skip 65536
.globl g_kstack_top
g_kstack_top:
.align 16
.globl g_ist1_bottom
g_ist1_bottom:
    .skip 32768
.globl g_ist1_top
g_ist1_top:

.align 16
.globl g_irq_kstack_bottom
g_irq_kstack_bottom:
    .skip 32768
.globl g_irq_kstack_top
g_irq_kstack_top:
.align 16
.globl g_syscall_kstack_bottom
g_syscall_kstack_bottom:
    .skip 32768
.globl g_syscall_kstack_top
g_syscall_kstack_top:
.align 8
.globl g_syscall_user_rsp
g_syscall_user_rsp:
    .skip 8
.globl g_syscall_user_rip
g_syscall_user_rip:
    .skip 8
.globl g_syscall_user_rflags
g_syscall_user_rflags:
    .skip 8
.align 8
g_syscall_saved_regs:
    .skip 64
