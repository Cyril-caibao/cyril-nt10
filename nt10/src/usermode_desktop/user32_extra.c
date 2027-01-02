/* user32_extra.c — NT10 ring3 user32 bridge extensions (round 27).
 *
 * Implements the class/message/paint APIs that need more than a single
 * register-only syscall stub:
 *   RegisterClassExW / UnregisterClassW / GetClassInfoExW
 *   CreateWindowExW (12-arg descriptor -> private USER 0x1F3A)
 *   DispatchMessageW / SendMessageW / DefWindowProcW / DestroyWindow
 *   UpdateWindow / GetWindowLongPtrW / SetWindowLongPtrW
 *
 * WNDPROC callbacks stay in ring3: nt10_user32.dll keeps its own class and
 * hwnd->wndproc tables.  The kernel class table (NtUserRegisterClassExWOW
 * 0x10A8) keeps class metadata and DefWindowProc as its kernel-side proc;
 * ring3 DispatchMessageW / SendMessageW / DestroyWindow / UpdateWindow call
 * the real ring3 WndProc at CPL3, which may itself call BeginPaint/EndPaint,
 * GDI drawing, DefWindowProcW, etc.
 *
 * All kernel syscalls go through nt_syscall6 (user32_syscall_asm.S).  No CRT
 * is linked; data tables are explicitly cleared on first use.
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int i32;
typedef unsigned long long u64;
typedef long long i64;

extern i64 nt_syscall6(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6);

void *memset(void *d, int c, u64 n)
{
    u8 *p = (u8 *)d;
    while (n--) *p++ = (u8)c;
    return d;
}
void *memcpy(void *d, const void *s, u64 n)
{
    u8 *dp = (u8 *)d;
    const u8 *sp = (const u8 *)s;
    while (n--) *dp++ = *sp++;
    return d;
}

/* Windows x64 layouts */
typedef struct {
    u32 cbSize;            /* 0 */
    u32 style;             /* 4 */
    u64 lpfnWndProc;       /* 8 */
    i32 cbClsExtra;        /* 16 */
    i32 cbWndExtra;        /* 20 */
    u64 hInstance;         /* 24 */
    u64 hIcon;             /* 32 */
    u64 hCursor;           /* 40 */
    u64 hbrBackground;     /* 48 */
    u64 lpszMenuName;      /* 56 */
    u64 lpszClassName;     /* 64 */
    u64 hIconSm;           /* 72 */
} WNDCLASSEXW_R3;

typedef struct {
    u64 hwnd;              /* 0 */
    u32 message;           /* 8 */
    u32 _pad;              /* 12 */
    u64 wParam;            /* 16 */
    i64 lParam;            /* 24 */
    u32 time;              /* 32 */
    i32 x;                 /* 36 */
    i32 y;                 /* 40 */
    u32 lPrivate;          /* 44 */
} MSG48_R3;
typedef char r3_msg_size_check[(sizeof(MSG48_R3) == 48) ? 1 : -1];

typedef struct {
    u32 left;
    i32 top, right, bottom;
} RECT_R3;

typedef struct {
    u16 Length;
    u16 MaximumLength;
    u32 _pad;
    const u16 *Buffer;
} UNICODE_STRING_R3;

typedef struct {
    u32 left, top, right, bottom;
} RECT32_R3;

/* Win10 x64 CREATESTRUCTW（80 字节），WM_NCCREATE/WM_CREATE 的 lParam */
typedef struct {
    u64 lpCreateParams;   /* +0  */
    u64 hInstance;        /* +8  */
    u64 hMenu;            /* +16 */
    u64 hwndParent;       /* +24 */
    i32 cy;               /* +32 */
    i32 cx;               /* +36 */
    i32 y;                /* +40 */
    i32 x;                /* +44 */
    u32 style;            /* +48 */
    u32 _pad;             /* +52 */
    const u16 *lpszName;  /* +56 */
    const u16 *lpszClass; /* +64 */
    u32 dwExStyle;        /* +72 */
    u32 _pad2;            /* +76 */
} CREATESTRUCTW_R3;

typedef i64 (*r3_wndproc_t)(u64 hwnd, u32 msg, u64 wparam, i64 lparam);

#define R3_CLASS_MAX 32
#define R3_HWND_MAX  64

