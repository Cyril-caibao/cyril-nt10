/* Native ring3 test program for NT10: flat x86-64 image linked at 0x40000000.
 * Invokes stock Windows 10 19045 x64 syscall numbers with the Windows x64 ABI:
 *   NtDisplayString (0xDC)
 *   NtAllocateVirtualMemory (0x18), NtQueryVirtualMemory (0x23),
 *   NtProtectVirtualMemory (0x50), NtFreeVirtualMemory (0x1E)
 *   NtTerminateProcess (0x2C)
 * Stack arguments follow a real ntdll syscall stub: [rsp+0x28]=arg5,
 * [rsp+0x30]=arg6 (caller return address occupies [rsp] logically).
 * Also uses nonvolatile RDI/R12 across syscalls to verify kernel preservation,
 * and spins in CPL3 so the PIT IRQ exercises TSS.RSP0 + iretq.
 */
.text
.globl _start
_start:
    /* ADDR64 relocation test: abs_ptr must have been relocated by the kernel */
    leaq msg_buf(%rip), %rax
    movq abs_ptr(%rip), %rdx
    cmpq %rax, %rdx
    jne fail

    /* TEB/PEB via GS base (set by nt10_enter_ring3) */
    movq %gs:0x30, %rax           /* NT_TIB.Self == TEB */
    movl $0x7FFDE000, %edx
    cmpq %rdx, %rax
    jne fail
    movq %gs:0x60, %rax           /* TEB.ProcessEnvironmentBlock == PEB */
    movl $0x7FFC0000, %edx
    cmpq %rdx, %rax
    jne fail
    cmpl $10, 0x118(%rax)         /* PEB.OSMajorVersion */
    jne fail
    cmpl $0, 0x11C(%rax)          /* PEB.OSMinorVersion */
    jne fail
    movzwl 0x120(%rax), %edx      /* PEB.OSBuildNumber */
    cmpl $19045, %edx
    jne fail
    cmpl $2, 0x124(%rax)          /* PEB.OSPlatformId = VER_PLATFORM_WIN32_NT */
    jne fail

    /* KUSER_SHARED_DATA at 0x7FFE0000 */
    movl $0x7FFE0000, %eax
    cmpl $19045, 0x260(%rax)      /* NtBuildNumber */
    jne fail
    cmpl $10, 0x26C(%rax)         /* NtMajorVersion */
    jne fail
    cmpl $0, 0x270(%rax)          /* NtMinorVersion */
    jne fail

    leaq msg(%rip), %r10
    movl $0xDC, %eax
    syscall

    /* GS/PEB pointer must survive NtDisplayString (swapgs path) */
    movq %gs:0x60, %rax
    movl $0x7FFC0000, %edx
    cmpq %rdx, %rax
    jne fail

    subq $0x90, %rsp
    /* ---- NtAllocateVirtualMemory(Process=-1, &base, 0, &size,
     *        MEM_COMMIT|MEM_RESERVE, PAGE_READWRITE) ---- */
    movq $0, 0x08(%rsp)        /* base */
    movq $0x4000, 0x10(%rsp)   /* size = 16 KiB */
    movq $0x3000, 0x28(%rsp)   /* arg5 */
    movq $0x04, 0x30(%rsp)     /* arg6 */
    movq $-1, %r10
    leaq 0x08(%rsp), %rdx
    xorl %r8d, %r8d
    leaq 0x10(%rsp), %r9
    movl $0x18, %eax
    syscall
    testq %rax, %rax
    jnz fail
    movq 0x08(%rsp), %rdi
    testq %rdi, %rdi
    jz fail
    movabsq $0x1122334455667788, %r12
    movq %r12, (%rdi)
    cmpq %r12, (%rdi)
    jne fail

    /* ---- NtQueryVirtualMemory(-1, base, MemoryBasicInformation,
     *        &mbi, 48, &retlen) ---- */
    movq $48, 0x28(%rsp)
    leaq 0x70(%rsp), %rax
    movq %rax, 0x30(%rsp)
    movq $-1, %r10
    movq %rdi, %rdx
    xorl %r8d, %r8d
    leaq 0x40(%rsp), %r9       /* MEMORY_BASIC_INFORMATION[48] */
    movl $0x23, %eax
    syscall
    testq %rax, %rax
    jnz fail
    cmpl $0x1000, 0x60(%rsp)   /* State == MEM_COMMIT */
    jne fail
    testq %rdi, %rdi           /* nonvolatile RDI preserved across syscall */
    jz fail
    cmpq %r12, (%rdi)          /* nonvolatile R12 preserved */
    jne fail

    /* ---- NtProtectVirtualMemory(-1, &base, &size, PAGE_READWRITE, &old) ---- */
    leaq 0x18(%rsp), %rax
    movq %rax, 0x28(%rsp)      /* arg5 = OldProtect* */
    movq $0, 0x30(%rsp)
    movq $-1, %r10
    leaq 0x08(%rsp), %rdx
    leaq 0x10(%rsp), %r8
    movq $0x04, %r9
    movl $0x50, %eax
    syscall
    testq %rax, %rax
    jnz fail
    cmpq %r12, (%rdi)
    jne fail

    /* ---- NtFreeVirtualMemory(-1, &base, &size, MEM_RELEASE) ---- */
    movq $-1, %r10
    leaq 0x08(%rsp), %rdx
    leaq 0x10(%rsp), %r8
    movq $0x8000, %r9
    movl $0x1E, %eax
    syscall
    testq %rax, %rax
    jnz fail
    /* NtFreeVirtualMemory (like Windows) leaves *BaseAddress untouched on success. */

    /* ---- NtAddAtom / NtFindAtom / NtQueryInformationAtom / NtDeleteAtom ---- */
    leaq atom_name(%rip), %r10
    movl $atom_name_len, %edx
    leaq 0x08(%rsp), %r8
    movl $0x47, %eax
    syscall
    testq %rax, %rax
    jnz fail
    movzwl 0x08(%rsp), %ebx
    cmpl $0xC001, %ebx
    jb fail

    leaq atom_name(%rip), %r10
    movl $atom_name_len, %edx
    leaq 0x0a(%rsp), %r8
    movl $0x14, %eax
    syscall
    testq %rax, %rax
    jnz fail
    movzwl 0x0a(%rsp), %eax
    cmpl %ebx, %eax
    jne fail

    /* NtQueryInformationAtom(atom, AtomBasicInformation=0, buf, 64, &retlen) */
    movzwl %bx, %r10d
    xorl %edx, %edx
    leaq 0x20(%rsp), %r8
    movl $64, %r9d
    leaq 0x0c(%rsp), %rax
    movq %rax, 0x28(%rsp)
    movq $0, 0x30(%rsp)
    movl $0x148, %eax
    syscall
    testq %rax, %rax
    jnz fail
    cmpw $1, 0x20(%rsp)              /* UsageCount == 1 */
    jne fail
    cmpw $atom_name_len, 0x24(%rsp)  /* NameLength == 16 */
    jne fail
    movl 0x0c(%rsp), %eax            /* ReturnLength == 6 + 16 */
    cmpl $22, %eax
    jne fail

    movzwl %bx, %r10d
    movl $0xd0, %eax
    syscall
    testq %rax, %rax
    jnz fail
    leaq atom_name(%rip), %r10
    movl $atom_name_len, %edx
    leaq 0x0a(%rsp), %r8
    movl $0x14, %eax
    syscall
    movabsq $0x00000000c0000034, %rcx
    cmpq %rcx, %rax
    jne fail

    /* ---- NtAllocateUuids(&time, &range, &seq, seed[6]) ---- */
    leaq 0x30(%rsp), %r10
    leaq 0x38(%rsp), %rdx
    leaq 0x3c(%rsp), %r8
    leaq 0x40(%rsp), %r9
    movl $0x75, %eax
    syscall
    testq %rax, %rax
    jnz fail
    cmpq $0, 0x30(%rsp)
    je fail
    movzbl 0x40(%rsp), %eax
    orb 0x45(%rsp), %al
    testb %al, %al
    jz fail

    /* ---- NtCompareSigningLevels: 3>=2 success, 1>=2 STATUS_INVALID_IMAGE_HASH ---- */
    movl $3, %r10d
    movl $2, %edx
    movl $0x9c, %eax
    syscall
    testq %rax, %rax
    jnz fail
    movl $1, %r10d
    movl $2, %edx
    movl $0x9c, %eax
    syscall
    movabsq $0x00000000c0000428, %rcx
    cmpq %rcx, %rax
    jne fail

    /* ---- NtVdmControl -> STATUS_NOT_IMPLEMENTED; NtMakePermanentObject(bad) -> INVALID_HANDLE ---- */
    xorl %r10d, %r10d
    xorl %edx, %edx
    movl $0x1d0, %eax
    syscall
    movabsq $0x00000000c0000002, %rcx
    cmpq %rcx, %rax
    jne fail
    movl $0x123456, %r10d
    movl $0x10f, %eax
    syscall
    movabsq $0x00000000c0000008, %rcx
    cmpq %rcx, %rax
    jne fail

    leaq msg2(%rip), %r10
    movl $0xDC, %eax
    syscall
    addq $0x90, %rsp

    movl $0x2000000, %ecx
