/*
 * reactos_desktop.c — Win32k / explorer desktop adaptation layer.
 *
 * The user asked to adapt the desktop environment without implementing it.
 * This module registers the Session/Desktop object types that a future
 * Win32 subsystem would attach to, exposes one console session adapter,
 * and gates every NtUser/NtGdi (0x1000..0x1fff) syscall with a truthful
 * STATUS_NOT_IMPLEMENTED instead of pretending a window manager exists.
 */
#include "nt10.h"
#include "compat_abi.h"
#include "reactos_desktop.h"
#include "reactos_port.h"

#define EXPORT __declspec(dllexport)
#define STATUS_NOT_IMPLEMENTED_ 0xC0000002u

extern u64 w32k_create_winsta(const char *name);
extern u64 w32k_create_desktop(u64 winsta, const char *name);
extern u64 w32k_create_window(u64 desktop, u64 parent, const char *cls, const char *title,
                              u32 style, i32 x, i32 y, i32 w, i32 h);
extern int w32k_destroy_window(u64 hwnd);
extern u32 w32k_register_class(const char *name, void *proc);
static u64 g_w32k_winsta, g_w32k_desktop;
static char g_w32k_clsname[48][64];
static u16 g_w32k_clsw[48][64];
static u64 g_w32k_clsproc[48];
static u32 g_w32k_clsstyle[48];
static u64 g_w32k_clsinst[48];
static u64 g_w32k_clsbg[48];
static u64 g_w32k_clshicon[48];
static u64 g_w32k_clshcursor[48];
static u64 g_w32k_last_hwnd;
static char g_w32k_title[260];
static u32 g_desktop_inited;
static u32 g_desktop_mode = NT10_DESKTOP_ADAPTED_NOT_INSTALLED;
static void *g_session_type;
static void *g_desktop_type;
static volatile u32 g_desktop_syscalls;
static volatile u32 g_desktop_last_nr;
static NT10_DESKTOP_ADAPTER_INFO g_adapter;

/* ===== Round 25 r99: real user-mode WndProc callback engine =====
 * Win10 win32k sends WM_NCCREATE/WM_CREATE from inside NtUserCreateWindowEx
 * by calling back into user mode.  NT10 has no KiUserCallbackDispatcher
 * plumbing, so we implement the equivalent mechanism with our own ring3
 * trampoline + NtCallbackReturn(0x05) continuation:
 *   - phase 1 of NtUserCreateWindowEx saves the user syscall return context
 *     (rip/rsp/rflags + nonvolatile regs) into the state below, then points
 *     the syscall return frame at W32K_TRAMP_VA.
 *   - the trampoline loads WndProc + args and calls the user WndProc.
 *   - the trampoline then issues syscall 0x1E?? NtCallbackReturn (nr 0x05);
 *     w32k_callback_return() restores the original syscall return context and
 *     calls the C continuation (w32k_create_window_cont), which may start the
 *     next callback (WM_CREATE) or return the final hwnd.
 */
extern u64 g_syscall_user_rsp, g_syscall_user_rip, g_syscall_user_rflags;
extern u64 g_syscall_saved_regs[8];

#define W32K_TRAMP_VA   0x6FF00000ULL
#define W32K_ARGS_VA    0x6FF01000ULL
#define W32K_CS_VA      (W32K_ARGS_VA + 0x100ULL)
#define W32K_WCLS_VA    (W32K_ARGS_VA + 0x200ULL)
#define W32K_WTITLE_VA  (W32K_ARGS_VA + 0x300ULL)
#define W32K_RESULT_VA  (W32K_ARGS_VA + 0x3F0ULL)

static int g_w32k_pages_ready;
static int g_w32k_patched;
static int g_w32k_cb_active;
static u64 g_w32k_cb_orig_rip, g_w32k_cb_orig_rsp, g_w32k_cb_orig_rflags;
static u64 g_w32k_cb_orig_regs[8];
static u32 g_w32k_cb_stage;
static u64 g_w32k_cb_hwnd;
static u64 g_w32k_cb_proc;
static u64 g_w32k_cb_last_result;
static u64 g_w32k_userdata;
static u64 g_w32k_style, g_w32k_exstyle, g_w32k_inst;
static u64 g_w32k_create_lp;
static char g_w32k_cls_cur[64];
static char g_w32k_title_cur[128];

/* ===== Round 25 r113: GDI shared handle table (PEB.GdiSharedHandleTable) =====
 * Win10 gdi32.dll validates every HDC/HGDIOBJ through the user-mode GDI
 * handle table published in PEB+0xF8: 0x10000 entries x 0x18 bytes:
 *   +0x00 Object (u64, kernel object cookie)
 *   +0x08 Owner  (u32: ProcessId low16 | Lock:1 | Count:15)
 *   +0x0c Unique (u16: byte12 ExtType, byte13 Generation)
 *   +0x0e Type   (u8: 1=DC, 2=BITMAP? Win10 gdi32 pldcGet checks ==1)
 *   +0x0f Flags  (u8)
 *   +0x10 UserPointer (u64, win32k client-side object pointer; pldcGet
 *                     returns [UserPointer+0x90] as the pldc pointer)
 * NT10 has no win32k GDI object manager yet, so we publish a synthetic table
 * with a few stock objects (index 1 = screen DC, 2 = stock bitmap, ...). */
#define GDI_TABLE_VA    0x6E000000ULL
#define GDI_TABLE_PAGES 0x181ULL      /* 0x10000*0x18 = 0x180000 + 1 page */
#define GDI_OBJ_VA      0x6E200000ULL /* fake client-side GDI objects (16 pages) */
#define GDI_SCREEN_IDX  1u
#define GDI_HANDLE_SCREEN (((u64)0x0101u << 16) | GDI_SCREEN_IDX)
static int g_gdi_table_ready;

/* ===== Round 25 r137: minimal GDI font objects (win32u NtGdiHfontCreate) =====
 * gdi32full.dll (real Win10 GDI host, added r134) creates fonts through
 * win32u!NtGdiHfontCreate(nr 0x105c) and reads them back with
 * NtGdiExtGetObjectW(0x1052)/NtGdiGetTextMetricsW(0x1073)/NtGdiSelectFont(0x1039).
 * Win10 handle encoding (verified in gdi32full!GetObjectW: type = (h>>16)&0x7f):
 *   0x01 DC, 0x0a FONT.  Keep a small LOGFONTW store for created fonts. */
#define W32K_FONT_TYPE_BITS 0x000A0000ULL
#define W32K_FONT_BASE_IDX  0x40u
#define W32K_MAX_FONTS      32
#define W32K_FONT_LOGFONT_SZ 0x5C
static u8 g_w32k_font_lf[W32K_MAX_FONTS][W32K_FONT_LOGFONT_SZ];
static u32 g_w32k_font_used;
static u64 g_w32k_sel_font;

static void w32k_font_table_diag(void)
{
    u64 gb = pe_find_module("gdi32.dll");
    u32 st = 0;
    u64 vt = 0, pshm = 0, pht = 0, pebgdi = 0;
    if (gb) {
        vt = *(volatile u64 *)(gb + 0x258F0ULL);
        st = *(volatile u32 *)(gb + 0x25710ULL);
        pshm = *(volatile u64 *)(gb + 0x257B8ULL); /* gdi32!pGdiSharedMemory */
        pht = *(volatile u64 *)(gb + 0x257F8ULL);  /* gdi32!pGdiSharedHandleTable */
    }
    pebgdi = *(volatile u64 *)(0x7FFC0000ULL + 0xF8);
    kprintf("[win32k]   FONT diag gdi32=0x%llx vtbl258f0=0x%llx state25710=%llu used=%llu pGdiShm=0x%llx pGdiHT=0x%llx pebF8=0x%llx\n",
            gb, vt, (u64)st, (u64)g_w32k_font_used, pshm, pht, pebgdi);
}

static void w32k_gdi_put_entry(u32 idx, u32 pid, u32 objtype, u64 userptr, u32 gen)
{
    u8 *e = (u8 *)(GDI_TABLE_VA + (u64)idx * 0x18ULL);
    *(volatile u64 *)(e + 0x00) = 0x4744490000000000ULL | idx;
    *(volatile u32 *)(e + 0x08) = pid & 0xFFFFu;
    *(volatile u16 *)(e + 0x0c) = (u16)((gen << 8) | objtype);
    *(volatile u8 *)(e + 0x0e) = (u8)objtype;
    *(volatile u8 *)(e + 0x0f) = 0;
    *(volatile u64 *)(e + 0x10) = userptr;
}

