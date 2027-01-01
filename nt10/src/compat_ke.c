/* compat_ke.c — NT10 kernel executive (Ke*) compatibility exports.
 * Implemented on top of NT10's real scheduler/PIT/console primitives. */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)

static volatile u32 g_ke_irql;
static volatile u32 g_ke_critical_depth;
static volatile u32 g_ke_guarded_depth;
static u32 g_ke_rand = 0x6b657931u;
static u8 g_ke_fake_thread[512];

static inline u64 ke_irq_save(void)
{
    u64 f;
    __asm__ __volatile__("pushfq; popq %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void ke_irq_restore(u64 f)
{
    __asm__ __volatile__("pushq %0; popfq" :: "r"(f) : "memory");
}

/* ---------------- IRQL ---------------- */
EXPORT u8 KeGetCurrentIrql(void) { return (u8)g_ke_irql; }
EXPORT u8 KfRaiseIrql(u8 new_irql)
{
    u8 old = (u8)g_ke_irql;
    if (new_irql > old) g_ke_irql = new_irql;
    return old;
}
EXPORT void KeLowerIrql(u8 new_irql)
{
    if (new_irql < (u8)g_ke_irql) g_ke_irql = new_irql;
}
EXPORT u8 KeRaiseIrqlToDpcLevel(void)
{
    u8 old = (u8)g_ke_irql;
    g_ke_irql = 2;
    return old;
}
EXPORT u8 KeGetEffectiveIrql(void) { return (u8)g_ke_irql; }
EXPORT void KeRaiseUserException(u32 code) { (void)code; }
EXPORT u8 KeShouldYieldProcessor(void) { return 0; }

/* ---------------- time / counters ---------------- */
static u64 ke_now_100ns(void)
{
    u64 hz = g_timer_hz ? g_timer_hz : 1000;
    return g_ticks * 10000000ULL / hz;
}
EXPORT u64 KeQueryPerformanceCounter(u64 *freq)
{
    if (freq) *freq = (g_timer_hz ? g_timer_hz : 1000); /* PIT-based counter frequency */
    return ke_now_100ns();
}
u64 KeQuerySystemTime(u64 *out)
{
    u64 v = 133500000000000000ULL + ke_now_100ns();
    if (out) *out = v;
    return v;
}
EXPORT u64 KeQuerySystemTimePrecise(u64 *out) { return KeQuerySystemTime(out); }
u64 KeQueryInterruptTime(void) { return ke_now_100ns(); }
EXPORT u64 KeQueryInterruptTimePrecise(u64 *out) { u64 t = ke_now_100ns(); if (out) *out = t; return t; }
EXPORT u64 KeQueryUnbiasedInterruptTime(void) { return ke_now_100ns(); }
EXPORT u64 KeQueryUnbiasedInterruptTimePrecise(void) { return ke_now_100ns(); }
EXPORT u64 KeQueryTimeIncrement(void) { return g_timer_hz ? 10000000ULL / g_timer_hz : 10000ULL; }
EXPORT u32 KeQueryActiveProcessorCount(u32 *out) { if (out) *out = 1; return 1; }
EXPORT u32 KeQueryActiveProcessorCountEx(u16 group, u32 *out) { (void)group; if (out) *out = 1; return 1; }
EXPORT u64 KeQueryActiveProcessors(void) { return 1; }
EXPORT u32 KeQueryMaximumProcessorCount(void) { return 1; }
EXPORT u32 KeQueryMaximumProcessorCountEx(u16 group) { (void)group; return 1; }
EXPORT u16 KeQueryActiveGroupCount(void) { return 1; }
EXPORT u16 KeQueryMaximumGroupCount(void) { return 1; }
EXPORT u32 KeQueryActiveProcessorAffinity(u16 group, u64 *affinity)
{
    (void)group;
    if (affinity) *affinity = 1;
    return 1;
}
EXPORT u32 KeGetCurrentNodeNumber(void) { return 0; }
EXPORT u16 KeGetCurrentProcessorNumberEx(void *out)
{
    if (out) { *(u16 *)out = 0; *((u8 *)out + 2) = 0; }
    return 0;
}
EXPORT u64 KeGetCurrentThread(void) { return (u64)g_ke_fake_thread; }
EXPORT u32 KeQueryHighestNodeNumber(void) { return 0; }
EXPORT u64 KeQueryNodeActiveAffinity(u16 node, u64 *affinity, u16 *count)
{
    (void)node;
    if (affinity) *affinity = 1;
    if (count) *count = 1;
    return 0;
}
EXPORT u32 KeQueryNodeMaximumProcessorCount(u16 node) { (void)node; return 1; }
EXPORT u64 KeQueryDpcWatchdogInformation(u64 *out)
{
    if (out) { *(u64 *)out = 0; *((u64 *)out + 1) = 0; }
    return 0;
}
EXPORT u8 KeIsExecutingDpc(void) { return 0; }
EXPORT u32 KeGetRecommendedSharedDataAlignment(void) { return 64; }
u64 KeQueryActiveProcessorAffinityEx(u64 *out)
{
    if (out) { *(u32 *)out = 1; *((u64 *)out + 1) = 1; }
    return 0;
}

/* ---------------- spin locks ---------------- */
EXPORT void KeInitializeSpinLock(u64 *lock) { if (lock) *lock = 0; }
EXPORT u8 KeAcquireSpinLockRaiseToDpc(u64 *lock)
{
    u8 old = (u8)g_ke_irql;
    u64 f = ke_irq_save();
    if (lock) { while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE)) __asm__ __volatile__("pause"); }
    g_ke_irql = 2;
    ke_irq_restore(f);
    return old;
}
EXPORT void KeReleaseSpinLock(u64 *lock, u8 old_irql)
{
    if (lock) __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
    g_ke_irql = old_irql;
}
EXPORT void KeAcquireSpinLockAtDpcLevel(u64 *lock)
{
    if (lock) while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE)) __asm__ __volatile__("pause");
}
EXPORT void KeReleaseSpinLockFromDpcLevel(u64 *lock) { if (lock) __atomic_store_n(lock, 0, __ATOMIC_RELEASE); }
EXPORT u8 KeAcquireSpinLockRaiseToSynch(u64 *lock) { return KeAcquireSpinLockRaiseToDpc(lock); }
EXPORT u8 KeAcquireSpinLockForDpc(u64 *lock) { return KeAcquireSpinLockRaiseToDpc(lock); }
EXPORT void KeReleaseSpinLockForDpc(u64 *lock, u8 old_irql) { KeReleaseSpinLock(lock, old_irql); }
EXPORT u8 KeTryToAcquireSpinLockAtDpcLevel(u64 *lock)
{
    if (!lock) return 0;
    return __atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE) == 0;
}
EXPORT u8 KeTestSpinLock(u64 *lock)
{
    if (!lock) return 0;
    if (__atomic_load_n(lock, __ATOMIC_ACQUIRE)) return 0;
    return __atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE) == 0;
}
EXPORT u8 KeTryToAcquireQueuedSpinLock(u32 *lock)
{
    if (!lock) return 0;
    if (__atomic_load_n(lock, __ATOMIC_ACQUIRE)) return 0;
    return __atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE) == 0 ? 0 : 1;
}

