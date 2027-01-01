/*
 * reactos_dynfntbl.c — dynamic function table support for NT10 AMD64 unwind.
 * Adapted from ReactOS sdk/lib/rtl/amd64/dynfntbl.c (MIT,
 * Copyright 2022-2025 Timo Kreuzer <timo.kreuzer@reactos.org>).
 * NT10 adaptations: kmalloc/kfree, private spinlock, no SEH around lookup.
 */
#include "reactos_unwind.h"

#define TAG_RTLDYNFNTBL 0x4c464e44u /* 'DNF L' */

typedef PRUNTIME_FUNCTION (*PGET_RUNTIME_FUNCTION_CALLBACK)(u64 ControlPc, void *Context);

typedef enum _FUNCTION_TABLE_TYPE {
    RF_SORTED = 0x0,
    RF_UNSORTED = 0x1,
    RF_CALLBACK = 0x2,
    RF_KERNEL_DYNAMIC = 0x3,
} FUNCTION_TABLE_TYPE;

typedef struct _DYNAMIC_FUNCTION_TABLE {
    LIST_ENTRY ListEntry;
    PRUNTIME_FUNCTION FunctionTable;
    u64 TimeStamp;
    u64 MinimumAddress;
    u64 MaximumAddress;
    u64 BaseAddress;
    PGET_RUNTIME_FUNCTION_CALLBACK Callback;
    void *Context;
    WCHAR *OutOfProcessCallbackDll;
    FUNCTION_TABLE_TYPE Type;
    u32 EntryCount;
} DYNAMIC_FUNCTION_TABLE, *PDYNAMIC_FUNCTION_TABLE;

static volatile u32 g_rx_dyn_tbl_lock;
static LIST_ENTRY g_rx_dyn_tbl_list = { &g_rx_dyn_tbl_list, &g_rx_dyn_tbl_list };

static void rx_dyn_lock(void)
{
    while (__atomic_exchange_n(&g_rx_dyn_tbl_lock, 1, __ATOMIC_ACQUIRE))
        __asm__ __volatile__("pause");
}
static void rx_dyn_unlock(void)
{
    __atomic_store_n(&g_rx_dyn_tbl_lock, 0, __ATOMIC_RELEASE);
}

PLIST_ENTRY NTAPI
RtlGetFunctionTableListHead(void)
{
    return &g_rx_dyn_tbl_list;
}

BOOLEAN NTAPI
RtlAddFunctionTable(PRUNTIME_FUNCTION FunctionTable, u32 EntryCount, u64 BaseAddress)
{
    PDYNAMIC_FUNCTION_TABLE dt;
    u32 i;
    if (!FunctionTable || !EntryCount) return FALSE;
    dt = (PDYNAMIC_FUNCTION_TABLE)kmalloc(sizeof(*dt));
    if (!dt) return FALSE;
    memset(dt, 0, sizeof(*dt));
    dt->FunctionTable = FunctionTable;
    dt->EntryCount = EntryCount;
    dt->BaseAddress = BaseAddress;
    dt->Type = RF_UNSORTED;
    dt->MinimumAddress = ~(u64)0;
    dt->MaximumAddress = 0;
    for (i = 0; i < EntryCount; i++) {
        if (FunctionTable[i].BeginAddress < dt->MinimumAddress)
            dt->MinimumAddress = FunctionTable[i].BeginAddress;
        if (FunctionTable[i].EndAddress > dt->MaximumAddress)
            dt->MaximumAddress = FunctionTable[i].EndAddress;
    }
    dt->MinimumAddress += BaseAddress;
    dt->MaximumAddress += BaseAddress;
    rx_dyn_lock();
    InsertTailList(&g_rx_dyn_tbl_list, &dt->ListEntry);
    rx_dyn_unlock();
    return TRUE;
}

BOOLEAN NTAPI
RtlInstallFunctionTableCallback(u64 TableIdentifier, u64 BaseAddress, u32 Length,
                                void *Callback, void *Context,
                                const WCHAR *OutOfProcessCallbackDll)
{
    PDYNAMIC_FUNCTION_TABLE dt;
    u32 slen = 0, i;
    if ((TableIdentifier & 3) != 3 || !Callback) return FALSE;
    { PGET_RUNTIME_FUNCTION_CALLBACK cb = (PGET_RUNTIME_FUNCTION_CALLBACK)Callback; (void)cb; }
    if (OutOfProcessCallbackDll) { while (OutOfProcessCallbackDll[slen]) slen++; slen++; }
    dt = (PDYNAMIC_FUNCTION_TABLE)kmalloc(sizeof(*dt) + (u64)slen * sizeof(WCHAR));
    if (!dt) return FALSE;
    memset(dt, 0, sizeof(*dt));
    dt->FunctionTable = (PRUNTIME_FUNCTION)TableIdentifier;
    dt->BaseAddress = BaseAddress;
    dt->Callback = (PGET_RUNTIME_FUNCTION_CALLBACK)Callback;
    dt->Context = Context;
    dt->Type = RF_CALLBACK;
    dt->MinimumAddress = BaseAddress;
    dt->MaximumAddress = BaseAddress + (u64)Length;
    if (slen) {
        dt->OutOfProcessCallbackDll = (WCHAR *)(dt + 1);
        for (i = 0; i < slen; i++) dt->OutOfProcessCallbackDll[i] = OutOfProcessCallbackDll[i];
    }
    rx_dyn_lock();
    InsertTailList(&g_rx_dyn_tbl_list, &dt->ListEntry);
    rx_dyn_unlock();
    return TRUE;
}

BOOLEAN NTAPI
RtlDeleteFunctionTable(PRUNTIME_FUNCTION FunctionTable)
{
    PLIST_ENTRY link;
    PDYNAMIC_FUNCTION_TABLE dt, victim = NULL;
    rx_dyn_lock();
    for (link = g_rx_dyn_tbl_list.Flink; link != &g_rx_dyn_tbl_list; link = link->Flink) {
        dt = (PDYNAMIC_FUNCTION_TABLE)((u8 *)link - FIELD_OFFSET(DYNAMIC_FUNCTION_TABLE, ListEntry));
        if (dt->FunctionTable == FunctionTable) {
            RemoveEntryList(&dt->ListEntry);
            victim = dt;
            break;
        }
    }
    rx_dyn_unlock();
    if (victim) { kfree(victim); return TRUE; }
    return FALSE;
}

PRUNTIME_FUNCTION NTAPI
RtlpLookupDynamicFunctionEntry(u64 ControlPc, u64 *ImageBase, PUNWIND_HISTORY_TABLE HistoryTable)
{
    PLIST_ENTRY link;
    PDYNAMIC_FUNCTION_TABLE dt;
    PRUNTIME_FUNCTION table, found = NULL;
    PGET_RUNTIME_FUNCTION_CALLBACK callback;
    u64 off;
    u32 i;
    (void)HistoryTable;
    if (!ImageBase) return NULL;
    rx_dyn_lock();
    for (link = g_rx_dyn_tbl_list.Flink; link != &g_rx_dyn_tbl_list; link = link->Flink) {
        dt = (PDYNAMIC_FUNCTION_TABLE)((u8 *)link - FIELD_OFFSET(DYNAMIC_FUNCTION_TABLE, ListEntry));
        if (ControlPc < dt->MinimumAddress || ControlPc >= dt->MaximumAddress) continue;
        callback = dt->Callback;
        if (callback) {
            *ImageBase = dt->BaseAddress;
            rx_dyn_unlock();
            return callback(ControlPc, dt->Context);
        }
        table = dt->FunctionTable;
        off = ControlPc - dt->BaseAddress;
        for (i = 0; i < dt->EntryCount; i++) {
            if (off >= table[i].BeginAddress && off < table[i].EndAddress) {
                found = &table[i];
                *ImageBase = dt->BaseAddress;
                goto out;
            }
        }
    }
out:
    rx_dyn_unlock();
    return found;
}