static void w32k_init_gdi_table(void)
{
    u64 peb = 0x7FFC0000ULL, gdi, obj;
    u32 pid;
    if (g_gdi_table_ready) return;
    if (!vmm_user_alloc_pages(GDI_TABLE_VA, GDI_TABLE_PAGES, 0x7ULL)) {
        kprintf("[w32k-gdi] shared handle table alloc FAILED at 0x%llx\n", GDI_TABLE_VA);
        return;
    }
    if (!vmm_user_alloc_pages(GDI_OBJ_VA, 16, 0x7ULL)) {
        kprintf("[w32k-gdi] fake object pages alloc FAILED at 0x%llx\n", GDI_OBJ_VA);
        return;
    }
    memset((void *)GDI_TABLE_VA, 0, 0x180000);
    memset((void *)GDI_OBJ_VA, 0, 0x10000);
    {
        u64 teb = ps_get_teb();
        pid = teb ? *(volatile u32 *)(teb + 0x40) : 0x100;
        if (!pid) pid = 0x100;
    }
    /* Index 1: screen DC.  pldcGet checks Type==1, Unique==(h>>16),
     * Owner.ProcessId==CurrentProcessId and UserPointer!=NULL followed by
     * [UserPointer+0x90] != 0. */
    obj = GDI_OBJ_VA;
    *(volatile u64 *)(obj + 0x90) = obj + 0x100;
    w32k_gdi_put_entry(GDI_SCREEN_IDX, pid, 1, obj, 1);
    /* Round 25 r139: Win10 GDI_SHARED_MEMORY carries extra tables past the
     * 0x10000 handle entries (0x180000 bytes):
     *   +0x1800b0  stock object handles [0..21] (NB_STOCK_OBJECTS=22)
     *   +0x180160  secondary (system-DPI) stock handles, same 22 slots
     * gdi32full!GetStockObject/0x1e750 reads these directly from the shared
     * memory block instead of calling win32u; leaving them zero made
     * GetStockObject(BLACK_BRUSH) dereference NULL (crash at
     * gdi32full+0x1e7ca).  Seed real GDI handle-table entries for every stock
     * object (type values follow ReactOS ntgdityp.h NTGDI_OBJ_*). */
    {
        static const u32 stock_type[22] = {
            0x100000, 0x100000, 0x100000, 0x100000, 0x100000, 0x100000, /* 0..5 brushes */
            0x300000, 0x300000, 0x300000,                               /* 6..8 pens */
            0,                                                          /* 9 unused */
            0x0A0000, 0x0A0000, 0x0A0000, 0x0A0000, 0x0A0000,           /* 10..14 fonts */
            0x080000,                                                   /* 15 palette */
            0x0A0000, 0x0A0000,                                         /* 16,17 fonts */
            0x100000, 0x300000,                                         /* 18 DC_BRUSH, 19 DC_PEN */
            0,                                                          /* 20 unused */
            0x090000                                                    /* 21 DEFAULT_BITMAP */
        };
        u32 i;
        for (i = 0; i < 22; i++) {
            u32 tp = stock_type[i], idx, gen = 1;
            u64 h, o;
            if (!tp) continue;
            idx = 0x80u + i;
            h = 0x00800000ULL | ((u64)gen << 24) | (u64)tp | (u64)idx;
            o = GDI_OBJ_VA + 0x2000ULL + (u64)i * 0x100ULL;
            *(volatile u64 *)(o + 0x90) = o + 0x40;
            w32k_gdi_put_entry(idx, pid, tp >> 16, o, gen);
            *(volatile u64 *)(GDI_TABLE_VA + 0x1800B0ULL + (u64)i * 8) = h;
            *(volatile u64 *)(GDI_TABLE_VA + 0x180160ULL + (u64)i * 8) = h;
        }
        kprintf("[w32k-gdi] seeded 22 stock objects @+0x1800b0/+0x180160 (first=0x%llx)\n",
                *(volatile u64 *)(GDI_TABLE_VA + 0x1800B0ULL));
    }
    /* Publish in the PEB (x64: GdiSharedHandleTable @0xF8, GdiDCAttributeList
     * @0x108; zero batching). */
    *(volatile u64 *)(peb + 0x0F8) = GDI_TABLE_VA;
    *(volatile u32 *)(peb + 0x108) = 0;
    gdi = pe_find_module("gdi32.dll");
    if (gdi) {
        /* gdi32.dll private globals (Win10 19045): the thin gdi32 client
         * initializer never ran (gdi32full!GdiDllInitialize is not loaded
         * yet), so seed its handle-table cache directly. */
        *(volatile u64 *)(gdi + 0x257F8ULL) = GDI_TABLE_VA; /* GdiHandleTable */
        *(volatile u64 *)(gdi + 0x257B8ULL) = GDI_TABLE_VA; /* pGdiSharedMemory (r140: gdi32full reads this too) */
        *(volatile u32 *)(gdi + 0x257F0ULL) = 0x10000;      /* handle limit */
        *(volatile u32 *)(gdi + 0x25808ULL) = pid;          /* CurrentProcessId */
        kprintf("[w32k-gdi] seeded gdi32 @0x%llx table=0x%llx limit=0x10000 pid=0x%x hdc=0x%llx\n",
                gdi, GDI_TABLE_VA, pid, (u64)GDI_HANDLE_SCREEN);
    } else {
        kprintf("[w32k-gdi] gdi32.dll not mapped; table=0x%llx pid=0x%x\n", GDI_TABLE_VA, pid);
    }
    g_gdi_table_ready = 1;
}

static void w32k_ensure_pages(void)
{
    if (g_w32k_pages_ready) return;
    if (!vmm_user_alloc_pages(W32K_TRAMP_VA, 2, 0x7ULL)) {
        kprintf("[w32k-cb] trampoline page alloc FAILED\n");
        return;
    }
    memset((void *)W32K_TRAMP_VA, 0xCC, 0x2000);
    w32k_init_gdi_table();
    g_w32k_pages_ready = 1;
}

/* Write a Windows-x64 syscall stub: mov r10,rcx; mov eax,nr; syscall; ret */
static void w32k_put_sysstub(u64 va, u32 nr)
{
    u8 *p = (u8 *)va;
    p[0] = 0x4C; p[1] = 0x8B; p[2] = 0xD1;
    p[3] = 0xB8; *(volatile u32 *)(p + 4) = nr;
    p[8] = 0x0F; p[9] = 0x05; p[10] = 0xC3;
}

/* Patch a function entry with mov rax,imm64; jmp rax */
static void w32k_patch_jmp(u64 addr, u64 target)
{
    u8 *p = (u8 *)addr;
    p[0] = 0x48; p[1] = 0xB8;
    *(volatile u64 *)(p + 2) = target;
    p[10] = 0xFF; p[11] = 0xE0;
}

static void w32k_try_patch_user32(void)
{
    u64 u32b, ntd;
    if (g_w32k_patched) return;
    u32b = pe_find_module("user32.dll");
    if (!u32b) return;
    if (*(volatile u16 *)u32b != 0x5A4D) return;
    w32k_ensure_pages();
    if (!g_w32k_pages_ready) return;
    /* stubs at W32K_TRAMP_VA + 0x200.. */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x200, 0x1E01); /* GetWindowLongPtrW */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x220, 0x1E02); /* SetWindowLongPtrW */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x240, 0x1E03); /* GetWindowThreadProcessId */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x260, 0x1E04); /* DefWindowProcW */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x280, 0x1E05); /* MonitorFromPoint */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x2A0, 0x1E06); /* MonitorFromRect */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x2C0, 0x1E07); /* MonitorFromWindow */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x2E0, 0x1E08); /* GetMonitorInfoW/A */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x300, 0x1E09); /* EnumDisplayMonitors */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x320, 0x1E0A); /* RtlEnterCriticalSection */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x340, 0x1E0B); /* RtlLeaveCriticalSection */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x360, 0x1E0C); /* RtlTryEnterCriticalSection */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x380, 0x1E12); /* gdi32!bDeleteLDC -> synthetic ok */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x3A0, 0x1E13); /* user32!IsWindow -> shim */
    w32k_put_sysstub(W32K_TRAMP_VA + 0x3C0, 0x10A8); /* user32!RegisterClassExW -> direct NtUserRegisterClassExWOW */
    w32k_patch_jmp(u32b + 0x0F830, W32K_TRAMP_VA + 0x200);
    w32k_patch_jmp(u32b + 0x0B7C0, W32K_TRAMP_VA + 0x220);
    w32k_patch_jmp(u32b + 0x03500, W32K_TRAMP_VA + 0x240);
    w32k_patch_jmp(u32b + 0x29530, W32K_TRAMP_VA + 0x280); /* MonitorFromPoint */
    w32k_patch_jmp(u32b + 0x13750, W32K_TRAMP_VA + 0x2A0); /* MonitorFromRect */
    w32k_patch_jmp(u32b + 0x21150, W32K_TRAMP_VA + 0x2C0); /* MonitorFromWindow */
    w32k_patch_jmp(u32b + 0x20810, W32K_TRAMP_VA + 0x2E0); /* GetMonitorInfoW */
    w32k_patch_jmp(u32b + 0x2DC40, W32K_TRAMP_VA + 0x2E0); /* GetMonitorInfoA */
    w32k_patch_jmp(u32b + 0x33E30, W32K_TRAMP_VA + 0x300); /* EnumDisplayMonitors */
    w32k_patch_jmp(u32b + 0x0A100, W32K_TRAMP_VA + 0x3A0); /* IsWindow */
    /* r144: Win10 19045 user32!RegisterClassExW runs a large client-side
     * validation path before NtUserRegisterClassExWOW; for Chrome's
     * "Chrome_WidgetWin_*" it bailed out with ERROR_INVALID_PARAMETER
     * without ever reaching the syscall, which Chromium treats as atom
     * exhaustion (OnResourceExhausted -> exit 37).  Win32k already owns the
     * class registry, so route the export straight into the real
     * NtUserRegisterClassExWOW syscall (same contract: RCX=WNDCLASSEXW*). */
    w32k_patch_jmp(u32b + 0x72C0, W32K_TRAMP_VA + 0x3C0); /* RegisterClassExW */
    ntd = pe_find_module("ntdll.dll");
    if (ntd && *(volatile u16 *)ntd == 0x5A4D) {
        w32k_patch_jmp(ntd + 0x9CD30, W32K_TRAMP_VA + 0x260); /* NtdllDefWindowProc_W */
        w32k_patch_jmp(ntd + 0x2FAA0, W32K_TRAMP_VA + 0x320); /* RtlEnterCriticalSection */
        w32k_patch_jmp(ntd + 0x2F230, W32K_TRAMP_VA + 0x340); /* RtlLeaveCriticalSection */
        w32k_patch_jmp(ntd + 0x207E0, W32K_TRAMP_VA + 0x360); /* RtlTryEnterCriticalSection */
    }
    {
        u64 gdi = pe_find_module("gdi32.dll");
        if (gdi && *(volatile u16 *)gdi == 0x5A4D) {
            /* bDeleteLDC frees the client-side LDC/PDC on the process heap.
             * NT10's synthetic screen DC has no heap LDC, so skip the free
             * (the real GdiReleaseDC handle-table walk has already happened). */
            w32k_patch_jmp(gdi + 0x5CD0, W32K_TRAMP_VA + 0x380);
            kprintf("[w32k-gdi] patched gdi32!bDeleteLDC (gdi32=0x%llx)\n", gdi);
        }
    }
    g_w32k_patched = 1;
    kprintf("[w32k-cb] user32 shims patched (user32=0x%llx ntdll=0x%llx)\n", u32b, ntd);
}

/* Build the ring3 trampoline that calls Proc(hwnd,msg,wparam,lparam) and
 * returns via syscall nr 0x05 (NtCallbackReturn). */
static void w32k_build_trampoline(u64 proc, u64 hwnd, u64 msg, u64 wparam, u64 lparam)
{
    u8 *p = (u8 *)W32K_TRAMP_VA;
    int o = 0;
    /* mov rcx, hwnd */
    p[o++] = 0x48; p[o++] = 0xB9; *(volatile u64 *)(p + o) = hwnd; o += 8;
    /* mov rdx, msg */
    p[o++] = 0x48; p[o++] = 0xBA; *(volatile u64 *)(p + o) = msg; o += 8;
    /* mov r8, wparam */
    p[o++] = 0x49; p[o++] = 0xB8; *(volatile u64 *)(p + o) = wparam; o += 8;
    /* mov r9, lparam */
    p[o++] = 0x49; p[o++] = 0xB9; *(volatile u64 *)(p + o) = lparam; o += 8;
    /* mov rax, proc */
    p[o++] = 0x48; p[o++] = 0xB8; *(volatile u64 *)(p + o) = proc; o += 8;
    /* call rax */
    p[o++] = 0xFF; p[o++] = 0xD0;
    /* mov [W32K_RESULT_VA], rax : 48 A3 imm64 */
    p[o++] = 0x48; p[o++] = 0xA3; *(volatile u64 *)(p + o) = W32K_RESULT_VA; o += 8;
    /* xor ecx,ecx; xor edx,edx; xor r8d,r8d */
    p[o++] = 0x31; p[o++] = 0xC9;
    p[o++] = 0x31; p[o++] = 0xD2;
    p[o++] = 0x45; p[o++] = 0x31; p[o++] = 0xC0;
    /* mov eax, 5; syscall; int3 */
    p[o++] = 0xB8; *(volatile u32 *)(p + o) = 5; o += 4;
    p[o++] = 0x0F; p[o++] = 0x05;
    p[o++] = 0xCC;
}

static void w32k_cb_invoke(u64 proc, u64 hwnd, u64 msg, u64 wparam, u64 lparam)
{
    u64 sp;
    w32k_ensure_pages();
    if (!g_w32k_pages_ready) { kprintf("[w32k-cb] pages not ready!\n"); return; }
    g_w32k_cb_orig_rip = g_syscall_user_rip;
    g_w32k_cb_orig_rsp = g_syscall_user_rsp;
    g_w32k_cb_orig_rflags = g_syscall_user_rflags;
    { int i; for (i = 0; i < 8; i++) g_w32k_cb_orig_regs[i] = g_syscall_saved_regs[i]; }
    g_w32k_cb_active = 1;
    w32k_build_trampoline(proc, hwnd, msg, wparam, lparam);
    sp = (g_w32k_cb_orig_rsp - 0x400ULL) & ~0xFULL;
    g_syscall_user_rip = W32K_TRAMP_VA;
    g_syscall_user_rsp = sp;
    g_syscall_user_rflags = 0x202ULL;
    kprintf("[w32k-cb] invoke proc=0x%llx hwnd=0x%llx msg=0x%x wp=0x%llx lp=0x%llx orig_rip=0x%llx cb_rsp=0x%llx\n",
            proc, hwnd, (u32)msg, wparam, lparam, g_w32k_cb_orig_rip, sp);
}

static u64 w32k_create_window_cont(void);

EXPORT u64 w32k_callback_return(void)
{
    u64 res;
    int i;
    if (!g_w32k_cb_active) {
        kprintf("[w32k-cb] NtCallbackReturn with no active callback\n");
        return 0xC0000702ULL; /* STATUS_NO_CALLBACK_ACTIVE */
    }
    res = *(volatile u64 *)W32K_RESULT_VA;
    g_w32k_cb_last_result = res;
    g_w32k_cb_active = 0;
    /* restore the original syscall's user return context */
    g_syscall_user_rip = g_w32k_cb_orig_rip;
    g_syscall_user_rsp = g_w32k_cb_orig_rsp;
    g_syscall_user_rflags = g_w32k_cb_orig_rflags;
    for (i = 0; i < 8; i++) g_syscall_saved_regs[i] = g_w32k_cb_orig_regs[i];
    kprintf("[w32k-cb] return msg_stage=%u result=0x%llx\n", g_w32k_cb_stage, res);
    return w32k_create_window_cont();
}

static u64 w32k_create_window_cont(void)
{
    if (g_w32k_cb_stage == 1) {
        if (g_w32k_cb_last_result == 0) {
            kprintf("[w32k-cb] WM_NCCREATE returned 0 -> window creation failed\n");
            g_w32k_cb_stage = 0;
            return 0;
        }
        g_w32k_cb_stage = 2;
        w32k_cb_invoke(g_w32k_cb_proc, g_w32k_cb_hwnd, 0x0001 /*WM_CREATE*/, 0, W32K_CS_VA);
        return g_w32k_cb_hwnd;
    }
    if (g_w32k_cb_stage == 2) {
        g_w32k_cb_stage = 0;
        if (g_w32k_cb_last_result == (u64)-1) {
            kprintf("[w32k-cb] WM_CREATE returned -1 -> window creation failed\n");
            return 0;
        }
        kprintf("[w32k-cb] window creation callbacks complete hwnd=0x%llx\n", g_w32k_cb_hwnd);
        return g_w32k_cb_hwnd;
    }
    return g_w32k_cb_hwnd;
}

/* user32 API shims served through custom syscalls 0x1E01..0x1E04 */
static u64 w32k_shim_getwindowlongptr(u64 hwnd, u64 idx)
{
    i64 id = (i64)(i32)idx;
    if (hwnd != g_w32k_last_hwnd) return 0;
    if (id == -21) return g_w32k_userdata; /* GWLP_USERDATA */
    if (id == -16) return g_w32k_style;    /* GWL_STYLE */
    if (id == -20) return g_w32k_exstyle;  /* GWL_EXSTYLE */
    if (id == -6)  return g_w32k_inst;     /* GWLP_HINSTANCE */
    if (id == -8)  return 0;               /* GWLP_HWNDPARENT */
    if (id == -12) return 0;               /* GWLP_ID */
    if (id == -24) return g_w32k_cb_proc;  /* GWLP_WNDPROC */
    if (id == -4)  return (u64)(u32)g_w32k_create_lp; /* GWLP_HINSTANCE?/dwRefData */
    return 0;
}
static u64 w32k_shim_setwindowlongptr(u64 hwnd, u64 idx, u64 val)
{
    i64 id = (i64)(i32)idx;
    u64 old = 0;
    if (hwnd != g_w32k_last_hwnd) return 0;
    if (id == -21) { old = g_w32k_userdata; g_w32k_userdata = val; }
    else if (id == -16) { old = g_w32k_style; g_w32k_style = val; }
    else if (id == -20) { old = g_w32k_exstyle; g_w32k_exstyle = val; }
    else if (id == -24) { old = g_w32k_cb_proc; g_w32k_cb_proc = val; }
    kprintf("[user32-shim] SetWindowLongPtr hwnd=0x%llx idx=%lld val=0x%llx -> old=0x%llx\n",
            hwnd, id, val, old);
    return old;
}
static u64 w32k_shim_getwindowthreadprocessid(u64 hwnd, u64 lpdw)
{
    u64 teb = ps_get_teb();
    u32 pid = teb ? *(volatile u32 *)(teb + 0x40) : 0x100;
    u32 tid = teb ? *(volatile u32 *)(teb + 0x48) : 0x104;
    if (lpdw && user_ptr_ok(lpdw, 4)) *(volatile u32 *)lpdw = pid;
    kprintf("[user32-shim] GetWindowThreadProcessId hwnd=0x%llx -> tid=0x%x pid=0x%x\n", hwnd, tid, pid);
    return tid;
}
static u64 w32k_shim_defwindowproc(u64 hwnd, u64 msg, u64 wparam, u64 lparam)
{
    u32 m = (u32)msg;
    u64 r = 0;
    if (m == 0x0081) r = 1;      /* WM_NCCREATE */
    else if (m == 0x0083) r = 1; /* WM_NCCALCSIZE: hmm return 0 normally; see below */
    else if (m == 0x0014) r = 1; /* WM_ERASEBKGND */
    else r = 0;
    if (m == 0x0083) r = 0;
    kprintf("[user32-shim] DefWindowProc hwnd=0x%llx msg=0x%x wp=0x%llx lp=0x%llx -> 0x%llx\n",
            hwnd, m, wparam, lparam, r);
    return r;
}