/* ---------------- dispatcher objects ---------------- */
typedef struct { u32 type; u32 signal; u32 size; u32 pad; } ke_event_t;
EXPORT void KeInitializeEvent(ke_event_t *e, u32 type, u8 state)
{
    if (!e) return;
    e->type = type; e->signal = state ? 1 : 0; e->size = 0; e->pad = 0;
}
EXPORT u32 KeReadStateEvent(ke_event_t *e) { return e ? e->signal : 0; }
EXPORT u32 KeSetEvent(ke_event_t *e, u32 increment, u8 wait)
{
    u32 old;
    (void)increment; (void)wait;
    if (!e) return 0;
    old = e->signal; e->signal = 1;
    return old;
}
EXPORT u32 KeResetEvent(ke_event_t *e)
{
    u32 old;
    if (!e) return 0;
    old = e->signal; e->signal = 0;
    return old;
}
EXPORT void KeClearEvent(ke_event_t *e) { if (e) e->signal = 0; }
EXPORT u32 KePulseEvent(ke_event_t *e, u32 increment, u8 wait)
{
    u32 old;
    (void)increment; (void)wait;
    if (!e) return 0;
    old = e->signal; e->signal = 1; e->signal = 0;
    return old;
}
EXPORT void KeInitializeMutex(u64 *m, u32 level)
{
    if (m) { *(u32 *)m = 0; *((u32 *)m + 1) = level; }
}
EXPORT u32 KeReleaseMutex(u64 *m, u8 wait)
{
    (void)wait;
    if (m) *(u32 *)m = 0;
    return 0;
}
EXPORT u32 KeReadStateMutex(u64 *m) { return m ? *(u32 *)m : 0; }
EXPORT void KeInitializeMutant(u64 *m, u8 initial_owner)
{
    if (m) { *(u32 *)m = initial_owner ? 1 : 0; *((u32 *)m + 1) = 0; }
}
EXPORT u32 KeReleaseMutant(u64 *m, u32 increment, u8 abandon, u8 wait)
{
    (void)increment; (void)abandon; (void)wait;
    if (m) *(u32 *)m = 0;
    return 0;
}
EXPORT u32 KeReadStateMutant(u64 *m) { return m ? *(u32 *)m : 0; }
EXPORT void KeInitializeSemaphore(u64 *s, u32 count, u32 limit)
{
    if (s) { *(u32 *)s = count; *((u32 *)s + 1) = limit; }
}
EXPORT u32 KeReleaseSemaphore(u64 *s, u32 increment, u32 adjust, u8 wait)
{
    u32 old;
    (void)wait;
    if (!s) return 0;
    old = *(u32 *)s;
    if (old + increment + adjust <= *((u32 *)s + 1)) *(u32 *)s = old + increment + adjust;
    return old;
}
EXPORT u32 KeReadStateSemaphore(u64 *s) { return s ? *(u32 *)s : 0; }

