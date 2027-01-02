/*
 * reactos_except.c — AMD64 exception dispatch, vectored handlers and CPU
 * exception glue for NT10. Concepts adapted from ReactOS
 * sdk/lib/rtl/amd64/except.c + vectoreh.c (GPL-2.0-or-later / MIT).
 * NT10 adaptation: kernel-mode dispatch from isr_dispatch, private heap
 * list locks, no user-mode exception frame setup (ring3 path unchanged).
 */
#include "reactos_unwind.h"

#define TAG_RTLVEH 0x48564552u

static volatile u32 g_veh_lock;
static LIST_ENTRY g_veh_list = { &g_veh_list, &g_veh_list };
static LIST_ENTRY g_vch_list = { &g_vch_list, &g_vch_list };
static u32 g_veh_seq;

static void veh_lock(void) { while (__atomic_exchange_n(&g_veh_lock, 1, __ATOMIC_ACQUIRE)) __asm__ __volatile__("pause"); }
static void veh_unlock(void) { __atomic_store_n(&g_veh_lock, 0, __ATOMIC_RELEASE); }

static void *add_veh(LIST_ENTRY *head, u32 first, PVECTORED_EXCEPTION_HANDLER Handler)
{
    RTL_VECTORED_HANDLER_ENTRY *e;
    if (!Handler) return NULL;
    e = (RTL_VECTORED_HANDLER_ENTRY *)kmalloc(sizeof(*e));
    if (!e) return NULL;
    memset(e, 0, sizeof(*e));
    e->Handler = Handler;
    veh_lock();
    if (first) InsertHeadList(head, &e->ListEntry);
    else InsertTailList(head, &e->ListEntry);
    veh_unlock();
    return e;
}

static u32 remove_veh(LIST_ENTRY *head, void *Handle)
{
    RTL_VECTORED_HANDLER_ENTRY *e = (RTL_VECTORED_HANDLER_ENTRY *)Handle;
    PLIST_ENTRY link;
    if (!e) return 0;
    veh_lock();
    for (link = head->Flink; link != head; link = link->Flink) {
        if (link == &e->ListEntry) {
            RemoveEntryList(link);
            veh_unlock();
            kfree(e);
            return 1;
        }
    }
    veh_unlock();
    return 0;
}

__declspec(dllexport) void *NTAPI
RtlAddVectoredExceptionHandler(u32 FirstHandler, PVECTORED_EXCEPTION_HANDLER Handler)
{
    return add_veh(&g_veh_list, FirstHandler, Handler);
}

__declspec(dllexport) u32 NTAPI
RtlRemoveVectoredExceptionHandler(void *Handle)
{
    return remove_veh(&g_veh_list, Handle);
}

__declspec(dllexport) void *NTAPI
RtlAddVectoredContinueHandler(u32 FirstHandler, PVECTORED_EXCEPTION_HANDLER Handler)
{
    return add_veh(&g_vch_list, FirstHandler, Handler);
}

__declspec(dllexport) u32 NTAPI
RtlRemoveVectoredContinueHandler(void *Handle)
{
    return remove_veh(&g_vch_list, Handle);
}

static int call_veh_list(LIST_ENTRY *head, EXCEPTION_POINTERS *ep)
{
    PVECTORED_EXCEPTION_HANDLER handlers[16];
    u32 n = 0, i;
    PLIST_ENTRY link;
    veh_lock();
    for (link = head->Flink; link != head && n < 16; link = link->Flink) {
        RTL_VECTORED_HANDLER_ENTRY *e = (RTL_VECTORED_HANDLER_ENTRY *)((u8 *)link - FIELD_OFFSET(RTL_VECTORED_HANDLER_ENTRY, ListEntry));
        handlers[n++] = e->Handler;
    }
    veh_unlock();
    for (i = 0; i < n; i++) {
        i32 r = handlers[i](ep);
        if (r == -1) return 1; /* EXCEPTION_CONTINUE_EXECUTION */
    }
    return 0;
}

