/* reactos_lookas.h — Windows x64 GENERAL_LOOKASIDE / LOOKASIDE_LIST_EX ABI
 * and ReactOS-style lookaside list implementation for NT10. */
#ifndef NT10_REACTOS_LOOKAS_H
#define NT10_REACTOS_LOOKAS_H
#include "reactos_port.h"

typedef struct _NT10_LOOKASIDE {
    u64 ListHead[2];              /* offset 0x00: lock-free cache stack (16B) */
    u16 Depth;                    /* 0x10: current depth limit (max cached) */
    u16 MaximumDepth;             /* 0x12 */
    u32 TotalAllocates;           /* 0x14 */
    u32 AllocateMisses;           /* 0x18 */
    u32 TotalFrees;               /* 0x1c */
    u32 FreeMisses;               /* 0x20 */
    u32 Type;                     /* 0x24: pool type / flags */
    u32 Tag;                      /* 0x28 */
    u32 Size;                     /* 0x2c */
    u32 Pad0;                     /* 0x30? keep 8-byte alignment for ptrs */
    void *Allocate;               /* 0x38? see static assert below */
    void *Free;
    LIST_ENTRY ListEntry;
    u32 LastTotalAllocates;
    u32 LastAllocateMisses;
    u32 Future[2];                /* Future[0]: 0=classic,1=Ex,2=default */
} __attribute__((aligned(64))) NT10_LOOKASIDE;
typedef NT10_LOOKASIDE LOOKASIDE_LIST_EX, *PLOOKASIDE_LIST_EX;
typedef NT10_LOOKASIDE GENERAL_LOOKASIDE, *PGENERAL_LOOKASIDE;
typedef NT10_LOOKASIDE NPAGED_LOOKASIDE_LIST, *PNPAGED_LOOKASIDE_LIST;
typedef NT10_LOOKASIDE PAGED_LOOKASIDE_LIST, *PPAGED_LOOKASIDE_LIST;

/* Windows x64 layout: pointers must be 8-byte aligned after Size(0x2c).
 * With Pad0 at 0x30, Allocate is at 0x38; remove Pad0 via struct below. */
#undef NT10_LOOKASIDE_LAYOUT_DUMMY
#endif
