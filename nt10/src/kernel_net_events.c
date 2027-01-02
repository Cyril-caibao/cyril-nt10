/* kernel_net_events.c — NT10 kernel dispatcher objects for user handles.
 *
 * Replaces the previous fake 0x200+ handles / unconditional-success wait
 * stubs with real handle-backed kernel events built on the ReactOS-style
 * KEVENT object + NT10 scheduler wait queue (sched_block_current_locked /
 * sched_wake_waiters_locked).  The first 16 bytes of nt10_kobj match the
 * KEVENT layout consumed by KeWaitForSingleObject/KeSetEvent in compat_ke.c.
 */
#include "nt10.h"
#include "kernel_net_events.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

extern void *memset(void *d, int c, u64 n);
extern void *memcpy(void *d, const void *s, u64 n);
extern void KeInitializeEvent(void *e, u32 type, u8 state);
extern u32 KeSetEvent(void *e, u32 increment, u8 wait);
extern u32 KeResetEvent(void *e);
extern void KeClearEvent(void *e);
extern u32 KePulseEvent(void *e, u32 increment, u8 wait);
extern u32 KeReadStateEvent(void *e);
extern u32 KeWaitForSingleObject(void *obj, u32 reason, u8 mode, u8 alertable, u64 *timeout);

#define KOBJ_MAX_OBJECTS 512
#define KOBJ_MAX_HANDLES 1024
#define KOBJ_HANDLE_BASE 0x90000000ULL
#define KOBJ_HANDLE_STEP 4ULL
#define KOBJ_KIND_EVENT 1u
#define KOBJ_KIND_SEMAPHORE 2u
#define KOBJ_KIND_MUTANT 3u
#define KOBJ_KIND_IO_COMPLETION 4u
#define KOBJ_KIND_TIMER 5u
#define KOBJ_NAME_MAX 48
#define KOBJ_IOCP_MAX 16
#define KOBJ_IOCP_QUEUE_MAX 128

typedef struct nt10_kobj {
    /* KEVENT-compatible header: offsets 0,4,8,12 consumed by compat_ke.c */
    u32 type;                 /* 0 NotificationEvent, 1 SynchronizationEvent */
    volatile u32 signal;
    u32 size;
    u32 marker;               /* NT10_EVENT_MARKER set by KeInitializeEvent */
    /* NT10 handle-object metadata */
    u32 magic;
    u32 kind;
    volatile u32 refs;
    volatile u32 in_use;
    char name[KOBJ_NAME_MAX];
    /* KOBJ_KIND_SEMAPHORE payload (ReactOS KeSemaphore-style counting) */
    volatile u32 sem_count;
    u32 sem_limit;
    /* KOBJ_KIND_MUTANT payload (recursive ownership by kernel thread id) */
    u32 own_valid;
    u32 owner_tid;
    u32 recursion;
    u32 abandoned;
    /* KOBJ_KIND_IO_COMPLETION payload */
    u32 iocp_idx;
    /* KOBJ_KIND_TIMER payload (Windows waitable timer; KEVENT-compatible header) */
    u64 timer_due_tick;
    u32 timer_period_ms;
    volatile u32 timer_armed;
} nt10_kobj;

typedef struct {
    u64 key;
    u64 apc;
    u32 status;
    u32 pad;
    u64 info;
} kobj_iocp_packet;

typedef struct {
    volatile u32 used;
    u32 depth;
    volatile u32 head;
    volatile u32 tail;
    volatile u32 count;
    kobj_iocp_packet q[KOBJ_IOCP_QUEUE_MAX];
} kobj_iocp_state;

static kobj_iocp_state g_iocps[KOBJ_IOCP_MAX];

/* File-handle -> IOCP association (FileCompletionInformation=30 /
 * FileReplaceCompletionInformation=61).  Each entry keeps a reference on the
 * IOCP object so the port stays alive while the file/socket handle is open. */
#define KOBJ_IOCP_BIND_MAX 64
typedef struct {
    volatile u32 used;
    u32 pad;
    u64 file_handle;
    nt10_kobj *port;
    u64 key;
} kobj_iocp_bind;

static kobj_iocp_bind g_iocp_binds[KOBJ_IOCP_BIND_MAX];

typedef struct {
    volatile u32 used;
    u32 flags; /* HANDLE_FLAG_INHERIT (1) / HANDLE_FLAG_PROTECT_FROM_CLOSE (2) */
    nt10_kobj *obj;
} kobj_handle_entry;

static nt10_kobj g_kobjs[KOBJ_MAX_OBJECTS];
static kobj_handle_entry g_khandles[KOBJ_MAX_HANDLES];
#define KOBJ_MAGIC 0x4B4F424Au /* 'KOBJ' */

/* Interrupt-masked critical sections for dispatcher state + wait-queue
 * registration (single CPU; mirrors compat_ke.c/sched.c). */