__declspec(dllexport) u8 NTAPI
RtlDispatchException(PEXCEPTION_RECORD ExceptionRecord, CONTEXT *ContextRecord)
{
    EXCEPTION_POINTERS ep;
    u8 Handled;
    if (!ExceptionRecord || !ContextRecord) return FALSE;
    ep.ExceptionRecord = ExceptionRecord;
    ep.ContextRecord = ContextRecord;
    if (call_veh_list(&g_veh_list, &ep)) {
        call_veh_list(&g_vch_list, &ep);
        return TRUE;
    }
    Handled = RtlpUnwindInternal(NULL, NULL, ExceptionRecord, NULL, ContextRecord, NULL, UNW_FLAG_EHANDLER);
    call_veh_list(&g_vch_list, &ep);
    return Handled;
}

__declspec(dllexport) void NTAPI
RtlRaiseStatus(i32 Status)
{
    EXCEPTION_RECORD rec;
    memset(&rec, 0, sizeof(rec));
    rec.ExceptionCode = Status;
    rec.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
    rec.ExceptionAddress = (void *)__builtin_return_address(0);
    RtlRaiseException(&rec);
    for (;;) __asm__ __volatile__("cli; hlt");
}

void nt10_unhandled_kexception(PEXCEPTION_RECORD rec, CONTEXT *ctx)
{
    if (rec) {
        kprintf("[seh] unhandled kernel exception code=0x%x flags=0x%x addr=0x%llx\n",
                (u32)rec->ExceptionCode, rec->ExceptionFlags, (u64)rec->ExceptionAddress);
    }
    if (ctx) kprintf("[seh] context rip=0x%llx rsp=0x%llx\n", ctx->Rip, ctx->Rsp);
    qemu_exit(0xE0u | ((rec ? (u32)rec->ExceptionCode : 0) & 0xFu));
}

/* Map a CPU exception vector to an NTSTATUS + EXCEPTION_RECORD parameters. */
void nt10_build_cpu_exception_record(u32 vec, u64 err, u64 fault_addr, u64 rip, EXCEPTION_RECORD *rec)
{
    memset(rec, 0, sizeof(*rec));
    rec->ExceptionAddress = (void *)rip;
    switch (vec) {
    case 0: rec->ExceptionCode = (i32)STATUS_INTEGER_DIVIDE_BY_ZERO; break;
    case 1: rec->ExceptionCode = (i32)STATUS_SINGLE_STEP; break;
    case 3: rec->ExceptionCode = (i32)STATUS_BREAKPOINT; break;
    case 4: rec->ExceptionCode = (i32)0xC0000095; break; /* STATUS_INTEGER_OVERFLOW */
    case 6: rec->ExceptionCode = (i32)STATUS_ILLEGAL_INSTRUCTION; break;
    case 13: rec->ExceptionCode = (i32)STATUS_ACCESS_VIOLATION; break;
    case 14:
        rec->ExceptionCode = (i32)STATUS_ACCESS_VIOLATION;
        rec->NumberParameters = 2;
        rec->ExceptionInformation[0] = (err & 2) ? ((err & 16) ? 8 : 1) : 0;
        rec->ExceptionInformation[1] = fault_addr;
        break;
    case 17: rec->ExceptionCode = (i32)STATUS_DATATYPE_MISALIGNMENT; break;
    default:
        if (vec == 8 || vec == 10 || vec == 11 || vec == 12)
            rec->ExceptionCode = (i32)STATUS_STACK_OVERFLOW;
        else
            rec->ExceptionCode = (i32)STATUS_ACCESS_VIOLATION;
        break;
    }
}

typedef struct {
    u64 r15, r14, r13, r12, r11, r10, r9, r8;
    u64 rdi, rsi, rbp, rbx, rdx, rcx, rax;
    u64 vec, err;
    u64 rip, cs, rflags, rsp, ss;
} nt10_isr_frame_t;

