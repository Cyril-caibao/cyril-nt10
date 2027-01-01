/* reactos_slist.c — ReactOS-style 16-byte SLIST + RTL query helpers (round 14).
 * SLIST_HEADER layout on x64 (Windows 8+ / ReactOS slist.S):
 *   qword0: Depth:16 | Sequence:48
 *   qword1: HeaderType:1 | Init:1 | Reserved:2 | NextEntry:60 (pointer & ~0xF)
 * Atomic update uses lock cmpxchg16b (r14_cmpxchg16b in reactos_slist_asm.S).
 * Also ports small RTL helpers: RtlGetCurrentPeb, RtlGetNtVersionNumbers,
 * RtlQueryPerformanceCounter/Frequency, RtlIsProcessorFeaturePresent,
 * RtlGetCurrentProcessorNumber(Ex), RtlWaitOnAddress, RtlWakeAddress*.
 */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)
#define SLIST_ALIGN_MASK  (~0xFULL)

typedef struct {
    u64 Alignment;
    u64 Region;
} SLIST_HEADER_T;

typedef struct {
    u64 Next;
} SLIST_ENTRY_T;

extern u8 r14_cmpxchg16b(void *head, u64 new_low, u64 new_high, u64 *old_vals);
extern u64 ps_get_peb(void);
extern u64 KeQueryPerformanceCounter(u64 *freq);
extern u64 KeQuerySystemTime(u64 *out);

static __attribute__((aligned(16))) u64 g_r14_wait_word;

static u64 r14_make_q0(u64 old0, int depth_delta)
{
    u64 depth = (old0 & 0xFFFFULL) + (u64)(long long)depth_delta;
    u64 seq = (old0 & ~0xFFFFULL) + 0x10000ULL;
    return (seq & ~0xFFFFULL) | (depth & 0xFFFFULL);
}

EXPORT void RtlInitializeSListHead(SLIST_HEADER_T *SListHead)
{
    if (!SListHead) return;
    SListHead->Alignment = 0;
    SListHead->Region = 0;
}

EXPORT SLIST_ENTRY_T *RtlFirstEntrySList(const SLIST_HEADER_T *SListHead)
{
    u64 r;
    if (!SListHead) return 0;
    r = SListHead->Region;
    if ((r & 1ULL) == 0) return 0; /* zero / legacy 8-byte header: empty */
    return (SLIST_ENTRY_T *)(r & SLIST_ALIGN_MASK);
}

EXPORT u16 RtlQueryDepthSList(const SLIST_HEADER_T *SListHead)
{
    if (!SListHead) return 0;
    return (u16)(SListHead->Alignment & 0xFFFFULL);
}

EXPORT SLIST_ENTRY_T *RtlInterlockedPushEntrySList(SLIST_HEADER_T *SListHead,
                                                   SLIST_ENTRY_T *SListEntry)
{
    u64 old0, old1, new0, new1;
    if (!SListHead || !SListEntry) return 0;
    old0 = SListHead->Alignment;
    old1 = SListHead->Region;
    for (;;) {
        SLIST_ENTRY_T *first = ((old1 & 1ULL) ? (SLIST_ENTRY_T *)(old1 & SLIST_ALIGN_MASK) : 0);
        *((volatile u64 *)SListEntry) = (u64)first;
        new0 = r14_make_q0(old0, 1);
        new1 = ((u64)SListEntry & SLIST_ALIGN_MASK) | 3ULL;
        {
            u64 oldv[2] = { old0, old1 };
            if (r14_cmpxchg16b(SListHead, new0, new1, oldv)) return first;
            old0 = oldv[0]; old1 = oldv[1];
        }
    }
}