/* timer / dpc: NT10 timer bookkeeping is real, delivery occurs on tick checks */
typedef struct { u64 due; u32 active; u32 period; } ke_timer_t;
EXPORT void KeInitializeTimer(ke_timer_t *t)
{
    if (t) { t->due = 0; t->active = 0; t->period = 0; }
}
EXPORT void KeInitializeTimerEx(ke_timer_t *t, u32 type)
{
    if (t) { t->due = 0; t->active = 0; t->period = type; }
}
EXPORT u8 KeSetTimer(ke_timer_t *t, i64 due, u64 dpc)
{
    (void)dpc;
    if (!t) return 0;
    u8 old = (u8)t->active;
    t->due = (u64)due; t->active = 1;
    return old;
}
EXPORT u8 KeSetTimerEx(ke_timer_t *t, i64 due, u32 period, u64 dpc)
{
    (void)dpc;
    if (!t) return 0;
    u8 old = (u8)t->active;
    t->due = (u64)due; t->period = period; t->active = 1;
    return old;
}
EXPORT u8 KeSetCoalescableTimer(ke_timer_t *t, i64 due, u32 period, u32 tol, u64 dpc)
{
    (void)tol;
    return KeSetTimerEx(t, due, period, dpc);
}
EXPORT u8 KeCancelTimer(ke_timer_t *t)
{
    u8 old;
    if (!t) return 0;
    old = (u8)t->active; t->active = 0;
    return old;
}
EXPORT u32 KeReadStateTimer(ke_timer_t *t) { return t ? t->active : 0; }
EXPORT void KeInitializeDpc(ke_timer_t *d, u64 routine, u64 context)
{
    if (d) { d->due = routine; d->active = 0; d->period = 0; *(u64 *)((u8 *)d + 16) = context; }
}
EXPORT void KeInitializeThreadedDpc(ke_timer_t *d, u64 routine, u64 context) { KeInitializeDpc(d, routine, context); }
EXPORT u8 KeInsertQueueDpc(ke_timer_t *d, u64 a1, u64 a2)
{
    (void)a1; (void)a2;
    if (!d) return 0;
    if (d->active) return 0;
    d->active = 1;
    return 1;
}
EXPORT u8 KeRemoveQueueDpc(ke_timer_t *d) { return d ? (u8)KeCancelTimer((ke_timer_t *)d) : 0; }
EXPORT void KeFlushQueuedDpcs(void) { }
EXPORT void KeSetTargetProcessorDpc(ke_timer_t *d, u8 cpu) { (void)d; (void)cpu; }
EXPORT void KeSetImportanceDpc(ke_timer_t *d, u32 imp) { (void)d; (void)imp; }
EXPORT u8 KeSetTargetProcessorDpcEx(ke_timer_t *d, u64 aff) { (void)d; (void)aff; return 0; }

