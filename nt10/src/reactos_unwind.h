/* reactos_unwind.h — x64 CONTEXT / RUNTIME_FUNCTION types for the
 * selective ReactOS AMD64 unwind port (see docs/NOTICE_REACTOS_PORT.md). */
#ifndef NT10_REACTOS_UNWIND_H
#define NT10_REACTOS_UNWIND_H
#include "reactos_port.h"

typedef u64 DWORD64;
typedef DWORD64 *PDWORD64;
typedef u64 *PULONG64;
typedef u32 *PULONG;
typedef struct _M128A {
    u64 Low;
    i64 High;
} M128A, *PM128A;

typedef struct __declspec(align(16)) _CONTEXT {
    u64 P1Home, P2Home, P3Home, P4Home, P5Home, P6Home;
    u32 ContextFlags;
    u32 MxCsr;
    u16 SegCs, SegDs, SegEs, SegFs, SegGs, SegSs;
    u32 EFlags;
    u64 Dr0, Dr1, Dr2, Dr3, Dr6, Dr7;
    u64 Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi;
    u64 R8, R9, R10, R11, R12, R13, R14, R15;
    u64 Rip;
    union {
        u8 FltSave[512];
        struct {
            M128A Header[2];
            M128A Legacy[8];
            M128A Xmm0, Xmm1, Xmm2, Xmm3, Xmm4, Xmm5, Xmm6, Xmm7;
            M128A Xmm8, Xmm9, Xmm10, Xmm11, Xmm12, Xmm13, Xmm14, Xmm15;
            M128A Reserved4[6];
        } Xmm;
    } U;
    M128A VectorRegister[26];
    u64 VectorControl;
    u64 DebugControl;
    u64 LastBranchToRip;
    u64 LastBranchFromRip;
    u64 LastExceptionToRip;
    u64 LastExceptionFromRip;
} CONTEXT, *PCONTEXT;

_Static_assert(sizeof(CONTEXT) == 0x4d0, "CONTEXT must match Windows x64 ABI layout");

typedef struct _KNONVOLATILE_CONTEXT_POINTERS {
    union {
        PM128A FloatingContext[16];
        PM128A Xmm0, Xmm1, Xmm2, Xmm3, Xmm4, Xmm5, Xmm6, Xmm7;
    } F;
    union {
        u64 *IntegerContext[16];
    } I;
} KNONVOLATILE_CONTEXT_POINTERS, *PKNONVOLATILE_CONTEXT_POINTERS;

#define UNW_FLAG_NHANDLER 0x0
#define UNW_FLAG_EHANDLER 0x1
#define UNW_FLAG_UHANDLER 0x2
#define UNW_FLAG_CHAININFO 0x4
#define UNW_FLAG_NO_EPILOGUE 0x80000000UL

typedef struct _RUNTIME_FUNCTION {
    u32 BeginAddress;
    u32 EndAddress;
    u32 UnwindData;
} RUNTIME_FUNCTION, *PRUNTIME_FUNCTION;

#define UNWIND_HISTORY_TABLE_SIZE 12
typedef struct _UNWIND_HISTORY_TABLE_ENTRY {
    u64 ImageBase;
    PRUNTIME_FUNCTION FunctionEntry;
} UNWIND_HISTORY_TABLE_ENTRY;

typedef struct _UNWIND_HISTORY_TABLE {
    u32 Count;
    u8 LocalHint;
    u8 GlobalHint;
    u8 Search;
    u8 Once;
    u64 LowAddress;
    u64 HighAddress;
    UNWIND_HISTORY_TABLE_ENTRY Entry[UNWIND_HISTORY_TABLE_SIZE];
} UNWIND_HISTORY_TABLE, *PUNWIND_HISTORY_TABLE;

typedef i32 (*PEXCEPTION_ROUTINE)(void *ExceptionRecord, void *EstablisherFrame,
                                  CONTEXT *ContextRecord, void *DispatcherContext);

typedef struct _DISPATCHER_CONTEXT {
    u64 ControlPc;
    u64 ImageBase;
    PRUNTIME_FUNCTION FunctionEntry;
    u64 EstablisherFrame;
    u64 TargetIp;
    void *ContextRecord;
    void *LanguageHandler;
    void *HandlerData;
    PUNWIND_HISTORY_TABLE HistoryTable;
    u32 ScopeIndex;
    u32 Fill0;
} DISPATCHER_CONTEXT, *PDISPATCHER_CONTEXT;

extern __declspec(dllexport) PRUNTIME_FUNCTION RtlLookupFunctionEntry(u64 ControlPc, u64 *ImageBase, PUNWIND_HISTORY_TABLE HistoryTable);
extern __declspec(dllexport) PEXCEPTION_ROUTINE RtlVirtualUnwind(u32 HandlerType, u64 ImageBase, u64 ControlPc,
    PRUNTIME_FUNCTION FunctionEntry, CONTEXT *Context, void **HandlerData,
    u64 *EstablisherFrame, KNONVOLATILE_CONTEXT_POINTERS *ContextPointers);
extern __declspec(dllexport) u32 RtlWalkFrameChain(void **Callers, u32 Count, u32 Flags);
extern __declspec(dllexport) void RtlCaptureContext(CONTEXT *Context);

#endif
