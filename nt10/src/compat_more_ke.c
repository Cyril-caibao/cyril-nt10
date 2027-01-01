/* compat_more_ke.c — additional NT10 Ke and Kf exports (affinity, queues, DPC, IRQL, timers). */
#include "compat_abi.h"
#define EXPORT __declspec(dllexport)
extern u64 KeQueryPerformanceCounter(u64 *freq);
extern u64 KeQueryInterruptTime(void);
extern u32 KeQueryActiveProcessorCount(u32 *n);
extern u64 KeGetCurrentIrql(void);

typedef struct { USHORT Count; USHORT Size; ULONG Reserved; u64 Bitmap[32]; } KAFFINITY_EX_T;
typedef struct { u32 head; u32 tail; u32 count; u32 size; void *entries[64]; } KQUEUE_T;
typedef struct { u32 magic; u32 busy; void *owner; } KDEVQ_T;

static void kaff_zero(KAFFINITY_EX_T *a) { if (a) { u32 i; a->Count = 0; a->Size = 1; a->Reserved = 0; for (i = 0; i < 32; i++) a->Bitmap[i] = 0; } }
static void kaff_set(KAFFINITY_EX_T *a, u32 bit) { if (a && bit < 2048) { a->Bitmap[bit >> 6] |= 1ULL << (bit & 63); if (bit + 1 > a->Count) a->Count = (USHORT)(bit + 1); } }
static u8 kaff_test(KAFFINITY_EX_T *a, u32 bit) { return (a && bit < 2048) ? (u8)((a->Bitmap[bit >> 6] >> (bit & 63)) & 1) : 0; }

EXPORT void KeFirstGroupAffinityEx(KAFFINITY_EX_T *out) { kaff_zero(out); kaff_set(out, 0); }
EXPORT u8 KeAddGroupAffinityEx(KAFFINITY_EX_T *dst, KAFFINITY_EX_T *src)
{
    u32 i;
    if (!dst || !src) return 0;
    for (i = 0; i < src->Count && i < 2048; i++) if (kaff_test(src, i)) kaff_set(dst, i);
    return 1;
}
EXPORT u8 KeAndGroupAffinityEx(KAFFINITY_EX_T *dst, KAFFINITY_EX_T *src)
{
    u32 i;
    if (!dst || !src) return 0;
    for (i = 0; i < 2048; i++) if (!kaff_test(src, i)) dst->Bitmap[i >> 6] &= ~(1ULL << (i & 63));
    return 1;
}
EXPORT u8 KeCheckProcessorGroupAffinity(KAFFINITY_EX_T *a, u32 proc)
{
    u32 i; (void)a;
    for (i = 0; i < 2048; i++) {}
    return (u8)(proc == 0);
}
EXPORT u16 KeCountSetBitsGroupAffinity(KAFFINITY_EX_T *a)
{
    u32 i, n = 0;
    if (!a) return 0;
    for (i = 0; i < 2048; i++) if (kaff_test(a, i)) n++;
    return (u16)n;
}
EXPORT u16 KeFindFirstSetLeftGroupAffinity(KAFFINITY_EX_T *a)
{
    int i; if (!a) return 0xffff;
    for (i = 2047; i >= 0; i--) if (kaff_test(a, (u32)i)) return (u16)i;
    return 0xffff;
}
EXPORT u16 KeFindFirstSetRightGroupAffinity(KAFFINITY_EX_T *a)
{
    u32 i; if (!a) return 0xffff;
    for (i = 0; i < 2048; i++) if (kaff_test(a, i)) return (u16)i;
    return 0xffff;
}
EXPORT u8 KeIsSubsetAffinityEx(KAFFINITY_EX_T *sub, KAFFINITY_EX_T *super)
{
    u32 i;
    if (!sub || !super) return 0;
    for (i = 0; i < 2048; i++) if (kaff_test(sub, i) && !kaff_test(super, i)) return 0;
    return 1;
}
EXPORT void KeSubtractAffinityEx(KAFFINITY_EX_T *dst, KAFFINITY_EX_T *src)
{
    u32 i;
    if (!dst || !src) return;
    for (i = 0; i < 2048; i++) if (kaff_test(src, i)) dst->Bitmap[i >> 6] &= ~(1ULL << (i & 63));
}
EXPORT void KeInterlockedClearProcessorAffinityEx(KAFFINITY_EX_T *a, u32 proc) { if (a && proc < 2048) a->Bitmap[proc >> 6] &= ~(1ULL << (proc & 63)); }
EXPORT void KeInterlockedSetProcessorAffinityEx(KAFFINITY_EX_T *a, u32 proc) { kaff_set(a, proc); }
EXPORT long KeQueryGroupAffinityEx(u16 group, KAFFINITY_EX_T *out)
{ (void)group; kaff_zero(out); kaff_set(out, 0); return 1; }
EXPORT u8 KeRemoveGroupAffinityEx(KAFFINITY_EX_T *a, u16 group)
{
    u32 i; u32 b = (u32)group * 64;
    if (!a) return 0;
    for (i = 0; i < 64 && b + i < 2048; i++) if (kaff_test(a, b + i)) { a->Bitmap[(b + i) >> 6] &= ~(1ULL << ((b + i) & 63)); return 1; }
    return 0;
}
EXPORT u32 KeGetProcessorIndexFromNumber(void *number) { u32 n = number ? *(u16 *)number : 0; return n; }
EXPORT long KeGetProcessorNumberFromIndex(u32 idx, void *out) { if (out) { *(u16 *)out = (u16)idx; *((u16 *)out + 1) = 0; } return 0; }
EXPORT u8 KeProcessorGroupAffinity(u16 group, KAFFINITY_EX_T *out) { (void)group; kaff_zero(out); kaff_set(out, 0); return 1; }