EXPORT SLIST_ENTRY_T *RtlInterlockedPopEntrySList(SLIST_HEADER_T *SListHead)
{
    u64 old0, old1, new0, new1;
    if (!SListHead) return 0;
    old0 = SListHead->Alignment;
    old1 = SListHead->Region;
    for (;;) {
        SLIST_ENTRY_T *first;
        SLIST_ENTRY_T *next;
        if ((old1 & 1ULL) == 0) return 0; /* not 16-byte initialized: empty */
        first = (SLIST_ENTRY_T *)(old1 & SLIST_ALIGN_MASK);
        if (!first) return 0;
        next = (SLIST_ENTRY_T *)(*((volatile u64 *)first));
        new0 = r14_make_q0(old0, -1);
        new1 = ((u64)next & SLIST_ALIGN_MASK) | 3ULL;
        {
            u64 oldv[2] = { old0, old1 };
            if (r14_cmpxchg16b(SListHead, new0, new1, oldv)) return first;
            old0 = oldv[0]; old1 = oldv[1];
        }
    }
}

EXPORT SLIST_ENTRY_T *RtlInterlockedFlushSList(SLIST_HEADER_T *SListHead)
{
    u64 old0, old1, new0, new1;
    if (!SListHead) return 0;
    old0 = SListHead->Alignment;
    old1 = SListHead->Region;
    for (;;) {
        SLIST_ENTRY_T *first = ((old1 & 1ULL) ? (SLIST_ENTRY_T *)(old1 & SLIST_ALIGN_MASK) : 0);
        if (!first) return 0;
        new0 = r14_make_q0(old0, -(int)(old0 & 0xFFFFULL));
        new1 = 3ULL;
        {
            u64 oldv[2] = { old0, old1 };
            if (r14_cmpxchg16b(SListHead, new0, new1, oldv)) return first;
            old0 = oldv[0]; old1 = oldv[1];
        }
    }
}

EXPORT SLIST_ENTRY_T *RtlInterlockedPushListSList(SLIST_HEADER_T *SListHead,
                                                  SLIST_ENTRY_T *List,
                                                  SLIST_ENTRY_T *ListEnd,
                                                  u32 Count)
{
    u64 old0, old1, new0, new1;
    if (!SListHead || !List || !ListEnd) return 0;
    old0 = SListHead->Alignment;
    old1 = SListHead->Region;
    for (;;) {
        SLIST_ENTRY_T *first = ((old1 & 1ULL) ? (SLIST_ENTRY_T *)(old1 & SLIST_ALIGN_MASK) : 0);
        *((volatile u64 *)ListEnd) = (u64)first;
        new0 = r14_make_q0(old0, (int)Count);
        new1 = ((u64)List & SLIST_ALIGN_MASK) | 3ULL;
        {
            u64 oldv[2] = { old0, old1 };
            if (r14_cmpxchg16b(SListHead, new0, new1, oldv)) return first;
            old0 = oldv[0]; old1 = oldv[1];
        }
    }
}

EXPORT SLIST_ENTRY_T *RtlInterlockedPushListSListEx(SLIST_HEADER_T *SListHead,
                                                    SLIST_ENTRY_T *List,
                                                    SLIST_ENTRY_T *ListEnd,
                                                    u32 Count)
{
    return RtlInterlockedPushListSList(SListHead, List, ListEnd, Count);
}

EXPORT void *RtlGetCurrentPeb(void)
{
    return (void *)ps_get_peb();
}

EXPORT void RtlGetNtVersionNumbers(u32 *Major, u32 *Minor, u32 *Build)
{
    if (Major) *Major = 10;
    if (Minor) *Minor = 0;
    if (Build) *Build = 0xF0004A65u; /* 19045 | VER_PLATFORM_WIN32_NT high nibble */
}

EXPORT u8 RtlQueryPerformanceCounter(u64 *PerformanceCount)
{
    u64 v;
    if (!PerformanceCount) return 0;
    v = KeQueryPerformanceCounter(0);
    *PerformanceCount = v;
    return 1;
}

EXPORT u8 RtlQueryPerformanceFrequency(u64 *Frequency)
{
    u64 f = 0;
    KeQueryPerformanceCounter(&f);
    if (Frequency) *Frequency = f ? f : 1000;
    return 1;
}