typedef struct {
    u32 used;
    u32 atom;   /* Round 29d: kernel NtUserRegisterClassExWOW 返回的类原子（类槽索引 1 起） */
    u32 style;
    u32 _pad;
    u64 proc;
    u64 hinst;
    u64 hicon;
    u64 hcursor;
    u64 hbr_background;
    u64 hicon_sm;
    u16 name[64];
    u16 menu[64];
} r3_class_entry_t;

typedef struct {
    u64 hwnd;
    u64 proc;
} r3_hwnd_entry_t;

/* .data guard: loader copies 0x13572468, ensure_init() then clears tables
 * (tables may live in .bss whose zero-fill is loader-dependent) and flips
 * the guard to 0xA5C35A3C. */
static volatile u32 g_r3_ready = 0x13572468u;
static r3_class_entry_t g_r3_class[R3_CLASS_MAX];
static r3_hwnd_entry_t g_r3_hwnd[R3_HWND_MAX];

static void r3_ensure_init(void)
{
    u32 i;
    if (g_r3_ready == 0xA5C35A3Cu) return;
    memset(g_r3_class, 0, sizeof(g_r3_class));
    memset(g_r3_hwnd, 0, sizeof(g_r3_hwnd));
    (void)i;
    g_r3_ready = 0xA5C35A3Cu;
}