/* simple queue object (KQUEUE-like); entries are stored FIFO in the struct */
EXPORT void KeInitializeQueue(KQUEUE_T *q, u32 threads)
{ if (q) { memset(q, 0, sizeof(*q)); q->size = threads ? threads : 64; if (q->size > 64) q->size = 64; } }
EXPORT u32 KeInsertQueue(KQUEUE_T *q, void *entry)
{
    if (!q || !entry || q->count >= q->size) return 0;
    q->entries[q->tail] = entry; q->tail = (q->tail + 1) % q->size; q->count++;
    return 1;
}
EXPORT u32 KeInsertHeadQueue(KQUEUE_T *q, void *entry)
{
    if (!q || !entry || q->count >= q->size) return 0;
    q->head = (q->head + q->size - 1) % q->size; q->entries[q->head] = entry; q->count++;
    return 1;
}
EXPORT void *KeRemoveQueue(KQUEUE_T *q, u8 mode, void *timeout)
{
    void *e; (void)mode; (void)timeout;
    if (!q || !q->count) return 0;
    e = q->entries[q->head]; q->head = (q->head + 1) % q->size; q->count--;
    return e;
}
EXPORT void *KeRemoveQueueEx(KQUEUE_T *q, u8 mode, u64 timeout, u8 alertable) { (void)timeout; (void)alertable; return KeRemoveQueue(q, mode, 0); }
EXPORT u32 KeReadStateQueue(KQUEUE_T *q) { return q ? q->count : 0; }
EXPORT void KeRundownQueue(KQUEUE_T *q) { if (q) { q->head = q->tail = q->count = 0; } }
EXPORT u8 KeIsWaitListEmpty(KQUEUE_T *q) { return (u8)(!q || q->count == 0); }
EXPORT void KeInitializeDeviceQueue(KDEVQ_T *q) { if (q) { q->magic = 0x4b445651u; q->busy = 0; q->owner = 0; } }
EXPORT u8 KeInsertDeviceQueue(KDEVQ_T *q, void *entry) { (void)entry; if (!q) return 0; return (u8)(q->busy ? 0 : (q->busy = 1, 1)); }
EXPORT u8 KeInsertByKeyDeviceQueue(KDEVQ_T *q, void *entry, u32 key) { (void)key; return KeInsertDeviceQueue(q, entry); }
EXPORT void *KeRemoveDeviceQueue(KDEVQ_T *q) { if (!q) return 0; if (q->busy) { q->busy = 0; return q->owner; } return 0; }
EXPORT void *KeRemoveByKeyDeviceQueue(KDEVQ_T *q, u32 key) { (void)key; return KeRemoveDeviceQueue(q); }
EXPORT void *KeRemoveByKeyDeviceQueueIfBusy(KDEVQ_T *q, u32 key) { (void)key; return KeRemoveDeviceQueue(q); }
EXPORT u8 KeRemoveEntryDeviceQueue(KDEVQ_T *q, void *entry) { if (q && q->owner == entry) { q->busy = 0; q->owner = 0; return 1; } return 0; }