EXPORT u8 RtlIsProcessorFeaturePresent(u32 Feature)
{
    /* x64 baseline + features exposed by KUSER_SHARED_DATA on Windows 10. */
    switch (Feature) {
    case 2:  /* PF_COMPARE_EXCHANGE_DOUBLE */
    case 3:  /* PF_MMX_INSTRUCTIONS_AVAILABLE */
    case 6:  /* PF_XMMI_INSTRUCTIONS_AVAILABLE */
    case 8:  /* PF_RDTSC_INSTRUCTION_AVAILABLE */
    case 9:  /* PF_PAE_ENABLED */
    case 10: /* PF_XMMI64_INSTRUCTIONS_AVAILABLE */
    case 12: /* PF_NX_ENABLED */
    case 13: /* PF_SSE3_INSTRUCTIONS_AVAILABLE */
    case 14: /* PF_COMPARE_EXCHANGE128 */
    case 15: /* PF_COMPARE64_EXCHANGE128 */
    case 16: /* PF_CHANNELS_ENABLED */
    case 17: /* PF_XSAVE_ENABLED */
    case 20: /* PF_SECOND_LEVEL_ADDRESS_TRANSLATION */
    case 22: /* PF_RDWRFSGSBASE_AVAILABLE */
    case 23: /* PF_FASTFAIL_AVAILABLE */
        return 1;
    default:
        return 0;
    }
}

EXPORT u32 RtlGetCurrentProcessorNumber(void)
{
    return 0;
}

EXPORT void RtlGetCurrentProcessorNumberEx(void *ProcessorNumber)
{
    if (ProcessorNumber) {
        u8 *p = (u8 *)ProcessorNumber;
        p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 0;
    }
}

EXPORT u8 RtlWaitOnAddress(volatile void *Address, void *CompareAddress,
                           u64 AddressSize, i64 *Timeout)
{
    u8 same = 1;
    u64 i;
    if (!Address || !CompareAddress || AddressSize > 8) return 0;
    for (i = 0; i < AddressSize; i++)
        if (((volatile u8 *)Address)[i] != ((u8 *)CompareAddress)[i]) { same = 0; break; }
    if (!same) return 0;
    /* Cooperative spin wait (single ring3 thread in NT10 today). A zero or
     * negative timeout returns immediately with timeout status. */
    if (Timeout && *Timeout <= 0) return 0;
    for (i = 0; i < 1000000ULL; i++) {
        if (*(volatile u64 *)Address != *(u64 *)CompareAddress) return 1;
        __asm__ __volatile__("pause");
    }
    if (Timeout) *Timeout = 0;
    return 0;
}

EXPORT void RtlWakeAddressSingle(void *Address) { (void)Address; }
EXPORT void RtlWakeAddressAll(void *Address) { (void)Address; }
EXPORT void RtlWakeAddressSingleNoFence(void *Address) { (void)Address; }
EXPORT void RtlWakeAddressAllNoFence(void *Address) { (void)Address; }

/* ------------------------- selftest ------------------------- */
typedef struct { u64 next; u64 pad[1]; } __attribute__((aligned(16))) slist_node_t;

