/* compat_ex.c — NT10 executive support (Ex*) exports: locks, resources,
 * rundown protection, interlocked lists, lookaside lists, timers, UUID/firmware. */
#include "nt10.h"
#include "compat_abi.h"
#include "reactos_lookaside.h"

#define EXPORT __declspec(dllexport)

typedef struct { u64 flink; u64 blink; } list_entry_t;

static inline u64 ex_irq_save(void)
{
    u64 f;
    __asm__ __volatile__("pushfq; popq %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void ex_irq_restore(u64 f)
{
    __asm__ __volatile__("pushq %0; popfq" :: "r"(f) : "memory");
}

/* ---------------- fast mutex ---------------- */
typedef struct { u32 locked; u32 old_irql; u32 owner; u32 recursion; } ex_fast_mutex_t;
EXPORT void ExAcquireFastMutex(ex_fast_mutex_t *m)
{
    if (!m) return;
    while (__atomic_exchange_n(&m->locked, 1, __ATOMIC_ACQUIRE)) __asm__ __volatile__("pause");
    m->old_irql = 2; m->owner = (u32)sched_current_tid(); m->recursion = 1;
}
EXPORT u8 ExTryToAcquireFastMutex(ex_fast_mutex_t *m)
{
    if (!m) return 0;
    if (__atomic_load_n(&m->locked, __ATOMIC_ACQUIRE)) return 0;
    if (__atomic_exchange_n(&m->locked, 1, __ATOMIC_ACQUIRE)) return 0;
    m->old_irql = 2; m->owner = (u32)sched_current_tid(); m->recursion = 1;
    return 1;
}
EXPORT void ExReleaseFastMutex(ex_fast_mutex_t *m)
{
    if (!m) return;
    m->owner = 0; m->recursion = 0;
    __atomic_store_n(&m->locked, 0, __ATOMIC_RELEASE);
}
EXPORT void ExAcquireFastMutexUnsafe(ex_fast_mutex_t *m) { ExAcquireFastMutex(m); }
EXPORT void ExReleaseFastMutexUnsafe(ex_fast_mutex_t *m) { ExReleaseFastMutex(m); }
EXPORT void ExReleaseFastMutexUnsafeAndLeaveCriticalRegion(ex_fast_mutex_t *m) { ExReleaseFastMutex(m); }
EXPORT void ExEnterCriticalRegionAndAcquireFastMutexUnsafe(ex_fast_mutex_t *m) { ExAcquireFastMutex(m); }

/* ---------------- push locks ---------------- */
typedef struct { volatile u32 state; } ex_push_lock_t;
/* bit31 = exclusive held; low 31 bits = shared readers */
EXPORT void ExInitializePushLock(ex_push_lock_t *l) { if (l) l->state = 0; }
static int ex_push_acquire_shared(ex_push_lock_t *l)
{
    u32 v;
    if (!l) return 0;
    for (;;) {
        v = __atomic_load_n(&l->state, __ATOMIC_ACQUIRE);
        if (v & 0x80000000u) { __asm__ __volatile__("pause"); continue; }
        if (__atomic_compare_exchange_n(&l->state, &v, v + 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return 1;
    }
}
static int ex_push_acquire_exclusive(ex_push_lock_t *l)
{
    u32 v;
    if (!l) return 0;
    for (;;) {
        v = __atomic_load_n(&l->state, __ATOMIC_ACQUIRE);
        if (v != 0) { __asm__ __volatile__("pause"); continue; }
        if (__atomic_compare_exchange_n(&l->state, &v, 0x80000000u, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return 1;
    }
}
static void ex_push_release_shared(ex_push_lock_t *l) { if (l) __atomic_sub_fetch(&l->state, 1, __ATOMIC_RELEASE); }
static void ex_push_release_exclusive(ex_push_lock_t *l) { if (l) __atomic_and_fetch(&l->state, 0x7fffffffu, __ATOMIC_RELEASE); }
EXPORT void ExAcquirePushLockExclusiveEx(ex_push_lock_t *l, u32 flags) { (void)flags; ex_push_acquire_exclusive(l); }
EXPORT void ExAcquirePushLockSharedEx(ex_push_lock_t *l, u32 flags) { (void)flags; ex_push_acquire_shared(l); }
EXPORT void ExReleasePushLockExclusiveEx(ex_push_lock_t *l, u32 flags) { (void)flags; ex_push_release_exclusive(l); }
EXPORT void ExReleasePushLockSharedEx(ex_push_lock_t *l, u32 flags) { (void)flags; ex_push_release_shared(l); }
EXPORT u8 ExTryAcquirePushLockExclusiveEx(ex_push_lock_t *l, u32 flags)
{
    u32 v = 0; (void)flags;
    if (!l) return 0;
    return __atomic_compare_exchange_n(&l->state, &v, 0x80000000u, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
EXPORT u8 ExTryAcquirePushLockSharedEx(ex_push_lock_t *l, u32 flags)
{
    u32 v; (void)flags;
    if (!l) return 0;
    v = __atomic_load_n(&l->state, __ATOMIC_ACQUIRE);
    if (v & 0x80000000u) return 0;
    return __atomic_compare_exchange_n(&l->state, &v, v + 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
EXPORT u8 ExTryConvertPushLockSharedToExclusiveEx(ex_push_lock_t *l, u32 flags)
{
    u32 v = 1; (void)flags;
    if (!l) return 0;
    return __atomic_compare_exchange_n(&l->state, &v, 0x80000000u, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
EXPORT void ExConvertPushLockExclusiveToShared(ex_push_lock_t *l)
{
    if (l) __atomic_store_n(&l->state, 1, __ATOMIC_RELEASE);
}
EXPORT void ExfAcquirePushLockExclusive(ex_push_lock_t *l) { ex_push_acquire_exclusive(l); }
EXPORT void ExfAcquirePushLockShared(ex_push_lock_t *l) { ex_push_acquire_shared(l); }
EXPORT void ExfReleasePushLock(ex_push_lock_t *l) { /* legacy: decides by bit */ if (l && (__atomic_load_n(&l->state, __ATOMIC_ACQUIRE) & 0x80000000u)) ex_push_release_exclusive(l); else ex_push_release_shared(l); }
EXPORT void ExfReleasePushLockExclusive(ex_push_lock_t *l) { ex_push_release_exclusive(l); }
EXPORT void ExfReleasePushLockShared(ex_push_lock_t *l) { ex_push_release_shared(l); }
EXPORT u8 ExfTryAcquirePushLockShared(ex_push_lock_t *l)
{
    u32 v; if (!l) return 0; v = __atomic_load_n(&l->state, __ATOMIC_ACQUIRE);
    if (v & 0x80000000u) return 0;
    return __atomic_compare_exchange_n(&l->state, &v, v + 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
EXPORT void ExfTryToWakePushLock(ex_push_lock_t *l) { (void)l; }
EXPORT void ExfUnblockPushLock(ex_push_lock_t *l, void *wait) { (void)wait; if (l && (__atomic_load_n(&l->state, __ATOMIC_ACQUIRE) & 0x80000000u)) ex_push_release_exclusive(l); else ex_push_release_shared(l); }
EXPORT u8 ExTryAcquireAutoExpandPushLockExclusive(void *l, u32 flags) { return ExTryAcquirePushLockExclusiveEx((ex_push_lock_t *)l, flags); }
EXPORT u8 ExTryAcquireAutoExpandPushLockShared(void *l, u32 flags) { return ExTryAcquirePushLockSharedEx((ex_push_lock_t *)l, flags); }
EXPORT void ExAcquireAutoExpandPushLockExclusive(void *l) { ex_push_acquire_exclusive((ex_push_lock_t *)l); }
EXPORT void ExAcquireAutoExpandPushLockShared(void *l) { ex_push_acquire_shared((ex_push_lock_t *)l); }
EXPORT void ExReleaseAutoExpandPushLockExclusive(void *l) { ex_push_release_exclusive((ex_push_lock_t *)l); }
EXPORT void ExReleaseAutoExpandPushLockShared(void *l) { ex_push_release_shared((ex_push_lock_t *)l); }
EXPORT void ExInitializeAutoExpandPushLock(void *l) { ExInitializePushLock((ex_push_lock_t *)l); }

/* ---------------- ERESOURCE ---------------- */
typedef struct { volatile u32 owner; volatile i32 recursion; volatile i32 shared; volatile i32 exclusive; volatile u32 waiters; u64 owner_ptr; } ex_resource_t;
EXPORT u32 ExInitializeResourceLite(ex_resource_t *r)
{
    if (!r) return STATUS_INVALID_PARAMETER;
    r->owner = 0; r->recursion = 0; r->shared = 0; r->exclusive = 0; r->waiters = 0; r->owner_ptr = 0;
    return 0;
}
EXPORT u32 ExDeleteResourceLite(ex_resource_t *r) { (void)r; return 0; }
EXPORT u32 ExReinitializeResourceLite(ex_resource_t *r) { return ExInitializeResourceLite(r); }
EXPORT u32 ExAcquireResourceExclusiveLite(ex_resource_t *r, u8 wait)
{
    u32 tid = (u32)sched_current_tid();
    if (!r) return 0;
    if (r->owner == tid) { r->recursion++; return 1; }
    for (;;) {
        if (r->exclusive == 0 && r->shared == 0) {
            i32 expected = 0;
            if (__atomic_compare_exchange_n(&r->exclusive, &expected, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                r->owner = tid; r->recursion = 1; return 1;
            }
        }
        if (!wait) return 0;
        r->waiters++;
        __asm__ __volatile__("pause");
    }
}
EXPORT u32 ExAcquireResourceSharedLite(ex_resource_t *r, u8 wait)
{
    u32 tid = (u32)sched_current_tid();
    if (!r) return 0;
    if (r->owner == tid && r->exclusive) { r->recursion++; return 1; }
    for (;;) {
        if (!r->exclusive) {
            r->shared++;
            if (!r->exclusive) { r->owner = tid; r->recursion = 1; return 1; }
            r->shared--;
        }
        if (!wait) return 0;
        r->waiters++;
        __asm__ __volatile__("pause");
    }
}
EXPORT void ExReleaseResourceLite(ex_resource_t *r)
{
    if (!r) return;
    if (r->recursion > 1) { r->recursion--; return; }
    if (r->exclusive) { r->exclusive = 0; }
    else if (r->shared > 0) r->shared--;
    r->owner = 0; r->recursion = 0;
}
EXPORT void ExReleaseResourceForThreadLite(ex_resource_t *r, u32 thread_id) { (void)thread_id; ExReleaseResourceLite(r); }
EXPORT void ExConvertExclusiveToSharedLite(ex_resource_t *r)
{
    if (r && r->exclusive) { r->exclusive = 0; r->shared++; r->recursion = 1; }
}
EXPORT u32 ExIsResourceAcquiredExclusiveLite(ex_resource_t *r) { return r && r->exclusive && r->recursion > 0; }
EXPORT u32 ExIsResourceAcquiredSharedLite(ex_resource_t *r) { return r && (r->shared > 0 || r->exclusive); }
EXPORT u32 ExTryToAcquireResourceExclusiveLite(ex_resource_t *r) { return ExAcquireResourceExclusiveLite(r, 0); }
EXPORT u32 ExGetExclusiveWaiterCount(ex_resource_t *r) { return r ? r->waiters : 0; }
EXPORT u32 ExGetSharedWaiterCount(ex_resource_t *r) { return r ? r->waiters : 0; }
EXPORT void ExSetResourceOwnerPointer(ex_resource_t *r, u64 owner) { if (r) r->owner_ptr = owner; }
EXPORT void ExSetResourceOwnerPointerEx(ex_resource_t *r, u64 owner, u32 flags) { (void)flags; if (r) r->owner_ptr = owner; }
EXPORT void ExDisableResourceBoostLite(ex_resource_t *r) { (void)r; }
EXPORT u32 ExInitializeFastResource(ex_resource_t *r) { return ExInitializeResourceLite(r); }
EXPORT u32 ExDeleteFastResource(ex_resource_t *r) { (void)r; return 0; }
EXPORT u32 ExAcquireFastResourceExclusive(ex_resource_t *r, u32 flags) { (void)flags; return ExAcquireResourceExclusiveLite(r, 1); }
EXPORT u32 ExAcquireFastResourceShared(ex_resource_t *r, u32 flags) { (void)flags; return ExAcquireResourceSharedLite(r, 1); }
EXPORT void ExReleaseFastResourceExclusive(ex_resource_t *r) { ExReleaseResourceLite(r); }
EXPORT void ExReleaseFastResourceShared(ex_resource_t *r) { ExReleaseResourceLite(r); }
EXPORT u8 ExIsFastResourceHeld(ex_resource_t *r) { return r && r->owner != 0; }
EXPORT u8 ExIsFastResourceHeldExclusive(ex_resource_t *r) { return r && r->exclusive != 0; }
EXPORT u32 ExReinitializeFastResource(ex_resource_t *r) { return ExInitializeResourceLite(r); }
EXPORT u32 ExConvertFastResourceExclusiveToShared(ex_resource_t *r, u32 flags) { (void)flags; ExConvertExclusiveToSharedLite(r); return 0; }
EXPORT void ExDisownFastResource(ex_resource_t *r, void *wait) { (void)wait; if (r) { r->owner = 0; r->recursion = 0; r->exclusive = 0; if (r->shared) r->shared--; } }
EXPORT void ExReleaseDisownedFastResource(ex_resource_t *r, u32 flags) { (void)flags; if (r) { r->owner = 0; r->recursion = 0; } }
EXPORT void ExReleaseDisownedFastResourceExclusive(ex_resource_t *r, u32 flags) { ExReleaseDisownedFastResource(r, flags); }
EXPORT void ExReleaseDisownedFastResourceShared(ex_resource_t *r, u32 flags) { ExReleaseDisownedFastResource(r, flags); }
EXPORT u32 ExIsFastResourceContended(ex_resource_t *r) { return r && r->waiters != 0; }

/* ---------------- rundown protection ---------------- */
typedef struct { volatile i32 count; } ex_rundown_t;
EXPORT void ExInitializeRundownProtection(ex_rundown_t *r) { if (r) r->count = 0; }
EXPORT u8 ExAcquireRundownProtection(ex_rundown_t *r)
{
    i32 v;
    if (!r) return 0;
    do { v = __atomic_load_n(&r->count, __ATOMIC_ACQUIRE); if (v < 0) return 0; }
    while (!__atomic_compare_exchange_n(&r->count, &v, v + 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED));
    return 1;
}
EXPORT void ExReleaseRundownProtection(ex_rundown_t *r) { if (r) __atomic_sub_fetch(&r->count, 1, __ATOMIC_RELEASE); }
EXPORT void ExReInitializeRundownProtection(ex_rundown_t *r) { ExInitializeRundownProtection(r); }
EXPORT void ExRundownCompleted(ex_rundown_t *r) { if (r) __atomic_store_n(&r->count, -1, __ATOMIC_RELEASE); }
EXPORT void ExWaitForRundownProtectionRelease(ex_rundown_t *r) { while (r && __atomic_load_n(&r->count, __ATOMIC_ACQUIRE) != -1) __asm__ __volatile__("pause"); }
EXPORT u8 ExAcquireRundownProtectionEx(ex_rundown_t *r, u32 count)
{
    i32 v;
    if (!r || count == 0) return 0;
    do { v = __atomic_load_n(&r->count, __ATOMIC_ACQUIRE); if (v < 0) return 0; }
    while (!__atomic_compare_exchange_n(&r->count, &v, v + (i32)count, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED));
    return 1;
}
EXPORT void ExReleaseRundownProtectionEx(ex_rundown_t *r, u32 count) { if (r) __atomic_sub_fetch(&r->count, (i32)count, __ATOMIC_RELEASE); }
EXPORT void ExInitializeRundownProtectionCacheAware(void *r) { ExInitializeRundownProtection((ex_rundown_t *)r); }
EXPORT void ExInitializeRundownProtectionCacheAwareEx(void *r, u32 flags) { (void)flags; ExInitializeRundownProtection((ex_rundown_t *)r); }
EXPORT u8 ExAcquireRundownProtectionCacheAware(void *r) { return ExAcquireRundownProtection((ex_rundown_t *)r); }
EXPORT void ExReleaseRundownProtectionCacheAware(void *r) { ExReleaseRundownProtection((ex_rundown_t *)r); }
EXPORT u8 ExAcquireRundownProtectionCacheAwareEx(void *r, u32 flags) { (void)flags; return ExAcquireRundownProtection((ex_rundown_t *)r); }
EXPORT void ExReleaseRundownProtectionCacheAwareEx(void *r, u32 flags) { (void)flags; ExReleaseRundownProtection((ex_rundown_t *)r); }
EXPORT void ExReInitializeRundownProtectionCacheAware(void *r) { ExInitializeRundownProtection((ex_rundown_t *)r); }
EXPORT void ExRundownCompletedCacheAware(void *r) { ExRundownCompleted((ex_rundown_t *)r); }
EXPORT void ExWaitForRundownProtectionReleaseCacheAware(void *r) { ExWaitForRundownProtectionRelease((ex_rundown_t *)r); }
EXPORT u32 ExSizeOfRundownProtectionCacheAware(void) { return 8; }

/* ---------------- interlocked lists / SLIST ---------------- */
EXPORT u64 ExInterlockedAddUlong(u32 *addend, u32 increment, u32 *lock)
{
    u64 f; u32 old;
    (void)lock;
    f = ex_irq_save();
    old = *addend; *addend = old + increment;
    ex_irq_restore(f);
    return old;
}
EXPORT i64 ExInterlockedAddLargeInteger(i64 *addend, i64 increment, u32 *lock)
{
    u64 f; i64 old;
    (void)lock;
    f = ex_irq_save();
    old = *addend; *addend = old + increment;
    ex_irq_restore(f);
    return old;
}
EXPORT list_entry_t *ExInterlockedInsertHeadList(list_entry_t *head, list_entry_t *entry, u32 *lock)
{
    list_entry_t *old; (void)lock;
    old = (list_entry_t *)head->flink;
    entry->flink = (u64)old; entry->blink = (u64)head;
    old->blink = (u64)entry; head->flink = (u64)entry;
    return old;
}
EXPORT list_entry_t *ExInterlockedInsertTailList(list_entry_t *head, list_entry_t *entry, u32 *lock)
{
    list_entry_t *old; (void)lock;
    old = (list_entry_t *)head->blink;
    entry->flink = (u64)head; entry->blink = (u64)old;
    old->flink = (u64)entry; head->blink = (u64)entry;
    return old;
}
EXPORT list_entry_t *ExInterlockedRemoveHeadList(list_entry_t *head, u32 *lock)
{
    list_entry_t *first; (void)lock;
    first = (list_entry_t *)head->flink;
    if (first == head) return 0;
    ((list_entry_t *)first->flink)->blink = (u64)head;
    head->flink = first->flink;
    return first;
}
EXPORT list_entry_t *ExInterlockedPopEntryList(list_entry_t *head, u32 *lock) { return ExInterlockedRemoveHeadList(head, lock); }
EXPORT list_entry_t *ExInterlockedPushEntryList(list_entry_t *head, list_entry_t *entry, u32 *lock) { return ExInterlockedInsertHeadList(head, entry, lock); }

typedef struct { volatile u64 next; } ex_slist_t;
EXPORT u64 ExpInterlockedPopEntrySList(ex_slist_t *head)
{
    u64 old;
    if (!head) return 0;
    do { old = __atomic_load_n(&head->next, __ATOMIC_ACQUIRE); if (!old) return 0; }
    while (!__atomic_compare_exchange_n(&head->next, &old, *(u64 *)old, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED));
    return old;
}
EXPORT u64 ExpInterlockedPushEntrySList(ex_slist_t *head, u64 entry)
{
    u64 old;
    if (!head || !entry) return 0;
    do { old = __atomic_load_n(&head->next, __ATOMIC_ACQUIRE); *(u64 *)entry = old; }
    while (!__atomic_compare_exchange_n(&head->next, &old, entry, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED));
    return old;
}
EXPORT u64 ExpInterlockedFlushSList(ex_slist_t *head)
{
    if (!head) return 0;
    return __atomic_exchange_n(&head->next, 0, __ATOMIC_ACQUIRE);
}
EXPORT u16 ExQueryDepthSList(ex_slist_t *head)
{
    u64 p; u16 depth = 0;
    if (!head) return 0;
    p = __atomic_load_n(&head->next, __ATOMIC_ACQUIRE);
    while (p && depth < 0xffff) { depth++; p = *(u64 *)p; }
    return depth;
}

/* ---------------- lookaside (ported from ReactOS ntoskrnl/ex/lookas.c) ---------------- */
/* Real free-list semantics: entries are parked on a lock-free SList up to
 * Depth; extra frees go back to the Free() callback (FreeMisses++), and
 * allocations pop from the SList before calling Allocate() (AllocateMisses++).
 * ReactOS initializes Depth=4 / MaximumDepth=256 regardless of the parameter. */
static void *ex_la_default_alloc(u32 type, u64 size, u32 tag)
{
    (void)type; (void)tag;
    return kmalloc(size);
}
static void ex_la_default_free(void *p) { kfree(p); }

static void ex_la_init(nt10_lookaside_t *l, u64 alloc, u64 free, u32 type, u32 flags,
                       u64 size, u32 tag)
{
    if (!l) return;
    memset(l, 0, sizeof(*l));
    l->type = type | flags;
    l->tag = tag;
    l->size = (u32)size;
    l->depth = 4;
    l->maximum_depth = 256;
    l->allocate = alloc ? alloc : (u64)ex_la_default_alloc;
    l->free = free ? free : (u64)ex_la_default_free;
}

EXPORT void ExInitializeLookasideListEx(nt10_lookaside_t *l, u64 alloc, u64 free, u32 pool, u32 flags, u64 size, u32 tag, u16 depth)
{
    (void)depth; (void)pool;
    ex_la_init(l, alloc, free, 0, flags, size, tag);
}
EXPORT void ExInitializeNPagedLookasideList(nt10_lookaside_t *l, u64 alloc, u64 free, u32 flags, u64 size, u32 tag, u16 depth)
{
    (void)depth;
    ex_la_init(l, alloc, free, 0, flags, size, tag);
}
EXPORT void ExInitializePagedLookasideList(nt10_lookaside_t *l, u64 alloc, u64 free, u32 flags, u64 size, u32 tag, u16 depth)
{
    (void)depth;
    ex_la_init(l, alloc, free, 1, flags, size, tag);
}

static void ex_la_drain(nt10_lookaside_t *l)
{
    for (;;) {
        void *e = (void *)ExpInterlockedPopEntrySList((ex_slist_t *)&l->listhead);
        if (!e) break;
        ((void (*)(void *))l->free)(e);
    }
}

EXPORT void ExDeleteLookasideListEx(nt10_lookaside_t *l)
{
    if (!l) return;
    ex_la_drain(l);
}
EXPORT void ExDeleteNPagedLookasideList(nt10_lookaside_t *l) { ExDeleteLookasideListEx(l); }
EXPORT void ExDeletePagedLookasideList(nt10_lookaside_t *l) { ExDeleteLookasideListEx(l); }
EXPORT void ExFlushLookasideListEx(nt10_lookaside_t *l) { if (l) ex_la_drain(l); }

static void *ex_la_allocate(nt10_lookaside_t *l)
{
    void *e;
    if (!l) return 0;
    l->total_allocates++;
    e = (void *)ExpInterlockedPopEntrySList((ex_slist_t *)&l->listhead);
    if (!e) {
        l->allocate_misses++;
        e = ((void *(*)(u32, u64, u32))l->allocate)(l->type, l->size, l->tag);
    }
    return e;
}

static void ex_la_free(nt10_lookaside_t *l, void *entry)
{
    if (!l || !entry) return;
    l->total_frees++;
    if (ExQueryDepthSList((ex_slist_t *)&l->listhead) >= l->depth) {
        l->free_misses++;
        ((void (*)(void *))l->free)(entry);
    } else {
        ExpInterlockedPushEntrySList((ex_slist_t *)&l->listhead, (u64)entry);
    }
}

EXPORT void *ExAllocateFromLookasideListEx(nt10_lookaside_t *l) { return ex_la_allocate(l); }
EXPORT void ExFreeToLookasideListEx(nt10_lookaside_t *l, void *entry) { ex_la_free(l, entry); }
EXPORT void *ExAllocateFromNPagedLookasideList(nt10_lookaside_t *l) { return ex_la_allocate(l); }
EXPORT void ExFreeToNPagedLookasideList(nt10_lookaside_t *l, void *entry) { ex_la_free(l, entry); }
EXPORT void *ExAllocateFromPagedLookasideList(nt10_lookaside_t *l) { return ex_la_allocate(l); }
EXPORT void ExFreeToPagedLookasideList(nt10_lookaside_t *l, void *entry) { ex_la_free(l, entry); }

/* ---------------- timers / misc ---------------- */
EXPORT u64 ExAllocateTimer(u64 callback, u64 context, u32 attributes)
{
    u64 *t = (u64 *)kmalloc(32);
    (void)attributes;
    if (!t) return 0;
    t[0] = 0; t[1] = callback; t[2] = context; t[3] = 0;
    return (u64)t;
}
EXPORT u32 ExDeleteTimer(u64 timer, u8 cancel, u8 wait, u64 arg)
{
    (void)cancel; (void)wait; (void)arg;
    if (timer) kfree((void *)timer);
    return 0;
}
EXPORT u8 ExSetTimer(u64 timer, i64 due, u64 period, u64 arg)
{
    (void)period; (void)arg;
    if (!timer) return 0;
    u8 old = (u8)((u64 *)timer)[0];
    ((u64 *)timer)[0] = (u64)due;
    return old;
}
EXPORT u8 ExCancelTimer(u64 timer, u64 arg)
{
    (void)arg;
    if (!timer) return 0;
    u8 old = (u8)((u64 *)timer)[0];
    ((u64 *)timer)[0] = 0;
    return old;
}
EXPORT u32 ExQueryTimerResolution(u32 *max, u32 *min, u32 *cur)
{
    if (max) *max = 156250; if (min) *min = 156250; if (cur) *cur = 156250;
    return 0;
}
EXPORT u32 ExSetTimerResolution(u32 desired, u8 set)
{
    (void)desired; (void)set;
    return 156250;
}
EXPORT u32 ExGetCurrentProcessorCpuUsage(u32 *usage)
{
    if (usage) *usage = 0;
    return 0;
}
EXPORT u32 ExGetCurrentProcessorCounts(u32 *idle, u32 *kernel, u32 *dpc)
{
    if (idle) *idle = 0; if (kernel) *kernel = 0; if (dpc) *dpc = 0;
    return 0;
}
EXPORT u32 ExUuidCreate(GUID *guid)
{
    static u32 counter = 0x4e543130u;
    u64 now = g_ticks;
    if (!guid) return STATUS_INVALID_PARAMETER;
    counter = counter * 1664525u + 1013904223u;
    guid->Data1 = counter ^ (u32)now;
    guid->Data2 = (USHORT)((now >> 8) ^ counter);
    guid->Data3 = (USHORT)((now >> 16) ^ 0x4e10);
    for (int i = 0; i < 8; i++) guid->Data4[i] = (BYTE)((counter >> (i * 4)) ^ (now >> (i * 3)));
    guid->Data3 = (USHORT)((guid->Data3 & 0x0fff) | 0x4000);
    guid->Data4[0] = (BYTE)((guid->Data4[0] & 0x3f) | 0x80);
    return 0;
}
EXPORT u32 ExRealTimeIsUniversal(void) { return 1; }
EXPORT u32 ExGetFirmwareType(void) { return 2; /* UEFI */ }
EXPORT u32 ExIsProcessorFeaturePresent(u32 feature)
{
    u32 eax = 0, ebx = 0, ecx = 0, edx = 0;
    (void)ebx;
    __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1));
    (void)eax;
    if (feature == 0) return 1; /* PF_FLOATING_POINT_PRECISION_ERRATA? report basic FPU */
    if (feature == 10) return (edx >> 26) & 1; /* SSE2 */
    if (feature == 6) return (edx >> 25) & 1;  /* SSE */
    if (feature == 12) return (edx >> 23) & 1; /* MMX */
    return 0;
}
EXPORT u32 ExVerifySuite(u32 suite) { return suite == 0x100; }
EXPORT u32 ExGetFirmwareEnvironmentVariable(const WCHAR *name, const GUID *vendor, void *buf, u32 len, u32 *ret)
{
    (void)name; (void)vendor; (void)buf; (void)len;
    if (ret) *ret = 0;
    return STATUS_NOT_SUPPORTED;
}
EXPORT u32 ExSetFirmwareEnvironmentVariable(const WCHAR *name, const GUID *vendor, void *buf, u32 len)
{
    (void)name; (void)vendor; (void)buf; (void)len;
    return STATUS_NOT_SUPPORTED;
}
EXPORT u32 ExEnumerateSystemFirmwareTables(u32 provider, u64 buf, u32 len)
{
    (void)provider; (void)buf; (void)len;
    return 0;
}
EXPORT u32 ExGetSystemFirmwareTable(u32 provider, u32 table_id, void *buf, u32 len)
{
    (void)provider; (void)table_id; (void)buf; (void)len;
    return 0;
}
EXPORT u32 ExQueryWnfStateData(u64 a1, u64 a2, u64 a3, u64 a4, u64 a5) { (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 ExSubscribeWnfStateChange(u64 a1, u64 a2, u64 a3, u64 a4) { (void)a1; (void)a2; (void)a3; (void)a4; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 ExUnsubscribeWnfStateChange(u64 a1) { (void)a1; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 ExCreateCallback(u64 *cb, u64 attrib, u64 a3, u64 a4) { (void)cb; (void)attrib; (void)a3; (void)a4; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 ExRegisterCallback(u64 cb, u64 routine, u64 context) { (void)cb; (void)routine; (void)context; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 ExUnregisterCallback(u64 cb) { (void)cb; return STATUS_NOT_IMPLEMENTED; }