/* DPC / callout / IPI */
EXPORT void *KeAllocateCalloutStack(void *a) { (void)a; return kmalloc(4096); }
EXPORT void *KeAllocateCalloutStackEx(void *a, u64 b, u64 c) { (void)a; (void)b; (void)c; return kmalloc(4096); }
EXPORT void KeFreeCalloutStack(void *p) { if (p) kfree(p); }
EXPORT u32 KeExpandKernelStackAndCallout(void (*fn)(void *), void *ctx, u64 size)
{ (void)size; if (fn) fn(ctx); return 0; }
EXPORT u32 KeExpandKernelStackAndCalloutEx(void (*fn)(void *), void *ctx, u64 size, u8 wait, void *lock)
{ (void)wait; (void)lock; return KeExpandKernelStackAndCallout(fn, ctx, size); }
EXPORT void KeGenericCallDpc(void (*fn)(void *, void *), void *ctx)
{ if (fn) fn(0, ctx); }
EXPORT u64 KeIpiGenericCall(u64 (*fn)(u64), u64 arg) { return fn ? fn(arg) : 0; }
EXPORT void KeSignalCallDpcDone(void *a) { (void)a; }
EXPORT void KeSignalCallDpcSynchronize(void *a) { (void)a; }
EXPORT void KeSetTracepoint(u64 a, u64 b, u64 c) { (void)a; (void)b; (void)c; }
EXPORT void *KeRemoveQueueDpcEx(void *a, void *b) { (void)a; (void)b; return 0; }

/* IRQL / spin / interrupt */
static volatile u32 g_ke_int_spin = 0;
EXPORT u8 KeAcquireInterruptSpinLock(void *a, u8 old)
{ (void)a; while (__atomic_exchange_n(&g_ke_int_spin, 1, __ATOMIC_ACQUIRE)) {} return old; }
EXPORT void KeReleaseInterruptSpinLock(void *a, u8 old) { (void)a; (void)old; __atomic_store_n(&g_ke_int_spin, 0, __ATOMIC_RELEASE); }
EXPORT void KeAcquireInStackQueuedSpinLockForDpc(void *lock, void *c)
{ if (c) { *(u64 *)c = 0; *((u64 *)c + 1) = 0; } if (lock) __atomic_exchange_n((u32 *)lock, 1, __ATOMIC_ACQUIRE); }
EXPORT void KeReleaseInStackQueuedSpinLockForDpc(void *c) { (void)c; }
EXPORT void KeAcquireInStackQueuedSpinLockRaiseToSynch(void *lock, void *c)
{ if (c) { *(u64 *)c = 0; *((u64 *)c + 1) = 0; } if (lock) __atomic_exchange_n((u32 *)lock, 1, __ATOMIC_ACQUIRE); }
EXPORT u8 KeAcquireQueuedSpinLockRaiseToSynch(u32 lock) { (void)lock; return 0; }
EXPORT u8 KeTryToAcquireQueuedSpinLockRaiseToSynch(u32 lock, u8 *old) { (void)lock; if (old) *old = 0; return 1; }
EXPORT u8 KeSetKernelStackSwapEnable(u8 en) { (void)en; return 0; }
EXPORT void KeSetProfileIrql(u8 irql) { (void)irql; }
EXPORT u8 KeGetClockOwner(void) { return 0; }
EXPORT u64 KeGetClockTimerResolution(void) { return 10000000ull; }
EXPORT u64 KeGetNextClockTickDuration(void) { return 156250ull; }
EXPORT void KeClockInterruptNotify(u32 a, u32 b, u32 c) { (void)a; (void)b; (void)c; }
EXPORT void KeClockTimerPowerChange(u64 a, u32 b) { (void)a; (void)b; }
EXPORT u8 KeQueryAuxiliaryCounterFrequency(u64 *out) { if (out) *out = 10000000ull; return 0; }
EXPORT long KeConvertAuxiliaryCounterToPerformanceCounter(u64 aux, u64 *out) { if (out) *out = aux; return 0; }
EXPORT long KeConvertPerformanceCounterToAuxiliaryCounter(u64 perf, u64 *out) { if (out) *out = perf; return 0; }
EXPORT u32 KeGetXSaveFeatureFlags(void) { return 0; }
EXPORT long KeLoadMTRR(void) { return 0; }
EXPORT void KeFlushIoBuffers(void *mdl, u8 ro, u8 rw) { (void)mdl; (void)ro; (void)rw; }
EXPORT u8 KeSynchronizeExecution(void *intr, u8 (*fn)(void *), void *ctx)
{ if (intr) { void *p = *(void **)intr; if (p && *(void **)p) {} } return fn ? fn(ctx) : 0; }
EXPORT void KeStallWhileFrozen(void) { }
EXPORT u8 KeSystemFullyCacheCoherent(void) { return 1; }
EXPORT void KeSetEventBoostPriority(void *ev, void *th) { (void)ev; (void)th; }
EXPORT long KeSetIdealProcessorThread(void *th, u8 proc) { (void)th; (void)proc; return 0; }
EXPORT void KeSetSelectedCpuSetsThread(void *th, u32 a, u32 *b) { (void)th; (void)a; (void)b; }
EXPORT long KeSetHeteroCpuPolicyThread(void *th, u32 pol) { (void)th; (void)pol; return 0; }
EXPORT void KeSetHardwareCounterConfiguration(void *cfg, u32 n) { (void)cfg; (void)n; }
EXPORT void KeUpdateThreadTag(void *th, u64 tag) { (void)th; (void)tag; }
EXPORT long KeUserModeCallback(u32 idx, void *inp, u32 insz, void *out, u32 *outsz)
{ (void)idx; (void)inp; (void)insz; if (outsz) *outsz = 0; return STATUS_NOT_IMPLEMENTED; }

