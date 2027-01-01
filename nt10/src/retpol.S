# retpol.S — real x86-64 retpoline indirect-branch thunks placed in RETPOL section
.section RETPOL,"x"

.macro RETPOL_THUNK reg
.globl __x86_indirect_thunk_\reg
__x86_indirect_thunk_\reg:
    call .Ldo_\reg
.Lcap_\reg:
    pause
    lfence
    jmp .Lcap_\reg
.Ldo_\reg:
    mov %\reg, (%rsp)
    ret
.endm

RETPOL_THUNK rax
RETPOL_THUNK rbx
RETPOL_THUNK rcx
RETPOL_THUNK rdx
RETPOL_THUNK rsi
RETPOL_THUNK rdi
RETPOL_THUNK rbp
RETPOL_THUNK r8
RETPOL_THUNK r9
RETPOL_THUNK r10
RETPOL_THUNK r11
RETPOL_THUNK r12
RETPOL_THUNK r13
RETPOL_THUNK r14
RETPOL_THUNK r15

.section .text,"x"
.globl nt10_retpoline_probe
nt10_retpoline_probe:
    /* Calls through __x86_indirect_thunk_rax with rax=rcx; returns result. */
    mov %rcx, %rax
    call __x86_indirect_thunk_rax
    ret
