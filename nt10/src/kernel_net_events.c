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
#define KOBJ_NAME_MAX 48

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
} nt10_kobj;

typedef struct {
    volatile u32 used;
    u32 pad;
    nt10_kobj *obj;
} kobj_handle_entry;

static nt10_kobj g_kobjs[KOBJ_MAX_OBJECTS];
static kobj_handle_entry g_khandles[KOBJ_MAX_HANDLES];
#define KOBJ_MAGIC 0x4B4F424Au /* 'KOBJ' */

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
            o->kind == KOBJ_KIND_MUTANT);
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

int nt10_kobj_close(u64 handle)
{
    u32 idx;
    if (!kobj_hslot(handle, &idx)) return 0;
    if (!__atomic_load_n(&g_khandles[idx].used, __ATOMIC_ACQUIRE)) return 0;
    if (kobj_handle_of_slot(idx) != handle) return 0;
    nt10_kobj *o = g_khandles[idx].obj;
    g_khandles[idx].obj = NULL;
    __atomic_store_n(&g_khandles[idx].used, 0, __ATOMIC_RELEASE);
    if (o) {
        if (__atomic_sub_fetch(&o->refs, 1, __ATOMIC_ACQ_REL) == 0) {
            o->in_use = 0;
            o->magic = 0;
            o->name[0] = 0;
        }
    }
    return 1;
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
        o->in_use = 0;
        o->magic = 0;
        o->name[0] = 0;
    }
}

void nt10_kobj_signal(nt10_kobj *o)
{
    if (kobj_is_event(o)) KeSetEvent(o, 0, 0);
}

u32 nt10_kobj_reset(nt10_kobj *o)
{
    if (!kobj_is_event(o)) return 0;
    return KeResetEvent(o);
}

u32 nt10_kobj_pulse(nt10_kobj *o)
{
    if (!kobj_is_event(o)) return 0;
    return KePulseEvent(o, 0, 0);
}

u32 nt10_kobj_read_state(nt10_kobj *o)
{
    if (!kobj_is_event(o)) return 0;
    return KeReadStateEvent(o);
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
    for (;;) {
        u32 cur = __atomic_load_n(&o->sem_count, __ATOMIC_ACQUIRE);
        if (cur > o->sem_limit || release_count > o->sem_limit - cur) {
            nt10_kobj_put(o);
            return KOBJ_STATUS_SEM_LIMIT_EXCEEDED;
        }
        if (__atomic_compare_exchange_n(&o->sem_count, &cur, cur + release_count,
                                        0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            prev = cur;
            break;
        }
    }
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
        u64 ticks = (u64)((rel + 9999) / 10000);
        if (ticks == 0 && rel > 0) ticks = 1;
        deadline = g_ticks + ticks;
    }
    for (;;) {
        u32 cur = __atomic_load_n(&o->sem_count, __ATOMIC_ACQUIRE);
        while (cur > 0) {
            if (__atomic_compare_exchange_n(&o->sem_count, &cur, cur - 1,
                                            0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
                return 0;
        }
        if (has_tmo && (rel == 0 || (i64)(g_ticks - deadline) >= 0))
            return 0x102;
        thread_sleep(1);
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
    prev = o->recursion ? o->recursion : 1;
    if (o->recursion > 1) {
        o->recursion--;
    } else {
        o->own_valid = 0;
        o->owner_tid = 0;
        o->recursion = 0;
        o->abandoned = 0;
    }
    nt10_kobj_put(o);
    if (prev_out) *prev_out = prev;
    return 0;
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
    if (has_tmo) {
        if (rel < 0) rel = -rel;
        u64 ticks = (u64)((rel + 9999) / 10000);
        if (ticks == 0 && rel > 0) ticks = 1;
        deadline = g_ticks + ticks;
    }
    for (;;) {
        int abandoned = 0;
        if (kobj_mutant_try_acquire(o, kobj_cur_tid(), &abandoned))
            return abandoned ? KOBJ_STATUS_ABANDONED_WAIT_0 : 0;
        if (has_tmo && (rel == 0 || (i64)(g_ticks - deadline) >= 0))
            return 0x102;
        thread_sleep(1);
    }
}

u32 nt10_kobj_wait(nt10_kobj *o, const i64 *rel_timeout_100ns)
{
    u64 local = 0;
    u64 *tp = NULL;
    if (!kobj_valid(o)) return 0xC0000008u; /* STATUS_INVALID_HANDLE */
    if (o->kind == KOBJ_KIND_SEMAPHORE) return kobj_wait_sem(o, rel_timeout_100ns);
    if (o->kind == KOBJ_KIND_MUTANT) return kobj_wait_mutant(o, rel_timeout_100ns);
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
    if (kobj_is_event(o)) return KeReadStateEvent(o) != 0;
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
    if (kobj_is_event(o)) {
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
        u64 ticks = (u64)((rel + 9999) / 10000);
        if (ticks == 0 && rel > 0) ticks = 1;
        deadline = g_ticks + ticks;
    }
    for (;;) {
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
                if (!failed) { st = aband ? KOBJ_STATUS_ABANDONED_WAIT_0 : 0; break; }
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
                break;
            }
        }
        if (has_tmo && (rel == 0 || (i64)(g_ticks - deadline) >= 0)) {
            st = 0x102;
            break;
        }
        thread_sleep(1);
    }
    for (u32 i = 0; i < count; i++) nt10_kobj_put(objs[i]);
    return st;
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

static u64 kobj_mut_wait_worker(void *arg)
{
    kobj_mut_worker_arg *a = (kobj_mut_worker_arg *)arg;
    if (!a || !a->handle) return 1;
    a->wait_status = nt10_kobj_wait_handle(a->handle, NULL);
    if (a->wait_status == 0 || a->wait_status == KOBJ_STATUS_ABANDONED_WAIT_0)
        a->release_status = nt10_kobj_release_mutant(a->handle, &a->prev);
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
        if (ev) nt10_kobj_close(ev);
        if (sm) nt10_kobj_close(sm);
        if (mu) nt10_kobj_close(mu);
    }
    if (h) nt10_kobj_close(h);
    if (h2) nt10_kobj_close(h2);
    if (hs) nt10_kobj_close(hs);
    if (hm) nt10_kobj_close(hm);
    if (nt10_kobj_open_event(nm) != 0) ok = 0; /* all handles closed -> gone */
    kprintf("[reactos-port] kernel handle dispatcher events + semaphores + mutants (create/open/set/reset/pulse/close, blocking wait wake, timeout, mixed wait-multiple, sem limit/count/release, mutant recursion/ownership/cross-thread wake) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