static void ctx_from_isr(CONTEXT *c, const nt10_isr_frame_t *f)
{
    memset(c, 0, sizeof(*c));
    c->ContextFlags = 0x0010000f;
    c->MxCsr = 0x1f80;
    c->SegCs = (u16)f->cs; c->SegSs = (u16)f->ss;
    c->SegDs = 0x10; c->SegEs = 0x10;
    c->EFlags = (u32)f->rflags;
    c->Rax = f->rax; c->Rcx = f->rcx; c->Rdx = f->rdx; c->Rbx = f->rbx;
    c->Rsp = f->rsp; c->Rbp = f->rbp; c->Rsi = f->rsi; c->Rdi = f->rdi;
    c->R8 = f->r8; c->R9 = f->r9; c->R10 = f->r10; c->R11 = f->r11;
    c->R12 = f->r12; c->R13 = f->r13; c->R14 = f->r14; c->R15 = f->r15;
    c->Rip = f->rip;
}

static void ctx_to_isr(nt10_isr_frame_t *f, const CONTEXT *c)
{
    f->rax = c->Rax; f->rcx = c->Rcx; f->rdx = c->Rdx; f->rbx = c->Rbx;
    f->rsp = c->Rsp; f->rbp = c->Rbp; f->rsi = c->Rsi; f->rdi = c->Rdi;
    f->r8 = c->R8; f->r9 = c->R9; f->r10 = c->R10; f->r11 = c->R11;
    f->r12 = c->R12; f->r13 = c->R13; f->r14 = c->R14; f->r15 = c->R15;
    f->rip = c->Rip;
    f->rflags = (u64)c->EFlags;
    if (c->SegCs) f->cs = c->SegCs;
    if (c->SegSs) f->ss = c->SegSs;
}

int nt10_kernel_exception_dispatch(void *isr_frame, u64 vec, u64 err, u64 fault_addr)
{
    nt10_isr_frame_t *f = (nt10_isr_frame_t *)isr_frame;
    EXCEPTION_RECORD rec;
    CONTEXT ctx;
    ctx_from_isr(&ctx, f);
    nt10_build_cpu_exception_record((u32)vec, err, fault_addr, f->rip, &rec);
    if (!RtlDispatchException(&rec, &ctx)) return 0;
    ctx_to_isr(f, &ctx);
    return 1;
}

/* ---- User-mode (ring3) exception dispatch: NtRaiseException / CPU faults ----
 * Builds the Windows x64 user stack frame expected by ntdll!KiUserExceptionDispatcher:
 *   [rsp+0x000 .. +0x4d0) CONTEXT
 *   [rsp+0x4d0 .. +0x4f0) 32-byte padding
 *   [rsp+0x4f0 ..          ) EXCEPTION_RECORD
 * The dispatcher (ntdll 19045) ignores incoming argument registers and derives
 * both pointers from RSP (add rsp,0x4f0 -> ExceptionRecord; rsp -> Context). */
