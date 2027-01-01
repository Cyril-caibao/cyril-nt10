/* compat_ke.c — NT10 kernel executive (Ke*) compatibility exports.
 * Implemented on top of NT10's real scheduler/PIT/console primitives. */
#include "nt10.h"
#include "compat_abi.h"
#include "reactos_ke.h"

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

/* ---------------- timer / DPC queues ----------------
 * Selective port of ReactOS ke/timerobj.c + ke/dpc.c queue semantics into
 * NT10's single-CPU PIT model.  Real x64 KDPC/KTIMER layouts (reactos_ke.h),
 * timer expiry processed on the PIT tick, DPCs drained at DISPATCH_LEVEL.
 */
#define REACTOS_MAX_TIMERS 32
#define REACTOS_MAX_DPCS   64

typedef struct {
    KTIMER *t;
    u64 expire_tick;
    u32 period_ticks;
} rx_timer_slot_t;

static rx_timer_slot_t g_rx_timers[REACTOS_MAX_TIMERS];
static KDPC *g_rx_dpcs[REACTOS_MAX_DPCS];
static volatile u32 g_rx_dpc_execs;
static volatile u32 g_rx_dpc_queued;

static u64 rx_tick_100ns(void)
{
    u64 hz = g_timer_hz ? g_timer_hz : 100;
    return 10000000ULL / hz;
}
static inline u32 rx_timer_signal(const KTIMER *t)
{
    return *(const volatile u32 *)((const u8 *)t + 4);
}
static inline void rx_timer_set_signal(KTIMER *t, u32 v)
{
    *(volatile u32 *)((u8 *)t + 4) = v;
}
static int rx_timer_find(KTIMER *t)
{
    int i;
    for (i = 0; i < REACTOS_MAX_TIMERS; i++)
        if (g_rx_timers[i].t == t) return i;
    return -1;
}
static void rx_timer_remove(KTIMER *t)
{
    int i = rx_timer_find(t);
    if (i >= 0) g_rx_timers[i].t = 0;
}
static void rx_timer_add(KTIMER *t, u64 expire, u32 period_ticks)
{
    int i, free_i = -1;
    for (i = 0; i < REACTOS_MAX_TIMERS; i++) {
        if (g_rx_timers[i].t == t) { free_i = i; break; }
        if (!g_rx_timers[i].t && free_i < 0) free_i = i;
    }
    if (free_i < 0) return;
    g_rx_timers[free_i].t = t;
    g_rx_timers[free_i].expire_tick = expire;
    g_rx_timers[free_i].period_ticks = period_ticks;
}
static int rx_dpc_queued(KDPC *d)
{
    int i;
    for (i = 0; i < REACTOS_MAX_DPCS; i++)
        if (g_rx_dpcs[i] == d) return 1;
    return 0;
}
static u8 rx_dpc_insert_locked(KDPC *d, u64 a1, u64 a2)
{
    int i, free_i = -1;
    if (!d) return 0;
    if (rx_dpc_queued(d) || d->Number) return 0;
    for (i = 0; i < REACTOS_MAX_DPCS; i++) {
        if (!g_rx_dpcs[i]) { free_i = i; break; }
    }
    if (free_i < 0) return 0;
    d->SystemArgument1 = (void *)a1;
    d->SystemArgument2 = (void *)a2;
    d->Number = 1;
    g_rx_dpcs[free_i] = d;
    g_rx_dpc_queued++;
    return 1;
}
static int rx_dpc_remove_locked(KDPC *d)
{
    int i;
    for (i = 0; i < REACTOS_MAX_DPCS; i++) {
        if (g_rx_dpcs[i] == d) {
            g_rx_dpcs[i] = 0;
            d->Number = 0;
            if (g_rx_dpc_queued) g_rx_dpc_queued--;
            return 1;
        }
    }
    return 0;
}
/* Drains queued DPCs in FIFO order. Caller must have interrupts disabled. */
static void rx_dpc_drain_locked(void)
{
    u32 budget = 256;
    u8 old_irql = (u8)g_ke_irql;
    g_ke_irql = 2; /* DISPATCH_LEVEL while executing a DPC */
    while (budget--) {
        int i;
        KDPC *d = 0;
        for (i = 0; i < REACTOS_MAX_DPCS; i++) {
            if (g_rx_dpcs[i]) { d = g_rx_dpcs[i]; g_rx_dpcs[i] = 0; break; }
        }
        if (!d) break;
        if (g_rx_dpc_queued) g_rx_dpc_queued--;
        d->Number = 0;
        if (d->DeferredRoutine) {
            typedef void (*dpc_fn_t)(KDPC *, void *, void *, void *);
            ((dpc_fn_t)d->DeferredRoutine)(d, d->DeferredContext,
                                           d->SystemArgument1, d->SystemArgument2);
            g_rx_dpc_execs++;
        }
    }
    g_ke_irql = old_irql;
}
/* Called from the PIT IRQ0 path with interrupts disabled after EOI. */
void reactos_ke_tick(void)
{
    int i;
    u32 old_irql = g_ke_irql;
    g_ke_irql = 2;
    for (i = 0; i < REACTOS_MAX_TIMERS; i++) {
        rx_timer_slot_t *slot = &g_rx_timers[i];
        KTIMER *t;
        if (!slot->t) continue;
        if (g_ticks < slot->expire_tick) continue;
        t = slot->t;
        if (slot->period_ticks) {
            slot->expire_tick += slot->period_ticks;
            if (slot->expire_tick <= g_ticks) slot->expire_tick = g_ticks + slot->period_ticks;
        } else {
            slot->t = 0;
        }
        rx_timer_set_signal(t, 1);
        if (t->Dpc) rx_dpc_insert_locked(t->Dpc, 0, 0);
    }
    g_ke_irql = old_irql;
    rx_dpc_drain_locked();
}
u32 reactos_ke_timer_count(void) { return (u32)REACTOS_MAX_TIMERS; }
u32 reactos_ke_dpc_queued_count(void) { return g_rx_dpc_queued; }
u32 reactos_ke_dpc_exec_count(void) { return g_rx_dpc_execs; }

