# Ring3 PE64 probe startup + raw syscall helpers (no CRT).
# Loaded by the NT10 boot chain as \compat\python.exe.
.text
.globl mainCRTStartup
mainCRTStartup:
    sub $0x28, %rsp
    call r3_main
    mov %eax, %ecx
    call r3_exit
    jmp .

# r3_display(const u16 *chars, u32 len_bytes): NtDisplayString (nr 0xDC)
.globl r3_display
r3_display:
    sub $0x38, %rsp
    mov %dx, 0x20(%rsp)          # UNICODE_STRING.Length
    mov %dx, 0x22(%rsp)          # UNICODE_STRING.MaximumLength
    movl $0, 0x24(%rsp)
    mov %rcx, 0x28(%rsp)         # UNICODE_STRING.Buffer
    lea 0x20(%rsp), %r10
    mov $0xdc, %eax
    syscall
    add $0x38, %rsp
    ret

# r3_exit(u32 status): NtTerminateProcess(-1, status), never returns
.globl r3_exit
r3_exit:
    mov %ecx, %edx
    mov $-1, %r10
    mov $0x2c, %eax
    syscall
1:  jmp 1b