static int sev_user_ok(u64 addr, u64 len)
{
    u64 va, last;
    if (addr < 0x10000ULL || addr >= (1ULL << 39)) return 0;
    if (len == 0) return 1;
    if (addr + len < addr) return 0;
    va = addr & ~0xFFFULL;
    last = (addr + len - 1) & ~0xFFFULL;
    while (va <= last) {
        if (!vmm_user_is_mapped(va)) return 0;
        if (va + 0x1000ULL < va) return 0;
        va += 0x1000ULL;
    }
    return 1;
}
static u64 sev_ki_user_exception_dispatcher(void)
{
    u64 ntdll = pe_find_module("ntdll.dll");
    u64 va = 0;
    if (ntdll && pe_lookup_export(ntdll, "KiUserExceptionDispatcher", &va) && va)
        return va;
    return 0;
}
int nt10_user_build_exception_frame(const EXCEPTION_RECORD *rec, const CONTEXT *ctx,
                                    u64 *out_rip, u64 *out_rsp)
{
    u64 kue = sev_ki_user_exception_dispatcher();
    u64 need = 0x4f0ULL + sizeof(EXCEPTION_RECORD);
    u64 cand, limit;
    if (!rec || !ctx || !out_rip || !out_rsp) return 0;
    if (!kue) {
        kprintf("[exc] user dispatch: ntdll!KiUserExceptionDispatcher not found\n");
        return 0;
    }
    if (!sev_user_ok(ctx->Rsp, 8)) return 0;
    cand = (ctx->Rsp - need - 0x40ULL) & ~0xFULL;
    limit = cand > 0x4000ULL ? cand - 0x4000ULL : 0x10000ULL;
    while (!(sev_user_ok(cand, need) && cand + need <= ctx->Rsp - 0x10ULL)) {
        if (cand <= limit) return 0;
        cand -= 0x10ULL;
    }
    memcpy((void *)cand, ctx, sizeof(CONTEXT));
    memset((void *)(cand + sizeof(CONTEXT)), 0, 0x4f0 - sizeof(CONTEXT));
    memcpy((void *)(cand + 0x4f0ULL), rec, sizeof(EXCEPTION_RECORD));
    *out_rip = kue;
    *out_rsp = cand;
    return 1;
}
void nt10_user_capture_fpu(CONTEXT *ctx)
{
    u8 fxs[512] __attribute__((aligned(16)));
    if (!ctx) return;
    memset(fxs, 0, sizeof(fxs));
    __asm__ __volatile__("fxsave64 (%0)" :: "r"(fxs) : "memory");
    memcpy(&ctx->U, fxs, 512);
    ctx->MxCsr = *(u32 *)(fxs + 24);
}
static int sev_dispatch_isr_frame(nt10_isr_frame_t *f, const EXCEPTION_RECORD *rec, CONTEXT *ctx)
{
    u64 rip = 0, rsp = 0;
    if (!nt10_user_build_exception_frame(rec, ctx, &rip, &rsp)) return 0;
    f->rip = rip;
    f->rsp = rsp;
    f->rflags = 0x202;
    f->rcx = 0; f->rdx = 0; f->rax = 0;
    /* Clear GPRs handed to KiUserExceptionDispatcher; it takes its arguments
     * from the stack frame we just built. */
    f->rbx = 0; f->rbp = 0; f->rsi = 0; f->rdi = 0;
    f->r8 = 0; f->r9 = 0; f->r10 = 0; f->r11 = 0;
    f->r12 = 0; f->r13 = 0; f->r14 = 0; f->r15 = 0;
    return 1;
}
int nt10_user_exception_dispatch_isr(void *isr_frame, u64 vec, u64 err, u64 fault_addr)
{
    nt10_isr_frame_t *f = (nt10_isr_frame_t *)isr_frame;
    EXCEPTION_RECORD rec;
    CONTEXT ctx;
    ctx_from_isr(&ctx, f);
    ctx.ContextFlags = 0x0010001f;
    nt10_user_capture_fpu(&ctx);
    nt10_build_cpu_exception_record((u32)vec, err, fault_addr, f->rip, &rec);
    kprintf("[exc] ring3 CPU vec=%u err=0x%llx code=0x%x rip=0x%llx rsp=0x%llx -> user dispatch\n",
            (u32)vec, err, (u32)rec.ExceptionCode, f->rip, f->rsp);
    return sev_dispatch_isr_frame(f, &rec, &ctx);
}
/* Windows x64 __fastfail uses INT 29h (vector 41) with ECX=fail-fast code.
 * Kernel converts it to a first-chance noncontinuable STATUS_STACK_BUFFER_OVERRUN
 * (0xC0000409) with ExceptionInformation[0]=fail code, matching ntoskrnl. */