/* timers / APC / interrupt objects / service tables */
EXPORT void KeInitializeTimer2(void *t, u64 a, u64 b) { if (t) { memset(t, 0, 64); *(u64 *)t = 0x4b544d5232ull; *(u64 *)((u8 *)t + 8) = a; *(u64 *)((u8 *)t + 16) = b; } }
EXPORT u8 KeSetTimer2(void *t, u64 due, u64 period, void *dpc) { (void)t; (void)due; (void)period; (void)dpc; return 0; }
EXPORT u8 KeCancelTimer2(void *t, void *a) { (void)t; (void)a; return 0; }
EXPORT void KeInitializeApc(void *apc, void *th, u32 env, void *kern, void *rundown, void (*normal)(void*,void*,void*,void*,void*), u8 mode, void *ctx)
{
    u8 *p = (u8 *)apc; (void)th; (void)env; (void)rundown; (void)mode; (void)ctx;
    if (!p) return;
    memset(p, 0, 0x40);
    *(u64 *)(p + 0x18) = (u64)kern; *(u64 *)(p + 0x20) = (u64)normal;
}
EXPORT u8 KeInsertQueueApc(void *apc, void *a, void *b, u8 prio) { (void)apc; (void)a; (void)b; (void)prio; return 0; }
EXPORT u8 KeInitializeInterrupt(void *intr, u64 a, u64 b, u64 c, u64 d) { if (intr) { memset(intr, 0, 0x80); *(u64 *)intr = 0x4b494e54ull; *(u64 *)((u8 *)intr + 8) = a; *(u64 *)((u8 *)intr + 16) = b; *(u64 *)((u8 *)intr + 24) = c; *(u64 *)((u8 *)intr + 32) = d; } return 1; }
static u64 g_ke_sst[8];
EXPORT u8 KeAddSystemServiceTable(u64 base, u32 limit, u32 count, u32 num, u8 arg)
{ (void)num; (void)arg; if (!base || count == 0) return 0; g_ke_sst[0] = base; g_ke_sst[1] = limit; g_ke_sst[2] = count; return 1; }
EXPORT u8 KeRemoveSystemServiceTable(u32 idx) { (void)idx; g_ke_sst[0] = 0; return 1; }
EXPORT long KeCapturePersistentThreadState(void *a, void *b, u64 c, u64 d, void *e) { (void)a; (void)b; (void)c; (void)d; (void)e; return STATUS_NOT_IMPLEMENTED; }
EXPORT void KeInitializeCrashDumpHeader(u32 a, u32 b, void *c, u32 d, void *e) { (void)a; (void)b; (void)d; (void)e; if (c) memset(c, 0, 0x100); }
EXPORT void KeInitializeTriageDumpDataArray(void *a, u32 b) { if (a) memset(a, 0, b); }
EXPORT void KeAddTriageDumpDataBlock(void *a, void *b) { (void)a; (void)b; }