int reactos_slist_selftest(void)
{
    SLIST_HEADER_T h __attribute__((aligned(16)));
    slist_node_t n[4] __attribute__((aligned(16)));
    void *p;
    int ok = 1;
    int i;
    u32 failmask = 0;
    memset(&h, 0xCC, sizeof(h));
    memset(n, 0, sizeof(n));
    RtlInitializeSListHead(&h);
    if (h.Alignment != 0 || h.Region != 0) failmask |= 1;
    if (RtlQueryDepthSList(&h) != 0) failmask |= 2;
    if (RtlFirstEntrySList(&h) != 0) failmask |= 4;
    if (RtlInterlockedPopEntrySList(&h) != 0) failmask |= 8;

    if (RtlInterlockedPushEntrySList(&h, (SLIST_ENTRY_T *)&n[0]) != 0) failmask |= 16;
    if (RtlInterlockedPushEntrySList(&h, (SLIST_ENTRY_T *)&n[1]) != (SLIST_ENTRY_T *)&n[0]) failmask |= 32;
    if (RtlInterlockedPushEntrySList(&h, (SLIST_ENTRY_T *)&n[2]) != (SLIST_ENTRY_T *)&n[1]) failmask |= 64;
    if (RtlQueryDepthSList(&h) != 3) failmask |= 128;
    if (RtlFirstEntrySList(&h) != (SLIST_ENTRY_T *)&n[2]) failmask |= 256;
    p = RtlInterlockedPopEntrySList(&h); if (p != &n[2]) failmask |= 512;
    p = RtlInterlockedPopEntrySList(&h); if (p != &n[1]) failmask |= 1024;
    if (RtlQueryDepthSList(&h) != 1) failmask |= 2048;
    p = RtlInterlockedFlushSList(&h); if (p != &n[0]) failmask |= 4096;
    if (RtlQueryDepthSList(&h) != 0) failmask |= 8192;
    if (RtlFirstEntrySList(&h) != 0) failmask |= 16384;
    if (RtlInterlockedPopEntrySList(&h) != 0) failmask |= 32768;

    /* Push a two-entry chain atomically. */
    n[2].next = (u64)&n[1];
    n[1].next = 0;
    p = RtlInterlockedPushListSList(&h, (SLIST_ENTRY_T *)&n[2], (SLIST_ENTRY_T *)&n[1], 2);
    if (p != 0) failmask |= 65536u;
    if (RtlQueryDepthSList(&h) != 2) failmask |= 131072u;
    if (RtlFirstEntrySList(&h) != (SLIST_ENTRY_T *)&n[2]) failmask |= 262144u;
    p = RtlInterlockedPopEntrySList(&h); if (p != &n[2]) failmask |= 524288u;
    p = RtlInterlockedPopEntrySList(&h); if (p != &n[1]) failmask |= 1048576u;
    if (RtlQueryDepthSList(&h) != 0) failmask |= 2097152u;

    /* Query helpers */
    {
        u32 maj = 0, min = 0, bld = 0;
        u64 t1 = 0, t2 = 0, f = 0;
        RtlGetNtVersionNumbers(&maj, &min, &bld);
        if (maj != 10 || min != 0 || (bld & 0x0FFFFFFF) != 19045) failmask |= 4194304u;
        if (!RtlGetCurrentPeb()) failmask |= 8388608u;
        if (!RtlQueryPerformanceFrequency(&f) || f == 0) failmask |= 16777216u;
        if (!RtlQueryPerformanceCounter(&t1)) failmask |= 33554432u;
        for (i = 0; i < 1000; i++) __asm__ __volatile__("pause");
        if (!RtlQueryPerformanceCounter(&t2)) failmask |= 67108864u;
        if (t2 < t1) failmask |= 134217728u;
        if (RtlIsProcessorFeaturePresent(14) != 1) failmask |= 268435456u;
        if (RtlIsProcessorFeaturePresent(7) != 0) failmask |= 536870912u;
        if (RtlGetCurrentProcessorNumber() != 0) failmask |= 1073741824u;
    }
    /* WaitOnAddress compare/return semantics */
    {
        volatile u64 w = 5, c = 5, c2 = 6;
        i64 to = 0;
        if (RtlWaitOnAddress(&w, (void *)&c2, 8, &to) != 0) failmask |= 0x80000000u;
        if (RtlWaitOnAddress(&w, (void *)&c, 8, &to) != 0) failmask |= 1u;
        RtlWakeAddressSingle((void *)&w);
        RtlWakeAddressAll((void *)&w);
        (void)g_r14_wait_word;
    }
    ok = (failmask == 0);
    if (!ok) kprintf("[reactos-port] slist selftest failmask=%x hdr=%llx/%llx n0=%llx n1=%llx n2=%llx\n",
                     failmask, h.Alignment, h.Region, n[0].next, n[1].next, n[2].next);
    kprintf("[reactos-port] RTL 16-byte SLIST (push/pop/flush/push-list) + version/PEB/perf queries : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