static u32 r3_wlen(const u16 *s)
{
    u32 n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static int r3_weq_ci(const u16 *a, const u16 *b)
{
    u16 ca, cb;
    if (!a || !b) return 0;
    for (;;) {
        ca = *a++; cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (u16)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (u16)(cb + 32);
        if (ca != cb) return 0;
        if (!ca) return 1;
    }
}

static void r3_wcopy(u16 *d, const u16 *s, u32 cap)
{
    u32 i = 0;
    if (!d || !cap) return;
    if (s) while (s[i] && i + 1 < cap) { d[i] = s[i]; i++; }
    d[i] = 0;
}

static r3_class_entry_t *r3_find_class(const u16 *name)
{
    u32 i;
    if (!name) return 0;
    for (i = 0; i < R3_CLASS_MAX; i++)
        if (g_r3_class[i].used && r3_weq_ci(g_r3_class[i].name, name))
            return &g_r3_class[i];
    return 0;
}

static r3_class_entry_t *r3_find_class_ptr(const void *ptr)
{
    u32 i;
    const u16 *name = (const u16 *)ptr;
    if (!ptr) return 0;
    /* Round 29d: 类原子（< 0x10000）不是字符串指针，按 RegisterClassExW
     * 保存的原子匹配，避免 Chromium MessageWindow 里读地址 0xb 缺页。 */
    if ((u64)ptr < 0x10000ULL) {
        for (i = 0; i < R3_CLASS_MAX; i++)
            if (g_r3_class[i].used && g_r3_class[i].atom == (u32)(u64)ptr)
                return &g_r3_class[i];
        return 0;
    }
    for (i = 0; i < R3_CLASS_MAX; i++)
        if (g_r3_class[i].used && r3_weq_ci(g_r3_class[i].name, name))
            return &g_r3_class[i];
    return 0;
}

static r3_hwnd_entry_t *r3_find_hwnd(u64 hwnd)
{
    u32 i;
    if (!hwnd) return 0;
    for (i = 0; i < R3_HWND_MAX; i++)
        if (g_r3_hwnd[i].hwnd == hwnd) return &g_r3_hwnd[i];
    return 0;
}

static void r3_set_hwnd_proc(u64 hwnd, u64 proc)
{
    r3_hwnd_entry_t *e;
    u32 i, free_i = R3_HWND_MAX;
    if (!hwnd) return;
    e = r3_find_hwnd(hwnd);
    if (e) { e->proc = proc; return; }
    for (i = 0; i < R3_HWND_MAX; i++)
        if (!g_r3_hwnd[i].hwnd) { free_i = i; break; }
    if (free_i == R3_HWND_MAX) return;
    g_r3_hwnd[free_i].hwnd = hwnd;
    g_r3_hwnd[free_i].proc = proc;
}

static void r3_drop_hwnd(u64 hwnd)
{
    r3_hwnd_entry_t *e = r3_find_hwnd(hwnd);
    if (e) { e->hwnd = 0; e->proc = 0; }
}

/* ---------------- class registration ---------------- */
u32 __stdcall RegisterClassExW(const WNDCLASSEXW_R3 *wc)
{
    u64 atom;
    r3_class_entry_t *e;
    const u16 *name;
    u32 i, slot = R3_CLASS_MAX;
    if (!wc || wc->cbSize != 0x50u) return 0;
    name = (const u16 *)wc->lpszClassName;
    if (!name || !name[0] || !wc->lpfnWndProc || !wc->hInstance) return 0;
    {
        /* ReactOS ntuser/class.c NtUserRegisterClassExWOW takes explicit
         * UNICODE_STRING ClassName/ClsVersion + CLSMENUNAME pointer. */
        UNICODE_STRING_R3 us_name, us_menu;
        const UNICODE_STRING_R3 *p_menu = 0;
        u64 menu_arg = 0;
        us_name.Length = (u16)(r3_wlen(name) * 2u);
        us_name.MaximumLength = (u16)(us_name.Length + 2u);
        us_name._pad = 0;
        us_name.Buffer = name;
        if (wc->lpszMenuName > 0xffffu) {
            const u16 *mn = (const u16 *)wc->lpszMenuName;
            us_menu.Length = (u16)(r3_wlen(mn) * 2u);
            us_menu.MaximumLength = (u16)(us_menu.Length + 2u);
            us_menu._pad = 0;
            us_menu.Buffer = mn;
            p_menu = &us_menu;
            menu_arg = (u64)&p_menu;
        }
        atom = (u64)nt_syscall6(0x10A8ull, (u64)wc, (u64)&us_name, (u64)&us_name,
                                menu_arg, 0, 0);
    }
    if (!atom) return 0;
    r3_ensure_init();
    e = r3_find_class(name);
    if (!e) {
        for (i = 0; i < R3_CLASS_MAX; i++)
            if (!g_r3_class[i].used) { slot = i; break; }
        if (slot == R3_CLASS_MAX) return 0;
        e = &g_r3_class[slot];
        memset(e, 0, sizeof(*e));
        e->used = 1;
    }
    e->atom = (u32)atom;
    r3_wcopy(e->name, name, 64);
    r3_wcopy(e->menu, (const u16 *)wc->lpszMenuName, 64);
    e->style = wc->style;
    e->proc = wc->lpfnWndProc;
    e->hinst = wc->hInstance;
    e->hicon = wc->hIcon;
    e->hcursor = wc->hCursor;
    e->hbr_background = wc->hbrBackground;
    e->hicon_sm = wc->hIconSm;
    return (u32)atom;
}

int __stdcall UnregisterClassW(const u16 *name, u64 hinst)
{
    UNICODE_STRING_R3 us;
    u64 out = 0, r;
    r3_class_entry_t *e;
    if (!name || !name[0]) return 0;
    r3_ensure_init();
    us.Length = (u16)(r3_wlen(name) * 2u);
    us.MaximumLength = (u16)(us.Length + 2u);
    us._pad = 0;
    us.Buffer = name;
    r = (u64)nt_syscall6(0x10B3ull, (u64)&us, hinst, (u64)&out, 0, 0, 0);
    if (!r) return 0;
    e = r3_find_class(name);
    if (e) memset(e, 0, sizeof(*e));
    return 1;
}

int __stdcall GetClassInfoExW(u64 hinst, const u16 *name, WNDCLASSEXW_R3 *out)
{
    r3_class_entry_t *e;
    (void)hinst;
    if (!out || !(name || (const u16 *)out->lpszClassName)) return 0;
    r3_ensure_init();
    if (!name) {
        /* Windows allows passing an atom in lpszClassName; the NT10 bridge
         * uses the same 1-based class slot index returned by RegisterClassExW */
        u32 atom = (u32)(u64)out->lpszClassName;
        if (!atom || atom > R3_CLASS_MAX || !g_r3_class[atom - 1].used) return 0;
        e = &g_r3_class[atom - 1];
    } else {
        e = r3_find_class(name);
    }
    if (!e) return 0;
    out->cbSize = 0x50u;
    out->style = e->style;
    out->lpfnWndProc = e->proc;
    out->cbClsExtra = 0;
    out->cbWndExtra = 0;
    out->hInstance = e->hinst;
    out->hIcon = e->hicon;
    out->hCursor = e->hcursor;
    out->hbrBackground = e->hbr_background;
    out->lpszMenuName = (u64)e->menu;
    out->lpszClassName = (u64)e->name;
    out->hIconSm = e->hicon_sm;
    return 1;
}

/* ---------------- window creation (12 args packed for 0x1F3A) ---------------- */
typedef struct {
    u32 exstyle;   /* +0 */
    u32 _pad0;     /* +4 */
    u64 cls;       /* +8 */
    u64 title;     /* +16 */
    u32 style;     /* +24 */
    u32 _pad1;     /* +28 */
    i64 x;         /* +32 */
    i64 y;         /* +40 */
    i64 w;         /* +48 */
    i64 h;         /* +56 */
    u64 parent;    /* +64 */
    u64 menu;      /* +72 */
    u64 instance;  /* +80 */
    u64 param;     /* +88 */
} r3_create_desc_t;
typedef char r3_create_desc_size_check[(sizeof(r3_create_desc_t) == 96) ? 1 : -1];

u64 __stdcall CreateWindowExW(u32 exstyle, const u16 *cls, const u16 *title,
                              u32 style, i32 x, i32 y, i32 w, i32 h,
                              u64 parent, u64 menu, u64 instance, u64 param)
{
    r3_create_desc_t d;
    r3_class_entry_t *ce;
    u64 hwnd;
    i32 cx, cy;
    r3_ensure_init();
    d.exstyle = exstyle; d._pad0 = 0;
    d.cls = (u64)cls; d.title = (u64)title;
    d.style = style; d._pad1 = 0;
    d.x = x; d.y = y; d.w = w; d.h = h;
    d.parent = parent; d.menu = menu; d.instance = instance; d.param = param;
    hwnd = (u64)nt_syscall6(0x1F3Aull, (u64)&d, 0, 0, 0, 0, 0);
    if (!hwnd) return 0;
    ce = r3_find_class_ptr(cls);
    if (ce && ce->proc) {
        r3_wndproc_t proc = (r3_wndproc_t)ce->proc;
        CREATESTRUCTW_R3 cs;
        r3_set_hwnd_proc(hwnd, ce->proc);
        /* Round 29e: 按 Windows 顺序在 CreateWindowExW 内同步发 WM_NCCREATE
         * (0x81) 与 WM_CREATE (0x01)，lParam 指向真实 CREATESTRUCTW。
         * Chromium MessageWindow::WndProc 在 WM_NCCREATE/WM_CREATE 里从
         * lParam->lpCreateParams 取 this，之前传 0 导致空指针缺页。 */
        cs.lpCreateParams = param; cs.hInstance = instance; cs.hMenu = menu;
        cs.hwndParent = parent; cs.cy = h; cs.cx = w; cs.y = y; cs.x = x;
        cs.style = style; cs._pad = 0; cs.lpszName = title; cs.lpszClass = cls;
        cs.dwExStyle = exstyle; cs._pad2 = 0;
        (void)proc(hwnd, 0x0081u /* WM_NCCREATE */, 0, (i64)&cs);
        (void)proc(hwnd, 0x0001u /* WM_CREATE */, 0, (i64)&cs);
        if (style & 0x10000000u /* WS_VISIBLE */) {
            RECT32_R3 rc;
            (void)proc(hwnd, 0x0018u /* WM_SHOWWINDOW */, 1, 0);
            cx = 0; cy = 0;
            if (nt_syscall6(0x1F21ull, hwnd, (u64)&rc, 0, 0, 0, 0)) {
                cx = rc.right - rc.left;
                cy = rc.bottom - rc.top;
                if (cx < 0) cx = 0;
                if (cy < 0) cy = 0;
            }
            (void)proc(hwnd, 0x0005u /* WM_SIZE */, 0 /* SIZE_RESTORED */,
                       (i64)(((u64)(u32)cx & 0xffffu) | (((u64)(u32)cy & 0xffffu) << 16)));
        }
    } else {
        r3_set_hwnd_proc(hwnd, 0);
    }
    return hwnd;
}

/* ---------------- message dispatch / destroy / paint ---------------- */
i64 __stdcall DispatchMessageW(const MSG48_R3 *msg)
{
    r3_hwnd_entry_t *e;
    r3_wndproc_t proc;
    if (!msg) return 0;
    if (msg->hwnd && msg->message != 0x0012u /* WM_QUIT */) {
        r3_ensure_init();
        e = r3_find_hwnd(msg->hwnd);
        if (e && e->proc) {
            proc = (r3_wndproc_t)e->proc;
            return proc(msg->hwnd, msg->message, msg->wParam, msg->lParam);
        }
    }
    return nt_syscall6(0x1036ull, (u64)msg, 0, 0, 0, 0, 0);
}

i64 __stdcall SendMessageW(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    r3_hwnd_entry_t *e;
    r3_ensure_init();
    e = r3_find_hwnd(hwnd);
    if (e && e->proc) {
        r3_wndproc_t proc = (r3_wndproc_t)e->proc;
        return proc(hwnd, msg, wparam, lparam);
    }
    return nt_syscall6(0x1F36ull, hwnd, msg, wparam, (u64)lparam, 0, 0);
}

i64 __stdcall DefWindowProcW(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    /* Kernel class proc is registered as DefWindowProc by 0x10A8; raw 0x1F36
     * reaches it without re-entering the ring3 WndProc table. */
    return nt_syscall6(0x1F36ull, hwnd, msg, wparam, (u64)lparam, 0, 0);
}

int __stdcall DestroyWindow(u64 hwnd)
{
    r3_hwnd_entry_t *e;
    r3_ensure_init();
    e = r3_find_hwnd(hwnd);
    if (e && e->proc) {
        r3_wndproc_t proc = (r3_wndproc_t)e->proc;
        (void)proc(hwnd, 0x0002u /* WM_DESTROY */, 0, 0);
        (void)proc(hwnd, 0x0082u /* WM_NCDESTROY */, 0, 0);
    }
    r3_drop_hwnd(hwnd);
    return (int)nt_syscall6(0x109Aull, hwnd, 0, 0, 0, 0, 0);
}

int __stdcall UpdateWindow(u64 hwnd)
{
    r3_hwnd_entry_t *e;
    r3_ensure_init();
    e = r3_find_hwnd(hwnd);
    if (e && e->proc) {
        r3_wndproc_t proc = (r3_wndproc_t)e->proc;
        (void)proc(hwnd, 0x000Fu /* WM_PAINT */, 0, 0);
    }
    return (int)nt_syscall6(0x1F31ull, hwnd, 0, 0, 0, 0, 0);
}

u64 __stdcall GetWindowLongPtrW(u64 hwnd, i32 index)
{
    r3_hwnd_entry_t *e;
    if (index == -4 /* GWLP_WNDPROC */) {
        r3_ensure_init();
        e = r3_find_hwnd(hwnd);
        return e ? e->proc : 0;
    }
    return (u64)nt_syscall6(0x1F32ull, hwnd, (u64)(i64)index, 0, 0, 0, 0);
}

u64 __stdcall SetWindowLongPtrW(u64 hwnd, i32 index, u64 value)
{
    r3_hwnd_entry_t *e;
    u64 old = 0;
    if (index == -4 /* GWLP_WNDPROC */) {
        r3_ensure_init();
        e = r3_find_hwnd(hwnd);
        old = e ? e->proc : 0;
        r3_set_hwnd_proc(hwnd, value);
        return old;
    }
    old = (u64)nt_syscall6(0x1F32ull, hwnd, (u64)(i64)index, 0, 0, 0, 0);
    (void)nt_syscall6(0x1523ull, hwnd, (u64)(i64)index, value, 0, 0, 0);
    return old;
}

/* ---------------- round 29: Win32 USER/GDI compatibility APIs ----------------
 * Bottom-up implementations based on REA of the original Win10 19045
 * binaries (user32.dll / win32kbase.sys / win32kfull.sys), not wrappers over
 * any compatibility layer.  All drawing goes through NT10's own win32u/private
 * GDI bridge syscalls. */

typedef struct { i32 cx; i32 cy; } SIZE_R3;

/* GetSystemMetrics — real Win10 metrics for the NT10 1280x720 96dpi shell. */
i32 __stdcall GetSystemMetrics(i32 index)
{
    switch (index) {
    case 0:  return 1280;  /* SM_CXSCREEN */
    case 1:  return 720;   /* SM_CYSCREEN */
    case 2:  return 17;    /* SM_CXVSCROLL */
    case 3:  return 17;    /* SM_CYHSCROLL */
    case 4:  return 31;    /* SM_CYCAPTION (matches NT10 DISP_CAPTION_H) */
    case 5:  return 1;     /* SM_CXBORDER */
    case 6:  return 1;     /* SM_CYBORDER */
    case 7:  return 1;     /* SM_CXFIXEDFRAME */
    case 8:  return 1;     /* SM_CYFIXEDFRAME */
    case 9:  return 17;    /* SM_CYVTHUMB */
    case 10: return 17;    /* SM_CXHTHUMB */
    case 11: return 32;    /* SM_CXICON */
    case 12: return 32;    /* SM_CYICON */
    case 13: return 32;    /* SM_CXCURSOR */
    case 14: return 32;    /* SM_CYCURSOR */
    case 15: return 20;    /* SM_CYMENU */
    case 16: return 1280;  /* SM_CXFULLSCREEN */
    case 17: return 720;   /* SM_CYFULLSCREEN */
    case 18: return 0;     /* SM_CYKANJIWINDOW */
    case 19: return 1;     /* SM_MOUSEPRESENT */
    case 20: return 17;    /* SM_CYVSCROLL */
    case 21: return 17;    /* SM_CXHSCROLL */
    case 22: return 0;     /* SM_DEBUG */
    case 23: return 0;     /* SM_SWAPBUTTON */
    case 24: return 136;   /* SM_CXMIN */
    case 25: return 39;    /* SM_CYMIN */
    case 30: return 46;    /* SM_CXSIZE (Win10 caption button width) */
    case 31: return 31;    /* SM_CYSIZE (caption height) */
    case 32: return 8;     /* SM_CXFRAME / SM_CXSIZEFRAME */
    case 33: return 8;     /* SM_CYFRAME / SM_CYSIZEFRAME */
    case 34: return 136;   /* SM_CXMINTRACK */
    case 35: return 39;    /* SM_CYMINTRACK */
    case 36: return 4;     /* SM_CXDOUBLECLK */
    case 37: return 4;     /* SM_CYDOUBLECLK */
    case 38: return 75;    /* SM_CXICONSPACING */
    case 39: return 75;    /* SM_CYICONSPACING */
    case 40: return 0;     /* SM_MENUDROPALIGNMENT */
    case 41: return 0;     /* SM_PENWINDOWS */
    case 42: return 0;     /* SM_DBCSENABLED */
    case 43: return 3;     /* SM_CMOUSEBUTTONS */
    case 44: return 0;     /* SM_SECURE */
    case 45: return 2;     /* SM_CXEDGE */
    case 46: return 2;     /* SM_CYEDGE */
    case 47: return 32;    /* SM_CXMINSPACING */
    case 48: return 32;    /* SM_CYMINSPACING */
    case 49: return 16;    /* SM_CXSMICON */
    case 50: return 16;    /* SM_CYSMICON */
    case 51: return 23;    /* SM_CYSMCAPTION */
    case 52: return 12;    /* SM_CXSMSIZE */
    case 53: return 12;    /* SM_CYSMSIZE */
    case 54: return 19;    /* SM_CXMENUSIZE */
    case 55: return 19;    /* SM_CYMENUSIZE */
    case 56: return 0;     /* SM_ARRANGE */
    case 57: return 160;   /* SM_CXMINIMIZED */
    case 58: return 31;    /* SM_CYMINIMIZED */
    case 59: return 1396;  /* SM_CXMAXTRACK */
    case 60: return 776;   /* SM_CYMAXTRACK */
    case 61: return 1280;  /* SM_CXMAXIMIZED */
    case 62: return 680;   /* SM_CYMAXIMIZED: work area above taskbar */
    case 63: return 1;     /* SM_NETWORK */
    case 67: return 0;     /* SM_CLEANBOOT */
    case 68: return 4;     /* SM_CXDRAG */
    case 69: return 4;     /* SM_CYDRAG */
    case 70: return 0;     /* SM_SHOWSOUNDS */
    case 71: return 13;    /* SM_CXMENUCHECK */
    case 72: return 13;    /* SM_CYMENUCHECK */
    case 73: return 0;     /* SM_SLOWMACHINE */
    case 74: return 0;     /* SM_MIDEASTENABLED */
    case 75: return 1;     /* SM_MOUSEWHEELPRESENT */
    case 76: return 0;     /* SM_XVIRTUALSCREEN */
    case 77: return 0;     /* SM_YVIRTUALSCREEN */
    case 78: return 1280;  /* SM_CXVIRTUALSCREEN */
    case 79: return 720;   /* SM_CYVIRTUALSCREEN */
    case 80: return 1;     /* SM_CMONITORS */
    case 81: return 1;     /* SM_SAMEDISPLAYFORMAT */
    case 82: return 0;     /* SM_IMMENABLED */
    case 83: return 1;     /* SM_CXFOCUSBORDER */
    case 84: return 1;     /* SM_CYFOCUSBORDER */
    case 86: return 0;     /* SM_TABLETPC */
    case 87: return 0;     /* SM_MEDIACENTER */
    case 88: return 0;     /* SM_STARTER */
    case 89: return 0;     /* SM_SERVERR2 */
    case 91: return 0;     /* SM_MOUSEHORIZONTALWHEELPRESENT */
    case 92: return 0;     /* SM_CXPADDEDBORDER */
    case 94: return 0;     /* SM_DIGITIZER */
    case 95: return 0;     /* SM_MAXIMUMTOUCHES */
    case 0x1000: return 0; /* SM_REMOTESESSION */
    case 0x2000: return 0; /* SM_SHUTTINGDOWN */
    case 0x2003: return 0; /* SM_CONVERTIBLESLATEMODE */
    case 0x2004: return 0; /* SM_SYSTEMDOCKED */
    default: return 0;
    }
}

/* LoadCursorW / LoadIconW: stock ID -> stable pseudo handle, named resource
 * -> deterministic fallback handle so class registration succeeds (the NT10
 * shell renders its own cursor/icon bitmaps; handles are opaque tokens). */
u64 __stdcall LoadCursorW(u64 hinst, const u16 *name)
{
    u64 id = (u64)name;
    (void)hinst;
    if (!name) return 0;
    if (id <= 0xffffu) return 0x70000000u | (id & 0xffffu);
    return 0x70000000u | 0x7f00u; /* default arrow */
}

u64 __stdcall LoadIconW(u64 hinst, const u16 *name)
{
    u64 id = (u64)name;
    (void)hinst;
    if (!name) return 0;
    if (id <= 0xffffu) return 0x71000000u | (id & 0xffffu);
    return 0x71000000u | 0x7f00u; /* default application icon */
}

/* FillRect(hdc, lprect, hbr) -> select brush, PatBlt, restore old brush. */
int __stdcall FillRect(u64 hdc, const RECT_R3 *rc, u64 hbr)
{
    u64 old;
    i32 l, t, r, b;
    if (!hdc || !rc) return 0;
    l = (i32)rc->left; t = rc->top; r = rc->right; b = rc->bottom;
    if (r < l) { i32 v = l; l = r; r = v; }
    if (b < t) { i32 v = t; t = b; b = v; }
    if (!hbr) return 1;
    old = (u64)nt_syscall6(0x1F06ull, hdc, hbr, 0, 0, 0, 0);
    if (!old) return 0;
    (void)nt_syscall6(0x1059ull, hdc, (u64)(i64)l, (u64)(i64)t,
                      (u64)(i64)(r - l), (u64)(i64)(b - t), 0);
    (void)nt_syscall6(0x1F06ull, hdc, old, 0, 0, 0, 0);
    return 1;
}

static void r3_text_extent(u64 hdc, const u16 *str, i32 count, SIZE_R3 *sz)
{
    sz->cx = 0; sz->cy = 16;
    if (!str || count <= 0) return;
    if (!nt_syscall6(0x1F09ull, hdc, (u64)str, (u64)(i64)count, (u64)sz, 0, 0))
        sz->cx = 0;
    if (sz->cy <= 0) sz->cy = 16;
}

static void r3_draw_text_line(u64 hdc, const u16 *str, i32 count, i32 l, i32 t,
                              i32 r, i32 b, u32 fmt)
{
    SIZE_R3 sz;
    i32 x, y;
    if (!str || count <= 0) return;
    r3_text_extent(hdc, str, count, &sz);
    x = l;
    if (fmt & 0x0002u) x = r - sz.cx;                 /* DT_RIGHT */
    else if (fmt & 0x0001u) x = l + ((r - l) - sz.cx) / 2; /* DT_CENTER */
    y = t;
    if (fmt & 0x0004u) y = t + ((b - t) - sz.cy) / 2; /* DT_VCENTER */
    else if (fmt & 0x0008u) y = b - sz.cy;            /* DT_BOTTOM */
    (void)nt_syscall6(0x1F08ull, hdc, (u64)(i64)x, (u64)(i64)y, 0,
                      (u64)str, (u64)(i64)count);
}

/* DrawTextW — real layout over NT10 GDI text metrics/ExtTextOutW:
 * single-line and word-break multi-line, left/center/right, top/vcenter/bottom,
 * DT_CALCRECT, DT_NOPREFIX (NT10 GDI doesn't interpret '&' anyway). */
i32 __stdcall DrawTextW(u64 hdc, const u16 *text, i32 count, RECT_R3 *rc, u32 fmt)
{
    u16 cw[512];
    u16 ls[64], ll[64];
    i32 n, i, pos, nlines = 0, cy = 16, maxw_seen = 0;
    i32 l, t, r, b, maxw, totalh, y, li;
    if (!hdc || !text || !rc) return 0;
    n = (count < 0) ? (i32)r3_wlen(text) : count;
    if (n <= 0) return 0;
    if (n > 512) n = 512;
    l = (i32)rc->left; t = rc->top; r = rc->right; b = rc->bottom;
    if (r < l) { i32 v = l; l = r; r = v; }
    if (b < t) { i32 v = t; t = b; b = v; }
    maxw = r - l;
    if (maxw <= 0) maxw = 1280;

    for (i = 0; i < n; i++) {
        SIZE_R3 one;
        if (text[i] == '\n' || text[i] == '\r') { cw[i] = 0; continue; }
        r3_text_extent(hdc, text + i, 1, &one);
        cw[i] = (u16)(one.cx > 0xffff ? 0xffff : one.cx);
        if (one.cy > cy) cy = one.cy;
    }

    pos = 0;
    while (pos < n && nlines < 64) {
        i32 start, width = 0, last_space = -1;
        if (text[pos] == '\r') { pos++; continue; }
        if (text[pos] == '\n') { ls[nlines] = (u16)pos; ll[nlines] = 0; nlines++; pos++; continue; }
        start = pos;
        while (pos < n && text[pos] != '\n' && text[pos] != '\r') {
            i32 w = cw[pos];
            if ((fmt & 0x0010u) /* DT_WORDBREAK */ && pos > start &&
                width + w > maxw) {
                if (last_space > start) pos = last_space;
                break;
            }
            if (text[pos] == ' ') last_space = pos;
            width += w; pos++;
        }
        ls[nlines] = (u16)start;
        ll[nlines] = (u16)(pos - start);
        if (width > maxw_seen) maxw_seen = width;
        nlines++;
        while (pos < n && text[pos] == ' ') pos++;
        if (pos < n && (text[pos] == '\n' || text[pos] == '\r')) pos++;
    }
    if (nlines <= 0) return 0;
    totalh = nlines * cy;

    if (fmt & 0x0400u) { /* DT_CALCRECT */
        rc->bottom = t + totalh;
        if ((fmt & 0x0020u) /* DT_SINGLELINE */ || nlines <= 1)
            rc->right = l + maxw_seen;
        return totalh;
    }

    y = t;
    if (fmt & 0x0020u) { /* DT_SINGLELINE honors VCENTER/BOTTOM */
        if (fmt & 0x0004u) y = t + ((b - t) - totalh) / 2;
        else if (fmt & 0x0008u) y = b - totalh;
    } else if (fmt & 0x0004u) y = t + ((b - t) - totalh) / 2;
    else if (fmt & 0x0008u) y = b - totalh;

    for (li = 0; li < nlines; li++) {
        if (ll[li] > 0) {
            if (fmt & 0x0020u) {
                r3_draw_text_line(hdc, text + ls[li], (i32)ll[li], l, y, r, y + cy, fmt);
            } else {
                r3_draw_text_line(hdc, text + ls[li], (i32)ll[li], l, y, r, y + cy, fmt & ~0x0004u);
            }
        }
        y += cy;
    }
    return totalh;
}

i32 __stdcall GetWindowLongW(u64 hwnd, i32 index)
{
    return (i32)GetWindowLongPtrW(hwnd, index);
}
u64 __stdcall SetWindowLongW(u64 hwnd, i32 index, u64 value)
{
    return SetWindowLongPtrW(hwnd, index, value);
}

/* ---- NT10 desktop screenshot probe helpers (round 27) ----
 * Private syscalls 0x1F3B (explorer showcase scene) and 0x1F3C (serial RLE
 * dump of win32k's real 1280x720 software primary surface).  Used only by the
 * freestanding desktop_shot.exe probe to capture the live NT10 desktop. */
u64 __stdcall R3DesktopShowcase(u32 mode)
{
    return nt_syscall6(0x1F3Bull, (u64)mode, 0, 0, 0, 0, 0);
}
u64 __stdcall R3DesktopSnapshot(u32 tag)
{
    return nt_syscall6(0x1F3Cull, (u64)tag, 0, 0, 0, 0, 0);
}