static u64 rx_due_to_tick(i64 due, u32 period_ms, u32 *period_ticks_out)
{
    u64 tick_ns = rx_tick_100ns();
    u64 now_100ns = ke_now_100ns();
    u64 delta;
    if (due < 0) {
        delta = (u64)(-(due + 1)) + 1;
    } else if (due == 0) {
        delta = 0;
    } else {
        u64 abs_now = 133500000000000000ULL + now_100ns;
        if ((u64)due <= abs_now) delta = 0;
        else delta = (u64)due - abs_now;
    }
    if (period_ticks_out) {
        u64 hz = g_timer_hz ? g_timer_hz : 100;
        u64 pt = ((u64)period_ms * hz + 999) / 1000;
        *period_ticks_out = (u32)(pt ? pt : (period_ms ? 1 : 0));
    }
    if (delta == 0) return g_ticks;
    return g_ticks + (delta + tick_ns - 1) / tick_ns;
}

EXPORT void KeInitializeTimer(KTIMER *t)
{
    if (t) memset(t, 0, sizeof(*t));
}
EXPORT void KeInitializeTimerEx(KTIMER *t, u32 type)
{
    if (!t) return;
    memset(t, 0, sizeof(*t));
    t->Header[0] = (u8)type;
}
EXPORT u8 KeSetTimer(KTIMER *t, i64 due, KDPC *dpc)
{
    return KeSetTimerEx(t, due, 0, dpc);
}
EXPORT u8 KeSetTimerEx(KTIMER *t, i64 due, u32 period, KDPC *dpc)
{
    u64 flags;
    u8 old;
    u32 period_ticks = 0;
    u64 expire;
    if (!t) return 0;
    flags = ke_irq_save();
    old = (u8)(rx_timer_find(t) >= 0 || rx_timer_signal(t) != 0);
    rx_timer_remove(t);
    rx_timer_set_signal(t, 0);
    t->DueTime = (u64)due;
    t->Period = period;
    t->Dpc = dpc;
    expire = rx_due_to_tick(due, period, &period_ticks);
    rx_timer_add(t, expire, period_ticks);
    ke_irq_restore(flags);
    return old;
}
EXPORT u8 KeSetCoalescableTimer(KTIMER *t, i64 due, u32 period, u32 tol, KDPC *dpc)
{
    (void)tol;
    return KeSetTimerEx(t, due, period, dpc);
}
EXPORT u8 KeCancelTimer(KTIMER *t)
{
    u64 flags;
    u8 old;
    if (!t) return 0;
    flags = ke_irq_save();
    old = (u8)(rx_timer_find(t) >= 0);
    rx_timer_remove(t);
    rx_timer_set_signal(t, 0);
    ke_irq_restore(flags);
    return old;
}
EXPORT u32 KeReadStateTimer(KTIMER *t)
{
    if (!t) return 0;
    return rx_timer_signal(t) ? 1 : 0;
}
EXPORT void KeInitializeDpc(KDPC *d, void *routine, void *context)
{
    if (!d) return;
    memset(d, 0, sizeof(*d));
    d->Type = 19;
    d->Importance = 1; /* MediumImportance */
    d->DeferredRoutine = routine;
    d->DeferredContext = context;
}
EXPORT void KeInitializeThreadedDpc(KDPC *d, void *routine, void *context)
{
    KeInitializeDpc(d, routine, context);
    if (d) d->Type = 20;
}
EXPORT u8 KeInsertQueueDpc(KDPC *d, u64 a1, u64 a2)
{
    u64 flags;
    u8 ok;
    if (!d) return 0;
    flags = ke_irq_save();
    ok = rx_dpc_insert_locked(d, a1, a2);
    ke_irq_restore(flags);
    return ok;
}
EXPORT u8 KeRemoveQueueDpc(KDPC *d)
{
    u64 flags;
    int ok;
    if (!d) return 0;
    flags = ke_irq_save();
    ok = rx_dpc_remove_locked(d);
    ke_irq_restore(flags);
    return (u8)ok;
}
EXPORT void KeFlushQueuedDpcs(void)
{
    u64 flags = ke_irq_save();
    rx_dpc_drain_locked();
    ke_irq_restore(flags);
}
EXPORT void KeSetTargetProcessorDpc(KDPC *d, u8 cpu)
{
    if (d) d->DpcData = (void *)(u64)cpu;
}
EXPORT void KeSetImportanceDpc(KDPC *d, u32 imp)
{
    if (d) d->Importance = (u8)imp;
}
EXPORT u8 KeSetTargetProcessorDpcEx(KDPC *d, void *affinity)
{
    (void)d; (void)affinity;
    return 0; /* STATUS_SUCCESS */
}
EXPORT u8 KeIsExecutingDpc(void) { return (u8)(g_ke_irql == 2 && g_rx_dpc_queued > 0); }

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