1:
    pause
    loop 1b

    xorl %r10d, %r10d
    xorl %edx, %edx
    movl $0x2C, %eax
    syscall
2:
    jmp 2b

fail:
    leaq msg_fail(%rip), %r10
    movl $0xDC, %eax
    syscall
    movq $-1, %r10
    movq $1, %rdx
    movl $0x2C, %eax
    syscall
3:
    jmp 3b

.section .rodata
.align 8
abs_ptr:
    .quad msg_buf
.align 2
atom_name:
    .short 0x004E, 0x0054, 0x0031, 0x0030, 0x0041, 0x0054, 0x004F, 0x004D
    .equ atom_name_len, 16
msg:
    .short msg_end - msg_buf
    .short msg_end - msg_buf
    .long 0
    .quad msg_buf
msg_buf:
    .short 0x004E, 0x0054, 0x0031, 0x0030, 0x002D, 0x0052, 0x0033, 0x003A, 0x0020, 0x0068, 0x0065, 0x006C
    .short 0x006C, 0x006F, 0x0020, 0x0066, 0x0072, 0x006F, 0x006D, 0x0020, 0x0072, 0x0069, 0x006E, 0x0067
    .short 0x0033, 0x0020, 0x0076, 0x0069, 0x0061, 0x0020, 0x0057, 0x0069, 0x006E, 0x0064, 0x006F, 0x0077
    .short 0x0073, 0x0020, 0x0073, 0x0079, 0x0073, 0x0063, 0x0061, 0x006C, 0x006C, 0x0020, 0x0041, 0x0042
    .short 0x0049, 0x0020, 0x0028, 0x004E, 0x0074, 0x0044, 0x0069, 0x0073, 0x0070, 0x006C, 0x0061, 0x0079
    .short 0x0053, 0x0074, 0x0072, 0x0069, 0x006E, 0x0067, 0x003D, 0x0030, 0x0078, 0x0044, 0x0043, 0x0029
    .short 0x0021, 0x000A