static inline u64 kobj_irq_save(void)
{
    u64 f;
    __asm__ __volatile__("pushfq; popq %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void kobj_irq_restore(u64 f)
{
    __asm__ __volatile__("pushq %0; popfq" :: "r"(f) : "memory");
}

/* Multi-object waiters.  The NT10 scheduler blocks a thread on a single
 * wait_obj pointer, so each NtWaitForMultipleObjects waiter registers its
 * local object array under a dedicated wait key; dispatcher signals scan this
 * table and wake the wait keys whose arrays contain the signaled object. */
#define KOBJ_MAX_MULTI_WAITERS 16
typedef struct {
    volatile u32 active;
    volatile u32 count;
    nt10_kobj *volatile *objs;
} kobj_multi_wait_entry;
static kobj_multi_wait_entry g_multi_waits[KOBJ_MAX_MULTI_WAITERS];
static volatile u32 g_kobj_block_count;

static int kobj_streq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == 0 && *b == 0;
}

static u32 kobj_strlen(const char *s)
{
    u32 n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static void kobj_name_copy(char *dst, const char *src)
{
    u32 i = 0;
    if (!dst) return;
    if (src) {
        for (; src[i] && i + 1 < KOBJ_NAME_MAX; i++) dst[i] = src[i];
    }
    dst[i] = 0;
}

static int kobj_valid(const nt10_kobj *o)
{
    return o && o->magic == KOBJ_MAGIC && o->in_use &&
           (o->kind == KOBJ_KIND_EVENT || o->kind == KOBJ_KIND_SEMAPHORE ||
            o->kind == KOBJ_KIND_MUTANT || o->kind == KOBJ_KIND_IO_COMPLETION ||
            o->kind == KOBJ_KIND_TIMER);
}
static int kobj_is_event(const nt10_kobj *o)
{
    return kobj_valid(o) && o->kind == KOBJ_KIND_EVENT;
}
static int kobj_is_sem(const nt10_kobj *o)
{
    return kobj_valid(o) && o->kind == KOBJ_KIND_SEMAPHORE;
}
static int kobj_is_mutant(const nt10_kobj *o)
{
    return kobj_valid(o) && o->kind == KOBJ_KIND_MUTANT;
}
static int kobj_is_iocp(const nt10_kobj *o)
{
    return kobj_valid(o) && o->kind == KOBJ_KIND_IO_COMPLETION;
}
static int kobj_is_timer(const nt10_kobj *o)
{
    return kobj_valid(o) && o->kind == KOBJ_KIND_TIMER;
}
static int kobj_is_waitsig(const nt10_kobj *o)
{
    return kobj_valid(o) && (o->kind == KOBJ_KIND_EVENT || o->kind == KOBJ_KIND_TIMER);
}
static u64 kobj_rel_to_ticks(i64 rel)
{
    u64 inc = g_timer_hz ? (10000000ULL / g_timer_hz) : 100000ULL;
    if (rel < 0) rel = -rel;
    if (rel == 0) return 0;
    u64 t = ((u64)rel + inc - 1) / inc;
    return t ? t : 1;
}

static void kobj_release_iocp_locked(nt10_kobj *o)
{
    if (o && o->kind == KOBJ_KIND_IO_COMPLETION && o->iocp_idx < KOBJ_IOCP_MAX) {
        memset(&g_iocps[o->iocp_idx], 0, sizeof(kobj_iocp_state));
        o->iocp_idx = 0;
    }
}

static u64 kobj_handle_of_slot(u32 i)
{
    return KOBJ_HANDLE_BASE + (u64)i * KOBJ_HANDLE_STEP;
}

static int kobj_hslot(u64 h, u32 *out)
{
    if (h < KOBJ_HANDLE_BASE) return 0;
    u64 d = h - KOBJ_HANDLE_BASE;
    if (d % KOBJ_HANDLE_STEP) return 0;
    u64 idx = d / KOBJ_HANDLE_STEP;
    if (idx >= KOBJ_MAX_HANDLES) return 0;
    if (out) *out = (u32)idx;
    return 1;
}

static u64 kobj_handle_alloc(nt10_kobj *o)
{
    if (!o) return 0;
    for (u32 i = 0; i < KOBJ_MAX_HANDLES; i++) {
        if (__atomic_exchange_n(&g_khandles[i].used, 1, __ATOMIC_ACQ_REL) == 0) {
            g_khandles[i].flags = 0;
            g_khandles[i].obj = o;
            __atomic_add_fetch(&o->refs, 1, __ATOMIC_ACQ_REL);
            return kobj_handle_of_slot(i);
        }
    }
    return 0;
}

static nt10_kobj *kobj_find_by_name(const char *name)
{
    if (!name || !name[0]) return NULL;
    for (u32 i = 0; i < KOBJ_MAX_OBJECTS; i++) {
        nt10_kobj *o = &g_kobjs[i];
        if (o->in_use && o->name[0] && kobj_streq(o->name, name)) return o;
    }
    return NULL;
}

u64 nt10_kobj_create_event(u32 type, u32 initial, const char *name)
{
    if (type > 1) return 0;
    if (name && name[0] && kobj_strlen(name) >= KOBJ_NAME_MAX) return 0;
    if (name && name[0] && kobj_find_by_name(name)) return 0;
    for (u32 i = 0; i < KOBJ_MAX_OBJECTS; i++) {
        nt10_kobj *o = &g_kobjs[i];
        if (o->in_use || o->refs) continue;
        memset(o, 0, sizeof(*o));
        KeInitializeEvent(o, type, (u8)(initial ? 1 : 0));
        o->magic = KOBJ_MAGIC;
        o->kind = KOBJ_KIND_EVENT;
        o->in_use = 1;
        o->refs = 0;
        if (name) kobj_name_copy(o->name, name);
        u64 h = kobj_handle_alloc(o);
        if (!h) {
            o->in_use = 0;
            o->magic = 0;
            return 0;
        }
        return h;
    }
    return 0;
}

int nt10_kobj_name_in_use(const char *name)
{
    return kobj_find_by_name(name) != NULL;
}

u64 nt10_kobj_open_event(const char *name)
{
    nt10_kobj *o = kobj_find_by_name(name);
    if (!o) return 0;
    return kobj_handle_alloc(o);
}

/* Returns 1 = closed, 2 = protected from close (not closed), 0 = not ours. */
int nt10_kobj_close_checked(u64 handle)
{
    u32 idx;
    if (!kobj_hslot(handle, &idx)) return 0;
    if (!__atomic_load_n(&g_khandles[idx].used, __ATOMIC_ACQUIRE)) return 0;
    if (kobj_handle_of_slot(idx) != handle) return 0;
    if (g_khandles[idx].flags & 2u) return 2; /* HANDLE_FLAG_PROTECT_FROM_CLOSE */
    nt10_kobj *o = g_khandles[idx].obj;
    g_khandles[idx].obj = NULL;
    g_khandles[idx].flags = 0;
    __atomic_store_n(&g_khandles[idx].used, 0, __ATOMIC_RELEASE);
    if (o) {
        if (__atomic_sub_fetch(&o->refs, 1, __ATOMIC_ACQ_REL) == 0) {
            kobj_release_iocp_locked(o);
            o->in_use = 0;
            o->magic = 0;
            o->name[0] = 0;
        }
    }
    return 1;
}

int nt10_kobj_close(u64 handle)
{
    return nt10_kobj_close_checked(handle) == 1 ? 1 : 0;
}

static nt10_kobj *kobj_ref_any(u64 handle)
{
    u32 idx;
    if (!kobj_hslot(handle, &idx)) return NULL;
    if (!__atomic_load_n(&g_khandles[idx].used, __ATOMIC_ACQUIRE)) return NULL;
    nt10_kobj *o = g_khandles[idx].obj;
    if (!kobj_valid(o)) return NULL;
    __atomic_add_fetch(&o->refs, 1, __ATOMIC_ACQ_REL);
    return o;
}

nt10_kobj *nt10_kobj_event_ref(u64 handle)
{
    nt10_kobj *o = kobj_ref_any(handle);
    if (o && !kobj_is_event(o)) {
        nt10_kobj_put(o);
        return NULL;
    }
    return o;
}

void nt10_kobj_put(nt10_kobj *o)
{
    if (!o || o->magic != KOBJ_MAGIC) return;
    if (__atomic_sub_fetch(&o->refs, 1, __ATOMIC_ACQ_REL) == 0) {
        kobj_release_iocp_locked(o);
        o->in_use = 0;
        o->magic = 0;
        o->name[0] = 0;
    }
}

static void kobj_wake_multi_waiters_locked(nt10_kobj *o)
{
    for (u32 i = 0; i < KOBJ_MAX_MULTI_WAITERS; i++) {
        kobj_multi_wait_entry *e = &g_multi_waits[i];
        if (!__atomic_load_n(&e->active, __ATOMIC_ACQUIRE)) continue;
        nt10_kobj *volatile *arr = e->objs;
        u32 n = e->count;
        if (!arr) continue;
        for (u32 j = 0; j < n; j++) {
            if (arr[j] == o) {
                sched_wake_waiters_locked(e, 1);
                break;
            }
        }
    }
}

void nt10_kobj_signal(nt10_kobj *o)
{
    if (!kobj_is_event(o)) return;
    u64 flags = kobj_irq_save();
    o->signal = 1;
    sched_wake_waiters_locked(o, o->type == 0 ? 1 : 0);
    kobj_wake_multi_waiters_locked(o);
    kobj_irq_restore(flags);
}

u32 nt10_kobj_reset(nt10_kobj *o)
{
    if (!kobj_is_event(o)) return 0;
    u64 flags = kobj_irq_save();
    u32 old = o->signal;
    o->signal = 0;
    kobj_irq_restore(flags);
    return old;
}

u32 nt10_kobj_pulse(nt10_kobj *o)
{
    if (!kobj_is_event(o)) return 0;
    u64 flags = kobj_irq_save();
    u32 old = o->signal;
    o->signal = 1;
    sched_wake_waiters_locked(o, o->type == 0 ? 1 : 0);
    kobj_wake_multi_waiters_locked(o);
    o->signal = 0;
    kobj_irq_restore(flags);
    return old;
}

u32 nt10_kobj_read_state(nt10_kobj *o)
{
    if (!kobj_is_event(o)) return 0;
    return __atomic_load_n(&o->signal, __ATOMIC_ACQUIRE);
}

/* ---------------- semaphore objects (KOBJ_KIND_SEMAPHORE) ---------------- */
/* ReactOS/Windows semaphore semantics: wait decrements CurrentCount, release
 * increments by ReleaseCount and fails without change if it would exceed
 * MaximumCount (STATUS_SEMAPHORE_LIMIT_EXCEEDED). Waiters poll the scheduler
 * tick (thread_sleep yields to runnable threads), so a blocking Release from
 * another thread wakes a waiter without busy-spinning the CPU. */
#define KOBJ_STATUS_INVALID_PARAMETER 0xC000000Du
#define KOBJ_STATUS_SEM_LIMIT_EXCEEDED 0xC0000047u

u64 nt10_kobj_create_semaphore(u32 initial, u32 limit, const char *name)
{
    if (limit == 0 || initial > limit) return 0;
    if (name && name[0] && kobj_strlen(name) >= KOBJ_NAME_MAX) return 0;
    if (name && name[0] && kobj_find_by_name(name)) return 0;
    for (u32 i = 0; i < KOBJ_MAX_OBJECTS; i++) {
        nt10_kobj *o = &g_kobjs[i];
        if (o->in_use || o->refs) continue;
        memset(o, 0, sizeof(*o));
        o->magic = KOBJ_MAGIC;
        o->kind = KOBJ_KIND_SEMAPHORE;
        o->in_use = 1;
        o->refs = 0;
        o->sem_count = initial;
        o->sem_limit = limit;
        if (name) kobj_name_copy(o->name, name);
        u64 h = kobj_handle_alloc(o);
        if (!h) {
            o->in_use = 0;
            o->magic = 0;
            return 0;
        }
        return h;
    }
    return 0;
}

u64 nt10_kobj_open_semaphore(const char *name)
{
    nt10_kobj *o = kobj_find_by_name(name);
    if (!o || !kobj_is_sem(o)) return 0;
    return kobj_handle_alloc(o);
}

u32 nt10_kobj_release_semaphore(u64 handle, u32 release_count, u32 *prev_out)
{
    nt10_kobj *o;
    u32 prev;
    if (prev_out) *prev_out = 0;
    if (release_count == 0) return KOBJ_STATUS_INVALID_PARAMETER;
    o = kobj_ref_any(handle);
    if (!o) return 0xC0000008u;
    if (!kobj_is_sem(o)) { nt10_kobj_put(o); return 0xC0000008u; }
    u64 flags = kobj_irq_save();
    for (;;) {
        u32 cur = __atomic_load_n(&o->sem_count, __ATOMIC_ACQUIRE);
        if (cur > o->sem_limit || release_count > o->sem_limit - cur) {
            kobj_irq_restore(flags);
            nt10_kobj_put(o);
            return KOBJ_STATUS_SEM_LIMIT_EXCEEDED;
        }
        if (__atomic_compare_exchange_n(&o->sem_count, &cur, cur + release_count,
                                        0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            prev = cur;
            break;
        }
    }
    /* Wake single-object waiters (they re-check the count themselves, so a
     * wake-all storm here is safe and avoids a 1e6-iteration loop on large
     * ReleaseCount) and any multi-object waiters watching this semaphore. */
    sched_wake_waiters_locked(o, 1);
    kobj_wake_multi_waiters_locked(o);
    kobj_irq_restore(flags);
    nt10_kobj_put(o);
    if (prev_out) *prev_out = prev;
    return 0;
}

u32 nt10_kobj_query_semaphore(u64 handle, u32 *cur_out, u32 *max_out)
{
    nt10_kobj *o = kobj_ref_any(handle);
    if (!o) return 0xC0000008u;
    if (!kobj_is_sem(o)) { nt10_kobj_put(o); return 0xC0000008u; }
    if (cur_out) *cur_out = __atomic_load_n(&o->sem_count, __ATOMIC_ACQUIRE);
    if (max_out) *max_out = o->sem_limit;
    nt10_kobj_put(o);
    return 0;
}

static u32 kobj_wait_sem(nt10_kobj *o, const i64 *rel_timeout_100ns)
{
    int has_tmo = rel_timeout_100ns != NULL;
    i64 rel = has_tmo ? *rel_timeout_100ns : 0;
    u64 deadline = 0;
    if (has_tmo) {
        if (rel < 0) rel = -rel;
        u64 ticks = kobj_rel_to_ticks(rel);
        if (ticks == 0 && rel > 0) ticks = 1;
        deadline = g_ticks + ticks;
    }
    for (;;) {
        u64 flags = kobj_irq_save();
        u32 cur = __atomic_load_n(&o->sem_count, __ATOMIC_ACQUIRE);
        while (cur > 0) {
            if (__atomic_compare_exchange_n(&o->sem_count, &cur, cur - 1,
                                            0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                kobj_irq_restore(flags);
                return 0;
            }
        }
        u64 rem = 0;
        if (has_tmo) {
            u64 now = g_ticks;
            if (rel == 0 || (i64)(now - deadline) >= 0) {
                kobj_irq_restore(flags);
                return 0x102;
            }
            rem = deadline - now;
            if (!rem) rem = 1;
        }
        g_kobj_block_count++;
        int got = sched_block_current_locked(o, rem);
        kobj_irq_restore(flags);
        if (!got) return 0x102; /* real scheduler timeout */
    }
}

/* ---------------- mutant objects (KOBJ_KIND_MUTANT) ---------------- */
#define KOBJ_STATUS_MUTANT_NOT_OWNED 0xC0000046u
#define KOBJ_STATUS_ABANDONED_WAIT_0 0x00000080u

static u32 kobj_cur_tid(void)
{
    int t = sched_current_tid();
    return (t < 0) ? 0xFFFFFFFFu : (u32)t;
}

static int kobj_mutant_try_acquire(nt10_kobj *o, u32 tid, int *was_abandoned)
{
    if (was_abandoned) *was_abandoned = 0;
    if (!kobj_is_mutant(o)) return 0;
    if (!o->own_valid) {
        if (was_abandoned) *was_abandoned = (int)o->abandoned;
        o->abandoned = 0;
        o->own_valid = 1;
        o->owner_tid = tid;
        o->recursion = 1;
        return 1;
    }
    if (o->owner_tid == tid) {
        if (o->recursion != 0x7FFFFFFFu) o->recursion++;
        return 1;
    }
    return 0;
}

u64 nt10_kobj_create_mutant(u32 initial_owner, const char *name)
{
    if (name && name[0] && kobj_strlen(name) >= KOBJ_NAME_MAX) return 0;
    if (name && name[0] && kobj_find_by_name(name)) return 0;
    for (u32 i = 0; i < KOBJ_MAX_OBJECTS; i++) {
        nt10_kobj *o = &g_kobjs[i];
        if (o->in_use || o->refs) continue;
        memset(o, 0, sizeof(*o));
        o->magic = KOBJ_MAGIC;
        o->kind = KOBJ_KIND_MUTANT;
        o->in_use = 1;
        o->refs = 0;
        if (initial_owner) {
            o->own_valid = 1;
            o->owner_tid = kobj_cur_tid();
            o->recursion = 1;
        }
        if (name) kobj_name_copy(o->name, name);
        u64 h = kobj_handle_alloc(o);
        if (!h) {
            o->in_use = 0;
            o->magic = 0;
            return 0;
        }
        return h;
    }
    return 0;
}

u64 nt10_kobj_open_mutant(const char *name)
{
    nt10_kobj *o = kobj_find_by_name(name);
    if (!o || !kobj_is_mutant(o)) return 0;
    return kobj_handle_alloc(o);
}

u32 nt10_kobj_release_mutant(u64 handle, u32 *prev_out)
{
    nt10_kobj *o;
    u32 tid = kobj_cur_tid();
    u32 prev;
    if (prev_out) *prev_out = 0;
    o = kobj_ref_any(handle);
    if (!o) return 0xC0000008u;
    if (!kobj_is_mutant(o) || !o->own_valid || o->owner_tid != tid) {
        nt10_kobj_put(o);
        return KOBJ_STATUS_MUTANT_NOT_OWNED;
    }
    u64 flags = kobj_irq_save();
    prev = o->recursion ? o->recursion : 1;
    if (o->recursion > 1) {
        o->recursion--;
    } else {
        o->own_valid = 0;
        o->owner_tid = 0;
        o->recursion = 0;
        o->abandoned = 0;
        /* Released: wake blocked waiters (single-object on o, plus any
         * multi-object waiters whose arrays contain this mutant). */
        sched_wake_waiters_locked(o, 1);
        kobj_wake_multi_waiters_locked(o);
    }
    kobj_irq_restore(flags);
    nt10_kobj_put(o);
    if (prev_out) *prev_out = prev;
    return 0;
}

/* Called from the syscall exit paths (NtTerminateThread / NtTerminateProcess)
 * because sched.c is a read-only shared file.  Any mutant owned by the exiting
 * thread becomes abandoned: ownership is cleared, abandoned=1 is latched, and
 * waiters are woken; the next waiter receives STATUS_ABANDONED_WAIT_0. */
u32 nt10_kobj_abandon_thread(u32 tid)
{
    u32 n = 0;
    /* tid 0 is the primary kernel thread (also hosts ring3), so it is valid. */
    u64 flags = kobj_irq_save();
    for (u32 i = 0; i < KOBJ_MAX_OBJECTS; i++) {
        nt10_kobj *o = &g_kobjs[i];
        if (!kobj_is_mutant(o) || !o->own_valid || o->owner_tid != tid) continue;
        o->own_valid = 0;
        o->owner_tid = 0;
        o->recursion = 0;
        o->abandoned = 1;
        sched_wake_waiters_locked(o, 1);
        kobj_wake_multi_waiters_locked(o);
        n++;
    }
    kobj_irq_restore(flags);
    if (n) kprintf("[kobj] thread %u exited: abandoned %u mutant(s)\n", (u64)tid, (u64)n);
    return n;
}

u32 nt10_kobj_query_mutant(u64 handle, u32 *count_out, u32 *owned_by_caller,
                           u32 *abandoned_out, u32 *owner_tid_out)
{
    nt10_kobj *o = kobj_ref_any(handle);
    if (!o) return 0xC0000008u;
    if (!kobj_is_mutant(o)) { nt10_kobj_put(o); return 0xC0000008u; }
    if (count_out) *count_out = o->own_valid ? o->recursion : 0;
    if (owned_by_caller) *owned_by_caller = (o->own_valid && o->owner_tid == kobj_cur_tid()) ? 1 : 0;
    if (abandoned_out) *abandoned_out = o->abandoned;
    if (owner_tid_out) *owner_tid_out = o->own_valid ? o->owner_tid : 0;
    nt10_kobj_put(o);
    return 0;
}

static u32 kobj_wait_mutant(nt10_kobj *o, const i64 *rel_timeout_100ns)
{
    int has_tmo = rel_timeout_100ns != NULL;
    i64 rel = has_tmo ? *rel_timeout_100ns : 0;
    u64 deadline = 0;
    u32 tid = kobj_cur_tid();
    if (has_tmo) {
        if (rel < 0) rel = -rel;
        u64 ticks = kobj_rel_to_ticks(rel);
        if (ticks == 0 && rel > 0) ticks = 1;
        deadline = g_ticks + ticks;
    }
    for (;;) {
        u64 flags = kobj_irq_save();
        int abandoned = 0;
        if (kobj_mutant_try_acquire(o, tid, &abandoned)) {
            kobj_irq_restore(flags);
            return abandoned ? KOBJ_STATUS_ABANDONED_WAIT_0 : 0;
        }
        u64 rem = 0;
        if (has_tmo) {
            u64 now = g_ticks;
            if (rel == 0 || (i64)(now - deadline) >= 0) {
                kobj_irq_restore(flags);
                return 0x102;
            }
            rem = deadline - now;
            if (!rem) rem = 1;
        }
        g_kobj_block_count++;
        int got = sched_block_current_locked(o, rem);
        kobj_irq_restore(flags);
        if (!got) return 0x102;
    }
}

u32 nt10_kobj_wait(nt10_kobj *o, const i64 *rel_timeout_100ns)
{
    u64 local = 0;
    u64 *tp = NULL;
    if (!kobj_valid(o)) return 0xC0000008u; /* STATUS_INVALID_HANDLE */
    if (o->kind == KOBJ_KIND_SEMAPHORE) return kobj_wait_sem(o, rel_timeout_100ns);
    if (o->kind == KOBJ_KIND_MUTANT) return kobj_wait_mutant(o, rel_timeout_100ns);
    if (o->kind != KOBJ_KIND_EVENT && o->kind != KOBJ_KIND_TIMER) return 0xC000000Du; /* not a waitable sync object */
    if (rel_timeout_100ns) {
        i64 v = *rel_timeout_100ns;
        if (v < 0) v = -v;
        local = (u64)v;
        tp = &local;
    }
    return KeWaitForSingleObject(o, 0, 0, 0, tp);
}

u32 nt10_kobj_wait_handle(u64 handle, const i64 *rel_timeout_100ns)
{
    nt10_kobj *o = kobj_ref_any(handle);
    u32 st;
    if (!o) return 0xC0000008u;
    st = nt10_kobj_wait(o, rel_timeout_100ns);
    nt10_kobj_put(o);
    return st;
}

static int kobj_ready_for(nt10_kobj *o, u32 tid)
{
    if (kobj_is_waitsig(o)) return KeReadStateEvent(o) != 0;
    if (kobj_is_sem(o)) return __atomic_load_n(&o->sem_count, __ATOMIC_ACQUIRE) > 0;
    if (kobj_is_mutant(o)) return !o->own_valid || o->owner_tid == tid;
    return 0;
}

/* Acquire one object previously observed ready. Returns 1 on success and sets
 * *abandoned_out for an abandoned mutant. Events are consumed through the
 * normal KEVENT waiter (synchronization events auto-reset, notifications stay
 * signaled); semaphores decrement; mutants take/re-enter ownership. */
static int kobj_acquire_ready(nt10_kobj *o, u32 tid, int *abandoned_out)
{
    if (abandoned_out) *abandoned_out = 0;
    if (kobj_is_waitsig(o)) {
        u64 zero = 0;
        return KeWaitForSingleObject(o, 0, 0, 0, &zero) == 0;
    }
    if (kobj_is_sem(o)) {
        for (;;) {
            u32 cur = __atomic_load_n(&o->sem_count, __ATOMIC_ACQUIRE);
            if (cur == 0) return 0;
            if (__atomic_compare_exchange_n(&o->sem_count, &cur, cur - 1,
                                            0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
                return 1;
        }
    }
    if (kobj_is_mutant(o)) return kobj_mutant_try_acquire(o, tid, abandoned_out);
    return 0;
}

u32 nt10_kobj_wait_multi(const u64 *handles, u32 count, u8 wait_all,
                         const i64 *rel_timeout_100ns)
{
    nt10_kobj *objs[64];
    u32 tid = kobj_cur_tid();
    u32 st = 0;
    i64 rel = 0;
    int has_tmo = 0;
    int slot = -1;
    u64 deadline = 0;
    if (!handles || count == 0 || count > 64) return 0xC000000Du;
    for (u32 i = 0; i < count; i++) {
        objs[i] = kobj_ref_any(handles[i]);
        if (!objs[i]) {
            for (u32 j = 0; j < i; j++) nt10_kobj_put(objs[j]);
            return 0xC0000008u;
        }
    }
    if (rel_timeout_100ns) {
        rel = *rel_timeout_100ns;
        if (rel < 0) rel = -rel;
        has_tmo = 1;
        u64 ticks = kobj_rel_to_ticks(rel);
        if (ticks == 0 && rel > 0) ticks = 1;
        deadline = g_ticks + ticks;
    }
    for (;;) {
        u64 flags = kobj_irq_save();
        int done = 0;
        if (wait_all) {
            u32 ready = 0;
            for (u32 i = 0; i < count; i++)
                if (kobj_ready_for(objs[i], tid)) ready++;
            if (ready == count) {
                int aband = 0, failed = 0;
                for (u32 i = 0; i < count; i++) {
                    int ab_i = 0;
                    if (!kobj_acquire_ready(objs[i], tid, &ab_i)) { failed = 1; break; }
                    if (ab_i) aband = 1;
                }
                if (!failed) {
                    st = aband ? KOBJ_STATUS_ABANDONED_WAIT_0 : 0;
                    done = 1;
                }
            }
        } else {
            u32 hit = 0xFFFFFFFFu;
            int aband = 0;
            for (u32 i = 0; i < count; i++) {
                int ab_i = 0;
                if (!kobj_ready_for(objs[i], tid)) continue;
                if (kobj_acquire_ready(objs[i], tid, &ab_i)) {
                    hit = i;
                    aband = ab_i;
                    break;
                }
            }
            if (hit != 0xFFFFFFFFu) {
                st = hit + (aband ? KOBJ_STATUS_ABANDONED_WAIT_0 : 0);
                done = 1;
            }
        }
        if (!done && has_tmo) {
            u64 now = g_ticks;
            if (rel == 0 || (i64)(now - deadline) >= 0) {
                st = 0x102;
                done = 1;
            }
        }
        if (done) {
            if (slot >= 0) {
                g_multi_waits[slot].objs = NULL;
                g_multi_waits[slot].count = 0;
                __atomic_store_n(&g_multi_waits[slot].active, 0, __ATOMIC_RELEASE);
            }
            kobj_irq_restore(flags);
            break;
        }
        if (slot < 0) {
            for (u32 i = 0; i < KOBJ_MAX_MULTI_WAITERS; i++) {
                if (__atomic_load_n(&g_multi_waits[i].active, __ATOMIC_ACQUIRE)) continue;
                g_multi_waits[i].objs = (nt10_kobj *volatile *)objs;
                g_multi_waits[i].count = count;
                __atomic_store_n(&g_multi_waits[i].active, 1, __ATOMIC_RELEASE);
                slot = (int)i;
                break;
            }
            if (slot < 0) {
                /* No wait-key slot (more than 16 concurrent multi-waiters):
                 * fall back to yield-polling so no handle table is corrupted. */
                kobj_irq_restore(flags);
                thread_sleep(1);
                continue;
            }
        }
        u64 rem = 0;
        if (has_tmo) {
            u64 now = g_ticks;
            if ((i64)(now - deadline) >= 0) {
                st = 0x102;
                g_multi_waits[slot].objs = NULL;
                g_multi_waits[slot].count = 0;
                __atomic_store_n(&g_multi_waits[slot].active, 0, __ATOMIC_RELEASE);
                kobj_irq_restore(flags);
                break;
            }
            rem = deadline - now;
            if (!rem) rem = 1;
        }
        g_kobj_block_count++;
        int got = sched_block_current_locked(&g_multi_waits[slot], rem);
        kobj_irq_restore(flags);
        if (!got) {
            flags = kobj_irq_save();
            g_multi_waits[slot].objs = NULL;
            g_multi_waits[slot].count = 0;
            __atomic_store_n(&g_multi_waits[slot].active, 0, __ATOMIC_RELEASE);
            kobj_irq_restore(flags);
            st = 0x102;
            break;
        }
    }
    for (u32 i = 0; i < count; i++) nt10_kobj_put(objs[i]);
    return st;
}

/* ---------------- waitable timer objects (KOBJ_KIND_TIMER) ---------------- */
/* Windows waitable-timer semantics (CreateWaitableTimerExW ->
 * NtCreateTimer + NtSetTimer + NtWaitForSingleObject): the timer is a
 * KEVENT-compatible synchronization/notification object whose signal state is
 * raised by the PIT tick (sched_tick -> nt10_kobj_timer_tick) when DueTime
 * elapses.  Period != 0 re-arms the timer; SetTimer/CancelTimer work. */
u64 nt10_kobj_create_timer(u32 timer_type, const char *name)
{
    if (timer_type > 1) return 0;
    if (name && name[0] && kobj_strlen(name) >= KOBJ_NAME_MAX) return 0;
    if (name && name[0] && kobj_find_by_name(name)) return 0;
    for (u32 i = 0; i < KOBJ_MAX_OBJECTS; i++) {
        nt10_kobj *o = &g_kobjs[i];
        if (o->in_use || o->refs) continue;
        memset(o, 0, sizeof(*o));
        KeInitializeEvent(o, timer_type, 0);
        o->magic = KOBJ_MAGIC;
        o->kind = KOBJ_KIND_TIMER;
        o->in_use = 1;
        o->refs = 0;
        o->timer_due_tick = 0;
        o->timer_period_ms = 0;
        o->timer_armed = 0;
        if (name) kobj_name_copy(o->name, name);
        u64 h = kobj_handle_alloc(o);
        if (!h) {
            o->in_use = 0;
            o->magic = 0;
            return 0;
        }
        return h;
    }
    return 0;
}

extern u64 KeQuerySystemTime(u64 *out);

static void kobj_timer_fire_locked(nt10_kobj *o)
{
    o->signal = 1;
    sched_wake_waiters_locked(o, o->type == 0 ? 1 : 0);
    kobj_wake_multi_waiters_locked(o);
}

u32 nt10_kobj_set_timer(u64 handle, i64 due_100ns, u32 period_ms, u32 *prev_state)
{
    nt10_kobj *o = kobj_ref_any(handle);
    if (!o) return 0xC0000008u;
    if (!kobj_is_timer(o)) { nt10_kobj_put(o); return 0xC0000008u; }
    u64 flags = kobj_irq_save();
    if (prev_state) *prev_state = o->signal ? 1u : 0u;
    o->signal = 0;
    o->timer_armed = 0;
    o->timer_due_tick = 0;
    o->timer_period_ms = period_ms;
    i64 rel = due_100ns;
    if (rel > 0) {
        /* Absolute NT FILETIME (100ns since 1601) */
        u64 now = 0;
        (void)KeQuerySystemTime(&now);
        rel = (rel > (i64)now) ? -(rel - (i64)now) : 0;
    } else if (rel < 0) {
        rel = -rel;
    }
    if (rel == 0) {
        if (period_ms) {
            u64 pt = ((u64)period_ms * g_timer_hz + 999ULL) / 1000ULL;
            if (pt == 0) pt = 1;
            o->timer_due_tick = g_ticks + pt;
            o->timer_armed = 1;
        }
        kobj_timer_fire_locked(o);
        kobj_irq_restore(flags);
        nt10_kobj_put(o);
        return 0;
    }
    u64 ticks = kobj_rel_to_ticks(rel);
    if (ticks == 0) ticks = 1;
    o->timer_due_tick = g_ticks + ticks;
    o->timer_armed = 1;
    kobj_irq_restore(flags);
    nt10_kobj_put(o);
    return 0;
}

u32 nt10_kobj_cancel_timer(u64 handle, u32 *prev_state)
{
    nt10_kobj *o = kobj_ref_any(handle);
    if (!o) return 0xC0000008u;
    if (!kobj_is_timer(o)) { nt10_kobj_put(o); return 0xC0000008u; }
    u64 flags = kobj_irq_save();
    if (prev_state) *prev_state = o->signal ? 1u : 0u;
    o->timer_armed = 0;
    o->timer_period_ms = 0;
    o->timer_due_tick = 0;
    kobj_irq_restore(flags);
    nt10_kobj_put(o);
    return 0;
}

u32 nt10_kobj_query_timer(u64 handle, u32 *state_out)
{
    nt10_kobj *o = kobj_ref_any(handle);
    if (!o) return 0xC0000008u;
    if (!kobj_is_timer(o)) { nt10_kobj_put(o); return 0xC0000008u; }
    u32 st = o->signal ? 2u : (o->timer_armed ? 1u : 0u);
    if (state_out) *state_out = st;
    nt10_kobj_put(o);
    return 0;
}

/* Called from sched_tick() with interrupts disabled.  Fires every armed timer
 * whose deadline has been reached and re-arms periodic timers. */
void nt10_kobj_timer_tick(u64 now_ticks)
{
    for (u32 i = 0; i < KOBJ_MAX_OBJECTS; i++) {
        nt10_kobj *o = &g_kobjs[i];
        if (!kobj_is_timer(o) || !o->timer_armed) continue;
        if ((i64)(now_ticks - o->timer_due_tick) < 0) continue;
        if (o->timer_period_ms) {
            u64 pt = ((u64)o->timer_period_ms * g_timer_hz + 999ULL) / 1000ULL;
            if (pt == 0) pt = 1;
            o->timer_due_tick = now_ticks + pt;
        } else {
            o->timer_armed = 0;
        }
        kobj_timer_fire_locked(o);
    }
}

u32 nt10_kobj_wait_block_probe(void)
{
    return __atomic_load_n(&g_kobj_block_count, __ATOMIC_ACQUIRE);
}

/* ---------------- I/O completion port objects (KOBJ_KIND_IO_COMPLETION) ---------------- */
/* Selective adaptation of ReactOS IoCompletion semantics to NT10's single
 * CPU scheduler: each object owns a fixed packet ring (128 entries) and a
 * real scheduler wait queue.  NtSetIoCompletion appends a packet and wakes a
 * blocked NtRemoveIoCompletion waiter; NtRemoveIoCompletion pops under
 * interrupt-masked state and blocks on the IOCP object when empty. */
u64 nt10_kobj_create_io_completion(u32 depth, const char *name)
{
    if (name && name[0] && kobj_strlen(name) >= KOBJ_NAME_MAX) return 0;
    if (name && name[0] && kobj_find_by_name(name)) return 0;
    for (u32 i = 0; i < KOBJ_MAX_OBJECTS; i++) {
        nt10_kobj *o = &g_kobjs[i];
        if (o->in_use || o->refs) continue;
        int slot = -1;
        for (u32 j = 0; j < KOBJ_IOCP_MAX; j++) {
            if (!g_iocps[j].used) { slot = (int)j; break; }
        }
        if (slot < 0) return 0;
        memset(o, 0, sizeof(*o));
        memset(&g_iocps[slot], 0, sizeof(kobj_iocp_state));
        g_iocps[slot].used = 1;
        g_iocps[slot].depth = depth ? depth : 1;
        o->magic = KOBJ_MAGIC;
        o->kind = KOBJ_KIND_IO_COMPLETION;
        o->in_use = 1;
        o->refs = 0;
        o->iocp_idx = (u32)slot;
        if (name) kobj_name_copy(o->name, name);
        u64 h = kobj_handle_alloc(o);
        if (!h) {
            g_iocps[slot].used = 0;
            o->in_use = 0;
            o->magic = 0;
            o->name[0] = 0;
            return 0;
        }
        return h;
    }
    return 0;
}

u64 nt10_kobj_open_io_completion(const char *name)
{
    nt10_kobj *o = kobj_find_by_name(name);
    if (!o || !kobj_is_iocp(o)) return 0;
    return kobj_handle_alloc(o);
}

static u32 kobj_iocp_post_obj(nt10_kobj *o, u64 key, u64 apc, u32 status, u64 info)
{
    if (!o || !kobj_is_iocp(o)) return 0xC0000008u;
    u64 flags = kobj_irq_save();
    kobj_iocp_state *st = &g_iocps[o->iocp_idx];
    if (!st->used || st->count >= KOBJ_IOCP_QUEUE_MAX) {
        kobj_irq_restore(flags);
        return 0xC000009Au; /* STATUS_INSUFFICIENT_RESOURCES: queue full */
    }
    kobj_iocp_packet *p = &st->q[st->tail];
    p->key = key; p->apc = apc; p->status = status; p->pad = 0; p->info = info;
    st->tail = (st->tail + 1) % KOBJ_IOCP_QUEUE_MAX;
    st->count++;
    sched_wake_waiters_locked(o, 0); /* one removal waiter per queued packet */
    kobj_irq_restore(flags);
    return 0;
}

u32 nt10_kobj_set_io_completion(u64 handle, u64 key, u64 apc, u32 status, u64 info)
{
    nt10_kobj *o = kobj_ref_any(handle);
    if (!o) return 0xC0000008u;
    if (!kobj_is_iocp(o)) { nt10_kobj_put(o); return 0xC0000008u; }
    u32 st = kobj_iocp_post_obj(o, key, apc, status, info);
    nt10_kobj_put(o);
    return st;
}

u32 nt10_kobj_iocp_bind_file(u64 file_handle, u64 iocp_handle, u64 key)
{
    if (!file_handle) return 0xC0000008u;
    if (!iocp_handle) return nt10_kobj_iocp_unbind_file(file_handle) ? 0u : 0xC0000008u;
    nt10_kobj *port = kobj_ref_any(iocp_handle);
    if (!port || !kobj_is_iocp(port)) {
        if (port) nt10_kobj_put(port);
        return 0xC0000008u;
    }
    u64 flags = kobj_irq_save();
    int slot = -1;
    nt10_kobj *old_port = NULL;
    for (u32 i = 0; i < KOBJ_IOCP_BIND_MAX; i++) {
        if (g_iocp_binds[i].used && g_iocp_binds[i].file_handle == file_handle) {
            slot = (int)i;
            old_port = g_iocp_binds[i].port;
            break;
        }
    }
    if (slot < 0) {
        for (u32 i = 0; i < KOBJ_IOCP_BIND_MAX; i++) {
            if (!g_iocp_binds[i].used) { slot = (int)i; break; }
        }
    }
    if (slot < 0) {
        kobj_irq_restore(flags);
        nt10_kobj_put(port);
        return 0xC000009Au; /* no free association slots */
    }
    g_iocp_binds[slot].file_handle = file_handle;
    g_iocp_binds[slot].port = port;
    g_iocp_binds[slot].key = key;
    __atomic_store_n(&g_iocp_binds[slot].used, 1u, __ATOMIC_RELEASE);
    kobj_irq_restore(flags);
    if (old_port) nt10_kobj_put(old_port);
    return 0;
}

u32 nt10_kobj_iocp_unbind_file(u64 file_handle)
{
    if (!file_handle) return 0;
    nt10_kobj *old_port = NULL;
    u64 flags = kobj_irq_save();
    for (u32 i = 0; i < KOBJ_IOCP_BIND_MAX; i++) {
        if (g_iocp_binds[i].used && g_iocp_binds[i].file_handle == file_handle) {
            old_port = g_iocp_binds[i].port;
            g_iocp_binds[i].port = NULL;
            g_iocp_binds[i].file_handle = 0;
            g_iocp_binds[i].key = 0;
            __atomic_store_n(&g_iocp_binds[i].used, 0u, __ATOMIC_RELEASE);
            break;
        }
    }
    kobj_irq_restore(flags);
    if (old_port) nt10_kobj_put(old_port);
    return old_port ? 1u : 0u;
}

u32 nt10_kobj_iocp_post_file(u64 file_handle, u64 apc_ctx, u32 status, u64 info)
{
    if (!file_handle) return 0xC0000008u;
    nt10_kobj *port = NULL;
    u64 key = 0;
    u64 flags = kobj_irq_save();
    for (u32 i = 0; i < KOBJ_IOCP_BIND_MAX; i++) {
        if (g_iocp_binds[i].used && g_iocp_binds[i].file_handle == file_handle) {
            port = g_iocp_binds[i].port;
            key = g_iocp_binds[i].key;
            break;
        }
    }
    kobj_irq_restore(flags);
    if (!port) return 0xC0000008u; /* no IOCP bound to this file handle */
    return kobj_iocp_post_obj(port, key, apc_ctx, status, info);
}

u32 nt10_kobj_remove_io_completion(u64 handle, const i64 *rel_timeout_100ns,
                                   u64 *key_out, u64 *apc_out, u32 *status_out,
                                   u64 *info_out)
{
    nt10_kobj *o = kobj_ref_any(handle);
    if (!o) return 0xC0000008u;
    if (!kobj_is_iocp(o)) { nt10_kobj_put(o); return 0xC0000008u; }
    int has_tmo = rel_timeout_100ns != NULL;
    i64 rel = has_tmo ? *rel_timeout_100ns : 0;
    u64 deadline = 0;
    if (has_tmo) {
        if (rel < 0) rel = -rel;
        u64 ticks = kobj_rel_to_ticks(rel);
        if (ticks == 0 && rel > 0) ticks = 1;
        deadline = g_ticks + ticks;
    }
    for (;;) {
        u64 flags = kobj_irq_save();
        kobj_iocp_state *st = &g_iocps[o->iocp_idx];
        if (!st->used) { kobj_irq_restore(flags); nt10_kobj_put(o); return 0xC0000008u; }
        if (st->count > 0) {
            kobj_iocp_packet p = st->q[st->head];
            st->head = (st->head + 1) % KOBJ_IOCP_QUEUE_MAX;
            st->count--;
            kobj_irq_restore(flags);
            if (key_out) *key_out = p.key;
            if (apc_out) *apc_out = p.apc;
            if (status_out) *status_out = p.status;
            if (info_out) *info_out = p.info;
            nt10_kobj_put(o);
            return 0;
        }
        u64 rem = 0;
        if (has_tmo) {
            u64 now = g_ticks;
            if (rel == 0 || (i64)(now - deadline) >= 0) {
                kobj_irq_restore(flags);
                nt10_kobj_put(o);
                return 0x102;
            }
            rem = deadline - now;
            if (!rem) rem = 1;
        }
        g_kobj_block_count++;
        int got = sched_block_current_locked(o, rem);
        kobj_irq_restore(flags);
        if (!got) { nt10_kobj_put(o); return 0x102; }
    }
}

u32 nt10_kobj_query_io_completion(u64 handle, u32 *depth_out, u32 *count_out)
{
    nt10_kobj *o = kobj_ref_any(handle);
    if (!o) return 0xC0000008u;
    if (!kobj_is_iocp(o)) { nt10_kobj_put(o); return 0xC0000008u; }
    u64 flags = kobj_irq_save();
    kobj_iocp_state *st = &g_iocps[o->iocp_idx];
    if (depth_out) *depth_out = st->depth;
    if (count_out) *count_out = st->count;
    kobj_irq_restore(flags);
    nt10_kobj_put(o);
    return 0;
}

/* ---------------- object manager introspection helpers ---------------- */
u32 nt10_kobj_handle_kind(u64 handle)
{
    u32 idx;
    if (!kobj_hslot(handle, &idx)) return 0;
    if (!__atomic_load_n(&g_khandles[idx].used, __ATOMIC_ACQUIRE)) return 0;
    nt10_kobj *o = g_khandles[idx].obj;
    if (!kobj_valid(o)) return 0;
    return o->kind;
}

u64 nt10_kobj_duplicate_ex(u64 handle, u32 handle_flags)
{
    nt10_kobj *o = kobj_ref_any(handle);
    if (!o) return 0;
    u64 nh = kobj_handle_alloc(o);
    if (nh) {
        u32 idx;
        if (kobj_hslot(nh, &idx)) g_khandles[idx].flags = handle_flags & 3u;
    }
    nt10_kobj_put(o);
    return nh;
}

u64 nt10_kobj_duplicate(u64 handle)
{
    return nt10_kobj_duplicate_ex(handle, 0);
}

u32 nt10_kobj_get_handle_flags(u64 handle)
{
    u32 idx;
    if (!kobj_hslot(handle, &idx)) return 0;
    if (!__atomic_load_n(&g_khandles[idx].used, __ATOMIC_ACQUIRE)) return 0;
    if (!kobj_valid(g_khandles[idx].obj)) return 0;
    return g_khandles[idx].flags & 3u;
}

u32 nt10_kobj_set_handle_flags(u64 handle, u32 flags)
{
    u32 idx;
    if (!kobj_hslot(handle, &idx)) return 0xC0000008u;
    if (!__atomic_load_n(&g_khandles[idx].used, __ATOMIC_ACQUIRE)) return 0xC0000008u;
    if (!kobj_valid(g_khandles[idx].obj)) return 0xC0000008u;
    g_khandles[idx].flags = flags & 3u;
    return 0;
}

u32 nt10_kobj_object_info(u64 handle, u32 *kind_out, u32 *handles_out,
                          u32 *refs_out, char *name_out, u32 name_cap)
{
    nt10_kobj *o = kobj_ref_any(handle);
    if (!o) return 0xC0000008u;
    u64 flags = kobj_irq_save();
    if (kind_out) *kind_out = o->kind;
    if (name_out && name_cap) {
        u32 i = 0;
        for (; o->name[i] && i + 1 < name_cap; i++) name_out[i] = o->name[i];
        name_out[i] = 0;
    }
    u32 hc = 0;
    for (u32 i = 0; i < KOBJ_MAX_HANDLES; i++) {
        if (__atomic_load_n(&g_khandles[i].used, __ATOMIC_ACQUIRE) &&
            g_khandles[i].obj == o) hc++;
    }
    if (handles_out) *handles_out = hc;
    if (refs_out) {
        u32 r = __atomic_load_n(&o->refs, __ATOMIC_ACQUIRE);
        *refs_out = r ? (r - 1) : 0; /* minus the temporary reference above */
    }
    kobj_irq_restore(flags);
    nt10_kobj_put(o);
    return 0;
}

u32 nt10_kobj_type_stats(u32 kind, u32 *objects_out, u32 *handles_out)
{
    u32 objs = 0, hs = 0;
    u64 flags = kobj_irq_save();
    for (u32 i = 0; i < KOBJ_MAX_OBJECTS; i++) {
        nt10_kobj *o = &g_kobjs[i];
        if (o->in_use && o->magic == KOBJ_MAGIC && o->kind == kind) objs++;
    }
    for (u32 i = 0; i < KOBJ_MAX_HANDLES; i++) {
        if (!__atomic_load_n(&g_khandles[i].used, __ATOMIC_ACQUIRE)) continue;
        nt10_kobj *o = g_khandles[i].obj;
        if (o && o->in_use && o->magic == KOBJ_MAGIC && o->kind == kind) hs++;
    }
    kobj_irq_restore(flags);
    if (objects_out) *objects_out = objs;
    if (handles_out) *handles_out = hs;
    return 0;
}

/* ---------------- kernel selftest ---------------- */
typedef struct {
    nt10_kobj *obj;
    u32 delay_ticks;
} kobj_test_worker_arg;

static u64 kobj_test_worker(void *arg)
{
    kobj_test_worker_arg *a = (kobj_test_worker_arg *)arg;
    if (!a || !a->obj) return 1;
    thread_sleep(a->delay_ticks ? a->delay_ticks : 1);
    nt10_kobj_signal(a->obj);
    return 0;
}

typedef struct {
    u64 handle;
    u32 delay_ticks;
} kobj_sem_worker_arg;

static u64 kobj_sem_worker(void *arg)
{
    kobj_sem_worker_arg *a = (kobj_sem_worker_arg *)arg;
    if (!a || !a->handle) return 1;
    thread_sleep(a->delay_ticks ? a->delay_ticks : 1);
    return (nt10_kobj_release_semaphore(a->handle, 1, NULL) == 0) ? 0 : 1;
}

typedef struct {
    u64 handle;
    u32 delay_ticks;
    u32 wait_status;
    u32 release_status;
    u32 prev;
} kobj_mut_worker_arg;

typedef struct {
    u64 event_handle;
    u64 sem_handle;
    u32 delay_ticks;
} kobj_mixed_worker_arg;

static u64 kobj_mixed_worker(void *arg)
{
    kobj_mixed_worker_arg *a = (kobj_mixed_worker_arg *)arg;
    if (!a || !a->event_handle || !a->sem_handle) return 1;
    thread_sleep(a->delay_ticks ? a->delay_ticks : 1);
    nt10_kobj *eo = nt10_kobj_event_ref(a->event_handle);
    if (eo) { nt10_kobj_signal(eo); nt10_kobj_put(eo); }
    return (nt10_kobj_release_semaphore(a->sem_handle, 1, NULL) == 0) ? 0 : 1;
}

typedef struct {
    u64 handle;
    u32 delay_ticks;
} kobj_iocp_worker_arg;

static u64 kobj_iocp_worker(void *arg)
{
    kobj_iocp_worker_arg *a = (kobj_iocp_worker_arg *)arg;
    if (!a || !a->handle) return 1;
    thread_sleep(a->delay_ticks ? a->delay_ticks : 1);
    return (nt10_kobj_set_io_completion(a->handle, 0x41, 0x42, 0, 0x43) == 0) ? 0 : 1;
}

static u64 kobj_mut_wait_worker(void *arg)
{
    kobj_mut_worker_arg *a = (kobj_mut_worker_arg *)arg;
    if (!a || !a->handle) return 1;
    a->wait_status = nt10_kobj_wait_handle(a->handle, NULL);
    if (a->wait_status == 0 || a->wait_status == KOBJ_STATUS_ABANDONED_WAIT_0)
        a->release_status = nt10_kobj_release_mutant(a->handle, &a->prev);
    return 0;
}

static u64 kobj_mut_hold_worker(void *arg)
{
    kobj_mut_worker_arg *a = (kobj_mut_worker_arg *)arg;
    if (!a || !a->handle) return 1;
    a->wait_status = nt10_kobj_wait_handle(a->handle, NULL);
    thread_sleep(a->delay_ticks ? a->delay_ticks : 10);
    return 0;
}

static u64 kobj_mut_release_worker(void *arg)
{
    kobj_mut_worker_arg *a = (kobj_mut_worker_arg *)arg;
    if (!a || !a->handle) return 1;
    thread_sleep(a->delay_ticks ? a->delay_ticks : 1);
    a->release_status = nt10_kobj_release_mutant(a->handle, &a->prev);
    return 0;
}

int kernel_net_events_selftest(void)
{
    int ok = 1;
    u64 ex = 0;
    static const char nm[] = "NT10SelftestEvent";
    u64 h = nt10_kobj_create_event(1, 0, nm);
    u64 h2 = nt10_kobj_open_event(nm);
    u64 hs = nt10_kobj_create_event(0, 0, NULL);
    u64 hm = nt10_kobj_create_event(0, 0, NULL);
    if (!h || !h2 || h == h2 || !hs || !hm) ok = 0;
    if (ok) {
        i64 zero = 0, rel = 2 * 10000LL;
        nt10_kobj *o = nt10_kobj_event_ref(h);
        if (!o) ok = 0;
        if (o) {
            /* unsignaled: zero and short relative timeout -> STATUS_TIMEOUT */
            if (nt10_kobj_wait(o, &zero) != 0x102) ok = 0;
            if (nt10_kobj_wait(o, &rel) != 0x102) ok = 0;
            /* signal through second handle, read through first */
            nt10_kobj *o2 = nt10_kobj_event_ref(h2);
            if (!o2) ok = 0;
            if (o2) { nt10_kobj_signal(o2); nt10_kobj_put(o2); }
            if (!nt10_kobj_read_state(o)) ok = 0;
            /* auto-reset consumes signal; second wait times out */
            if (nt10_kobj_wait(o, &zero) != 0) ok = 0;
            if (nt10_kobj_read_state(o) != 0) ok = 0;
            nt10_kobj_put(o);
        }
    }
    if (ok) {
        /* blocking wait wakes when a kernel worker thread signals */
        nt10_kobj *o = nt10_kobj_event_ref(hs);
        kobj_test_worker_arg a;
        a.obj = o;
        a.delay_ticks = 2;
        int tid = thread_create("kobj-wake", kobj_test_worker, &a, 12);
        u32 st = o ? nt10_kobj_wait(o, NULL) : 0xFFFFFFFFu;
        if (tid >= 0) thread_join(tid, &ex);
        if (st != 0 || !o || nt10_kobj_read_state(o) != 1) ok = 0;
        if (o) nt10_kobj_put(o);
    }
    if (ok) {
        /* pulse wakes but leaves event unsignaled */
        nt10_kobj *o = nt10_kobj_event_ref(hs);
        if (o) {
            nt10_kobj_reset(o);
            nt10_kobj_pulse(o);
            if (nt10_kobj_read_state(o) != 0) ok = 0;
            nt10_kobj_put(o);
        }
    }
    if (ok) {
        /* wait-multiple: wait-any index 1, then wait-all */
        u64 arr[2];
        arr[0] = hm;
        arr[1] = h;
        nt10_kobj *om = nt10_kobj_event_ref(hm);
        nt10_kobj *oh = nt10_kobj_event_ref(h);
        if (om && oh) {
            nt10_kobj_reset(om); nt10_kobj_reset(oh);
            nt10_kobj_signal(oh);
            if (nt10_kobj_wait_multi(arr, 2, 0, NULL) != 1) ok = 0;
        } else ok = 0;
        if (om) nt10_kobj_put(om);
        if (oh) nt10_kobj_put(oh);
    }
    /* semaphore object selftest: counts, limit, named open, wait/release */
    {
        u64 s = nt10_kobj_create_semaphore(1, 2, "NT10SelftestSem");
        u64 s2 = nt10_kobj_open_semaphore("NT10SelftestSem");
        u32 cur = 0, lim = 0;
        if (!s || !s2 || s == s2) ok = 0;
        if (ok && nt10_kobj_wait_handle(s, &(i64){0}) != 0) ok = 0;
        if (ok && nt10_kobj_wait_handle(s, &(i64){0}) != 0x102) ok = 0;
        if (ok && nt10_kobj_release_semaphore(s2, 1, &cur) != 0) ok = 0;
        if (ok && nt10_kobj_release_semaphore(s, 1, &cur) != 0) ok = 0;
        if (ok && nt10_kobj_release_semaphore(s, 1, &cur) != KOBJ_STATUS_SEM_LIMIT_EXCEEDED) ok = 0;
        if (ok && (nt10_kobj_query_semaphore(s, &cur, &lim) != 0 || cur != 2 || lim != 2)) ok = 0;
        if (ok && nt10_kobj_wait_handle(s2, &(i64){0}) != 0) ok = 0;
        if (ok && nt10_kobj_wait_handle(s2, &(i64){0}) != 0) ok = 0;
        if (ok && nt10_kobj_wait_handle(s2, &(i64){0}) != 0x102) ok = 0;
        if (s) nt10_kobj_close(s);
        if (s2) nt10_kobj_close(s2);
        if (nt10_kobj_open_semaphore("NT10SelftestSem") != 0) ok = 0;
        /* blocking wait woken by worker Release */
        u64 s3 = ok ? nt10_kobj_create_semaphore(0, 1, NULL) : 0;
        if (ok && s3) {
            kobj_sem_worker_arg a;
            a.handle = s3;
            a.delay_ticks = 2;
            int tid = thread_create("kobj-sem", kobj_sem_worker, &a, 12);
            u32 wst = nt10_kobj_wait_handle(s3, NULL);
            u64 ex2 = 0;
            if (tid >= 0) thread_join(tid, &ex2);
            if (wst != 0) ok = 0;
            if (nt10_kobj_wait_handle(s3, &(i64){0}) != 0x102) ok = 0;
            nt10_kobj_close(s3);
        }
    }
    /* mutant selftest: recursion, wrong-owner release, cross-thread wait wake */
    {
        u64 m = nt10_kobj_create_mutant(1, "NT10SelftestMutant");
        u64 m2 = nt10_kobj_open_mutant("NT10SelftestMutant");
        u32 cnt = 0, owned = 0, ab = 0, otid = 0, prev = 0;
        if (!m || !m2 || m == m2) ok = 0;
        if (ok && nt10_kobj_query_mutant(m, &cnt, &owned, &ab, &otid) != 0) ok = 0;
        if (ok && (cnt != 1 || owned != 1 || ab != 0)) ok = 0;
        if (ok && nt10_kobj_wait_handle(m2, &(i64){0}) != 0) ok = 0; /* re-enter */
        if (ok && (nt10_kobj_release_mutant(m, &prev) != 0 || prev != 2)) ok = 0;
        if (ok && (nt10_kobj_release_mutant(m2, &prev) != 0 || prev != 1)) ok = 0;
        if (ok && nt10_kobj_release_mutant(m, &prev) != KOBJ_STATUS_MUTANT_NOT_OWNED) ok = 0;
        if (ok && nt10_kobj_query_mutant(m, &cnt, &owned, &ab, &otid) != 0) ok = 0;
        if (ok && (cnt != 0 || owned != 0)) ok = 0;
        /* wrong-owner release from another thread must fail without unlocking */
        if (ok) {
            kobj_mut_worker_arg wa;
            memset(&wa, 0, sizeof(wa));
            wa.handle = m;
            wa.delay_ticks = 1;
            /* main owns it now */
            if (nt10_kobj_wait_handle(m, &(i64){0}) != 0) ok = 0;
            int tid = thread_create("kobj-mut", kobj_mut_release_worker, &wa, 12);
            u64 ex3 = 0;
            if (tid >= 0) thread_join(tid, &ex3);
            if (wa.release_status != KOBJ_STATUS_MUTANT_NOT_OWNED) ok = 0;
            if (nt10_kobj_query_mutant(m, &cnt, &owned, &ab, &otid) != 0 || !owned) ok = 0;
            if (nt10_kobj_release_mutant(m, &prev) != 0 || prev != 1) ok = 0;
        }
        /* cross-thread wait: main owns, worker blocks, main releases -> worker gets it */
        if (ok) {
            kobj_mut_worker_arg wb;
            memset(&wb, 0, sizeof(wb));
            wb.handle = m;
            if (nt10_kobj_wait_handle(m, &(i64){0}) != 0) ok = 0; /* main owns */
            int tid = thread_create("kobj-mut2", kobj_mut_wait_worker, &wb, 12);
            if (tid < 0) ok = 0;
            thread_sleep(2);
            if (nt10_kobj_release_mutant(m, &prev) != 0 || prev != 1) ok = 0;
            u64 ex4 = 0;
            if (tid >= 0) thread_join(tid, &ex4);
            if (wb.wait_status != 0 || wb.release_status != 0) ok = 0;
            if (nt10_kobj_release_mutant(m, &prev) != KOBJ_STATUS_MUTANT_NOT_OWNED) ok = 0;
        }
        /* thread exit abandonment: worker owns a mutant, main abandons by tid,
         * next wait returns STATUS_ABANDONED_WAIT_0 (0x80) and acquires it */
        if (ok) {
            u64 ma = nt10_kobj_create_mutant(0, NULL);
            if (!ma) ok = 0;
            if (ok) {
                kobj_mut_worker_arg wa2;
                memset(&wa2, 0, sizeof(wa2));
                wa2.handle = ma;
                wa2.delay_ticks = 20;
                int tid = thread_create("kobj-ab", kobj_mut_hold_worker, &wa2, 12);
                if (tid < 0) ok = 0;
                thread_sleep(3);
                if (ok && nt10_kobj_query_mutant(ma, &cnt, &owned, &ab, &otid) != 0) ok = 0;
                if (ok && (owned != 0 || ab != 0 || otid == 0 || otid != (u32)tid)) ok = 0;
                if (ok && nt10_kobj_abandon_thread(otid) < 1) ok = 0;
                if (ok && nt10_kobj_query_mutant(ma, &cnt, &owned, &ab, &otid) != 0) ok = 0;
                if (ok && (cnt != 0 || owned != 0 || ab != 1)) ok = 0;
                u32 wst = nt10_kobj_wait_handle(ma, &(i64){0});
                if (wst != KOBJ_STATUS_ABANDONED_WAIT_0) ok = 0;
                if (ok && nt10_kobj_query_mutant(ma, &cnt, &owned, &ab, &otid) != 0) ok = 0;
                if (ok && (cnt != 1 || owned != 1 || ab != 0)) ok = 0;
                if (ok && nt10_kobj_release_mutant(ma, &prev) != 0) ok = 0;
                if (tid >= 0) thread_join(tid, &ex);
            }
            if (ma) nt10_kobj_close(ma);
        }
        if (m) nt10_kobj_close(m);
        if (m2) nt10_kobj_close(m2);
        if (nt10_kobj_open_mutant("NT10SelftestMutant") != 0) ok = 0;
    }
    /* mixed wait-multiple: event + semaphore + mutant in one handle array */
    {
        u64 ev = nt10_kobj_create_event(0, 0, NULL);
        u64 sm = nt10_kobj_create_semaphore(1, 1, NULL);
        u64 mu = nt10_kobj_create_mutant(0, NULL);
        u64 arr[3];
        arr[0] = ev; arr[1] = sm; arr[2] = mu;
        u32 prev = 0;
        kobj_mixed_worker_arg wb_arg;
        if (!ev || !sm || !mu) ok = 0;
        if (ok && nt10_kobj_wait_multi(arr, 3, 0, &(i64){0}) != 1) ok = 0;
        if (ok && nt10_kobj_wait_handle(sm, &(i64){0}) != 0x102) ok = 0;
        if (ok && nt10_kobj_wait_multi(arr, 3, 0, &(i64){0}) != 2) ok = 0;
        if (ok && nt10_kobj_release_mutant(mu, &prev) != 0) ok = 0;
        if (ok && nt10_kobj_wait_multi(arr, 3, 1, &(i64){0}) != 0x102) ok = 0;
        if (ok) {
            nt10_kobj *eo = nt10_kobj_event_ref(ev);
            if (eo) { nt10_kobj_signal(eo); nt10_kobj_put(eo); }
            if (nt10_kobj_wait_multi(arr, 3, 0, &(i64){0}) != 0) ok = 0;
            if (nt10_kobj_release_semaphore(sm, 1, NULL) != 0) ok = 0;
            if (nt10_kobj_wait_multi(arr, 3, 1, &(i64){0}) != 0) ok = 0;
            if (nt10_kobj_wait_handle(sm, &(i64){0}) != 0x102) ok = 0;
            if (nt10_kobj_release_mutant(mu, &prev) != 0 || prev != 1) ok = 0;
        }
        /* Scheduler wait-queue tests (Round 30): multi-object waits block
         * on a dedicated wait key and wake only when a watched object is
         * signaled/released, not on a tick poll. */
        if (ok && ev && sm) {
            u32 blocks0 = nt10_kobj_wait_block_probe();
            wb_arg.event_handle = ev; wb_arg.sem_handle = sm; wb_arg.delay_ticks = 3;
            /* wait-all blocks until BOTH event signaled and semaphore released */
            nt10_kobj *eo = nt10_kobj_event_ref(ev);
            if (eo) { nt10_kobj_reset(eo); nt10_kobj_put(eo); }
            int tid = thread_create("kobj-mixwa", kobj_mixed_worker, &wb_arg, 12);
            u32 wst = nt10_kobj_wait_multi(arr, 3, 1, NULL);
            if (tid >= 0) thread_join(tid, &ex);
            if (wst != 0) ok = 0;
            if (nt10_kobj_wait_block_probe() <= blocks0) ok = 0;
            if (nt10_kobj_wait_handle(sm, &(i64){0}) != 0x102) ok = 0;
            eo = nt10_kobj_event_ref(ev);
            if (eo) { nt10_kobj_reset(eo); nt10_kobj_put(eo); }
            /* wait-any blocks on semaphore release -> index 1 */
            blocks0 = nt10_kobj_wait_block_probe();
            kobj_sem_worker_arg sa; sa.handle = sm; sa.delay_ticks = 3;
            tid = thread_create("kobj-mixws", kobj_sem_worker, &sa, 12);
            wst = nt10_kobj_wait_multi(arr, 2, 0, NULL);
            if (tid >= 0) thread_join(tid, &ex);
            if (wst != 1) ok = 0;
            if (nt10_kobj_wait_block_probe() <= blocks0) ok = 0;
            eo = nt10_kobj_event_ref(ev);
            if (eo) { nt10_kobj_reset(eo); nt10_kobj_put(eo); }
            /* wait-any blocks on event signal -> index 0 */
            blocks0 = nt10_kobj_wait_block_probe();
            kobj_test_worker_arg ea; ea.obj = nt10_kobj_event_ref(ev); ea.delay_ticks = 3;
            tid = thread_create("kobj-mixwe", kobj_test_worker, &ea, 12);
            wst = nt10_kobj_wait_multi(arr, 2, 0, NULL);
            if (tid >= 0) thread_join(tid, &ex);
            if (wst != 0) ok = 0;
            if (nt10_kobj_wait_block_probe() <= blocks0) ok = 0;
            if (ea.obj) nt10_kobj_put(ea.obj);
        }
        if (ev) nt10_kobj_close(ev);
        if (sm) nt10_kobj_close(sm);
        if (mu) nt10_kobj_close(mu);
    }
    /* I/O completion port selftest: create/query/set/remove, blocking wake and timeout */
    if (ok) {
        u64 io = nt10_kobj_create_io_completion(2, "NT10SelftestIocp");
        u64 io2 = io ? nt10_kobj_open_io_completion("NT10SelftestIocp") : 0;
        if (!io || !io2 || io2 == io) ok = 0;
        if (ok) {
            u32 d = 0, c = 0, st;
            st = nt10_kobj_query_io_completion(io, &d, &c);
            if (st != 0 || d != 2 || c != 0) ok = 0;
            if (nt10_kobj_set_io_completion(io, 0x11, 0x22, 0xC0000011u, 0x33) != 0) ok = 0;
            u64 k = 0, a = 0, inf = 0; u32 stat = 0;
            st = nt10_kobj_remove_io_completion(io, NULL, &k, &a, &stat, &inf);
            if (st != 0 || k != 0x11 || a != 0x22 || stat != 0xC0000011u || inf != 0x33) ok = 0;
            i64 z = 0;
            if (nt10_kobj_remove_io_completion(io, &z, &k, &a, &stat, &inf) != 0x102) ok = 0;
            /* blocking wake: worker posts after 3 ticks, main waits up to 500 ms */
            u64 blocks0 = nt10_kobj_wait_block_probe();
            kobj_iocp_worker_arg wa; wa.handle = io; wa.delay_ticks = 3;
            int tid = thread_create("kobj-iocp", kobj_iocp_worker, &wa, 12);
            i64 tmo500 = 5000000; k = 0; a = 0; inf = 0;
            st = nt10_kobj_remove_io_completion(io, &tmo500, &k, &a, &stat, &inf);
            if (tid >= 0) thread_join(tid, &ex);
            if (st != 0 || k != 0x41 || a != 0x42 || inf != 0x43) ok = 0;
            if (nt10_kobj_wait_block_probe() <= blocks0) ok = 0;
            /* blocking timeout: empty queue with 1 tick deadline must return 0x102 */
            i64 tmo1 = 10000; blocks0 = nt10_kobj_wait_block_probe();
            st = nt10_kobj_remove_io_completion(io, &tmo1, &k, &a, &stat, &inf);
            if (st != 0x102) ok = 0;
            if (nt10_kobj_wait_block_probe() <= blocks0) ok = 0;
            if (nt10_kobj_set_io_completion(h, 0, 0, 0, 0) != 0xC0000008u) ok = 0; /* event is not an IOCP */
        }
        if (io) nt10_kobj_close(io);
        if (io2) nt10_kobj_close(io2);
        if (nt10_kobj_open_io_completion("NT10SelftestIocp") != 0) ok = 0;
    }
    /* object-manager helper selftest: duplicate handle + object metadata */
    if (ok && h) {
        u32 k = 0, hc = 0, rc = 0;
        char nmbuf[64];
        u64 hd = nt10_kobj_duplicate(h);
        if (!hd || nt10_kobj_handle_kind(hd) != KOBJ_KIND_EVENT) ok = 0;
        if (ok && nt10_kobj_object_info(h, &k, &hc, &rc, nmbuf, sizeof(nmbuf)) != 0) ok = 0;
        if (ok && (k != KOBJ_KIND_EVENT || hc < 3 || rc < 3 || !kobj_streq(nmbuf, nm))) ok = 0;
        if (hd) nt10_kobj_close(hd);
    }
    if (h) nt10_kobj_close(h);
    if (h2) nt10_kobj_close(h2);
    if (hs) nt10_kobj_close(hs);
    if (hm) nt10_kobj_close(hm);
    if (nt10_kobj_open_event(nm) != 0) ok = 0; /* all handles closed -> gone */
    kprintf("[reactos-port] kernel handle dispatcher events + semaphores + mutants + io completion ports (create/open/set/reset/pulse/close, blocking wait wake, timeout, mixed wait-multiple, sem limit/count/release, mutant recursion/ownership/cross-thread wake, IOCP queue/blocking remove wake/timeout) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
