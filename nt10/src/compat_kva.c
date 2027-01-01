/* compat_kva.c — kernel virtual-address / cache & TLB maintenance exports in KVASCODE */
#include "nt10.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("KVASCODE")

static void reload_cr3(void)
{
    u64 cr3;
    __asm__ __volatile__("mov %%cr3, %0" : "=r"(cr3));
    __asm__ __volatile__("mov %0, %%cr3" :: "r"(cr3) : "memory");
}

EXPORT void KeFlushCurrentTbImmediately(void)
{
    reload_cr3();
}

EXPORT void KeFlushEntireTb(u32 invalidate, u32 sync)
{
    (void)invalidate; (void)sync;
    reload_cr3();
}

EXPORT void KeInvalidateAllCaches(void)
{
    __asm__ __volatile__("wbinvd" ::: "memory");
}

EXPORT void KeInvalidateRangeAllCaches(u64 base, u64 length)
{
    u64 p;
    if (!base || !length) return;
    /* clflush is ordered by mfence; works for normal WB memory. */
    for (p = base & ~63ULL; p < base + length; p += 64)
        __asm__ __volatile__("clflush (%0)" :: "r"(p) : "memory");
    __asm__ __volatile__("mfence" ::: "memory");
}

EXPORT void KeInvalidateRangeAllCachesNoIpi(u64 base, u64 length)
{
    KeInvalidateRangeAllCaches(base, length);
}

EXPORT void KeSweepLocalCaches(void)
{
    __asm__ __volatile__("wbinvd" ::: "memory");
}

EXPORT void KeFlushWriteBuffer(void)
{
    __asm__ __volatile__("sfence; mfence" ::: "memory");
}

EXPORT void KeForceEnableNx(void)
{
    u32 lo, hi;
    __asm__ __volatile__("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080)); /* EFER */
    lo |= (1U << 11);
    __asm__ __volatile__("wrmsr" :: "c"(0xC0000080), "a"(lo), "d"(hi));
}

EXPORT void KeWriteProtectPAT(void)
{
    u64 cr0;
    __asm__ __volatile__("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= (1ULL << 16); /* WP */
    __asm__ __volatile__("mov %0, %%cr0" :: "r"(cr0) : "memory");
}

#pragma code_seg()
