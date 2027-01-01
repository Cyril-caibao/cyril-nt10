/* reactos_port.h — minimal NT types/macros for selective ReactOS RTL ports.
 * Only the subset needed by reactos_rtl_tree.c / reactos_unwind.c.
 * The ported implementations keep their original ReactOS license headers. */
#ifndef NT10_REACTOS_PORT_H
#define NT10_REACTOS_PORT_H
#include "compat_abi.h"

/* Basic NT / ReactOS names not already provided by compat_abi.h */
typedef unsigned char UCHAR;
typedef signed char CHAR;
typedef unsigned long long ULONG64;
typedef unsigned long long DWORD64;
typedef long long LONG64;

#define NULL ((void *)0)
typedef void *PVOID;
typedef unsigned char *PBOOLEAN;
typedef unsigned char *PUCHAR;
typedef char *PCHAR;
typedef unsigned int *PULONG;
typedef int *PLONG;
#define NT10_EXPORT __declspec(dllexport)
#define VOID void
#define TRUE 1
#define FALSE 0
#define MAXULONG 0xffffffffu
#define MAXUSHORT 0xffffu
#define FIELD_OFFSET(type, field) ((u64)__builtin_offsetof(type, field))
#define CONTAINING_RECORD(address, type, field) \
    ((type *)((u8 *)(address) - FIELD_OFFSET(type, field)))
#define ASSERT(x) ((void)0)
#define UNIMPLEMENTED ((void)0)
#define IN
#define OUT
#define INOUT
#define OPTIONAL
#define NTAPI
#define FORCEINLINE static inline
#define C_ASSERT(expr) _Static_assert(expr, #expr)

/* LIST_ENTRY and list helpers (Windows x64 layout: 16 bytes) */
typedef struct _LIST_ENTRY {
    struct _LIST_ENTRY *Flink;
    struct _LIST_ENTRY *Blink;
} LIST_ENTRY, *PLIST_ENTRY;

static inline void InitializeListHead(PLIST_ENTRY Head) {
    Head->Flink = Head;
    Head->Blink = Head;
}
static inline u8 IsListEmpty(const LIST_ENTRY *Head) {
    return (u8)(Head->Flink == Head);
}
static inline void InsertTailList(PLIST_ENTRY Head, PLIST_ENTRY Entry) {
    PLIST_ENTRY Blink = Head->Blink;
    Entry->Flink = Head;
    Entry->Blink = Blink;
    Blink->Flink = Entry;
    Head->Blink = Entry;
}
static inline void InsertHeadList(PLIST_ENTRY Head, PLIST_ENTRY Entry) {
    PLIST_ENTRY Flink = Head->Flink;
    Entry->Flink = Flink;
    Entry->Blink = Head;
    Flink->Blink = Entry;
    Head->Flink = Entry;
}
static inline void RemoveEntryList(PLIST_ENTRY Entry) {
    PLIST_ENTRY Blink = Entry->Blink;
    PLIST_ENTRY Flink = Entry->Flink;
    Flink->Blink = Blink;
    Blink->Flink = Flink;
}

/* RTL splay / balanced links and generic table layouts (x64 ABI) */
typedef struct _RTL_SPLAY_LINKS {
    struct _RTL_SPLAY_LINKS *Parent;
    struct _RTL_SPLAY_LINKS *LeftChild;
    struct _RTL_SPLAY_LINKS *RightChild;
} RTL_SPLAY_LINKS, *PRTL_SPLAY_LINKS;

typedef struct _RTL_BALANCED_LINKS {
    struct _RTL_BALANCED_LINKS *Parent;
    struct _RTL_BALANCED_LINKS *LeftChild;
    struct _RTL_BALANCED_LINKS *RightChild;
    CHAR Balance;
    UCHAR Reserved[3];
} RTL_BALANCED_LINKS, *PRTL_BALANCED_LINKS;

typedef enum _TABLE_SEARCH_RESULT {
    TableEmptyTree,
    TableFoundNode,
    TableInsertAsLeft,
    TableInsertAsRight
} TABLE_SEARCH_RESULT, *PTABLE_SEARCH_RESULT;

typedef enum _RTL_GENERIC_COMPARE_RESULTS {
    GenericLessThan,
    GenericGreaterThan,
    GenericEqual
} RTL_GENERIC_COMPARE_RESULTS;

