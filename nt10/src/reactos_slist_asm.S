/* reactos_slist_asm.S — 128-bit compare-exchange helper for ReactOS-style
 * 16-byte SLIST_HEADER support on x86-64. Uses lock cmpxchg16b.
 * CMPXCHG16B operand order: RDX:RAX compare, RCX:RBX replace (RBX=low, RCX=high). */
.text
.globl r14_cmpxchg16b
.p2align 4
r14_cmpxchg16b:
    pushq %rbx
    movq %rcx, %r10          /* head pointer */
    movq %rdx, %rbx          /* new low  -> RBX */
    movq %r8, %r11           /* new high -> RCX later */
    movq (%r9), %rax         /* expected low */
    movq 8(%r9), %rdx        /* expected high */
    movq %r11, %rcx          /* replacement high */
    lock cmpxchg16b (%r10)
    sete %r11b
    movq %rax, (%r9)         /* updated expected (or old on success) */
    movq %rdx, 8(%r9)
    movzbl %r11b, %eax
    popq %rbx
    ret
