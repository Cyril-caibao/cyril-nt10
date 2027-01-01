.section .rdata
.globl g_umtest_bin_start
g_umtest_bin_start:
.incbin "build/user/nt10r3.exe"
.globl g_umtest_bin_end
g_umtest_bin_end:
