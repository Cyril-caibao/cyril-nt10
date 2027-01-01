/*
 * reactos_unwind.c — selective port of ReactOS AMD64 unwind core into NT10.
 * Source: reactos/reactos sdk/lib/rtl/amd64/unwind.c
 * LICENSE: MIT (Copyright 2010-2025 Timo Kreuzer <timo.kreuzer@reactos.org>)
 * Ported subset: RtlLookupFunctionEntry, RtlVirtualUnwind, RtlWalkFrameChain,
 * RtlpUnwindInternal, RtlUnwindEx, RtlUnwind, RtlRestoreContext and helper ops.
 * NT10 adaptations: own PE module lookup (kernel image + pe.c loaded modules),
 * dynamic function tables (reactos_dynfntbl.c), stack limits from sched.c,
 * no SEH frame around internal bookkeeping.
 */
#include "reactos_unwind.h"

#define RVA(base, rva) ((void *)((u8 *)(base) + (u64)(rva)))
#define ALIGN_UP_POINTER_BY(ptr, align) ((void *)(((u64)(ptr) + ((align) - 1)) & ~((u64)(align) - 1)))

#define UNWIND_HISTORY_TABLE_NONE 0
#define UNWIND_HISTORY_TABLE_GLOBAL 1
#define UNWIND_HISTORY_TABLE_LOCAL 2

#define UWOP_PUSH_NONVOL 0
#define UWOP_ALLOC_LARGE 1
#define UWOP_ALLOC_SMALL 2
#define UWOP_SET_FPREG 3
#define UWOP_SAVE_NONVOL 4
#define UWOP_SAVE_NONVOL_FAR 5
#define UWOP_EPILOG 6
#define UWOP_SPARE_CODE 7
#define UWOP_SAVE_XMM128 8
#define UWOP_SAVE_XMM128_FAR 9
#define UWOP_PUSH_MACHFRAME 10

typedef unsigned char UBYTE;
typedef union _UNWIND_CODE {
    struct {
        UBYTE CodeOffset;
        UBYTE UnwindOp:4;
        UBYTE OpInfo:4;
    };
    USHORT FrameOffset;
} UNWIND_CODE, *PUNWIND_CODE;

typedef struct _UNWIND_INFO {
    UBYTE Version:3;
    UBYTE Flags:5;
    UBYTE SizeOfProlog;
    UBYTE CountOfCodes;
    UBYTE FrameRegister:4;
    UBYTE FrameOffset:4;
    UNWIND_CODE UnwindCode[1];
} UNWIND_INFO, *PUNWIND_INFO;

extern u64 g_nt10_image_base;

/* Return exception directory (.pdata) for the image containing ControlPc. */
static PRUNTIME_FUNCTION
RtlLookupFunctionTable(u64 ControlPc, u64 *ImageBase, u32 *Length)
{
    u64 candidates[2 + 64];
    u32 n = 0, i;
    u64 base;
    if (!ImageBase || !Length) return NULL;
    *ImageBase = 0;
    *Length = 0;

    /* Kernel image itself is not in pe.c's loaded-module table. */
    base = g_nt10_image_base;
    if (base && ControlPc >= base) {
        u32 lfanew = *(volatile u32 *)(base + 0x3c);
        if (lfanew < 0x1000) {
            u32 image_size = *(volatile u32 *)(base + (u64)lfanew + 24 + 56);
            if (image_size > 0x200000 && image_size < 0x8000000 &&
                ControlPc >= base && ControlPc < base + image_size) {
                candidates[n++] = base;
            }
        }
    }
    for (i = 0; i < pe_module_count() && n < 2 + 64; i++) {
        u64 mb = 0, ms = 0;
        if (pe_module_get(i, NULL, &mb, &ms, NULL) && ControlPc >= mb && ControlPc < mb + ms)
            candidates[n++] = mb;
    }
    for (i = 0; i < n; i++) {
        u32 lfanew, num_dirs, exc_rva, exc_size;
        u64 image_size;
        base = candidates[i];
        if (*(volatile u16 *)base != 0x5a4d) continue; /* MZ */
        lfanew = *(volatile u32 *)(base + 0x3c);
        if (lfanew < 0x40 || lfanew > 0x1000) continue;
        if (*(volatile u32 *)(base + lfanew) != 0x00004550u) continue; /* PE signature */
        image_size = *(volatile u32 *)(base + lfanew + 24 + 56);
        if (ControlPc < base || ControlPc >= base + image_size) continue;
        num_dirs = *(volatile u32 *)(base + lfanew + 24 + 108);
        if (num_dirs <= 3) continue;
        exc_rva = *(volatile u32 *)(base + lfanew + 24 + 112 + 3 * 8);
        exc_size = *(volatile u32 *)(base + lfanew + 24 + 112 + 3 * 8 + 4);
        if (!exc_rva || exc_size < 12) continue;
        *ImageBase = base;
        *Length = exc_size / 12;
        return (PRUNTIME_FUNCTION)(base + exc_rva);
    }
    return NULL;
}

PRUNTIME_FUNCTION
NTAPI __declspec(dllexport)
RtlLookupFunctionEntry(u64 ControlPc, u64 *ImageBase, PUNWIND_HISTORY_TABLE HistoryTable)
{
    PRUNTIME_FUNCTION FunctionTable, FunctionEntry;
    u32 TableLength;
    u32 IndexLo, IndexHi, IndexMid;
    if (!ImageBase) return NULL;
    FunctionTable = RtlLookupFunctionTable(ControlPc, ImageBase, &TableLength);
    if (!FunctionTable) return RtlpLookupDynamicFunctionEntry(ControlPc, ImageBase, HistoryTable);
    ControlPc -= *ImageBase;
    IndexLo = 0;
    IndexHi = TableLength;
    while (IndexHi > IndexLo) {
        IndexMid = (IndexLo + IndexHi) / 2;
        FunctionEntry = &FunctionTable[IndexMid];
        if (ControlPc < FunctionEntry->BeginAddress) IndexHi = IndexMid;
        else if (ControlPc >= FunctionEntry->EndAddress) IndexLo = IndexMid + 1;
        else return FunctionEntry;
    }
    /* Not in the image's .pdata: try runtime-registered function tables.
     * ControlPc was converted to an RVA above, restore the absolute PC. */
    return RtlpLookupDynamicFunctionEntry(ControlPc + *ImageBase, ImageBase, HistoryTable);
}

static
__inline
ULONG
UnwindOpSlots(
     UNWIND_CODE UnwindCode)
{
    static const UCHAR UnwindOpExtraSlotTable[] =
    {
        0, // UWOP_PUSH_NONVOL
        1, // UWOP_ALLOC_LARGE (or 3, special cased in lookup code)
        0, // UWOP_ALLOC_SMALL
        0, // UWOP_SET_FPREG
        1, // UWOP_SAVE_NONVOL
        2, // UWOP_SAVE_NONVOL_FAR
        1, // UWOP_EPILOG // previously UWOP_SAVE_XMM
        2, // UWOP_SPARE_CODE // previously UWOP_SAVE_XMM_FAR
        1, // UWOP_SAVE_XMM128
        2, // UWOP_SAVE_XMM128_FAR
        0, // UWOP_PUSH_MACHFRAME
        2, // UWOP_SET_FPREG_LARGE
    };

    if ((UnwindCode.UnwindOp == UWOP_ALLOC_LARGE) &&
        (UnwindCode.OpInfo != 0))
    {
        return 3;
    }
    else
    {
        return UnwindOpExtraSlotTable[UnwindCode.UnwindOp] + 1;
    }
}

static
__inline
void
SetReg(
     PCONTEXT Context,
     BYTE Reg,
     DWORD64 Value)
{
    ((DWORD64*)(&Context->Rax))[Reg] = Value;
}

static
__inline
void
SetRegFromStackValue(
     PCONTEXT Context,
     PKNONVOLATILE_CONTEXT_POINTERS ContextPointers,
     BYTE Reg,
     PDWORD64 ValuePointer)
{
    SetReg(Context, Reg, *ValuePointer);
    if (ContextPointers != NULL)
    {
        ContextPointers->I.IntegerContext[Reg] = ValuePointer;
    }
}

static
__inline
DWORD64
GetReg(
     PCONTEXT Context,
     BYTE Reg)
{
    return ((DWORD64*)(&Context->Rax))[Reg];
}

static
__inline
void
PopReg(
     PCONTEXT Context,
     PKNONVOLATILE_CONTEXT_POINTERS ContextPointers,
     BYTE Reg)
{
    SetRegFromStackValue(Context, ContextPointers, Reg, (PDWORD64)Context->Rsp);
    Context->Rsp += sizeof(DWORD64);
}

static
__inline
void
SetXmmReg(
     PCONTEXT Context,
     BYTE Reg,
     M128A Value)
{
    ((M128A*)(&Context->U.Xmm.Xmm0))[Reg] = Value;
}

static
__inline
void
SetXmmRegFromStackValue(
     PCONTEXT Context,
     PKNONVOLATILE_CONTEXT_POINTERS ContextPointers,
     BYTE Reg,
     M128A *ValuePointer)
{
    SetXmmReg(Context, Reg, *ValuePointer);
    if (ContextPointers != NULL)
    {
        ContextPointers->F.FloatingContext[Reg] = ValuePointer;
    }
}

static
__inline
M128A
GetXmmReg(PCONTEXT Context, BYTE Reg)
{
    return ((M128A*)(&Context->U.Xmm.Xmm0))[Reg];
}

/*! RtlpTryToUnwindEpilog
 * \brief Helper function that tries to unwind epilog instructions.
 * \return TRUE if we have been in an epilog and it could be unwound.
 *         FALSE if the instructions were not allowed for an epilog.
 * \ref
 *  https://docs.microsoft.com/en-us/cpp/build/unwind-procedure
 *  https://docs.microsoft.com/en-us/cpp/build/prolog-and-epilog
 * \todo
 *  - Test and compare with Windows behaviour
 */
static
__inline
BOOLEAN
RtlpTryToUnwindEpilog(
     PCONTEXT Context,
     ULONG64 ControlPc,
     PKNONVOLATILE_CONTEXT_POINTERS ContextPointers,
     ULONG64 ImageBase,
     PRUNTIME_FUNCTION FunctionEntry)
{
    CONTEXT LocalContext;
    BYTE *InstrPtr;
    DWORD Instr;
    BYTE Reg, Mod;
    ULONG64 EndAddress;

    /* Make a local copy of the context */
    LocalContext = *Context;

    InstrPtr = (BYTE*)ControlPc;

    /* Check if first instruction of epilog is "add rsp, x" */
    Instr = *(DWORD*)InstrPtr;
    if ( (Instr & 0x00fffdff) == 0x00c48148 )
    {
        if ( (Instr & 0x0000ff00) == 0x8300 )
        {
            /* This is "add rsp, 0x??" */
            LocalContext.Rsp += Instr >> 24;
            InstrPtr += 4;
        }
        else
        {
            /* This is "add rsp, 0x???????? */
            LocalContext.Rsp += *(DWORD*)(InstrPtr + 3);
            InstrPtr += 7;
        }
    }
    /* Check if first instruction of epilog is "lea rsp, ..." */
    else if ( (Instr & 0x38fffe) == 0x208d48 )
    {
        /* Get the register */
        Reg = (Instr >> 16) & 0x7;

        /* REX.R */
        Reg += (Instr & 1) * 8;

        LocalContext.Rsp = GetReg(&LocalContext, Reg);

        /* Get addressing mode */
        Mod = (Instr >> 22) & 0x3;
        if (Mod == 0)
        {
            /* No displacement */
            InstrPtr += 3;
        }
        else if (Mod == 1)
        {
            /* 1 byte displacement */
            LocalContext.Rsp += (LONG)(CHAR)(Instr >> 24);
            InstrPtr += 4;
        }
        else if (Mod == 2)
        {
            /* 4 bytes displacement */
            LocalContext.Rsp += *(LONG*)(InstrPtr + 3);
            InstrPtr += 7;
        }
    }

    /* Loop the following instructions before the ret */
    EndAddress = FunctionEntry->EndAddress + ImageBase - 1;
    while ((DWORD64)InstrPtr < EndAddress)
    {
        Instr = *(DWORD*)InstrPtr;

        /* Check for a simple pop */
        if ( (Instr & 0xf8) == 0x58 )
        {
            /* Opcode pops a basic register from stack */
            Reg = Instr & 0x7;
            PopReg(&LocalContext, ContextPointers, Reg);
            InstrPtr++;
            continue;
        }

        /* Check for REX + pop */
        if ( (Instr & 0xf8fb) == 0x5841 )
        {
            /* Opcode is pop r8 .. r15 */
            Reg = ((Instr >> 8) & 0x7) + 8;
            PopReg(&LocalContext, ContextPointers, Reg);
            InstrPtr += 2;
            continue;
        }

        /* Opcode not allowed for Epilog */
        return FALSE;
    }

    // check for popfq

    // also allow end with jmp imm, jmp [target], iretq

    /* Check if we are at the ret instruction */
    if ((DWORD64)InstrPtr != EndAddress)
    {
        /* If we went past the end of the function, something is broken! */
        ASSERT((DWORD64)InstrPtr <= EndAddress);
        return FALSE;
    }

    /* Make sure this is really a ret instruction */
    if (*InstrPtr != 0xc3)
    {
        return FALSE;
    }

    /* Unwind is finished, pop new Rip from Stack */
    LocalContext.Rip = *(DWORD64*)LocalContext.Rsp;
    LocalContext.Rsp += sizeof(DWORD64);

    *Context = LocalContext;
    return TRUE;
}

/*!

    \ref https://docs.microsoft.com/en-us/cpp/build/unwind-data-definitions-in-c
*/
static
ULONG64
GetEstablisherFrame(
     PCONTEXT Context,
     PUNWIND_INFO UnwindInfo,
     ULONG_PTR CodeOffset)
{
    ULONG i;

    /* Check if we have a frame register */
    if (UnwindInfo->FrameRegister == 0)
    {
        /* No frame register means we use Rsp */
        return Context->Rsp;
    }

    if ((CodeOffset >= UnwindInfo->SizeOfProlog) ||
        ((UnwindInfo->Flags & UNW_FLAG_CHAININFO) != 0))
    {
        return GetReg(Context, UnwindInfo->FrameRegister) -
               UnwindInfo->FrameOffset * 16;
    }

    /* Loop all unwind ops */
    for (i = 0;
         i < UnwindInfo->CountOfCodes;
         i += UnwindOpSlots(UnwindInfo->UnwindCode[i]))
    {
        /* Skip codes past our code offset */
        if (UnwindInfo->UnwindCode[i].CodeOffset > CodeOffset)
        {
            continue;
        }

        /* Check for SET_FPREG */
        if (UnwindInfo->UnwindCode[i].UnwindOp == UWOP_SET_FPREG)
        {
            return GetReg(Context, UnwindInfo->FrameRegister) -
                       UnwindInfo->FrameOffset * 16;
        }
    }

    return Context->Rsp;
}

PEXCEPTION_ROUTINE
NTAPI
RtlVirtualUnwind(
     ULONG HandlerType,
     ULONG64 ImageBase,
     ULONG64 ControlPc,
     PRUNTIME_FUNCTION FunctionEntry,
     PCONTEXT Context,
     PVOID *HandlerData,
     PULONG64 EstablisherFrame,
     PKNONVOLATILE_CONTEXT_POINTERS ContextPointers)
{
    PUNWIND_INFO UnwindInfo;
    ULONG_PTR ControlRva, CodeOffset;
    ULONG i, Offset;
    UNWIND_CODE UnwindCode;
    BYTE Reg;
    PULONG LanguageHandler;

    /* Get relative virtual address */
    ControlRva = ControlPc - ImageBase;

    /* Sanity checks */
    if ( (ControlRva < FunctionEntry->BeginAddress) ||
         (ControlRva >= FunctionEntry->EndAddress) )
    {
        return NULL;
    }

    /* Get a pointer to the unwind info */
    UnwindInfo = RVA(ImageBase, FunctionEntry->UnwindData);

    /* The language specific handler data follows the unwind info */
    LanguageHandler = ALIGN_UP_POINTER_BY(&UnwindInfo->UnwindCode[UnwindInfo->CountOfCodes], sizeof(ULONG));

    /* Calculate relative offset to function start */
    CodeOffset = ControlRva - FunctionEntry->BeginAddress;

    *EstablisherFrame = GetEstablisherFrame(Context, UnwindInfo, CodeOffset);

    /* Check if we are in the function epilog and try to finish it */
    if ((CodeOffset > UnwindInfo->SizeOfProlog) && (UnwindInfo->CountOfCodes > 0))
    {
        if (RtlpTryToUnwindEpilog(Context, ControlPc, ContextPointers, ImageBase, FunctionEntry))
        {
            /* There's no exception routine */
            return NULL;
        }
    }

    /* Skip all Ops with an offset greater than the current Offset */
    i = 0;
    while ((i < UnwindInfo->CountOfCodes) &&
           (UnwindInfo->UnwindCode[i].CodeOffset > CodeOffset))
    {
        i += UnwindOpSlots(UnwindInfo->UnwindCode[i]);
    }

RepeatChainedInfo:

    /* Process the remaining unwind ops */
    while (i < UnwindInfo->CountOfCodes)
    {
        UnwindCode = UnwindInfo->UnwindCode[i];
        switch (UnwindCode.UnwindOp)
        {
            case UWOP_PUSH_NONVOL:
                Reg = UnwindCode.OpInfo;
                PopReg(Context, ContextPointers, Reg);
                i++;
                break;

            case UWOP_ALLOC_LARGE:
                if (UnwindCode.OpInfo)
                {
                    Offset = *(ULONG*)(&UnwindInfo->UnwindCode[i+1]);
                    Context->Rsp += Offset;
                    i += 3;
                }
                else
                {
                    Offset = UnwindInfo->UnwindCode[i+1].FrameOffset;
                    Context->Rsp += Offset * 8;
                    i += 2;
                }
                break;

            case UWOP_ALLOC_SMALL:
                Context->Rsp += (UnwindCode.OpInfo + 1) * 8;
                i++;
                break;

            case UWOP_SET_FPREG:
                Reg = UnwindInfo->FrameRegister;
                Context->Rsp = GetReg(Context, Reg) - UnwindInfo->FrameOffset * 16;
                i++;
                break;

            case UWOP_SAVE_NONVOL:
                Reg = UnwindCode.OpInfo;
                Offset = UnwindInfo->UnwindCode[i + 1].FrameOffset;
                /* The slot stores offset / 8; adding it to a DWORD64* scales it back to bytes.
                 * See https://github.com/dotnet/runtime/blob/421be955e4b70cddf583b10f5ad99814b713fb87/src/coreclr/unwinder/amd64/unwinder.cpp#L831 */
                SetRegFromStackValue(Context, ContextPointers, Reg, (DWORD64*)Context->Rsp + Offset);
                i += 2;
                break;

            case UWOP_SAVE_NONVOL_FAR:
                Reg = UnwindCode.OpInfo;
                Offset = *(ULONG*)(&UnwindInfo->UnwindCode[i + 1]);
                SetRegFromStackValue(Context, ContextPointers, Reg, (PDWORD64)(Context->Rsp + Offset));
                i += 3;
                break;

            case UWOP_EPILOG:
                i += 2;
                break;

            case UWOP_SPARE_CODE:
                ASSERT(FALSE);
                i += 3;
                break;

            case UWOP_SAVE_XMM128:
                Reg = UnwindCode.OpInfo;
                Offset = UnwindInfo->UnwindCode[i + 1].FrameOffset;
                /* The slot stores offset / 16; adding it to an M128A* scales it back to bytes.
                 * See https://github.com/dotnet/runtime/blob/421be955e4b70cddf583b10f5ad99814b713fb87/src/coreclr/unwinder/amd64/unwinder.cpp#L890 */
                SetXmmRegFromStackValue(Context, ContextPointers, Reg, (M128A*)Context->Rsp + Offset);
                i += 2;
                break;

            case UWOP_SAVE_XMM128_FAR:
                Reg = UnwindCode.OpInfo;
                Offset = *(ULONG*)(&UnwindInfo->UnwindCode[i + 1]);
                SetXmmRegFromStackValue(Context, ContextPointers, Reg, (M128A*)(Context->Rsp + Offset));
                i += 3;
                break;

            case UWOP_PUSH_MACHFRAME:
                /* OpInfo is 1, when an error code was pushed, otherwise 0. */
                Context->Rsp += UnwindCode.OpInfo * sizeof(DWORD64);

                /* Now pop the MACHINE_FRAME (RIP/RSP only. And yes, "magic numbers", deal with it) */
                Context->Rip = *(PDWORD64)(Context->Rsp + 0x00);
                Context->Rsp = *(PDWORD64)(Context->Rsp + 0x18);
                ASSERT((i + 1) == UnwindInfo->CountOfCodes);
                goto Exit;
        }
    }

    /* Check for chained info */
    if (UnwindInfo->Flags & UNW_FLAG_CHAININFO)
    {
        /* See https://docs.microsoft.com/en-us/cpp/build/exception-handling-x64?view=msvc-160#chained-unwind-info-structures */
        FunctionEntry = (PRUNTIME_FUNCTION)&(UnwindInfo->UnwindCode[(UnwindInfo->CountOfCodes + 1) & ~1]);
        UnwindInfo = RVA(ImageBase, FunctionEntry->UnwindData);
        i = 0;
        goto RepeatChainedInfo;
    }

    /* Unwind is finished, pop new Rip from Stack */
    if (Context->Rsp != 0)
    {
        Context->Rip = *(DWORD64*)Context->Rsp;
        Context->Rsp += sizeof(DWORD64);
    }

Exit:

    /* Check if we have a handler and return it */
    if (UnwindInfo->Flags & (HandlerType & (UNW_FLAG_EHANDLER | UNW_FLAG_UHANDLER)))
    {
        *HandlerData = (LanguageHandler + 1);
        return RVA(ImageBase, *LanguageHandler);
    }

    return NULL;
}

/* Simple non-SEH frame walker built on the real lookup/virtual-unwind core. */
u32
NTAPI __declspec(dllexport)
RtlWalkFrameChain(void **Callers, u32 Count, u32 Flags)
{
    CONTEXT Context;
    u32 i, FramesToSkip = Flags >> 8;
    u32 Saved = 0;
    u64 PrevRsp;
    if (!Callers || !Count) return 0;
    RtlCaptureContext(&Context);
    PrevRsp = Context.Rsp;
    for (i = 0; i < FramesToSkip + Count && i < 64; i++) {
        u64 ImageBase = 0, EstablisherFrame = 0;
        void *HandlerData = 0;
        PRUNTIME_FUNCTION FunctionEntry;
        if (!Context.Rip) break;
        FunctionEntry = RtlLookupFunctionEntry(Context.Rip, &ImageBase, NULL);
        if (!FunctionEntry) {
            if (Context.Rsp < 0x10000) break;
            Context.Rip = *(u64 *)Context.Rsp;
            Context.Rsp += 8;
        } else {
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, ImageBase, Context.Rip, FunctionEntry,
                             &Context, &HandlerData, &EstablisherFrame, NULL);
        }
        if (!Context.Rip || Context.Rsp <= PrevRsp ||
            Context.Rsp > PrevRsp + 0x200000ULL) break;
        PrevRsp = Context.Rsp;
        if (i >= FramesToSkip) Callers[Saved++] = (void *)Context.Rip;
    }
    return Saved;
}


/* ------------------------------------------------------------------------
 * Full AMD64 SEH unwind path (adapted from ReactOS unwind.c lines 640-1332).
 * ------------------------------------------------------------------------ */
static __inline int RtlpIsStackPointerValid(u64 StackPointer, u64 StackLow, u64 StackHigh)
{
    return (StackPointer >= StackLow) && (StackPointer < StackHigh) && ((StackPointer & 7) == 0);
}

static void RtlpGetStackLimits(u64 *StackLow, u64 *StackHigh)
{
    nt10_current_stack_bounds(StackLow, StackHigh);
}

static void RtlpCheckLogException(PEXCEPTION_RECORD ExceptionRecord, CONTEXT *Context,
                                  DISPATCHER_CONTEXT *DispatcherContext, u32 Size)
{
    (void)ExceptionRecord; (void)Context; (void)DispatcherContext; (void)Size;
}

__declspec(dllexport) u8 NTAPI
RtlpUnwindInternal(void *TargetFrame, void *TargetIp, PEXCEPTION_RECORD ExceptionRecord,
                   void *ReturnValue, CONTEXT *ContextRecord, UNWIND_HISTORY_TABLE *HistoryTable,
                   u32 HandlerType)
{
    DISPATCHER_CONTEXT DispatcherContext;
    PEXCEPTION_ROUTINE ExceptionRoutine;
    i32 Disposition;
    PRUNTIME_FUNCTION FunctionEntry;
    u64 StackLow, StackHigh, ImageBase, EstablisherFrame;
    CONTEXT UnwindContext;

    RtlpGetStackLimits(&StackLow, &StackHigh);
    if (TargetFrame != NULL) StackHigh = (u64)TargetFrame + 1;

    UnwindContext = *ContextRecord;
    DispatcherContext.ContextRecord = (HandlerType == UNW_FLAG_UHANDLER) ? ContextRecord : &UnwindContext;
    DispatcherContext.HistoryTable = HistoryTable;
    DispatcherContext.TargetIp = (u64)TargetIp;

    for (;;) {
        if (!RtlpIsStackPointerValid(UnwindContext.Rsp, StackLow, StackHigh)) return FALSE;
        FunctionEntry = RtlLookupFunctionEntry(UnwindContext.Rip, &ImageBase, NULL);
        if (!FunctionEntry) {
            UnwindContext.Rip = *(u64 *)UnwindContext.Rsp;
            UnwindContext.Rsp += 8;
            if (HandlerType == UNW_FLAG_UHANDLER) *ContextRecord = UnwindContext;
            continue;
        }
        DispatcherContext.ControlPc = UnwindContext.Rip;
        ExceptionRoutine = RtlVirtualUnwind(HandlerType, ImageBase, UnwindContext.Rip, FunctionEntry,
                                            &UnwindContext, &DispatcherContext.HandlerData,
                                            &EstablisherFrame, NULL);
        if ((EstablisherFrame < StackLow) || (EstablisherFrame >= StackHigh) || (EstablisherFrame & 7)) {
            if (HandlerType == UNW_FLAG_EHANDLER) {
                ExceptionRecord->ExceptionFlags |= EXCEPTION_STACK_INVALID;
                return FALSE;
            }
            RtlRaiseStatus(STATUS_BAD_STACK);
        }
        if (ExceptionRoutine) {
            if (EstablisherFrame == (u64)TargetFrame)
                ExceptionRecord->ExceptionFlags |= EXCEPTION_TARGET_UNWIND;
            RtlpCheckLogException(ExceptionRecord, &UnwindContext, &DispatcherContext, sizeof(DispatcherContext));
            DispatcherContext.ImageBase = ImageBase;
            DispatcherContext.FunctionEntry = FunctionEntry;
            DispatcherContext.LanguageHandler = (void *)ExceptionRoutine;
            DispatcherContext.EstablisherFrame = EstablisherFrame;
            DispatcherContext.ScopeIndex = 0;
            UnwindContext.Rax = (u64)ReturnValue;
            do {
                Disposition = RtlpExecuteHandlerForUnwind(ExceptionRecord, (void *)EstablisherFrame,
                                                          ContextRecord, &DispatcherContext);
                ExceptionRecord->ExceptionFlags &= ~(EXCEPTION_TARGET_UNWIND | EXCEPTION_COLLIDED_UNWIND);
                if (HandlerType == UNW_FLAG_EHANDLER) {
                    if (Disposition == ExceptionContinueExecution) {
                        if (ExceptionRecord->ExceptionFlags & EXCEPTION_NONCONTINUABLE)
                            RtlRaiseStatus(STATUS_NONCONTINUABLE_EXCEPTION);
                        return TRUE;
                    } else if (Disposition == ExceptionNestedException) {
                        RtlRaiseStatus(STATUS_INVALID_DISPOSITION);
                    }
                }
                if (Disposition == ExceptionCollidedUnwind) {
                    UnwindContext = *ContextRecord = *DispatcherContext.ContextRecord;
                    RtlVirtualUnwind(HandlerType, DispatcherContext.ImageBase, UnwindContext.Rip,
                                     DispatcherContext.FunctionEntry, &UnwindContext,
                                     &DispatcherContext.HandlerData, &EstablisherFrame, NULL);
                    DispatcherContext.ContextRecord = &UnwindContext;
                    EstablisherFrame = DispatcherContext.EstablisherFrame;
                    ExceptionRecord->ExceptionFlags |= EXCEPTION_COLLIDED_UNWIND;
                    continue;
                } else if (Disposition != ExceptionContinueSearch) {
                    RtlRaiseStatus(STATUS_INVALID_DISPOSITION);
                }
            } while (ExceptionRecord->ExceptionFlags & EXCEPTION_COLLIDED_UNWIND);
        }
        if ((EstablisherFrame < StackLow) || (EstablisherFrame > StackHigh) || (EstablisherFrame & 7)) {
            if (UnwindContext.Rip == ContextRecord->Rip) RtlRaiseStatus(STATUS_BAD_FUNCTION_TABLE);
            RtlRaiseStatus(STATUS_BAD_STACK);
        }
        if (EstablisherFrame == (u64)TargetFrame) break;
        if (HandlerType == UNW_FLAG_UHANDLER) *ContextRecord = UnwindContext;
    }

    if (ExceptionRecord->ExceptionCode != (i32)STATUS_UNWIND_CONSOLIDATE)
        ContextRecord->Rip = (u64)TargetIp;
    ContextRecord->Rax = (u64)ReturnValue;
    RtlRestoreContext(ContextRecord, ExceptionRecord);
    return FALSE;
}

__declspec(dllexport) void NTAPI
RtlUnwindEx(void *TargetFrame, void *TargetIp, PEXCEPTION_RECORD ExceptionRecord,
            void *ReturnValue, CONTEXT *ContextRecord, UNWIND_HISTORY_TABLE *HistoryTable)
{
    EXCEPTION_RECORD LocalExceptionRecord;
    RtlCaptureContext(ContextRecord);
    if (!ExceptionRecord) {
        memset(&LocalExceptionRecord, 0, sizeof(LocalExceptionRecord));
        LocalExceptionRecord.ExceptionCode = (i32)STATUS_UNWIND;
        LocalExceptionRecord.ExceptionAddress = (void *)ContextRecord->Rip;
        ExceptionRecord = &LocalExceptionRecord;
    }
    ExceptionRecord->ExceptionFlags = EXCEPTION_UNWINDING;
    if (!TargetFrame) ExceptionRecord->ExceptionFlags |= EXCEPTION_EXIT_UNWIND;
    RtlpUnwindInternal(TargetFrame, TargetIp, ExceptionRecord, ReturnValue,
                       ContextRecord, HistoryTable, UNW_FLAG_UHANDLER);
}

__declspec(dllexport) void NTAPI
RtlUnwind(void *TargetFrame, void *TargetIp, PEXCEPTION_RECORD ExceptionRecord, void *ReturnValue)
{
    CONTEXT Context;
    RtlUnwindEx(TargetFrame, TargetIp, ExceptionRecord, ReturnValue, &Context, NULL);
}

typedef struct _NT10_JUMP_BUFFER {
    u64 Frame, Rbx, Rsp, Rbp, Rsi, Rdi, R12, R13, R14, R15, Rip;
    u32 MxCsr;
    u16 FpCsr, Spare;
    M128A Xmm6, Xmm7, Xmm8, Xmm9, Xmm10, Xmm11, Xmm12, Xmm13, Xmm14, Xmm15;
} NT10_JUMP_BUFFER;

__declspec(dllexport) void NTAPI
RtlRestoreContext(CONTEXT *ContextRecord, PEXCEPTION_RECORD ExceptionRecord)
{
    if (ExceptionRecord && ExceptionRecord->ExceptionCode == (i32)STATUS_LONGJUMP) {
        NT10_JUMP_BUFFER *jb = (NT10_JUMP_BUFFER *)ContextRecord;
        CONTEXT Local;
        RtlCaptureContext(&Local);
        Local.Rbx = jb->Rbx; Local.Rsp = jb->Rsp; Local.Rbp = jb->Rbp;
        Local.Rsi = jb->Rsi; Local.Rdi = jb->Rdi;
        Local.R12 = jb->R12; Local.R13 = jb->R13; Local.R14 = jb->R14; Local.R15 = jb->R15;
        Local.Rip = jb->Rip; Local.MxCsr = jb->MxCsr;
        Local.U.Xmm.Xmm6 = jb->Xmm6; Local.U.Xmm.Xmm7 = jb->Xmm7;
        Local.U.Xmm.Xmm8 = jb->Xmm8; Local.U.Xmm.Xmm9 = jb->Xmm9;
        Local.U.Xmm.Xmm10 = jb->Xmm10; Local.U.Xmm.Xmm11 = jb->Xmm11;
        Local.U.Xmm.Xmm12 = jb->Xmm12; Local.U.Xmm.Xmm13 = jb->Xmm13;
        Local.U.Xmm.Xmm14 = jb->Xmm14; Local.U.Xmm.Xmm15 = jb->Xmm15;
        RtlpRestoreContextInternal(&Local);
        return;
    }
    RtlpRestoreContextInternal(ContextRecord);
}
