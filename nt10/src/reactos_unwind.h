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
    CONTEXT *ContextRecord;
    void *LanguageHandler;
    void *HandlerData;
    PUNWIND_HISTORY_TABLE HistoryTable;
    u32 ScopeIndex;
    u32 Fill0;
} DISPATCHER_CONTEXT, *PDISPATCHER_CONTEXT;

#define UNW_FLAG_EHANDLER_VAL UNW_FLAG_EHANDLER
#ifndef EXCEPTION_MAXIMUM_PARAMETERS
#define EXCEPTION_MAXIMUM_PARAMETERS 15
#endif
#define EXCEPTION_NONCONTINUABLE  0x01u
#define EXCEPTION_UNWINDING       0x02u
#define EXCEPTION_EXIT_UNWIND     0x04u
#define EXCEPTION_STACK_INVALID   0x08u
#define EXCEPTION_NESTED_CALL     0x10u
#define EXCEPTION_TARGET_UNWIND   0x20u
#define EXCEPTION_COLLIDED_UNWIND 0x40u
#define EXCEPTION_UNWIND (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND | \
                          EXCEPTION_TARGET_UNWIND | EXCEPTION_COLLIDED_UNWIND)
#define IS_UNWINDING(Flag) (((Flag) & EXCEPTION_UNWIND) != 0)

#ifndef STATUS_ACCESS_VIOLATION
#define STATUS_ACCESS_VIOLATION      0xC0000005u
#define STATUS_IN_PAGE_ERROR         0xC0000006u
#define STATUS_ILLEGAL_INSTRUCTION   0xC000001Du
#define STATUS_NONCONTINUABLE_EXCEPTION 0xC0000025u
#define STATUS_INVALID_DISPOSITION   0xC0000026u
#define STATUS_UNWIND                0xC0000027u
#define STATUS_BAD_STACK             0xC0000028u
#define STATUS_ARRAY_BOUNDS_EXCEEDED 0xC000008Cu
#define STATUS_INTEGER_DIVIDE_BY_ZERO 0xC0000094u
#define STATUS_PRIVILEGED_INSTRUCTION 0xC0000096u
#define STATUS_STACK_OVERFLOW        0xC00000FDu
#define STATUS_BAD_FUNCTION_TABLE    0xC00000FFu
#define STATUS_DATATYPE_MISALIGNMENT 0x80000002u
#define STATUS_BREAKPOINT            0x80000003u
#define STATUS_SINGLE_STEP           0x80000004u
#define STATUS_LONGJUMP              0x80000026u
#define STATUS_UNWIND_CONSOLIDATE    0x80000029u
#define STATUS_ASSERTION_FAILURE     0xC0000420u
#endif

typedef struct _EXCEPTION_RECORD {
    i32 ExceptionCode;
    u32 ExceptionFlags;
    struct _EXCEPTION_RECORD *ExceptionRecord;
    void *ExceptionAddress;
    u32 NumberParameters;
    u32 _pad;
    u64 ExceptionInformation[EXCEPTION_MAXIMUM_PARAMETERS];
} EXCEPTION_RECORD, *PEXCEPTION_RECORD;

typedef struct _EXCEPTION_POINTERS {
    PEXCEPTION_RECORD ExceptionRecord;
    CONTEXT *ContextRecord;
} EXCEPTION_POINTERS, *PEXCEPTION_POINTERS;

typedef enum _EXCEPTION_DISPOSITION {
    ExceptionContinueExecution = 0,
    ExceptionContinueSearch = 1,
    ExceptionNestedException = 2,
    ExceptionCollidedUnwind = 3
} EXCEPTION_DISPOSITION;

typedef i32 (*PVECTORED_EXCEPTION_HANDLER)(EXCEPTION_POINTERS *ExceptionInfo);

typedef struct _RTL_VECTORED_HANDLER_ENTRY {
    LIST_ENTRY ListEntry;
    PVECTORED_EXCEPTION_HANDLER Handler;
    u32 Refs;
    u32 Linked;
} RTL_VECTORED_HANDLER_ENTRY, *PRTL_VECTORED_HANDLER_ENTRY;

extern __declspec(dllexport) PRUNTIME_FUNCTION RtlLookupFunctionEntry(u64 ControlPc, u64 *ImageBase, PUNWIND_HISTORY_TABLE HistoryTable);
extern __declspec(dllexport) PEXCEPTION_ROUTINE RtlVirtualUnwind(u32 HandlerType, u64 ImageBase, u64 ControlPc,
    PRUNTIME_FUNCTION FunctionEntry, CONTEXT *Context, void **HandlerData,
    u64 *EstablisherFrame, KNONVOLATILE_CONTEXT_POINTERS *ContextPointers);