msg_end:

msg2:
    .short msg2_end - msg2_buf
    .short msg2_end - msg2_buf
    .long 0
    .quad msg2_buf
msg2_buf:
    .short 0x004E, 0x0054, 0x0031, 0x0030, 0x002D, 0x0052, 0x0033, 0x003A, 0x0020, 0x004E, 0x0074, 0x0041
    .short 0x006C, 0x006C, 0x006F, 0x0063, 0x0061, 0x0074, 0x0065, 0x002F, 0x0051, 0x0075, 0x0065, 0x0072
    .short 0x0079, 0x002F, 0x0050, 0x0072, 0x006F, 0x0074, 0x0065, 0x0063, 0x0074, 0x002F, 0x0046, 0x0072
    .short 0x0065, 0x0065, 0x0056, 0x0069, 0x0072, 0x0074, 0x0075, 0x0061, 0x006C, 0x004D, 0x0065, 0x006D
    .short 0x006F, 0x0072, 0x0079, 0x0020, 0x0050, 0x0041, 0x0053, 0x0053, 0x000A
msg2_end:

msg_fail:
    .short msg_fail_end - msg_fail_buf
    .short msg_fail_end - msg_fail_buf
    .long 0
    .quad msg_fail_buf
msg_fail_buf:
    .short 0x004E, 0x0054, 0x0031, 0x0030, 0x002D, 0x0052, 0x0033, 0x003A, 0x0020, 0x006D, 0x0065, 0x006D
    .short 0x006F, 0x0072, 0x0079, 0x0020, 0x0073, 0x0079, 0x0073, 0x0063, 0x0061, 0x006C, 0x006C, 0x0020
    .short 0x0074, 0x0065, 0x0073, 0x0074, 0x0020, 0x0046, 0x0041, 0x0049, 0x004C, 0x0045, 0x0044, 0x000A
msg_fail_end:
