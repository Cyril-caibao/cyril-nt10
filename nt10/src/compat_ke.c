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
    /* Round 40: absolute system time (2027-01-02 00:00:00 UTC base + elapsed). */
    u64 v = 0x01DD9A4C35B18000ULL + (g_ticks * 100000ULL);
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
#define NT10_EVENT_MARKER 0x45564E54u /* 'EVNT' in the normally-unused pad word */
EXPORT void KeInitializeEvent(ke_event_t *e, u32 type, u8 state)
{
    if (!e) return;
    e->type = type; e->signal = state ? 1 : 0; e->size = 0; e->pad = NT10_EVENT_MARKER;
}
EXPORT u32 KeReadStateEvent(ke_event_t *e) { return e ? e->signal : 0; }
EXPORT u32 KeSetEvent(ke_event_t *e, u32 increment, u8 wait)
{
    u32 old;
    u64 flags;
    (void)increment; (void)wait;
    if (!e) return 0;
    flags = ke_irq_save();
    old = e->signal; e->signal = 1;
    /* NotificationEvent (0) wakes all; SynchronizationEvent (1) wakes one. */
    sched_wake_waiters_locked(e, e->type == 0 ? 1 : 0);
    ke_irq_restore(flags);
    return old;
}
EXPORT u32 KeResetEvent(ke_event_t *e)
{
    u32 old;
    u64 flags;
    if (!e) return 0;
    flags = ke_irq_save();
    old = e->signal; e->signal = 0;
    ke_irq_restore(flags);
    return old;
}
EXPORT void KeClearEvent(ke_event_t *e)
{
    u64 flags;
    if (!e) return;
    flags = ke_irq_save(); e->signal = 0; ke_irq_restore(flags);
}
EXPORT u32 KePulseEvent(ke_event_t *e, u32 increment, u8 wait)
{
    u32 old;
    u64 flags;
    (void)increment; (void)wait;
    if (!e) return 0;
    flags = ke_irq_save();
    old = e->signal;
    e->signal = 1;
    sched_wake_waiters_locked(e, e->type == 0 ? 1 : 0);
    e->signal = 0;
    ke_irq_restore(flags);
    return old;
}
EXPORT void KeInitializeMutex(u64 *m, u32 level)
{
    if (m) { *(u32 *)m = 0; *((u32 *)m + 1) = level; }
}
EXPORT u32 KeReleaseMutex(u64 *m, u8 wait)
{
    u64 flags;
    (void)wait;
    if (!m) return 0;
    flags = ke_irq_save();
    *(u32 *)m = 0;
    sched_wake_waiters_locked(m, 1);
    ke_irq_restore(flags);
    return 0;
}
EXPORT u32 KeReadStateMutex(u64 *m) { return m ? *(u32 *)m : 0; }
EXPORT void KeInitializeMutant(u64 *m, u8 initial_owner)
{
    if (m) { *(u32 *)m = initial_owner ? 1 : 0; *((u32 *)m + 1) = 0; }
}
EXPORT u32 KeReleaseMutant(u64 *m, u32 increment, u8 abandon, u8 wait)
{
    u64 flags;
    (void)increment; (void)abandon; (void)wait;
    if (!m) return 0;
    flags = ke_irq_save();
    *(u32 *)m = 0;
    sched_wake_waiters_locked(m, 1);
    ke_irq_restore(flags);
    return 0;
}
EXPORT u32 KeReadStateMutant(u64 *m) { return m ? *(u32 *)m : 0; }
EXPORT void KeInitializeSemaphore(u64 *s, u32 count, u32 limit)
{
    if (s) { *(u32 *)s = count; *((u32 *)s + 1) = limit; }
}
EXPORT u32 KeReleaseSemaphore(u64 *s, u32 increment, u32 adjust, u8 wait)
{
    u32 old, i;
    u64 flags;
    (void)wait;
    if (!s) return 0;
    flags = ke_irq_save();
    old = *(u32 *)s;
    if (old + increment + adjust <= *((u32 *)s + 1)) *(u32 *)s = old + increment + adjust;
    for (i = 0; i < increment + adjust; i++) sched_wake_waiters_locked(s, 0);
    ke_irq_restore(flags);
    return old;
}
EXPORT u32 KeReadStateSemaphore(u64 *s) { return s ? *(u32 *)s : 0; }

/* ---------------- timer / DPC queues ----------------
 * Selective port of ReactOS ke/timerobj.c + ke/dpc.c queue semantics into
 * NT10's single-CPU PIT model, upgraded from fixed 32/64 slots to:
 *   - 512-bucket hashed timer wheel; timers are linked through their
 *     embedded KTIMER.TimerListEntry (no fixed slot array / no timer limit);
 *   - per-CPU DPC FIFO queues (8 processor slots; the active CPU count is 1
 *     today, so target CPU 0 is used until SMP is enabled);
 *   - dynamic timer insert/cancel/re-arm, KeFlushQueuedDpcs and re-queue
 *     during DPC callbacks.
 * KTIMER.DueTime stores the absolute PIT tick while armed; KTIMER.Period
 * keeps the requested millisecond period.
 */
#define REACTOS_TIMER_BUCKETS 512
#define REACTOS_MAX_CPUS      8

static LIST_ENTRY g_rx_timer_buckets[REACTOS_TIMER_BUCKETS];
static int g_rx_timer_ready;
static volatile u32 g_rx_timer_active;

static LIST_ENTRY g_rx_dpc_heads[REACTOS_MAX_CPUS];
static int g_rx_dpc_ready;
static volatile u32 g_rx_dpc_execs;
static volatile u32 g_rx_dpc_queued;
static volatile u32 g_rx_in_dpc;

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
static void rx_timer_queues_init_locked(void)
{
    u32 i;
    if (!g_rx_timer_ready) {
        for (i = 0; i < REACTOS_TIMER_BUCKETS; i++)
            InitializeListHead(&g_rx_timer_buckets[i]);
        g_rx_timer_ready = 1;
    }
}
static void rx_dpc_queues_init_locked(void)
{
    u32 i;
    if (!g_rx_dpc_ready) {
        for (i = 0; i < REACTOS_MAX_CPUS; i++)
            InitializeListHead(&g_rx_dpc_heads[i]);
        g_rx_dpc_ready = 1;
    }
}
static inline u32 rx_timer_bucket(u64 expire)
{
    return (u32)(expire & (REACTOS_TIMER_BUCKETS - 1));
}
static inline int rx_timer_is_active(const KTIMER *t)
{
    return t && t->TimerListEntry.Flink != NULL;
}
static void rx_timer_unlink_locked(KTIMER *t)
{
    if (rx_timer_is_active(t)) {
        RemoveEntryList(&t->TimerListEntry);
        t->TimerListEntry.Flink = NULL;
        t->TimerListEntry.Blink = NULL;
        if (g_rx_timer_active) g_rx_timer_active--;
    }
}
static void rx_timer_link_locked(KTIMER *t, u64 expire)
{
    u32 b = rx_timer_bucket(expire);
    t->DueTime = expire;
    InsertTailList(&g_rx_timer_buckets[b], &t->TimerListEntry);
    g_rx_timer_active++;
}
static u64 rx_period_ticks(u32 period_ms)
{
    u64 hz = g_timer_hz ? g_timer_hz : 100;
    u64 pt;
    if (!period_ms) return 0;
    pt = ((u64)period_ms * hz + 999) / 1000;
    return pt ? pt : 1;
}
static u32 rx_dpc_cpu_of(const KDPC *d)
{
    u32 cpu = (u32)(u64)d->DpcData;
    if (cpu >= REACTOS_MAX_CPUS) cpu = 0;
    /* Active processor count is 1 in current NT10; route all targets to 0. */
    {
        u32 online = 1;
        if (cpu >= online) cpu = 0;
    }
    return cpu;
}
static int rx_dpc_is_queued(const KDPC *d)
{
    return d && (d->DpcListEntry.Flink != NULL || d->Number != 0);
}
static u8 rx_dpc_insert_locked(KDPC *d, u64 a1, u64 a2)
{
    u32 cpu;
    if (!d) return 0;
    rx_dpc_queues_init_locked();
    if (rx_dpc_is_queued(d)) return 0;
    cpu = rx_dpc_cpu_of(d);
    d->SystemArgument1 = (void *)a1;
    d->SystemArgument2 = (void *)a2;
    d->Number = 1;
    InsertTailList(&g_rx_dpc_heads[cpu], &d->DpcListEntry);
    g_rx_dpc_queued++;
    return 1;
}
static int rx_dpc_remove_locked(KDPC *d)
{
    u32 cpu;
    if (!d || !d->DpcListEntry.Flink) return 0;
    rx_dpc_queues_init_locked();
    for (cpu = 0; cpu < REACTOS_MAX_CPUS; cpu++) {
        PLIST_ENTRY e = g_rx_dpc_heads[cpu].Flink;
        while (e != &g_rx_dpc_heads[cpu]) {
            if (e == &d->DpcListEntry) {
                RemoveEntryList(e);
                d->DpcListEntry.Flink = NULL;
                d->DpcListEntry.Blink = NULL;
                d->Number = 0;
                if (g_rx_dpc_queued) g_rx_dpc_queued--;
                return 1;
            }
            e = e->Flink;
        }
    }
    return 0;
}
/* Drains queued DPCs round-robin across processor queues (FIFO per CPU).
 * Caller must have interrupts disabled. DPCs may re-queue themselves. */
static void rx_dpc_drain_locked(void)
{
    u32 budget = 512;
    u32 next_cpu = 0;
    u8 old_irql = (u8)g_ke_irql;
    u8 was_in_dpc = (u8)g_rx_in_dpc;
    rx_dpc_queues_init_locked();
    g_ke_irql = 2; /* DISPATCH_LEVEL while executing a DPC */
    g_rx_in_dpc = 1;
    while (budget--) {
        KDPC *d = NULL;
        u32 scan;
        for (scan = 0; scan < REACTOS_MAX_CPUS; scan++) {
            u32 cpu = (next_cpu + scan) % REACTOS_MAX_CPUS;
            if (!IsListEmpty(&g_rx_dpc_heads[cpu])) {
                PLIST_ENTRY e = g_rx_dpc_heads[cpu].Flink;
                d = (KDPC *)((u8 *)e - __builtin_offsetof(KDPC, DpcListEntry));
                RemoveEntryList(e);
                d->DpcListEntry.Flink = NULL;
                d->DpcListEntry.Blink = NULL;
                next_cpu = (cpu + 1) % REACTOS_MAX_CPUS;
                break;
            }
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
    g_rx_in_dpc = was_in_dpc;
    g_ke_irql = old_irql;
}
/* Called from the PIT IRQ0 path with interrupts disabled after EOI. */
void reactos_ke_tick(void)
{
    u32 b;
    u32 old_irql = g_ke_irql;
    g_ke_irql = 2;
    rx_timer_queues_init_locked();
    rx_dpc_queues_init_locked();
    for (b = 0; b < REACTOS_TIMER_BUCKETS; b++) {
        PLIST_ENTRY head = &g_rx_timer_buckets[b];
        PLIST_ENTRY e = head->Flink;
        while (e != head) {
            PLIST_ENTRY next = e->Flink;
            KTIMER *t = (KTIMER *)((u8 *)e - __builtin_offsetof(KTIMER, TimerListEntry));
            if (t->DueTime <= g_ticks) {
                u64 expire = t->DueTime;
                u32 period_ms = t->Period;
                rx_timer_unlink_locked(t);
                rx_timer_set_signal(t, 1);
                if (t->Dpc) rx_dpc_insert_locked(t->Dpc, 0, 0);
                if (period_ms) {
                    u64 pt = rx_period_ticks(period_ms);
                    u64 next_expire = expire + pt;
                    if (next_expire <= g_ticks) next_expire = g_ticks + pt;
                    rx_timer_link_locked(t, next_expire);
                }
            }
            e = next;
        }
    }
    {
        extern void nt10_io_timer_tick(void);
        nt10_io_timer_tick();
    }
    g_ke_irql = old_irql;
    rx_dpc_drain_locked();
}
u32 reactos_ke_timer_count(void) { return g_rx_timer_active; }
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
    if (period_ticks_out) *period_ticks_out = (u32)rx_period_ticks(period_ms);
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
    u64 expire;
    if (!t) return 0;
    flags = ke_irq_save();
    rx_timer_queues_init_locked();
    old = (u8)(rx_timer_is_active(t) || rx_timer_signal(t) != 0);
    rx_timer_unlink_locked(t);
    rx_timer_set_signal(t, 0);
    t->Period = period;
    t->Dpc = dpc;
    expire = rx_due_to_tick(due, period, NULL);
    rx_timer_link_locked(t, expire);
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
    rx_timer_queues_init_locked();
    old = (u8)rx_timer_is_active(t);
    rx_timer_unlink_locked(t);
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
    u64 mask, cpu = 0;
    if (!d || !affinity) return 0x0D; /* STATUS_INVALID_PARAMETER low byte */
    mask = *(u64 *)affinity;
    if (!mask) return 0x0D;
    while (cpu < 64 && !(mask & (1ULL << cpu))) cpu++;
    if (cpu >= REACTOS_MAX_CPUS) return 0x0D;
    d->DpcData = (void *)(u64)cpu;
    return 0; /* STATUS_SUCCESS */
}
EXPORT u8 KeIsExecutingDpc(void) { return (u8)(g_rx_in_dpc != 0); }

/* ---------------- waits / delays ---------------- */
EXPORT u32 KeWaitForSingleObject(void *obj, u32 reason, u8 mode, u8 alertable, u64 *timeout)
{
    u64 ticks = 0, deadline = 0;
    int has_timeout = 0, deadline_set = 0;
    (void)reason; (void)mode; (void)alertable;
    if (!obj) return STATUS_INVALID_PARAMETER;

    if (timeout) {
        i64 v = *(i64 *)timeout;
        if (v > 0) {
            u64 inc = KeQueryTimeIncrement(); /* 100ns per PIT tick (100000 at 100Hz) */
            ticks = (u64)((v + (i64)inc - 1) / (i64)inc);
            if (!ticks) ticks = 1;
            has_timeout = 1;
        } else if (v == 0) {
            /* zero timeout: poll once below */
        } else {
            /* absolute timeout is outside NT10's current wall-clock model;
             * treat as infinite rather than returning a false success */
            has_timeout = 0;
        }
    }

    for (;;) {
        u64 flags = ke_irq_save();
        u32 is_event = (*(u32 *)((u8 *)obj + 12) == NT10_EVENT_MARKER);
        volatile u32 *sig = is_event ? (volatile u32 *)((u8 *)obj + 4) : (volatile u32 *)obj;
        u32 etype = is_event ? *(u32 *)obj : 0;

        if (*sig) {
            /* SynchronizationEvent is auto-reset; NotificationEvent stays set. */
            if (is_event && etype == 1) *sig = 0;
            ke_irq_restore(flags);
            return 0; /* STATUS_WAIT_0 */
        }
        if (timeout && *(i64 *)timeout == 0) {
            ke_irq_restore(flags);
            return 0x102; /* STATUS_TIMEOUT */
        }
        if (has_timeout) {
            u64 now = g_ticks;
            if (!deadline_set) { deadline = now + ticks; deadline_set = 1; }
            if ((i64)(now - deadline) >= 0) {
                ke_irq_restore(flags);
                if (timeout) *timeout = 0;
                return 0x102;
            }
        }
        {
            u64 rem = 0;
            int got;
            if (has_timeout) {
                u64 now = g_ticks;
                if ((i64)(now - deadline) >= 0) { ke_irq_restore(flags); return 0x102; }
                rem = deadline - now;
                if (!rem) rem = 1;
            }
            got = sched_block_current_locked(obj, rem);
            ke_irq_restore(flags);
            if (got) {
                /* Consume a SynchronizationEvent atomically on wake. */
                if (is_event) {
                    flags = ke_irq_save();
                    if (*(u32 *)obj == 1) *(u32 *)((u8 *)obj + 4) = 0;
                    ke_irq_restore(flags);
                }
                return 0;
            }
            if (has_timeout) {
                if (timeout) *timeout = 0;
                return 0x102;
            }
        }
    }
}
EXPORT u32 KeWaitForMultipleObjects(u32 count, void **objs, u32 type, u32 reason,
                                    u8 mode, u8 alertable, u64 *timeout, void *wait_block)
{
    u64 ticks = 0;
    (void)type; (void)reason; (void)mode; (void)alertable; (void)wait_block;
    if (!objs || count == 0) return STATUS_INVALID_PARAMETER;
    if (timeout && *(i64 *)timeout > 0) {
        u64 inc = KeQueryTimeIncrement();
        ticks = (u64)((*(i64 *)timeout + (i64)inc - 1) / (i64)inc);
        if (!ticks) ticks = 1;
    }
    for (;;) {
        u32 i;
        for (i = 0; i < count; i++) {
            if (!objs[i]) continue;
            if (*(u32 *)((u8 *)objs[i] + 12) == NT10_EVENT_MARKER) {
                if (*(u32 *)((u8 *)objs[i] + 4)) {
                    if (*(u32 *)objs[i] == 1) *(u32 *)((u8 *)objs[i] + 4) = 0;
                    return i;
                }
            } else if (*(u32 *)objs[i]) return i;
        }
        if (timeout && *(i64 *)timeout == 0) return 0x102;
        if (ticks) {
            if (!--ticks) return 0x102;
        }
        thread_sleep(1);
    }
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
        if (v > 0) { u64 inc = KeQueryTimeIncrement(); ticks = (u64)((v + (i64)inc - 1) / (i64)inc); if (!ticks) ticks = 1; } /* relative 100ns -> PIT ticks */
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