extern __declspec(dllexport) u32 RtlWalkFrameChain(void **Callers, u32 Count, u32 Flags);
extern __declspec(dllexport) void RtlCaptureContext(CONTEXT *Context);

/* dynamic function tables (reactos_dynfntbl.c) */
extern __declspec(dllexport) PLIST_ENTRY RtlGetFunctionTableListHead(void);
extern __declspec(dllexport) u8 RtlAddFunctionTable(PRUNTIME_FUNCTION FunctionTable, u32 EntryCount, u64 BaseAddress);
extern __declspec(dllexport) u8 RtlInstallFunctionTableCallback(u64 TableIdentifier, u64 BaseAddress, u32 Length,
    void *Callback, void *Context, const WCHAR *OutOfProcessCallbackDll);
extern __declspec(dllexport) u8 RtlDeleteFunctionTable(PRUNTIME_FUNCTION FunctionTable);
extern PRUNTIME_FUNCTION RtlpLookupDynamicFunctionEntry(u64 ControlPc, u64 *ImageBase, PUNWIND_HISTORY_TABLE HistoryTable);

/* AMD64 SEH / unwind (reactos_unwind.c + reactos_except.c + asm) */
extern __declspec(dllexport) void RtlUnwindEx(void *TargetFrame, void *TargetIp,
    PEXCEPTION_RECORD ExceptionRecord, void *ReturnValue, CONTEXT *ContextRecord, UNWIND_HISTORY_TABLE *HistoryTable);
extern __declspec(dllexport) void RtlUnwind(void *TargetFrame, void *TargetIp,
    PEXCEPTION_RECORD ExceptionRecord, void *ReturnValue);
extern __declspec(dllexport) void RtlRestoreContext(CONTEXT *ContextRecord, PEXCEPTION_RECORD ExceptionRecord);
extern __declspec(dllexport) void RtlRaiseException(PEXCEPTION_RECORD ExceptionRecord);
extern __declspec(dllexport) void RtlRaiseStatus(i32 Status);
extern __declspec(dllexport) u8 RtlDispatchException(PEXCEPTION_RECORD ExceptionRecord, CONTEXT *ContextRecord);
extern __declspec(dllexport) void *RtlAddVectoredExceptionHandler(u32 FirstHandler, PVECTORED_EXCEPTION_HANDLER Handler);
extern __declspec(dllexport) u32 RtlRemoveVectoredExceptionHandler(void *Handle);
extern __declspec(dllexport) void *RtlAddVectoredContinueHandler(u32 FirstHandler, PVECTORED_EXCEPTION_HANDLER Handler);
extern __declspec(dllexport) u32 RtlRemoveVectoredContinueHandler(void *Handle);
extern void reactos_except_init(void);
extern i32 RtlpExecuteHandlerForUnwind(PEXCEPTION_RECORD ExceptionRecord, void *EstablisherFrame,
    CONTEXT *ContextRecord, DISPATCHER_CONTEXT *DispatcherContext);
extern void RtlpRestoreContextInternal(CONTEXT *ContextRecord);

extern u8 RtlpUnwindInternal(void *TargetFrame, void *TargetIp, PEXCEPTION_RECORD ExceptionRecord,
    void *ReturnValue, CONTEXT *ContextRecord, UNWIND_HISTORY_TABLE *HistoryTable, u32 HandlerType);
extern void nt10_current_stack_bounds(u64 *low, u64 *high);
extern void nt10_dispatch_cpu_exception(u32 vec, u64 err, u64 fault_addr, CONTEXT *ctx, u64 control_rip);
extern int nt10_seh_dispatch_isr(void *isr_frame, u64 vec, u64 err, u64 fault_addr, CONTEXT *ctx);
extern int nt10_user_build_exception_frame(const EXCEPTION_RECORD *rec, const CONTEXT *ctx, u64 *out_rip, u64 *out_rsp);
extern void nt10_user_capture_fpu(CONTEXT *ctx);
extern int nt10_user_exception_dispatch_isr(void *isr_frame, u64 vec, u64 err, u64 fault_addr);
extern int nt10_user_exception_dispatch_fastfail(void *isr_frame, u64 fail_code);

#endif