/* registration stubs with real callback storage */
static u64 g_ke_bugcallbacks[8];
EXPORT u8 KeRegisterBugCheckCallback(void *cb, u8 *buf, u32 len, u32 tag)
{
    u32 i; (void)buf; (void)len; (void)tag;
    for (i = 0; i < 8; i++) if (!g_ke_bugcallbacks[i]) { g_ke_bugcallbacks[i] = (u64)cb; return 1; }
    return 0;
}
EXPORT u8 KeDeregisterBugCheckCallback(void *cb)
{
    u32 i; for (i = 0; i < 8; i++) if (g_ke_bugcallbacks[i] == (u64)cb) { g_ke_bugcallbacks[i] = 0; return 1; } return 0;
}
EXPORT u8 KeRegisterBugCheckReasonCallback(void *a, void *b, u32 c) { (void)a; (void)b; (void)c; return 1; }
EXPORT u8 KeDeregisterBugCheckReasonCallback(void *a) { (void)a; return 1; }
EXPORT void *KeRegisterNmiCallback(void *cb, void *ctx) { (void)cb; (void)ctx; return (void *)0x4e4d4931ull; }
EXPORT u32 KeDeregisterNmiCallback(void *h) { (void)h; return 0; }
EXPORT void *KeRegisterBoundCallback(void *cb) { (void)cb; return (void *)0x424f554eull; }
EXPORT u32 KeDeregisterBoundCallback(void *h) { (void)h; return 0; }
EXPORT void *KeRegisterProcessorChangeCallback(void *cb, void *ctx, u32 flags) { (void)cb; (void)ctx; (void)flags; return (void *)0x50524331ull; }
EXPORT void KeDeregisterProcessorChangeCallback(void *h) { (void)h; }
EXPORT u8 KeNotifyProcessorFreezeSupported(void) { return 0; }
EXPORT void KePrepareToDispatchVirtualProcessor(void) { }
EXPORT void *KeQueryPrcbAddress(u32 proc) { (void)proc; return 0; }
EXPORT u8 KeEnumerateNextProcessor(u32 from, u32 *out) { (void)from; if (out) *out = 0; return 0; }
EXPORT void *KeFindConfigurationEntry(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void *KeFindConfigurationNextEntry(void *a, void *b, void *c, void *d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT long KeHwPolicyLocateResource(void *a, void *b) { (void)a; (void)b; return STATUS_NOT_FOUND; }
EXPORT void KeInitializeEnumerationContext(u32 a, void *b) { (void)a; (void)b; }
EXPORT void KeInitializeEnumerationContextFromAffinity(void *a, void *b) { (void)a; (void)b; }
EXPORT void KeInitializeEnumerationContextFromGroup(u16 g, void *a) { (void)g; (void)a; }
EXPORT void KeInitializeSecondaryInterruptServices(void) { }
EXPORT u8 KeConnectInterruptForHal(void *a) { (void)a; return 1; }
EXPORT void KeDispatchSecondaryInterrupt(void *a) { (void)a; }
EXPORT u32 KeProfileInterruptWithSource(void *a) { (void)a; return 0; }
EXPORT u8 KeSaveFloatingPointState(void *a) { if (a) memset(a, 0, 512); return 1; }
EXPORT u8 KeRestoreFloatingPointState(void *a) { (void)a; return 1; }
EXPORT u8 KeSaveExtendedProcessorState(u64 mask, void *a) { (void)mask; if (a) memset(a, 0, 512); return 1; }
EXPORT u8 KeRestoreExtendedProcessorState(void *a) { (void)a; return 1; }