/* ---------------- waits / delays ---------------- */
EXPORT u32 KeWaitForSingleObject(void *obj, u32 reason, u8 mode, u8 alertable, u64 *timeout)
{
    (void)reason; (void)mode; (void)alertable;
    if (obj && *(u32 *)obj) return 0;
    if (timeout && *timeout == 0) return 0x102; /* STATUS_TIMEOUT */
    if (timeout && *timeout < 0) { if (timeout) *timeout = 0; return 0; }
    thread_sleep(1);
    return 0;
}
EXPORT u32 KeWaitForMultipleObjects(u32 count, void **objs, u32 type, u32 reason,
                                    u8 mode, u8 alertable, u64 *timeout, void *wait_block)
{
    u32 i;
    (void)type; (void)reason; (void)mode; (void)alertable; (void)timeout; (void)wait_block;
    if (!objs || count == 0) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < count; i++) if (objs[i] && *(u32 *)objs[i]) return i;
    thread_sleep(1);
    return 0;
}
EXPORT u32 KeWaitForMutexObject(u64 *m, u32 reason, u8 mode, u8 alertable, u64 *timeout)
{
    return KeWaitForSingleObject(m, reason, mode, alertable, timeout);
}
EXPORT u32 KeDelayExecutionThread(u8 mode, u8 alertable, u64 *interval)
{
    u64 ticks = 1;
    (void)mode; (void)alertable;
    if (interval) {
        i64 v = (i64)*interval;
        if (v == 0) return 0;
        if (v > 0) ticks = (u64)(v / 10000); /* relative 100ns */
        else ticks = 1;
        if (ticks < 1) ticks = 1;
        if (ticks > 1000) ticks = 1000;
        *interval = -(i64)ticks * 10000LL;
    }
    thread_sleep(ticks);
    return 0;
}
EXPORT u8 KeAreApcsDisabled(void) { return g_ke_critical_depth || g_ke_guarded_depth; }
EXPORT u8 KeAreAllApcsDisabled(void) { return KeAreApcsDisabled(); }
EXPORT void KeEnterCriticalRegion(void) { g_ke_critical_depth++; }
EXPORT void KeLeaveCriticalRegion(void) { if (g_ke_critical_depth) g_ke_critical_depth--; }
EXPORT void KeEnterGuardedRegion(void) { g_ke_guarded_depth++; }
EXPORT void KeLeaveGuardedRegion(void) { if (g_ke_guarded_depth) g_ke_guarded_depth--; }
EXPORT u8 KeTestAlertThread(u8 mode) { (void)mode; return 0; }
EXPORT u32 KeAlertThread(void *thread, u32 mode) { (void)thread; (void)mode; return 0; }
EXPORT u8 KiCheckForKernelApcDelivery(void) { return g_ke_irql < 2; }

/* ---------------- priority / affinity ---------------- */
EXPORT u32 KeSetPriorityThread(void *thread, u32 prio) { (void)thread; (void)prio; return 8; }
EXPORT u32 KeQueryPriorityThread(void *thread) { (void)thread; return 8; }
EXPORT u32 KeSetBasePriorityThread(void *thread, u32 prio) { (void)thread; (void)prio; return 8; }
EXPORT u32 KeSetActualBasePriorityThread(void *thread, u32 prio) { (void)thread; (void)prio; return 8; }
EXPORT u32 KeQueryEffectivePriorityThread(void *thread) { (void)thread; return 8; }
EXPORT u64 KeQueryRuntimeThread(void *thread, u64 *arg) { (void)thread; if (arg) *arg = 0; return 0; }
EXPORT u64 KeQueryTotalCycleTimeThread(void *thread, u64 *arg) { (void)thread; if (arg) *arg = 0; return 0; }

