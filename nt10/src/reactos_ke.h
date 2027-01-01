/* reactos_ke.h — KDPC / KTIMER x64 ABI layouts for the selective
 * ReactOS Ke DPC/timer queue port. */
#ifndef NT10_REACTOS_KE_H
#define NT10_REACTOS_KE_H
#include "reactos_port.h"

typedef struct _KDPC {
    u8 Type;
    u8 Importance;
    u16 Number;
    LIST_ENTRY DpcListEntry;
    void *DeferredRoutine;
    void *DeferredContext;
    void *SystemArgument1;
    void *SystemArgument2;
    void *DpcData;
} KDPC, *PKDPC;
_Static_assert(sizeof(KDPC) == 0x40, "KDPC x64 layout");

typedef struct _KTIMER {
    u8 Header[0x18];
    u64 DueTime;
    LIST_ENTRY TimerListEntry;
    KDPC *Dpc;
    u32 Processor;
    u32 Period;
} KTIMER, *PKTIMER;
_Static_assert(sizeof(KTIMER) == 0x40, "KTIMER x64 layout");

extern __declspec(dllexport) void KeInitializeDpc(KDPC *d, void *routine, void *context);
extern __declspec(dllexport) void KeInitializeTimer(KTIMER *t);
extern __declspec(dllexport) void KeInitializeTimerEx(KTIMER *t, u32 type);
extern __declspec(dllexport) u8 KeSetTimer(KTIMER *t, i64 due, KDPC *dpc);
extern __declspec(dllexport) u8 KeSetTimerEx(KTIMER *t, i64 due, u32 period, KDPC *dpc);
extern __declspec(dllexport) u8 KeCancelTimer(KTIMER *t);
extern __declspec(dllexport) u32 KeReadStateTimer(KTIMER *t);
extern __declspec(dllexport) u8 KeInsertQueueDpc(KDPC *d, u64 a1, u64 a2);
extern __declspec(dllexport) u8 KeRemoveQueueDpc(KDPC *d);
extern __declspec(dllexport) void KeFlushQueuedDpcs(void);
extern void reactos_ke_tick(void);
extern u32 reactos_ke_timer_count(void);
extern u32 reactos_ke_dpc_queued_count(void);
extern u32 reactos_ke_dpc_exec_count(void);

#endif