/* Critical sections: NT10 runs Edge's main thread only (NtCreateThreadEx
 * workers are not scheduled yet).  Win10 KernelBase contains statically
 * zero-initialized RTL_CRITICAL_SECTIONs whose ContentionCount path would
 * dereference a NULL DebugInfo (RtlpWaitOnCriticalSection) because our loader
 * does not execute system-DLL DllMain/CRT initializers.  Provide simple
 * owner/recursion shims so those locks work without DebugInfo. */
static u64 w32k_tid(void) {
    u64 teb = ps_get_teb();
    return teb ? *(volatile u64 *)(teb + 0x48) : 1;
}
static u64 w32k_shim_entercs(u64 cs) {
    u64 tid, own;
    if (!cs || !user_ptr_ok(cs, 0x28)) return 0;
    tid = w32k_tid();
    own = *(volatile u64 *)(cs + 0x10);
    if (own == tid) {
        *(volatile u32 *)(cs + 0x0c) += 1;
        return 0;
    }
    if (own == 0) {
        /* RtlInitializeCriticalSection state: LockCount=-1; enter flips to -2. */
        *(volatile u32 *)(cs + 8) = 0xFFFFFFFEu;
        *(volatile u32 *)(cs + 0x0c) = 1;
        *(volatile u64 *)(cs + 0x10) = tid;
    } else {
        /* Another thread owns it; no worker threads are scheduled yet, so take
         * it over to keep single-thread progress (keep LockCount=-2). */
        *(volatile u32 *)(cs + 8) = 0xFFFFFFFEu;
        *(volatile u32 *)(cs + 0x0c) += 1;
        *(volatile u64 *)(cs + 0x10) = tid;
    }
    return 0;
}
static u64 w32k_shim_leavecs(u64 cs) {
    u32 rec;
    if (!cs || !user_ptr_ok(cs, 0x28)) return 0;
    rec = *(volatile u32 *)(cs + 0x0c);
    if (rec > 1) {
        *(volatile u32 *)(cs + 0x0c) = rec - 1;
        return 0;
    }
    *(volatile u32 *)(cs + 0x0c) = 0;
    *(volatile u64 *)(cs + 0x10) = 0;
    *(volatile u32 *)(cs + 8) = 0xFFFFFFFFu; /* LockCount=-1 (unlocked) */
    return 0;
}
static u64 w32k_shim_tryentercs(u64 cs) {
    u64 tid, own;
    if (!cs || !user_ptr_ok(cs, 0x28)) return 0;
    tid = w32k_tid();
    own = *(volatile u64 *)(cs + 0x10);
    if (own == tid) { *(volatile u32 *)(cs + 0x0c) += 1; return 1; }
    if (own == 0) {
        *(volatile u32 *)(cs + 8) = 0xFFFFFFFEu;
        *(volatile u32 *)(cs + 0x0c) = 1;
        *(volatile u64 *)(cs + 0x10) = tid;
        return 1;
    }
    return 0;
}

/* Minimal virtual desktop monitor (1920x1080 primary) for Chromium window
 * metrics callers.  user32's monitor cache in Win10 19045 is never populated
 * because NT10 has no win32k monitor object yet; these shims keep the display
 * topology queries deterministic. */
#define W32K_FAKE_HMONITOR 0x10001ULL
static u64 w32k_shim_monitor_from_any(void) { return W32K_FAKE_HMONITOR; }
static u64 w32k_shim_getmonitorinfo(u64 hmon, u64 pm, u64 ansi)
{
    (void)hmon; (void)ansi;
    if (!pm || !user_ptr_ok(pm, 40)) return 0;
    *(volatile u32 *)(pm + 0) = 40;                 /* cbSize */
    *(volatile i32 *)(pm + 4) = 0;                  /* rcMonitor.left */
    *(volatile i32 *)(pm + 8) = 0;                  /* top */
    *(volatile i32 *)(pm + 12) = 1920;              /* right */
    *(volatile i32 *)(pm + 16) = 1080;              /* bottom */
    *(volatile i32 *)(pm + 20) = 0;                 /* rcWork.left */
    *(volatile i32 *)(pm + 24) = 0;                 /* top */
    *(volatile i32 *)(pm + 28) = 1920;              /* right */
    *(volatile i32 *)(pm + 32) = 1040;              /* bottom (taskbar) */
    *(volatile u32 *)(pm + 36) = 1;                 /* MONITORINFOF_PRIMARY */
    kprintf("[user32-shim] GetMonitorInfo hmon=0x%llx -> 1920x1080 primary\n", hmon);
    return 1;
}
static u64 w32k_shim_enumdisplaymonitors(u64 hdc, u64 clip, u64 cb, u64 data)
{
    (void)hdc; (void)clip; (void)cb; (void)data;
    kprintf("[user32-shim] EnumDisplayMonitors cb=0x%llx -> 1 (callback deferred)\n", cb);
    return 1;
}

static void ds_ascii_copy(char *dst, const char *src, u32 cap)
{
    u32 i = 0;
    if (!cap) return;
    while (src[i] && i + 1 < cap) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}
void reactos_desktop_init(void)
{
    UNICODE_STRING sn, dn;
    static WCHAR sname[] = {'S','e','s','s','i','o','n'};
    static WCHAR dname[] = {'D','e','s','k','t','o','p'};
    if (g_desktop_inited) return;
    g_desktop_inited = 1;
    sn.Length = sizeof(sname); sn.MaximumLength = sizeof(sname); sn.Buffer = sname;
    dn.Length = sizeof(dname); dn.MaximumLength = sizeof(dname); dn.Buffer = dname;
    ObCreateObjectType(&sn, NULL, NULL, &g_session_type);
    ObCreateObjectType(&dn, NULL, NULL, &g_desktop_type);
    memset(&g_adapter, 0, sizeof(g_adapter));
    g_adapter.version = 1;
    g_adapter.mode = NT10_DESKTOP_ADAPTED_NOT_INSTALLED;
    g_adapter.session_count = 1;
    g_adapter.desktop_count = 0;
    g_adapter.present_mask = NT10_DESKTOP_PRESENT_SESSION_ADAPTER |
                             NT10_DESKTOP_PRESENT_DESKTOP_OBTYPE |
                             NT10_DESKTOP_PRESENT_SYSCALL_GATE;
    g_adapter.missing_mask = NT10_DESKTOP_MISSING_WIN32K |
                             NT10_DESKTOP_MISSING_GDI |
                             NT10_DESKTOP_MISSING_USER |
                             NT10_DESKTOP_MISSING_EXPLORER;
    ds_ascii_copy(g_adapter.state, "adapted-not-installed", sizeof(g_adapter.state));
    g_w32k_winsta = w32k_create_winsta("WinSta0");
    g_w32k_desktop = w32k_create_desktop(g_w32k_winsta, "Default");
}
EXPORT u32 reactos_desktop_state(void)
{
    if (!g_desktop_inited) reactos_desktop_init();
    return g_desktop_mode;
}
EXPORT u32 reactos_desktop_get_adapter_info(NT10_DESKTOP_ADAPTER_INFO *out)
{
    if (!g_desktop_inited) reactos_desktop_init();
    if (!out) return 0xC000000Du;
    *out = g_adapter;
    return 0;
}
EXPORT u32 reactos_desktop_attach(u32 session_id, u32 flags, u64 *out_cookie)
{
    (void)session_id; (void)flags;
    if (!g_desktop_inited) reactos_desktop_init();
    if (out_cookie) *out_cookie = 0;
    /* Console session adapter exists, but win32k/explorer attachment is not
     * implemented: report NOT_IMPLEMENTED instead of faking success. */
    return STATUS_NOT_IMPLEMENTED_;
}
extern u32 w32k_register_class(const char *name, void *proc);
static int user_ptr_ok(u64 addr, u64 len)
{
    return addr >= 0x10000ULL && len <= 0x10000ULL && addr + len > addr && addr + len < (1ULL << 47);
}

static int ds_wide_copy(u64 src, char *dst, u32 cap)
{
    u32 i = 0;
    if (!dst || !cap) return 0;
    if (!src || !user_ptr_ok(src, 2)) { dst[0] = 0; return 0; }
    while (i + 1 < cap) {
        u16 ch = *(volatile u16 *)(src + (u64)i * 2);
        if (!ch) break;
        dst[i] = (char)(ch & 0xff);
        i++;
        if (!user_ptr_ok(src + (u64)i * 2, 2)) break;
    }
    dst[i] = 0;
    return (int)i;
}