typedef struct _RTL_GENERIC_TABLE RTL_GENERIC_TABLE, *PRTL_GENERIC_TABLE;
typedef struct _RTL_AVL_TABLE RTL_AVL_TABLE, *PRTL_AVL_TABLE;

typedef RTL_GENERIC_COMPARE_RESULTS (*PRTL_GENERIC_COMPARE_ROUTINE)(
    PRTL_GENERIC_TABLE Table, void *FirstStruct, void *SecondStruct);
typedef void *(*PRTL_GENERIC_ALLOCATE_ROUTINE)(PRTL_GENERIC_TABLE Table, LONG ByteSize);
typedef void (*PRTL_GENERIC_FREE_ROUTINE)(PRTL_GENERIC_TABLE Table, void *Buffer);
typedef RTL_GENERIC_COMPARE_RESULTS (*PRTL_AVL_COMPARE_ROUTINE)(
    PRTL_AVL_TABLE Table, void *FirstStruct, void *SecondStruct);
typedef void *(*PRTL_AVL_ALLOCATE_ROUTINE)(PRTL_AVL_TABLE Table, ULONG ByteSize);
typedef void (*PRTL_AVL_FREE_ROUTINE)(PRTL_AVL_TABLE Table, void *Buffer);
typedef u8 (*PRTL_AVL_MATCH_FUNCTION)(PRTL_AVL_TABLE Table, void *UserData, void *MatchData);

struct _RTL_GENERIC_TABLE {
    PRTL_SPLAY_LINKS TableRoot;
    LIST_ENTRY InsertOrderList;
    PLIST_ENTRY OrderedPointer;
    ULONG WhichOrderedElement;
    ULONG NumberGenericTableElements;
    PRTL_GENERIC_COMPARE_ROUTINE CompareRoutine;
    PRTL_GENERIC_ALLOCATE_ROUTINE AllocateRoutine;
    PRTL_GENERIC_FREE_ROUTINE FreeRoutine;
    void *TableContext;
};

struct _RTL_AVL_TABLE {
    RTL_BALANCED_LINKS BalancedRoot;
    void *OrderedPointer;
    ULONG WhichOrderedElement;
    ULONG NumberGenericTableElements;
    ULONG DepthOfTree;
    PRTL_BALANCED_LINKS RestartKey;
    ULONG DeleteCount;
    PRTL_AVL_COMPARE_ROUTINE CompareRoutine;
    PRTL_AVL_ALLOCATE_ROUTINE AllocateRoutine;
    PRTL_AVL_FREE_ROUTINE FreeRoutine;
    void *TableContext;
};

/* Windows x64 RTL_BALANCED_NODE / RTL_RB_TREE ABI (low 2 bits of
 * ParentValue are reserved; bit 0 is Red, bit 1 Balance/unused). */
typedef struct _RTL_BALANCED_NODE {
    struct _RTL_BALANCED_NODE *Children[2];
    union {
        UCHAR Red : 1;
        UCHAR Balance : 2;
        ULONG_PTR ParentValue;
    } DUMMYUNIONNAME2;
} RTL_BALANCED_NODE, *PRTL_BALANCED_NODE;
#define RTL_BALANCED_NODE_RESERVED_PARENT_MASK 3
#define RTL_BALANCED_NODE_GET_PARENT_POINTER(Node) \
    ((PRTL_BALANCED_NODE)((Node)->DUMMYUNIONNAME2.ParentValue & ~(ULONG_PTR)RTL_BALANCED_NODE_RESERVED_PARENT_MASK))
typedef struct _RTL_RB_TREE {
    PRTL_BALANCED_NODE Root;
    PRTL_BALANCED_NODE Min;
} RTL_RB_TREE, *PRTL_RB_TREE;

