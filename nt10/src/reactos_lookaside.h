/* reactos_lookaside.h — GENERAL_LOOKASIDE-compatible lookaside list state
 * for the selective ReactOS port of ntoskrnl/ex/lookas.c semantics.
 * Layout keeps the Windows x64 GENERAL_LOOKASIDE fields we actually use:
 * SList head, Depth/MaximumDepth, statistics, Type/Tag/Size, Allocate/Free. */
#ifndef NT10_REACTOS_LOOKASIDE_H
#define NT10_REACTOS_LOOKASIDE_H
#include "reactos_port.h"

typedef struct { volatile u64 next; } nt10_slist_head_t;

typedef struct _NT10_LOOKASIDE {
    nt10_slist_head_t listhead;   /* SList of parked entries (LIFO) */
    u16 depth;                    /* current free-list cap (ReactOS init: 4) */
    u16 maximum_depth;            /* maximum cap (ReactOS init: 256) */
    u32 total_allocates;
    u32 allocate_misses;          /* = AllocateHits twin in union terms */
    u32 total_frees;
    u32 free_misses;              /* = FreeHits twin in union terms */
    u32 type;
    u32 tag;
    u32 size;
    u32 reserved0;
    u64 allocate;                 /* PVOID (*)(u32 Type, u64 Size, u32 Tag) */
    u64 free;                     /* void (*)(void *Entry) */
    u64 list_entry[2];            /* LIST_ENTRY for owning-global-list */
    u32 last_total_allocates;
    u32 last_allocate_misses;
    u32 future[2];
} nt10_lookaside_t;

extern void ExInitializeLookasideListEx(nt10_lookaside_t *l, u64 alloc, u64 free,
                                        u32 pool, u32 flags, u64 size, u32 tag, u16 depth);
extern void ExDeleteLookasideListEx(nt10_lookaside_t *l);
extern void ExFlushLookasideListEx(nt10_lookaside_t *l);
extern void ExInitializeNPagedLookasideList(nt10_lookaside_t *l, u64 alloc, u64 free,
                                            u32 flags, u64 size, u32 tag, u16 depth);
extern void ExDeleteNPagedLookasideList(nt10_lookaside_t *l);
extern void ExInitializePagedLookasideList(nt10_lookaside_t *l, u64 alloc, u64 free,
                                           u32 flags, u64 size, u32 tag, u16 depth);
extern void ExDeletePagedLookasideList(nt10_lookaside_t *l);
extern void *ExAllocateFromLookasideListEx(nt10_lookaside_t *l);
extern void ExFreeToLookasideListEx(nt10_lookaside_t *l, void *entry);
extern void *ExAllocateFromNPagedLookasideList(nt10_lookaside_t *l);
extern void ExFreeToNPagedLookasideList(nt10_lookaside_t *l, void *entry);
extern void *ExAllocateFromPagedLookasideList(nt10_lookaside_t *l);
extern void ExFreeToPagedLookasideList(nt10_lookaside_t *l, void *entry);
#endif