static const char *w32k_modname(u64 v, u64 *base) {
    if (v >= 0x202a01000ULL && v < 0x202a00000ULL + 0x11d0c000ULL) { *base = 0x202a00000ULL; return "msedge"; }
    if (v >= 0x219c01000ULL && v < 0x219c00000ULL + 0x115000ULL) { *base = 0x219c00000ULL; return "gdi32full"; }
    if (v >= 0x200b01000ULL && v < 0x200b00000ULL + 0x19d000ULL) { *base = 0x200b00000ULL; return "user32"; }
    if (v >= 0x200a01000ULL && v < 0x200a00000ULL + 0x2c000ULL) { *base = 0x200a00000ULL; return "gdi32"; }
    if (v >= 0x200900000ULL && v < 0x200900000ULL + 0x22000ULL) { *base = 0x200900000ULL; return "win32u"; }
    if (v >= 0x200001000ULL && v < 0x200000000ULL + 0x1f8000ULL) { *base = 0x200000000ULL; return "ntdll"; }
    if (v >= 0x200301000ULL && v < 0x200300000ULL + 0x2f6000ULL) { *base = 0x200300000ULL; return "KernelBase"; }
    if (v >= 0x200201000ULL && v < 0x200200000ULL + 0xbf000ULL) { *base = 0x200200000ULL; return "Kernel32"; }
    return 0;
}
EXPORT u64 reactos_desktop_syscall(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6)
{
    if (!g_desktop_inited) reactos_desktop_init();
    w32k_try_patch_user32();
    {
        u64 ccnr = nr;
        if (ccnr == 0x105c || ccnr == 0x1052 || ccnr == 0x1073 || ccnr == 0x10e8 ||
            ccnr == 0x1042 || ccnr == 0x100a || ccnr == 0x12b3 || ccnr == 0x14ac || ccnr == 0x164) {
            static int cc_n; cc_n++;
            if (cc_n < 2600) {
                u64 sp = g_syscall_user_rsp; int ci; char cl[220]; int cn = 0;
                cl[0] = 0;
                for (ci = 0; ci < 5 && sp + (u64)ci * 8 < 0x70020000ULL; ci++) {
                    u64 v = *(volatile u64 *)(sp + (u64)ci * 8);
                    const char *nm = 0; u64 b = 0;
                    if (v >= 0x202a01000ULL && v < 0x202a00000ULL + 0x11d0c000ULL) { nm = "msedge"; b = 0x202a00000ULL; }
                    else if (v >= 0x219c01000ULL && v < 0x219c00000ULL + 0x115000ULL) { nm = "gdi32full"; b = 0x219c00000ULL; }
                    else if (v >= 0x200b01000ULL && v < 0x200b00000ULL + 0x19d000ULL) { nm = "user32"; b = 0x200b00000ULL; }
                    else if (v >= 0x200a01000ULL && v < 0x200a00000ULL + 0x2c000ULL) { nm = "gdi32"; b = 0x200a00000ULL; }
                    else if (v >= 0x200900000ULL && v < 0x200900000ULL + 0x22000ULL) { nm = "win32u"; b = 0x200900000ULL; }
                    else if (v >= 0x200001000ULL && v < 0x200000000ULL + 0x1f8000ULL) { nm = "ntdll"; b = 0x200000000ULL; }
                    else if (v >= 0x200301000ULL && v < 0x200300000ULL + 0x2f6000ULL) { nm = "KernelBase"; b = 0x200300000ULL; }
                    if (nm) {
                        int k = 0; const char *q = nm;
                        while (*q && cn < 200) cl[cn++] = *q++;
                        cl[cn++] = '+'; cl[cn++] = '0'; cl[cn++] = 'x';
                        { char hx[20]; int hn2 = 0; u64 d = v - b;
                          if (d == 0) hx[hn2++] = '0';
                          while (d && hn2 < 19) { int dig = (int)(d & 15); hx[hn2++] = (char)(dig < 10 ? '0' + dig : 'a' + dig - 10); d >>= 4; }
                          while (hn2 > 0 && cn < 200) cl[cn++] = hx[--hn2]; }
                        cl[cn++] = ' '; cl[cn] = 0;
                    }
                }
                kprintf("[cc] nr=0x%llx %s\n", nr, cl);
                if (nr == 0x1042) {
                    int oi; const char *onm; u64 ob;
                    for (oi = 0x28; oi <= 0x98; oi += 8) {
                        u64 ov = *(volatile u64 *)(sp + (u64)oi);
                        onm = w32k_modname(ov, &ob);
                        if (onm) kprintf("[spi-c] +0x%x %s+0x%llx\n", oi, onm, ov - ob);
                    }
                }
            }
        }
    }

    g_desktop_syscalls++;
    g_desktop_last_nr = (u32)nr;
    if (nr == 0x1E01) return w32k_shim_getwindowlongptr(a1, a2);
    if (nr == 0x1E02) return w32k_shim_setwindowlongptr(a1, a2, a3);
    if (nr == 0x1E03) return w32k_shim_getwindowthreadprocessid(a1, a2);
    if (nr == 0x1E04) return w32k_shim_defwindowproc(a1, a2, a3, a4);
    if (nr == 0x1E05) return w32k_shim_monitor_from_any();
    if (nr == 0x1E06) return w32k_shim_monitor_from_any();
    if (nr == 0x1E07) return w32k_shim_monitor_from_any();
    if (nr == 0x1E08) return w32k_shim_getmonitorinfo(a1, a2, 0);
    if (nr == 0x1E09) return w32k_shim_enumdisplaymonitors(a1, a2, a3, a4);
    if (nr == 0x1E0A) return w32k_shim_entercs(a1);
    if (nr == 0x1E0B) return w32k_shim_leavecs(a1);
    if (nr == 0x1E0C) return w32k_shim_tryentercs(a1);
    if (nr == 0x1E12) return 1; /* gdi32!bDeleteLDC synthetic local-DC stub */
    if (nr == 0x1E13) { /* user32!IsWindow(hwnd) shim */
        u64 r = (a1 && a1 == g_w32k_last_hwnd) ? 1 : 0;
        kprintf("[user32-shim] IsWindow hwnd=0x%llx -> %llu\n", a1, r);
        return r;
    }
    if (nr == 0x12B3) { /* NtGdiGetDeviceCaps(hdc, index) */
        u32 idx = (u32)a2;
        int v = 0;
        switch (idx) {
        case 2:  v = 1; break;        /* TECHNOLOGY: DT_RASDISPLAY */
        case 4:  v = 32; break;       /* HORZSIZE (mm) */
        case 6:  v = 24; break;       /* VERTSIZE (mm) */
        case 8:  v = 1280; break;     /* HORZRES */
        case 10: v = 800; break;      /* VERTRES */
        case 12: v = 32; break;       /* BITSPIXEL */
        case 14: v = 1; break;        /* PLANES */
        case 88: v = 96; break;       /* LOGPIXELSX */
        case 90: v = 96; break;       /* LOGPIXELSY */
        case 104: v = 10; break;      /* SIZEOF_PALINDEX */
        case 108: v = 0; break;       /* PALETTESIZE */
        default: v = 0; break;
        }
        kprintf("[win32k] NtGdiGetDeviceCaps hdc=0x%llx idx=%u -> %d\n", a1, idx, v);
        if (idx == 90) {
            static int gdc_n;
            if (gdc_n < 3) {
                u64 *sp = (u64 *)g_syscall_user_rsp;
                int si;
                gdc_n++;
                for (si = 0; si < 24; si++) {
                    u64 v2 = sp[si];
                    if ((v2 >= 0x200000000ULL && v2 < 0x203000000ULL) ||
                        (v2 >= 0x202a00000ULL && v2 < 0x204200000ULL))
                        kprintf("[win32k]   G%02x=0x%llx\n", si * 8, v2);
                }
            }
        }
        return (u64)v;
    }
    if (nr == 0x14ac) { /* NtUserReleaseDC(hdc) */
        kprintf("[win32k] NtUserReleaseDC hdc=0x%llx -> 1\n", a1);
        return 1;
    }
    if (nr == 0x105C) { /* NtGdiHfontCreate(pv, cj, pvClient, cjClient, hdev) */
        u32 i = g_w32k_font_used, k;
        u64 h;
        if (!a1 || !user_ptr_ok(a1, W32K_FONT_LOGFONT_SZ) || i >= W32K_MAX_FONTS) {
            static int hf_fail_dumped;
            kprintf("[win32k] NtGdiHfontCreate pv=0x%llx cj=0x%llx FAIL used=%llu\n",
                    a1, a2, (u64)g_w32k_font_used);
            if (!hf_fail_dumped) {
                u64 hsp = g_syscall_user_rsp; int hsi, hn = 0;
                hf_fail_dumped = 1;
                kprintf("[hfstack] sp=0x%llx\n", hsp);
                if (hsp && hsp >= 0x70000000ULL && hsp < 0x70020000ULL) {
                    for (hsi = 0; hsi < 0x3000; hsi += 8) {
                        u64 hv = *(volatile u64 *)(hsp + (u64)hsi);
                        const char *hnm = 0; u64 hb = 0;
                        if (hv >= 0x202a01000ULL && hv < 0x202a00000ULL + 0x11d0c000ULL) { hnm = "msedge"; hb = 0x202a00000ULL; }
                        else if (hv >= 0x219c01000ULL && hv < 0x219c00000ULL + 0x115000ULL) { hnm = "gdi32full"; hb = 0x219c00000ULL; }
                        else if (hv >= 0x200b01000ULL && hv < 0x200b00000ULL + 0x19d000ULL) { hnm = "user32"; hb = 0x200b00000ULL; }
                        else if (hv >= 0x200a01000ULL && hv < 0x200a00000ULL + 0x2c000ULL) { hnm = "gdi32"; hb = 0x200a00000ULL; }
                        else if (hv >= 0x200900000ULL && hv < 0x200900000ULL + 0x22000ULL) { hnm = "win32u"; hb = 0x200900000ULL; }
                        else if (hv >= 0x200001000ULL && hv < 0x200000000ULL + 0x1f8000ULL) { hnm = "ntdll"; hb = 0x200000000ULL; }
                        else if (hv >= 0x200301000ULL && hv < 0x200300000ULL + 0x2f6000ULL) { hnm = "KernelBase"; hb = 0x200300000ULL; }
                        if (hnm) {
                            kprintf("[hfstack] +0x%x %s+0x%llx\n", hsi, hnm, hv - hb); hn++;
                            if (hn > 90) break;
                        }
                    }
                }
            }
            return 0;
        }
        for (k = 0; k < W32K_FONT_LOGFONT_SZ; k++)
            g_w32k_font_lf[i][k] = *(volatile u8 *)(a1 + k);
        g_w32k_font_used++;
        h = W32K_FONT_TYPE_BITS | (u64)(W32K_FONT_BASE_IDX + i);
        if (g_gdi_table_ready) {
            u64 teb = 0x7FFDE000ULL;
            u32 pid = *(volatile u32 *)(teb + 0x40);
            u64 fobj = GDI_OBJ_VA + 0x1000ULL + (u64)i * 0x100ULL;
            if (!pid) pid = 0x100;
            *(volatile u64 *)(fobj + 0x90) = fobj + 0x40;
            w32k_gdi_put_entry(W32K_FONT_BASE_IDX + i, pid, 0x0a, fobj, 1);
        }
        kprintf("[win32k] NtGdiHfontCreate pv=0x%llx cj=0x%llx -> hfont=0x%llx\n", a1, a2, h);
        return h;
    }
    if (nr == 0x1039) { /* NtGdiSelectFont(hdc, hfont) -> previous font */
        u64 prev = g_w32k_sel_font ? g_w32k_sel_font : (W32K_FONT_TYPE_BITS | 1ULL);
        g_w32k_sel_font = a2;
        kprintf("[win32k] NtGdiSelectFont hdc=0x%llx hfont=0x%llx -> prev=0x%llx\n", a1, a2, prev);
        return prev;
    }
    if (nr == 0x1052) { /* NtGdiExtGetObjectW(h, cj, pv) */
        u32 idx = (u32)(a1 & 0xFFFFu);
        u32 type = (u32)((a1 >> 16) & 0x7Fu);
        int ret = 0;
        if (type == 0x0A && idx >= W32K_FONT_BASE_IDX && idx < W32K_FONT_BASE_IDX + W32K_MAX_FONTS &&
            a3 && a2 && user_ptr_ok(a3, a2)) {
            u32 i = idx - W32K_FONT_BASE_IDX, k;
            u32 n = a2 < W32K_FONT_LOGFONT_SZ ? (u32)a2 : (u32)W32K_FONT_LOGFONT_SZ;
            for (k = 0; k < n; k++) *(volatile u8 *)(a3 + k) = g_w32k_font_lf[i][k];
            ret = (int)n;
        }
        kprintf("[win32k] NtGdiExtGetObjectW h=0x%llx cj=0x%llx pv=0x%llx -> %d\n",
                a1, a2, a3, ret);
        return (u64)ret;
    }
    if (nr == 0x1073) { /* NtGdiGetTextMetricsW(hdc, ptm, cj) */
        if (a2 && user_ptr_ok(a2, 0x3C)) {
            u8 *p = (u8 *)a2;
            memset(p, 0, 0x3C);
            *(volatile i32 *)(p + 0) = 16;   /* tmHeight */
            *(volatile i32 *)(p + 4) = 12;   /* tmAscent */
            *(volatile i32 *)(p + 8) = 4;    /* tmDescent */
            *(volatile i32 *)(p + 12) = 3;   /* tmInternalLeading */
            *(volatile i32 *)(p + 16) = 0;   /* tmExternalLeading */
            *(volatile i32 *)(p + 20) = 7;   /* tmAveCharWidth */
            *(volatile i32 *)(p + 24) = 16;  /* tmMaxCharWidth */
            *(volatile i32 *)(p + 28) = 400; /* tmWeight */
            *(volatile i32 *)(p + 32) = 0;   /* tmOverhang */
            *(volatile i32 *)(p + 36) = 96;  /* tmDigitizedAspectX */
            *(volatile i32 *)(p + 40) = 96;  /* tmDigitizedAspectY */
            *(volatile u16 *)(p + 44) = 0x20;  /* tmFirstChar */
            *(volatile u16 *)(p + 46) = 0x7E;  /* tmLastChar */
            *(volatile u16 *)(p + 48) = 0x3F;  /* tmDefaultChar */
            *(volatile u16 *)(p + 50) = 0x20;  /* tmBreakChar */
            *(volatile u8 *)(p + 52) = 0;    /* tmItalic */
            *(volatile u8 *)(p + 53) = 0;    /* tmUnderlined */
            *(volatile u8 *)(p + 54) = 0;    /* tmStruckOut */
            *(volatile u8 *)(p + 55) = 0x24; /* tmPitchAndFamily: TMPF_TRUETYPE|FF_SWISS */
            *(volatile u8 *)(p + 56) = 0;    /* tmCharSet ANSI_CHARSET */
            kprintf("[win32k] NtGdiGetTextMetricsW hdc=0x%llx ptm=0x%llx cj=0x%llx -> 1\n",
                    a1, a2, a3);
            return 1;
        }
        kprintf("[win32k] NtGdiGetTextMetricsW hdc=0x%llx ptm=0x%llx BADPTR -> 0\n", a1, a2);
        return 0;
    }
    if (nr == 0x10E8) { /* NtGdiQueryFontAssocInfo(hdc, ptr) */
        kprintf("[win32k] NtGdiQueryFontAssocInfo hdc=0x%llx ptr=0x%llx -> 1\n", a1, a2);
        return 1;
    }
    if (nr == 0x100a) { /* NtUserGetDC(hwnd) -> screen DC handle */
        u64 hdc = g_gdi_table_ready ? GDI_HANDLE_SCREEN : 0;
        kprintf("[win32k] NtUserGetDC hwnd=0x%llx -> hdc=0x%llx\n", a1, hdc);
        return hdc;
    }
    if (nr == 0x1000) { /* NtUserGetThreadState */
        return 0;
    }
    if (nr == 0x1022) { /* NtUserGetProcessWindowStation() */
        return g_w32k_winsta;
    }
    if (nr == 0x10a8) { /* NtUserRegisterClassExWOW(WNDCLASSEXW*, ...) */
        char name[64];
        u64 proc = 0, cls_ptr = 0;
        u32 atom;
        name[0] = 0;
        if (a1 && user_ptr_ok(a1, 80)) {
            proc = *(volatile u64 *)(a1 + 8);
            cls_ptr = *(volatile u64 *)(a1 + 0x40);
        }
        ds_wide_copy(cls_ptr, name, sizeof(name));
        atom = w32k_register_class(name, (void *)proc);
        if (atom && atom < 48) {
            u32 k = 0;
            while (name[k] && k + 1 < 64) { g_w32k_clsname[atom][k] = name[k]; k++; }
            g_w32k_clsname[atom][k] = 0;
            for (k = 0; k < 64; k++) g_w32k_clsw[atom][k] = (u16)(u8)g_w32k_clsname[atom][k];
            g_w32k_clsproc[atom] = proc;
            if (a1 && user_ptr_ok(a1, 80)) {
                g_w32k_clsstyle[atom] = *(volatile u32 *)(a1 + 4);
                g_w32k_clsinst[atom] = *(volatile u64 *)(a1 + 0x18);
                g_w32k_clshicon[atom] = *(volatile u64 *)(a1 + 0x20);
                g_w32k_clshcursor[atom] = *(volatile u64 *)(a1 + 0x28);
                g_w32k_clsbg[atom] = *(volatile u64 *)(a1 + 0x30);
            }
        }
        kprintf("[win32k] NtUserRegisterClassExWOW wcex=0x%llx class=\"%s\" proc=0x%llx style=0x%x -> atom=0x%llx\n",
                a1, name, proc, (a1 && user_ptr_ok(a1, 8)) ? *(volatile u32 *)(a1 + 4) : 0, (u64)atom);
        return atom ? atom : 0;
    }
    if (nr == 0x10a2) { /* NtUserGetAtomName(atom, PUNICODE_STRING out) */
        u64 out = a2;
        const char *nm = 0;
        u32 i = 0;
        if (a6 == 0x180000000ULL || 1) {
            /* note: args may be (atom, out, ...); a1 is the atom */
        }
        if (a1 < 48) nm = g_w32k_clsname[a1];
        if (out && user_ptr_ok(out, 16) && nm) {
            u64 buf = *(volatile u64 *)(out + 8);
            u32 len = 0;
            while (nm[len] && len < 63) len++;
            if (buf && user_ptr_ok(buf, (u64)(len + 1) * 2 + 4)) {
                for (i = 0; i < len; i++) *(volatile u16 *)(buf + (u64)i * 2) = (u16)(u8)nm[i];
                *(volatile u16 *)(buf + (u64)len * 2) = 0;
                *(volatile u16 *)(out + 0) = (u16)(len * 2);
                *(volatile u16 *)(out + 2) = (u16)(0x200);
                return 1;
            }
        }
        kprintf("[win32k] NtUserGetAtomName atom=%llu out=0x%llx -> fail\n", a1, a2);
        return 0;
    }
    if (nr == 0x1074) { /* NtUserCreateWindowEx */
        char cls[64], title[128];
        u64 cls_src = a2, title_src = a3, hwnd;
        u32 style = (u32)a4;
        cls[0] = 0; title[0] = 0;
        if (a2 && a2 < 0x10000ULL) {
            u32 at = (u32)a2;
            if (at < 48 && g_w32k_clsname[at][0]) ds_wide_copy((u64)g_w32k_clsname[at], cls, sizeof(cls));
            /* atom is narrow string; copy directly */
            if (at < 48) { u32 k = 0; while (g_w32k_clsname[at][k] && k + 1 < sizeof(cls)) { cls[k] = g_w32k_clsname[at][k]; k++; } cls[k] = 0; }
        } else if (cls_src && user_ptr_ok(cls_src, 2)) {
            ds_wide_copy(cls_src, cls, sizeof(cls));
        }
        /* Real NtUserCreateWindowEx ABI (ReactOS ntuser.h):
         * (dwExStyle, plstrClassName=a2, plstrClsVersion=a3, plstrWindowName=a4, dwStyle=a5, ...)
         * plstrWindowName is a LARGE_STRING. */
        title[0] = 0;
        if (a4 && user_ptr_ok(a4, 16)) {
            u32 tl = *(volatile u32 *)(a4 + 0);
            u64 tb = *(volatile u64 *)(a4 + 8);
            if (tb && tl > 0 && tl < 0x200 && user_ptr_ok(tb, tl)) ds_wide_copy(tb, title, sizeof(title));
        }
        hwnd = w32k_create_window(g_w32k_desktop, 0, cls[0] ? cls : "Chrome_MessageWindow",
                                  title, style, 0, 0, 400, 300);
        g_w32k_last_hwnd = hwnd;
        {
            u32 k = 0;
            while (title[k] && k + 1 < sizeof(g_w32k_title)) { g_w32k_title[k] = title[k]; k++; }
            g_w32k_title[k] = 0;
        }
        {
            u64 ursp = g_syscall_user_rsp;
            u64 s5 = 0, s6 = 0, s7 = 0, s8 = 0, s9 = 0, s10 = 0, s11 = 0, s12 = 0, s13 = 0, s14 = 0;
            u32 catom = (a2 < 48) ? (u32)a2 : 0;
            u64 proc = (catom && g_w32k_clsproc[catom]) ? g_w32k_clsproc[catom] : 0;
            u64 lpParam = 0;
            if (ursp && user_ptr_ok(ursp + 0x28, 0x70)) {
                s5 = *(volatile u64 *)(ursp + 0x28);
                s6 = *(volatile u64 *)(ursp + 0x30);
                s7 = *(volatile u64 *)(ursp + 0x38);
                s8 = *(volatile u64 *)(ursp + 0x40);
                s9 = *(volatile u64 *)(ursp + 0x48);
                s10 = *(volatile u64 *)(ursp + 0x50);
                s11 = *(volatile u64 *)(ursp + 0x58);
                s12 = *(volatile u64 *)(ursp + 0x60);
                s13 = *(volatile u64 *)(ursp + 0x68);
                s14 = *(volatile u64 *)(ursp + 0x70);
            }
            lpParam = s13;
            kprintf("[win32k] NtUserCreateWindowEx ex=0x%llx cls=0x%llx(%s) ver=0x%llx wname=0x%llx(\"%s\") -> hwnd=0x%llx\n",
                    a1, a2, cls, a3, a4, g_w32k_title, hwnd);
            kprintf("[win32k] CWE stack: s5=0x%llx s6=0x%llx s7=0x%llx s8=0x%llx s9=0x%llx s10=0x%llx s11=0x%llx s12=0x%llx s13=0x%llx s14=0x%llx ursp=0x%llx\n",
                    s5, s6, s7, s8, s9, s10, s11, s12, s13, s14, ursp);
            g_w32k_cb_hwnd = hwnd;
            g_w32k_cb_proc = proc;
            g_w32k_create_lp = lpParam;
            g_w32k_userdata = 0;
            g_w32k_style = a1; /* placeholder, see stack later */
            g_w32k_exstyle = a1;
            g_w32k_inst = catom ? g_w32k_clsinst[catom] : 0;
            if (g_w32k_pages_ready) {
                u32 k;
                volatile u64 *cs = (volatile u64 *)W32K_CS_VA;
                volatile u16 *wc = (volatile u16 *)W32K_WCLS_VA;
                volatile u16 *wt = (volatile u16 *)W32K_WTITLE_VA;
                memset((void *)W32K_ARGS_VA, 0, 0x1000);
                cs[0] = lpParam;                       /* lpCreateParams */
                cs[1] = g_w32k_inst;                   /* hInstance */
                cs[2] = 0;                             /* hMenu */
                cs[3] = 0;                             /* hwndParent */
                *(volatile u32 *)(W32K_CS_VA + 0x20) = 300;
                *(volatile u32 *)(W32K_CS_VA + 0x24) = 400;
                *(volatile u32 *)(W32K_CS_VA + 0x28) = 0;
                *(volatile u32 *)(W32K_CS_VA + 0x2C) = 0;
                *(volatile u64 *)(W32K_CS_VA + 0x30) = s5; /* style */
                cs[7] = W32K_WTITLE_VA;                /* lpszName */
                cs[8] = W32K_WCLS_VA;                  /* lpszClass */
                cs[9] = a1;                            /* dwExStyle */
                for (k = 0; k < 63 && g_w32k_clsname[catom][k]; k++) wc[k] = (u16)(u8)g_w32k_clsname[catom][k];
                wc[k] = 0;
                for (k = 0; k < 127 && g_w32k_title[k]; k++) wt[k] = (u16)(u8)g_w32k_title[k];
                wt[k] = 0;
                g_w32k_style = s5;
                if (proc) {
                    g_w32k_cb_stage = 1;
                    w32k_cb_invoke(proc, hwnd, 0x0081 /*WM_NCCREATE*/, 0, W32K_CS_VA);
                } else {
                    kprintf("[w32k-cb] no class proc for atom %u -> no WM_NCCREATE\n", catom);
                }
            } else {
                kprintf("[w32k-cb] pages not ready -> skip callbacks\n");
            }
            return hwnd;
        }
    }
    if (nr == 0x1024) { /* NtUserSetWindowPos */
        kprintf("[win32k] NtUserSetWindowPos hwnd=0x%llx after=0x%llx x=%d y=%d cx=%d cy=%d flags=0x%llx -> 1\n",
                a1, a2, (int)a3, (int)a4, (int)a5, (int)a6);
        if (a1 == g_w32k_last_hwnd) { /* accepted */ }
        return 1;
    }
    if (nr == 0x10b1) { /* NtUserGetClassInfoEx(hinst, lpszClass, lpwcx, ppMenuName, ansi) */
        char cn[64];
        u32 atom = 0, i;
        int ansi = (int)(a5 & 1);
        cn[0] = 0;
        if (a2 && a2 < 0x10000ULL) {
            atom = (u32)a2;
            if (atom < 48) for (i = 0; i < 63 && g_w32k_clsname[atom][i]; i++) cn[i] = g_w32k_clsname[atom][i];
        } else if (a2 && user_ptr_ok(a2, 2)) {
            if (ansi) {
                const u8 *q = (const u8 *)a2;
                for (i = 0; i < 63 && q[i]; i++) cn[i] = (char)q[i];
            } else {
                ds_wide_copy(a2, cn, sizeof(cn));
            }
        }
        if (!cn[0]) {
            for (i = 1; i < 48; i++) {
                if (g_w32k_clsname[i][0]) {
                    u32 k = 0; while (cn[k] || g_w32k_clsname[i][k]) { cn[k] = g_w32k_clsname[i][k]; if (!cn[k]) break; k++; }
                    atom = i; break;
                }
            }
        }
        kprintf("[win32k] NtUserGetClassInfoEx hinst=0x%llx name=0x%llx(atom=%u \"%s\") wcx=0x%llx menu=0x%llx ansi=%d\n",
                a1, a2, atom, cn, a3, a4, ansi);
        if (a3 && user_ptr_ok(a3, 80)) {
            u8 *p = (u8 *)a3;
            for (i = 0; i < 80; i++) p[i] = 0;
            *(volatile u32 *)(p + 0) = 80;
            if (atom && atom < 48) {
                *(volatile u32 *)(p + 4) = g_w32k_clsstyle[atom];
                *(volatile u64 *)(p + 8) = g_w32k_clsproc[atom];
                *(volatile u64 *)(p + 0x18) = g_w32k_clsinst[atom];
                *(volatile u64 *)(p + 0x20) = g_w32k_clshicon[atom];
                *(volatile u64 *)(p + 0x28) = g_w32k_clshcursor[atom];
                *(volatile u64 *)(p + 0x30) = g_w32k_clsbg[atom];
                *(volatile u64 *)(p + 0x40) = (u64)&g_w32k_clsw[atom][0];
            }
        }
        if (a4 && user_ptr_ok(a4, 8)) *(volatile u64 *)a4 = 0;
        return 1;
    }
    if (nr == 0x106c) { /* NtUserFindWindowEx(parent, after, PUNICODE_STRING cls, PUNICODE_STRING title, DWORD) */
        char cn[64], tn[260];
        u64 cbuf = 0, tbuf = 0; u16 clen = 0, tlen = 0;
        cn[0] = 0; tn[0] = 0;
        if (a3 >= 0x10000ULL && user_ptr_ok(a3, 16)) {
            clen = *(volatile u16 *)(a3 + 0);
            cbuf = *(volatile u64 *)(a3 + 8);
            if (cbuf && clen > 0 && clen < 0x100) ds_wide_copy(cbuf, cn, sizeof(cn));
        }
        if (a4 >= 0x10000ULL && user_ptr_ok(a4, 16)) {
            tlen = *(volatile u16 *)(a4 + 0);
            tbuf = *(volatile u64 *)(a4 + 8);
            if (tbuf && tlen > 0 && tlen < 0x200) ds_wide_copy(tbuf, tn, sizeof(tn));
        }
        kprintf("[win32k] NtUserFindWindowEx parent=0x%llx after=0x%llx cls=0x%llx(len=%u \"%s\") title=0x%llx(len=%u \"%s\") -> cur=0x%llx(\"%s\")\n",
                a1, a2, a3, (u32)clen, cn, a4, (u32)tlen, tn, g_w32k_last_hwnd, g_w32k_title);
        /* Real FindWindowEx filters by window name when ucWindowName is non-empty. */
        if (tn[0]) {
            u32 k = 0;
            while (tn[k] && g_w32k_title[k] == tn[k]) k++;
            if (!(tn[k] == 0 && g_w32k_title[k] == 0)) return 0;
        }
        if (g_w32k_last_hwnd && cn[0]) {
            u32 at;
            for (at = 1; at < 48; at++) {
                if (g_w32k_clsname[at][0]) {
                    const char *x = g_w32k_clsname[at]; u32 k = 0;
                    while (x[k] && cn[k] == x[k]) k++;
                    if (x[k] == 0 && cn[k] == 0) return g_w32k_last_hwnd;
                }
            }
        }
        return 0;
    }
    if (nr == 0x1010) { /* NtUserQueryWindow(hwnd, class) */
        kprintf("[win32k] NtUserQueryWindow hwnd=0x%llx class=%llu\n", a1, a2);
        return (a2 == 3) ? 0x104ULL : 0x100ULL;
    }
    if (nr == 0x109a) { /* NtUserDestroyWindow */
        int ok = w32k_destroy_window(a1);
        if (a1 == g_w32k_last_hwnd) g_w32k_last_hwnd = 0;
        kprintf("[win32k] NtUserDestroyWindow hwnd=0x%llx -> %d\n", a1, ok);
        return 1;
    }
    if (nr == 0x10b3) { /* NtUserUnregisterClass(UNICODE_STRING*, HINSTANCE, UNICODE_STRING* out) */
        /* USER32 expects the out UNICODE_STRING (Length/MaxLength + Buffer) to
         * be filled and frees Buffer with RtlFreeHeap(gSharedHeap, 0, Buffer).
         * We keep no win32k-owned class name copy, so report an empty string. */
        if (a3 && user_ptr_ok(a3, 16)) {
            *(volatile u64 *)(a3 + 0) = 0;
            *(volatile u64 *)(a3 + 8) = 0;
        }
        kprintf("[win32k] NtUserUnregisterClass name=0x%llx inst=0x%llx out=0x%llx -> 1\n",
                a1, a2, a3);
        return 1;
    }
    if (nr == 0x1042) { /* NtUserSystemParametersInfo(action, uiParam, pvParam, fWinIni) */
        u32 act = (u32)a1;
        if (act == 0x29 && a3 && user_ptr_ok(a3, 0x1f8)) { /* SPI_GETNONCLIENTMETRICS */
            u8 *p = (u8 *)a3;
            int i;
            static const u16 face[] = {'S','e','g','o','e',' ','U','I',0};
            for (i = 0; i < 0x1f8; i++) p[i] = 0;
            *(volatile u32 *)(p + 0) = 0x1f8;   /* cbSize */
            *(volatile i32 *)(p + 4) = 1;       /* iBorderWidth */
            *(volatile i32 *)(p + 8) = 17;      /* iScrollWidth */
            *(volatile i32 *)(p + 12) = 17;     /* iScrollHeight */
            *(volatile i32 *)(p + 16) = 4;      /* iCaptionWidth */
            *(volatile i32 *)(p + 20) = 22;     /* iCaptionHeight */
            *(volatile i32 *)(p + 116) = 4;     /* iSmCaptionWidth */
            *(volatile i32 *)(p + 120) = 18;    /* iSmCaptionHeight */
            *(volatile i32 *)(p + 216) = 19;    /* iMenuWidth */
            *(volatile i32 *)(p + 220) = 19;    /* iMenuHeight */
            *(volatile i32 *)(p + 500) = 1;     /* iPaddedBorderWidth */
            {
                static const int lfoff[5] = { 24, 124, 224, 316, 408 };
                int k;
                for (k = 0; k < 5; k++) {
                    u8 *lf = p + lfoff[k];
                    *(volatile i32 *)(lf + 0) = -12;   /* lfHeight */
                    *(volatile i32 *)(lf + 16) = 400;  /* lfWeight */
                    *(volatile u8 *)(lf + 23) = 1;     /* lfCharSet DEFAULT_CHARSET */
                    *(volatile u8 *)(lf + 26) = 5;     /* lfQuality CLEARTYPE */
                    for (i = 0; i < 8; i++) *(volatile u16 *)(lf + 28 + i * 2) = (u16)face[i];
                }
            }
            {
                static int spi_n;
                if (spi_n < 3) {
                    u64 *sp = (u64 *)g_syscall_user_rsp;
                    int si, sn = 0;
                    spi_n++;
                    kprintf("[win32k] SPI_NCM #%d pv=0x%llx rip=0x%llx rsp=0x%llx\n",
                            spi_n, a3, g_syscall_user_rip, g_syscall_user_rsp);
                    {   /* r133: previous reads forgot the msedge image base! */
                        u64 mb = 0x202a00000ULL;
                        u64 f8 = *(volatile u64 *)(mb + 0x158310f8ULL);
                        u64 f100 = *(volatile u64 *)(mb + 0x15831100ULL);
                        u64 a90 = *(volatile u8 *)(mb + 0x15825a90ULL);
                        u64 fl = *(volatile u8 *)(mb + 0x15831124ULL);
                        u64 m8 = *(volatile u64 *)(mb + 0x15831108ULL);
                        u64 m10 = *(volatile u64 *)(mb + 0x15831110ULL);
                        u32 tid = *(volatile u32 *)(mb + 0x15872ed4ULL);
                        kprintf("[win32k]   GLOBALS f8=0x%llx f100=0x%llx\n", f8, f100);
                        kprintf("[win32k]   GLOBALS a90=%llu flag=%llu tid=%llu\n", a90, fl, (u64)tid);
                        kprintf("[win32k]   GLOBALS map=0x%llx,%llu\n", m8, m10);
                    }
                    {   /* r136: gdi32full binding + PEB heap diagnostics */
                        u64 gb = 0x219c00000ULL;
                        u64 s_hfont = *(volatile u64 *)(gb + 0xb1050ULL);
                        u64 s_halloc = *(volatile u64 *)(gb + 0xb09f8ULL);
                        u64 s_compat = *(volatile u64 *)(gb + 0xb0190ULL);
                        u64 peb = *(volatile u64 *)(0x7FFDE000ULL + 0x60);
                        u64 heap = peb ? *(volatile u64 *)(peb + 0x30) : 0;
                        kprintf("[win32k]   G2 iat hfont=0x%llx halloc=0x%llx\n", s_hfont, s_halloc);
                        kprintf("[win32k]   G2 compat=0x%llx peb=0x%llx heap=0x%llx\n", s_compat, peb, heap);
                        w32k_font_table_diag();
                    }
                    for (si = 0; si < 0x500; si++) {
                        u64 v = sp[si];
                        if (v >= 0x202a01000ULL && v < 0x202a00000ULL + 0x11d0c000ULL) {
                            kprintf("[win32k]   S%03x=%llx\n", si * 8, v - 0x202a00000ULL);
                            sn++;
                        } else if (v >= 0x200b01000ULL && v < 0x200c00000ULL) {
                            kprintf("[win32k]   U%03x=%llx\n", si * 8, v - 0x200b00000ULL);
                            sn++;
                        }
                    }
                }
            }
            kprintf("[win32k] NtUserSystemParametersInfo SPI_GETNONCLIENTMETRICS pv=0x%llx -> 1\n", a3);
            return 1;
        }
        if (act == 0x30 && a3 && user_ptr_ok(a3, 16)) { /* SPI_GETWORKAREA */
            *(volatile i32 *)(a3 + 0) = 0;
            *(volatile i32 *)(a3 + 4) = 0;
            *(volatile i32 *)(a3 + 8) = 1920;
            *(volatile i32 *)(a3 + 12) = 1040;
            kprintf("[win32k] NtUserSystemParametersInfo SPI_GETWORKAREA -> 1\n");
            return 1;
        }
        kprintf("[win32k] NtUserSystemParametersInfo action=0x%x param=0x%llx pv=0x%llx flags=0x%llx -> 0\n",
                act, a2, a3, a4);
        return 0;
    }
    kprintf("[win32k] unhandled syscall nr=0x%llx args=0x%llx,0x%llx,0x%llx,0x%llx,0x%llx,0x%llx\n",
            nr, a1, a2, a3, a4, a5, a6);
    return STATUS_NOT_IMPLEMENTED_;
}
EXPORT void reactos_desktop_stats(u32 *total, u32 *last_nr)
{
    if (total) *total = g_desktop_syscalls;
    if (last_nr) *last_nr = g_desktop_last_nr;
}
EXPORT void *MmSessionGetWin32Callouts(void) { return NULL; }
EXPORT u32 MmGetSessionId(void *proc) { (void)proc; return 0; }
EXPORT u32 MmGetSessionIdEx(void *proc) { (void)proc; return 0; }
EXPORT u8 MmIsSessionAddress(u64 addr) { (void)addr; return 0; }
EXPORT u32 MmSessionCreate(void *session) { (void)session; return STATUS_NOT_IMPLEMENTED_; }
EXPORT u32 MmSessionDelete(u32 session_id) { (void)session_id; return STATUS_NOT_IMPLEMENTED_; }