/* RTL splay helper macros (Windows ndk/rtlfuncs.h semantics) */
#define RtlLeftChild(Links)  (((PRTL_SPLAY_LINKS)(Links))->LeftChild)
#define RtlRightChild(Links) (((PRTL_SPLAY_LINKS)(Links))->RightChild)
#define RtlParent(Links)     (((PRTL_SPLAY_LINKS)(Links))->Parent)
#define RtlIsRoot(Links)     (RtlParent(Links) == (PRTL_SPLAY_LINKS)(Links))
#define RtlIsLeftChild(Links) (RtlLeftChild(RtlParent(Links)) == (PRTL_SPLAY_LINKS)(Links))
#define RtlIsRightChild(Links) (RtlRightChild(RtlParent(Links)) == (PRTL_SPLAY_LINKS)(Links))
#define RtlInitializeSplayLinks(Links) do { \
    PRTL_SPLAY_LINKS _sl = (PRTL_SPLAY_LINKS)(Links); \
    _sl->Parent = _sl; _sl->LeftChild = 0; _sl->RightChild = 0; \
} while (0)
#define RtlInsertAsLeftChild(ParentLinks, ChildLinks) do { \
    PRTL_SPLAY_LINKS _sp = (PRTL_SPLAY_LINKS)(ParentLinks); \
    PRTL_SPLAY_LINKS _sc = (PRTL_SPLAY_LINKS)(ChildLinks); \
    _sp->LeftChild = _sc; _sc->Parent = _sp; \
} while (0)
#define RtlInsertAsRightChild(ParentLinks, ChildLinks) do { \
    PRTL_SPLAY_LINKS _sp = (PRTL_SPLAY_LINKS)(ParentLinks); \
    PRTL_SPLAY_LINKS _sc = (PRTL_SPLAY_LINKS)(ChildLinks); \
    _sp->RightChild = _sc; _sc->Parent = _sp; \
} while (0)

/* AVL helper macros (ReactOS rtlavl.h) */
#define RtlLeftChildAvl(x)       ((PRTL_BALANCED_LINKS)(RtlLeftChild(x)))
#define RtlRightChildAvl(x)      ((PRTL_BALANCED_LINKS)(RtlRightChild(x)))
#define RtlParentAvl(x)          ((PRTL_BALANCED_LINKS)(RtlParent(x)))
#define RtlRealPredecessorAvl(x) ((PRTL_BALANCED_LINKS)(RtlRealPredecessor((PRTL_SPLAY_LINKS)(x))))
#define RtlRealSuccessorAvl(x)   ((PRTL_BALANCED_LINKS)(RtlRealSuccessor((PRTL_SPLAY_LINKS)(x))))
#define RtlIsLeftChildAvl(x)     RtlIsLeftChild(x)
#define RtlIsRightChildAvl(x)    RtlIsRightChild(x)
#define RtlSetParentAvl(n,p)     do { (n)->Parent = (p); } while (0)
#define RtlInsertAsLeftChildAvl  RtlInsertAsLeftChild
#define RtlInsertAsRightChildAvl RtlInsertAsRightChild
#define MI_ASSERT(x)
static inline void RtlSetParent(PRTL_BALANCED_LINKS Node, PRTL_BALANCED_LINKS Parent) {
    Node->Parent = Parent;
}
static inline void RtlSetBalance(PRTL_BALANCED_LINKS Node, CHAR Balance) {
    Node->Balance = Balance;
}
static inline CHAR RtlBalance(PRTL_BALANCED_LINKS Node) {
    return Node->Balance;
}
static inline RTL_GENERIC_COMPARE_RESULTS RtlpAvlCompareRoutine(
    PRTL_AVL_TABLE Table, void *Buffer, void *UserData) {
    return Table->CompareRoutine(Table, Buffer, UserData);
}
static inline void RtlpCopyAvlNodeData(PRTL_BALANCED_LINKS Node1, PRTL_BALANCED_LINKS Node2) {
    *Node1 = *Node2;
}

extern void *RtlZeroMemory(void *dst, u64 len);
extern NT10_EXPORT PRTL_SPLAY_LINKS RtlDelete(PRTL_SPLAY_LINKS Links);
extern NT10_EXPORT VOID RtlDeleteNoSplay(PRTL_SPLAY_LINKS Links, PRTL_SPLAY_LINKS *Root);
extern NT10_EXPORT PRTL_SPLAY_LINKS RtlRealPredecessor(PRTL_SPLAY_LINKS Links);
extern NT10_EXPORT PRTL_SPLAY_LINKS RtlRealSuccessor(PRTL_SPLAY_LINKS Links);
extern NT10_EXPORT PRTL_SPLAY_LINKS RtlSplay(PRTL_SPLAY_LINKS Links);
extern NT10_EXPORT PRTL_SPLAY_LINKS RtlSubtreePredecessor(PRTL_SPLAY_LINKS Links);
extern NT10_EXPORT PRTL_SPLAY_LINKS RtlSubtreeSuccessor(PRTL_SPLAY_LINKS Links);
extern void RtlCopyMemory(void *dst, const void *src, u64 len);

#endif
