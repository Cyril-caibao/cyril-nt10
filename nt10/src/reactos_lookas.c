/*
 * reactos_lookas.c — Lookaside list implementation adapted from ReactOS
 * ntoskrnl/ex/lookas.c to NT10 (single active CPU, lock-free shared cache).
 */
#include "nt10.h"
#include "compat_abi.h"
#include "reactos_lookas.h"

#define EXPORT __declspec(dllexport)
static void la_flush(NT10_LOOKASIDE *l);

static inline u64 la_irq_save(void)
{
    u64 f;
    __asm__ __volatile__("pushfq; popq %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void la_irq_restore(u64 f)
{
    __asm__ __volatile__("pushq %0; popfq" :: "r"(f) : "memory");
}

static void *la_pop(NT10_LOOKASIDE *l)
{
    volatile u64 *head = (volatile u64 *)&l->ListHead[0];
    u64 old = __atomic_load_n(head, __ATOMIC_ACQUIRE);
    while (old) {
        u64 next = *(u64 *)old;
        if (__atomic_compare_exchange_n(head, &old, next, 0,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
            return (void *)old;
    }
    return NULL;
}
static void la_push(NT10_LOOKASIDE *l, void *entry)
{
    volatile u64 *head = (volatile u64 *)&l->ListHead[0];
    u64 old = __atomic_load_n(head, __ATOMIC_RELAXED);
    do {
        *(u64 *)entry = old;
    } while (!__atomic_compare_exchange_n(head, &old, (u64)entry, 0,
                                          __ATOMIC_RELEASE, __ATOMIC_RELAXED));
}
static u32 la_depth(NT10_LOOKASIDE *l)
{
    u64 p = __atomic_load_n(&l->ListHead[0], __ATOMIC_ACQUIRE);
    u32 depth = 0;
    while (p && depth < 0xffffu) { depth++; p = *(u64 *)p; }
    return depth;
}
static void *la_default_alloc(u32 pool, u64 size, u32 tag, void *ctx)
{
    (void)pool; (void)tag; (void)ctx;
    return kmalloc(size);
}
static void la_default_free(void *entry, void *ctx)
{
    (void)ctx;
    kfree(entry);
}
static void *la_call_alloc(NT10_LOOKASIDE *l)
{
    if (!l->Allocate) return la_default_alloc(l->Type, l->Size, l->Tag, l);
    if (l->Future[0] == 1) {
        typedef void *(*alloc_ex_t)(u32, u64, u32, void *);
        return ((alloc_ex_t)l->Allocate)(l->Type, l->Size, l->Tag, l);
    } else {
        typedef void *(*alloc_t)(u32, u64, u32);
        return ((alloc_t)l->Allocate)(l->Type, l->Size, l->Tag);
    }
}
static void la_call_free(NT10_LOOKASIDE *l, void *entry)
{
    if (!l->Free) { la_default_free(entry, l); return; }
    if (l->Future[0] == 1) {
        typedef void (*free_ex_t)(void *, void *);
        ((free_ex_t)l->Free)(entry, l);
    } else {
        typedef void (*free_t)(void *);
        ((free_t)l->Free)(entry);
    }
}

static void la_init_common(NT10_LOOKASIDE *l, void *alloc, void *free,
                           u32 pool, u32 flags, u64 size, u32 tag, u16 depth,
                           u32 kind)
{
    if (!l) return;
    memset(l, 0, sizeof(*l));
    l->Depth = depth ? (depth > 256 ? 256 : depth) : 4;
    l->MaximumDepth = 256;
    l->Type = pool | (kind == 1 ? 0 : flags);
    l->Tag = tag;
    l->Size = (u32)size;
    l->Allocate = alloc;
    l->Free = free;
    l->Future[0] = kind;
}

EXPORT void ExInitializeLookasideListEx(NT10_LOOKASIDE *l, u64 alloc, u64 free,
                                        u32 pool, u32 flags, u64 size, u32 tag,
                                        u16 depth)
{
    la_init_common(l, (void *)alloc, (void *)free, pool, flags, size, tag,
                   depth, 1);
}
static void la_flush(NT10_LOOKASIDE *l)
{
    void *e;
    if (!l) return;
    while ((e = la_pop(l)) != NULL) la_call_free(l, e);
}
EXPORT void ExDeleteLookasideListEx(NT10_LOOKASIDE *l) { la_flush(l); }
EXPORT void ExFlushLookasideListEx(NT10_LOOKASIDE *l) { la_flush(l); }
EXPORT void ExInitializeNPagedLookasideList(NT10_LOOKASIDE *l, u64 alloc, u64 free,
                                            u32 flags, u64 size, u32 tag, u16 depth)
{
    la_init_common(l, (void *)alloc, (void *)free, 0 /* NonPagedPool */, flags,
                   size, tag, depth, 0);
}
EXPORT void ExDeleteNPagedLookasideList(NT10_LOOKASIDE *l) { la_flush(l); }
EXPORT void ExInitializePagedLookasideList(NT10_LOOKASIDE *l, u64 alloc, u64 free,
                                           u32 flags, u64 size, u32 tag, u16 depth)
{
    la_init_common(l, (void *)alloc, (void *)free, 1 /* PagedPool */, flags,
                   size, tag, depth, 0);
}
EXPORT void ExDeletePagedLookasideList(NT10_LOOKASIDE *l) { la_flush(l); }

static void *la_allocate(NT10_LOOKASIDE *l)
{
    u64 flags;
    void *e;
    if (!l) return NULL;
    flags = la_irq_save();
    l->TotalAllocates++;
    e = la_pop(l);
    if (!e) {
        l->AllocateMisses++;
    }
    la_irq_restore(flags);
    if (!e) e = la_call_alloc(l);
    return e;
}
static void la_free(NT10_LOOKASIDE *l, void *entry)
{
    u64 flags;
    u32 depth;
    if (!l || !entry) return;
    flags = la_irq_save();
    l->TotalFrees++;
    depth = la_depth(l);
    if (depth >= l->Depth) {
        l->FreeMisses++;
        la_irq_restore(flags);
        la_call_free(l, entry);
        return;
    }
    la_push(l, entry);
    la_irq_restore(flags);
}

EXPORT void *ExAllocateFromLookasideListEx(NT10_LOOKASIDE *l) { return la_allocate(l); }
EXPORT void ExFreeToLookasideListEx(NT10_LOOKASIDE *l, void *entry) { la_free(l, entry); }
EXPORT void *ExAllocateFromNPagedLookasideList(NT10_LOOKASIDE *l) { return la_allocate(l); }
EXPORT void ExFreeToNPagedLookasideList(NT10_LOOKASIDE *l, void *entry) { la_free(l, entry); }
EXPORT void *ExAllocateFromPagedLookasideList(NT10_LOOKASIDE *l) { return la_allocate(l); }
EXPORT void ExFreeToPagedLookasideList(NT10_LOOKASIDE *l, void *entry) { la_free(l, entry); }

/* Introspection for NT10 selftests / diagnostics */
EXPORT u32 Nt10LookasideDepth(NT10_LOOKASIDE *l) { return l ? la_depth(l) : 0; }
EXPORT u32 Nt10LookasideMaxDepth(NT10_LOOKASIDE *l) { return l ? l->Depth : 0; }