int nt10_user_exception_dispatch_fastfail(void *isr_frame, u64 fail_code)
{
    nt10_isr_frame_t *f = (nt10_isr_frame_t *)isr_frame;
    EXCEPTION_RECORD rec;
    CONTEXT ctx;
    memset(&rec, 0, sizeof(rec));
    rec.ExceptionCode = (i32)0xC0000409u;
    rec.ExceptionFlags = 0x1; /* EXCEPTION_NONCONTINUABLE */
    rec.ExceptionAddress = (void *)f->rip;
    rec.NumberParameters = 1;
    rec.ExceptionInformation[0] = fail_code;
    ctx_from_isr(&ctx, f);
    ctx.ContextFlags = 0x0010001f;
    nt10_user_capture_fpu(&ctx);
    kprintf("[exc] ring3 FASTFAIL vec=41 code=0x%llx rip=0x%llx rsp=0x%llx -> user dispatch\n",
            fail_code, f->rip, f->rsp);
    return sev_dispatch_isr_frame(f, &rec, &ctx);
}

int nt10_seh_dispatch_isr(void *isr_frame, u64 vec, u64 err, u64 fault_addr, CONTEXT *ctx)
{
    nt10_isr_frame_t *f = (nt10_isr_frame_t *)isr_frame;
    EXCEPTION_RECORD rec;
    if (ctx) ctx_from_isr(ctx, f);
    nt10_build_cpu_exception_record((u32)vec, err, fault_addr, f->rip, &rec);
    {
        CONTEXT local;
        ctx_from_isr(&local, f);
        if (!RtlDispatchException(&rec, &local)) return 0;
        ctx_to_isr(f, &local);
    }
    return 1;
}

/* Runtime function-table entries for the hand-written asm entry points that
 * can be crossed while unwinding (RtlRaiseException and the handler thunk).
 * They are not in the compiler-generated .pdata, so register them once. */
extern u8 RtlRaiseException_end[];
extern u8 RtlpExecuteHandlerForUnwind_end[];
extern u64 g_nt10_image_base;
static RUNTIME_FUNCTION g_rp_asm_rf[2];
static u8 g_rp_asm_unwind[2][8];
static int g_rp_except_inited;

void reactos_except_init(void)
{
    u64 base = g_nt10_image_base;
    if (g_rp_except_inited) return;
    memset(g_rp_asm_unwind, 0, sizeof(g_rp_asm_unwind));
    /* RtlRaiseException: sub rsp,0x4d8 (prolog 7 bytes), UWOP_ALLOC_LARGE(0x4d8/8=0x9b). */
    g_rp_asm_unwind[0][0] = 0x01;
    g_rp_asm_unwind[0][1] = 7;
    g_rp_asm_unwind[0][2] = 2;
    g_rp_asm_unwind[0][3] = 0;
    g_rp_asm_unwind[0][4] = 7; g_rp_asm_unwind[0][5] = 0x01; /* ALLOC_LARGE, OpInfo=0 */
    g_rp_asm_unwind[0][6] = 0x9b; g_rp_asm_unwind[0][7] = 0x00;
    /* RtlpExecuteHandlerForUnwind: sub rsp,0x28 (prolog 4 bytes), ALLOC_SMALL OpInfo=4. */
    g_rp_asm_unwind[1][0] = 0x01;
    g_rp_asm_unwind[1][1] = 4;
    g_rp_asm_unwind[1][2] = 1;
    g_rp_asm_unwind[1][3] = 0;
    g_rp_asm_unwind[1][4] = 4; g_rp_asm_unwind[1][5] = 0x42;
    g_rp_asm_rf[0].BeginAddress = (u32)((u64)(void (*)(void))RtlRaiseException - base);
    g_rp_asm_rf[0].EndAddress = (u32)((u64)RtlRaiseException_end - base);
    g_rp_asm_rf[0].UnwindData = (u32)((u64)g_rp_asm_unwind[0] - base);
    g_rp_asm_rf[1].BeginAddress = (u32)((u64)(void (*)(void *))RtlpExecuteHandlerForUnwind - base);
    g_rp_asm_rf[1].EndAddress = (u32)((u64)RtlpExecuteHandlerForUnwind_end - base);
    g_rp_asm_rf[1].UnwindData = (u32)((u64)g_rp_asm_unwind[1] - base);
    RtlAddFunctionTable(g_rp_asm_rf, 2, base);
    g_rp_except_inited = 1;
}