typedef struct { u32 count; u32 pad; u64 mask; } ke_affinity_ex_t;
EXPORT void KeInitializeAffinityEx(ke_affinity_ex_t *a) { if (a) { a->count = 1; a->pad = 0; a->mask = 1; } }
EXPORT void KeAddProcessorAffinityEx(ke_affinity_ex_t *a, u32 cpu)
{
    if (!a) return;
    if (cpu < 64) { a->mask |= 1ULL << cpu; a->count = 1; }
}
EXPORT void KeAddProcessorGroupAffinity(void *a, u16 group, u64 mask) { (void)group; if (a) { *(u64 *)((u8 *)a + 8) |= mask; *(u32 *)a = 1; } }
EXPORT u32 KeCountSetBitsAffinityEx(ke_affinity_ex_t *a)
{
    u32 n = 0; u64 m;
    if (!a) return 0;
    m = a->mask;
    while (m) { m &= m - 1; n++; }
    return n;
}
EXPORT u8 KeFindFirstSetLeftAffinityEx(ke_affinity_ex_t *a)
{
    int i;
    if (!a) return 0xff;
    for (i = 63; i >= 0; i--) if (a->mask & (1ULL << i)) return (u8)i;
    return 0xff;
}
EXPORT u8 KeFindFirstSetRightAffinityEx(ke_affinity_ex_t *a)
{
    u32 i;
    if (!a) return 0xff;
    for (i = 0; i < 64; i++) if (a->mask & (1ULL << i)) return (u8)i;
    return 0xff;
}
EXPORT u8 KeIsEmptyAffinityEx(ke_affinity_ex_t *a) { return !a || a->mask == 0; }
EXPORT u8 KeIsEqualAffinityEx(ke_affinity_ex_t *a, ke_affinity_ex_t *b) { return a && b && a->mask == b->mask; }
EXPORT void KeCopyAffinityEx(ke_affinity_ex_t *dst, ke_affinity_ex_t *src) { if (dst && src) *dst = *src; }
EXPORT u8 KeCheckProcessorAffinityEx(ke_affinity_ex_t *a, u32 cpu) { return a && cpu < 64 && ((a->mask >> cpu) & 1); }
EXPORT void KeAndAffinityEx(ke_affinity_ex_t *a, ke_affinity_ex_t *b, u32 *out)
{
    u64 m = (a && b) ? (a->mask & b->mask) : 0;
    if (a) a->mask = m;
    if (out) *out = (u32)__builtin_popcountll(m);
}
EXPORT void KeOrAffinityEx(ke_affinity_ex_t *a, ke_affinity_ex_t *b, u32 *out)
{
    u64 m = (a && b) ? (a->mask | b->mask) : 0;
    if (a) a->mask = m;
    if (out) *out = (u32)__builtin_popcountll(m);
}
EXPORT void KeComplementAffinityEx(ke_affinity_ex_t *a)
{
    if (a) { a->mask = ~a->mask; a->count = 1; }
}
EXPORT u8 KeIsSingleGroupAffinityEx(void *a, u16 group) { (void)a; return group == 0; }
EXPORT u32 KeSetAffinityThread(void *thread, ke_affinity_ex_t *aff) { (void)thread; return aff ? 0 : STATUS_INVALID_PARAMETER; }
EXPORT void KeSetSystemAffinityThread(u64 mask) { (void)mask; }
EXPORT void KeSetSystemAffinityThreadEx(u64 mask) { (void)mask; }
EXPORT void KeRevertToUserAffinityThread(void) { }
EXPORT void KeRevertToUserAffinityThreadEx(u64 mask) { (void)mask; }
EXPORT void KeSetSystemGroupAffinityThread(void *aff, void *old) { (void)aff; if (old) memset(old, 0, 16); }
EXPORT void KeRevertToUserGroupAffinityThread(void *old) { (void)old; }
EXPORT u32 KeQueryGroupAffinity(u16 group, u64 *aff) { (void)group; if (aff) *aff = 1; return 1; }
u32 KeQueryProcessorAffinity(u32 cpu, u64 *aff) { (void)cpu; if (aff) *aff = 1; return 1; }

