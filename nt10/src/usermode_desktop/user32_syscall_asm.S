/* user32_syscall_asm.S — NT10 ring3 user32 bridge syscall helper (round 27).
 *
 * i64 nt_syscall6(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6)
 *
 * Windows x64 C ABI: args 1..4 in rcx/rdx/r8/r9, args 5..7 at
 * [rsp+0x28]/[rsp+0x30]/[rsp+0x38] on entry.
 * NT10 syscall ABI: rax=nr, r10=a1, rdx=a2, r8=a3, r9=a4, a5/a6 read by
 * arch.S from user [rsp+0x28]/[rsp+0x30] at the syscall instruction.
 */
.text
.globl nt_syscall6
.def nt_syscall6; .scl 2; .type 32; .endef
nt_syscall6:
    subq $0x40, %rsp
    movq 0x68(%rsp), %rax      /* a4 (C arg5) */
    movq %rax, 0x20(%rsp)
    movq 0x70(%rsp), %rax      /* a5 (C arg6) */
    movq %rax, 0x28(%rsp)
    movq 0x78(%rsp), %rax      /* a6 (C arg7) */
    movq %rax, 0x30(%rsp)
    movq %rcx, %rax            /* nr */
    movq %rdx, %r10            /* a1 */
    movq %r8, %rdx             /* a2 */
    movq %r9, %r8              /* a3 */
    movq 0x20(%rsp), %r9       /* a4 */
    syscall
    addq $0x40, %rsp
    ret