/* ---------------- guarded mutex ---------------- */
typedef struct { u32 locked; u32 owner; u32 recursion; u32 pad; } ke_guarded_mutex_t;
EXPORT void KeInitializeGuardedMutex(ke_guarded_mutex_t *m) { if (m) { m->locked = 0; m->owner = 0; m->recursion = 0; m->pad = 0; } }
EXPORT u32 KeAcquireGuardedMutex(ke_guarded_mutex_t *m)
{
    if (!m) return STATUS_INVALID_PARAMETER;
    while (__atomic_exchange_n(&m->locked, 1, __ATOMIC_ACQUIRE)) __asm__ __volatile__("pause");
    m->owner = (u32)sched_current_tid(); m->recursion = 1;
    return 0;
}
EXPORT u32 KeTryToAcquireGuardedMutex(ke_guarded_mutex_t *m)
{
    if (!m) return 0;
    if (__atomic_load_n(&m->locked, __ATOMIC_ACQUIRE)) return 0;
    if (__atomic_exchange_n(&m->locked, 1, __ATOMIC_ACQUIRE)) return 0;
    m->owner = (u32)sched_current_tid(); m->recursion = 1;
    return 1;
}
EXPORT void KeReleaseGuardedMutex(ke_guarded_mutex_t *m)
{
    if (!m) return;
    m->owner = 0; m->recursion = 0;
    __atomic_store_n(&m->locked, 0, __ATOMIC_RELEASE);
}
EXPORT void KeAcquireGuardedMutexUnsafe(ke_guarded_mutex_t *m) { KeAcquireGuardedMutex(m); }
EXPORT void KeReleaseGuardedMutexUnsafe(ke_guarded_mutex_t *m) { KeReleaseGuardedMutex(m); }

/* ---------------- bugcheck / misc ---------------- */
EXPORT void KeBugCheckEx(u64 code, u64 p1, u64 p2, u64 p3, u64 p4)
{
    kprintf("[NT10] BUGCHECK 0x%llx %llx %llx %llx %llx\n", code, p1, p2, p3, p4);
    qemu_exit(0xE0u | (u32)(code & 0x1f));
}
EXPORT void KeBugCheck(u64 code) { KeBugCheckEx(code, 0, 0, 0, 0); }
EXPORT void KeStallExecutionProcessor(u32 microseconds)
{
    u64 hz = g_timer_hz ? g_timer_hz : 1000;
    u64 ticks = ((u64)microseconds * hz + 999999) / 1000000;
    u64 start = g_ticks;
    if (ticks == 0) ticks = 1;
    while (g_ticks - start < ticks) __asm__ __volatile__("pause");
}
EXPORT void KeEnterKernelDebugger(void) { __asm__ __volatile__("int3"); }
EXPORT u32 KeQueryHardwareCounterConfiguration(u64 a1, u64 a2) { (void)a1; (void)a2; return STATUS_NOT_SUPPORTED; }
EXPORT u64 KeQueryLogicalProcessorRelationship(u32 a1, u64 a2, u64 a3) { (void)a1; (void)a2; if (a3) *(u32 *)a3 = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u64 KeQueryHeteroCpuPolicyThread(void *t) { (void)t; return 0; }

/* ---------------- queued spin locks (in-stack) ---------------- */
typedef struct { u32 locked; u32 pad; } ke_queued_lock_t;
EXPORT void KeAcquireInStackQueuedSpinLock(u32 *lock, ke_queued_lock_t *ctx)
{
    if (!lock || !ctx) return;
    while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE)) __asm__ __volatile__("pause");
    ctx->locked = 1; ctx->pad = 0;
}
EXPORT void KeReleaseInStackQueuedSpinLock(ke_queued_lock_t *ctx)
{
    if (!ctx) return;
    ctx->locked = 0;
}
EXPORT void KeAcquireInStackQueuedSpinLockAtDpcLevel(u32 *lock, ke_queued_lock_t *ctx) { KeAcquireInStackQueuedSpinLock(lock, ctx); }
EXPORT void KeReleaseInStackQueuedSpinLockFromDpcLevel(ke_queued_lock_t *ctx) { KeReleaseInStackQueuedSpinLock(ctx); }
EXPORT unsigned long KeAcquireQueuedSpinLock(u32 *lock)
{
    if (lock) while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE)) __asm__ __volatile__("pause");
    return 0;
}
EXPORT void KeReleaseQueuedSpinLock(u32 *lock, unsigned long old) { (void)old; if (lock) __atomic_store_n(lock, 0, __ATOMIC_RELEASE); }
