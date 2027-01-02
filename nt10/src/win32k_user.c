/* win32k_user.c — NT10 Win32k USER message/class/timer core (round 23).
 * Semantic reference: ReactOS win32ss/user/ntuser/{message.c,queue.c,
 * class.c,timer.c,window.c,focus.c} and Win10 19045 win32u syscall map
 * (analysis/win32u_syscall_map.csv, REA).
 * Per-thread input queues (8 threads), window lifecycle messages
 * (CREATE/SHOW/SIZE/PAINT/DESTROY), focus/active/foreground activation state,
 * BeginPaint/EndPaint, invalidate and a dirty-window painter hooking into
 * win32k_display.c compositing.
 */
#include "nt10.h"
#include "compat_abi.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

#define W32K_CLASS_MAX   32
#define W32K_MSG_MAX     128
#define W32K_TIMER_MAX   32
#define W32K_THREADS     8

#define WM_NULL          0x0000
#define WM_CREATE        0x0001
#define WM_DESTROY       0x0002
#define WM_MOVE          0x0003
#define WM_SIZE          0x0005
#define WM_ACTIVATE      0x0006
#define WM_SETFOCUS      0x0007
#define WM_KILLFOCUS     0x0008
#define WM_ENABLE        0x000A
#define WM_SETTEXT       0x000C
#define WM_GETTEXT       0x000D
#define WM_GETTEXTLENGTH 0x000E
#define WM_PAINT         0x000F
#define WM_CLOSE         0x0010
#define WM_QUIT          0x0012
#define WM_ERASEBKGND    0x0014
#define WM_SHOWWINDOW    0x0018
#define WM_ACTIVATEAPP   0x001C
#define WM_WINDOWPOSCHANGING 0x0046
#define WM_WINDOWPOSCHANGED  0x0047
#define WM_NCDESTROY     0x0082
#define WM_NCACTIVATE    0x0086
#define WM_GETICON       0x007F
#define WM_SETICON       0x0080
#define WM_NCLBUTTONDOWN 0x00A1
#define WM_NCLBUTTONDBLCLK 0x00A3
#define WM_SYSCOLORCHANGE 0x001D
#define WM_DEVICECHANGE  0x0219
#define WM_PRINT         0x0317
#define WM_PRINTCLIENT   0x0318
#define SC_SIZE          0xF000
#define SC_MOVE          0xF010
#define SC_MINIMIZE      0xF020
#define SC_MAXIMIZE      0xF030
#define SC_CLOSE         0xF060
#define SC_RESTORE       0xF120
#define PRF_CHECKVISIBLE 0x00000001u
#define PRF_NONCLIENT    0x00000002u
#define PRF_CLIENT       0x00000004u
#define PRF_ERASEBKGND   0x00000008u
#define PRF_CHILDREN     0x00000010u
#define PRF_OWNED        0x00000020u
#define WM_KEYDOWN       0x0100
#define WM_KEYUP         0x0101
#define WM_CHAR          0x0102
#define WM_SYSKEYDOWN    0x0104
#define WM_SYSKEYUP      0x0105
#define WM_SYSCOMMAND    0x0112
#define WM_TIMER         0x0113
#define WM_MOUSEMOVE     0x0200
#define WM_LBUTTONDOWN   0x0201
#define WM_LBUTTONUP     0x0202
#define WM_USER          0x0400

#define WA_INACTIVE      0
#define WA_ACTIVE        1
#define SIZE_RESTORED    0
#define SIZE_MINIMIZED   1
#define SIZE_MAXIMIZED   2

#define W32K_PM_REMOVE    0x0001
#define W32K_PM_NOYIELD   0x0002
#define W32K_QS_POSTMESSAGE 0x0008
#define W32K_QS_PAINT       0x0080
#define W32K_QS_TIMER       0x0010

#define W32K_PAINT_SLOTS 16

typedef i64 (*w32k_wndproc_t)(u64 hwnd, u32 msg, u64 wparam, i64 lparam);

/* core layer (win32k_core.c) */
extern u64 w32k_create_winsta(const char *name);
extern u64 w32k_create_desktop(u64 winsta, const char *name);
extern u64 w32k_create_window(u64 desktop, u64 parent, const char *cls, const char *title, u32 style, i32 x, i32 y, i32 w, i32 h);
extern u64 w32k_create_window_ex(u64 desktop, u64 parent, const char *cls, const char *title,
                                 u32 style, u32 exstyle, i32 x, i32 y, i32 w, i32 h, u32 thread_id, u32 pid);
extern int w32k_set_window_title(u64 hwnd, const char *title);
extern int w32k_window_info(u64 hwnd, const char **cls, const char **title, u64 *parent, u32 *style);
extern int w32k_window_get_style(u64 hwnd, u32 *style);
extern int w32k_window_set_style(u64 hwnd, u32 style);
extern int w32k_window_set_thread(u64 hwnd, u32 tid, u32 pid);
extern u32 w32k_window_thread(u64 hwnd);
extern int w32k_window_get_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b);
extern int w32k_window_set_rect(u64 hwnd, i32 l, i32 t, i32 r, i32 b);
extern int w32k_window_client_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b);
extern int w32k_window_screen_to_client(u64 hwnd, i32 sx, i32 sy, i32 *cx, i32 *cy);
extern int w32k_window_get_visible(u64 hwnd, u32 *visible, u32 *minimized, u32 *maximized);
extern int w32k_window_show(u64 hwnd, int cmd);
extern int w32k_window_set_z_top(u64 hwnd);
extern int w32k_window_invalidate(u64 hwnd, i32 l, i32 t, i32 r, i32 b, int erase);
extern int w32k_window_validate(u64 hwnd);
extern int w32k_window_dirty_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b, u32 *erase);
extern int w32k_window_has_caption(u64 hwnd);
extern u32 w32k_enum_desktop_windows(u64 desktop, u64 *out, u32 cap);
extern u32 w32k_enum_children(u64 parent, u64 *out, u32 cap);
extern int w32k_destroy_window(u64 hwnd);
extern u64 w32k_current_desktop(void);
extern u32 w32k_window_state_flags(u64 hwnd);
int w32k_user_show_window(u64 hwnd, int cmd);
int w32k_user_destroy_window(u64 hwnd);
int w32k_send_message(u64 hwnd, u32 msg, u64 wparam, i64 lparam, i64 *result);

/* display layer (win32k_display.c) */
extern u64 win32k_display_window_dc(u64 hwnd);
extern int win32k_display_paint_window(u64 hwnd, int active);
extern int win32k_display_detach_window(u64 hwnd);
extern u32 win32k_display_window_bg(u64 hwnd);
extern void win32k_display_set_origin(u64 hdc, i32 ox, i32 oy);
extern void win32k_display_reset_dc(u64 hdc);
extern int gdi_set_clip_rect(u64 hdc, i32 l, i32 t, i32 r, i32 b);
extern int gdi_reset_clip(u64 hdc);
extern int gdi_dc_fill_rect(u64 hdc, i32 x, i32 y, i32 w, i32 h, u32 color);
extern int gdi_brush_color(u64 h, u32 *color);
extern int w32k_window_hit_test(u64 hwnd, i32 sx, i32 sy);
extern i32 win32k_font_default_extent(const char *s);

typedef struct {
    u32 in_use;
    char name[64];
    w32k_wndproc_t proc;
    /* WNDCLASSEXW metadata (round 27: NtUserRegisterClassExWOW 0x10A8). */
    u32 style;
    u32 cb_cls_extra;
    u32 cb_wnd_extra;
    u32 reserved;
    u64 hinstance;
    u64 hicon;
    u64 hcursor;
    u64 hbr_background;
    u64 hicon_sm;
    char menu[64];
    u32 atom;
    u16 name_w[64];
    u16 menu_w[64];
} w32k_class_t;

typedef struct {
    u64 hwnd;
    u32 msg;
    u64 wparam;
    i64 lparam;
    u32 time;
    i32 x, y;
    u32 posted;
    u32 seq;
} w32k_msg_t;

typedef struct {
    w32k_msg_t m[W32K_MSG_MAX];
    u32 count;
    u32 quit_code;
    u32 has_quit;
    u32 wake_bits;
} w32k_tq_t;

typedef struct {
    u32 in_use;
    u64 hwnd;
    u32 id;
    u32 interval;
    u32 next_tick;
} w32k_timer_t;

typedef struct {
    u32 active;
    u64 hwnd;
    u64 hdc;
    u32 erase;
    i32 l, t, r, b;
} w32k_paint_slot_t;

static w32k_class_t g_class[W32K_CLASS_MAX];
static w32k_tq_t g_tq[W32K_THREADS];
static w32k_timer_t g_timer[W32K_TIMER_MAX];
static w32k_paint_slot_t g_paint[W32K_PAINT_SLOTS];
static u32 g_tick_ms;
static u32 g_msg_seq;
static u32 g_quit_code;
static u32 g_user_inited;
static u32 g_cur_tid;
static u64 g_focus_hwnd;
static u64 g_active_hwnd;
static u64 g_fg_hwnd;

static int wu_streq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/* Win32 window class names are case-insensitive (ntuser/class.c uses
 * RtlEqualUnicodeString(..., TRUE)).  ASCII input is what the NT10 bridge
 * stores, so lower-case comparison is sufficient here. */
static int wu_ieq(const char *a, const char *b)
{
    char ca, cb;
    if (!a || !b) return 0;
    for (;;) {
        ca = *a++; cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return 0;
        if (!ca) return 1;
    }
}

void w32k_user_init(void)
{
    if (g_user_inited) return;
    memset(g_class, 0, sizeof(g_class));
    memset(g_tq, 0, sizeof(g_tq));
    memset(g_timer, 0, sizeof(g_timer));
    memset(g_paint, 0, sizeof(g_paint));
    g_tick_ms = 0;
    g_msg_seq = 1;
    g_quit_code = 0;
    g_cur_tid = 0;
    g_focus_hwnd = 0;
    g_active_hwnd = 0;
    g_fg_hwnd = 0;
    g_user_inited = 1;
}

u32 w32k_get_current_tid(void) { w32k_user_init(); return g_cur_tid; }
u32 w32k_set_current_tid(u32 tid)
{
    u32 old;
    w32k_user_init();
    old = g_cur_tid;
    if (tid < W32K_THREADS) g_cur_tid = tid;
    return old;
}

/* ---------- window class registry (ntuser/class.c semantics) ---------- */
int w32k_register_class_ex(const char *name, w32k_wndproc_t proc, u32 style,
                           u64 hinstance, u64 hicon, u64 hcursor, u64 hbr_background,
                           const char *menu, u64 hicon_sm)
{
    u32 i, j = 0;
    w32k_user_init();
    if (!name || !name[0] || !proc) return 0;
    for (i = 0; i < W32K_CLASS_MAX; i++) {
        if (g_class[i].in_use && wu_ieq(g_class[i].name, name)) break;
    }
    if (i == W32K_CLASS_MAX) {
        for (i = 0; i < W32K_CLASS_MAX; i++)
            if (!g_class[i].in_use) break;
        if (i == W32K_CLASS_MAX) return 0;
        memset(&g_class[i], 0, sizeof(g_class[i]));
        g_class[i].in_use = 1;
        while (name[j] && j + 1 < sizeof(g_class[i].name)) {
            g_class[i].name[j] = name[j]; j++;
        }
        g_class[i].name[j] = 0;
    }
    g_class[i].proc = proc;
    g_class[i].style = style;
    g_class[i].hinstance = hinstance;
    g_class[i].hicon = hicon;
    g_class[i].hcursor = hcursor;
    g_class[i].hbr_background = hbr_background;
    g_class[i].hicon_sm = hicon_sm;
    if (menu) {
        j = 0;
        while (menu[j] && j + 1 < sizeof(g_class[i].menu)) {
            g_class[i].menu[j] = menu[j]; j++;
        }
        g_class[i].menu[j] = 0;
    } else {
        g_class[i].menu[0] = 0;
    }
    g_class[i].atom = 0xC000u | (i + 1u);
    for (j = 0; j < 63 && g_class[i].name[j]; j++) g_class[i].name_w[j] = (u16)(u8)g_class[i].name[j];
    g_class[i].name_w[j] = 0;
    for (j = 0; j < 63 && g_class[i].menu[j]; j++) g_class[i].menu_w[j] = (u16)(u8)g_class[i].menu[j];
    g_class[i].menu_w[j] = 0;
    return (int)(i + 1);
}

u32 w32k_register_class(const char *name, w32k_wndproc_t proc)
{
    return (u32)w32k_register_class_ex(name, proc, 0, 0, 0, 0, 0, NULL, 0);
}

int w32k_class_query(const char *name, u32 *style, u64 *hinstance, u64 *hicon,
                     u64 *hcursor, u64 *hbr_background, char *menu, u32 menucap,
                     u64 *hicon_sm)
{
    u32 i, j;
    w32k_user_init();
    if (!name || !name[0]) return 0;
    for (i = 0; i < W32K_CLASS_MAX; i++) {
        if (!g_class[i].in_use || !wu_ieq(g_class[i].name, name)) continue;
        if (style) *style = g_class[i].style;
        if (hinstance) *hinstance = g_class[i].hinstance;
        if (hicon) *hicon = g_class[i].hicon;
        if (hcursor) *hcursor = g_class[i].hcursor;
        if (hbr_background) *hbr_background = g_class[i].hbr_background;
        if (hicon_sm) *hicon_sm = g_class[i].hicon_sm;
        if (menu && menucap) {
            for (j = 0; j + 1 < menucap && g_class[i].menu[j]; j++)
                menu[j] = g_class[i].menu[j];
            menu[j] = 0;
        }
        return 1;
    }
    return 0;
}

u32 w32k_class_atom_by_name(const char *name)
{
    u32 i;
    w32k_user_init();
    if (!name) return 0;
    for (i = 0; i < W32K_CLASS_MAX; i++)
        if (g_class[i].in_use && wu_ieq(g_class[i].name, name)) return g_class[i].atom;
    return 0;
}

int w32k_class_name_by_atom(u32 atom, char *out, u32 cap)
{
    u32 i;
    w32k_user_init();
    for (i = 0; i < W32K_CLASS_MAX; i++) {
        /* Round 29c: w32k_register_class 返回 1 起的类槽索引（Chromium 把它当
         * lpClassName 原子传回，如 0xb）；同时兼容 0xC0xx 形式的 ATOM。 */
        if (g_class[i].in_use && (g_class[i].atom == atom || atom == i + 1)) {
            u32 j = 0;
            if (out && cap) {
                while (j + 1 < cap && g_class[i].name[j]) { out[j] = g_class[i].name[j]; j++; }
                out[j] = 0;
            }
            return 1;
        }
    }
    return 0;
}

/* Fill a Win10 x64 WNDCLASSEXW (80 bytes) for GetClassInfoEx-style syscalls.
 * Returns the class atom or 0.  The lpszClassName/lpszMenuName pointers point
 * at the persistent per-class wide buffers (NT10 is a single address space). */
u32 w32k_class_info_ex(const char *name, u8 *out80)
{
    u32 i, j;
    w32k_user_init();
    if (!name || !out80) return 0;
    for (i = 0; i < W32K_CLASS_MAX; i++) {
        if (!g_class[i].in_use || !wu_ieq(g_class[i].name, name)) continue;
        memset(out80, 0, 80);
        *(u32 *)(out80 + 0) = 80;
        *(u32 *)(out80 + 4) = g_class[i].style;
        *(u64 *)(out80 + 8) = (u64)g_class[i].proc;
        *(u32 *)(out80 + 16) = g_class[i].cb_cls_extra;
        *(u32 *)(out80 + 20) = g_class[i].cb_wnd_extra;
        *(u64 *)(out80 + 24) = g_class[i].hinstance;
        *(u64 *)(out80 + 32) = g_class[i].hicon;
        *(u64 *)(out80 + 40) = g_class[i].hcursor;
        *(u64 *)(out80 + 48) = g_class[i].hbr_background;
        *(u64 *)(out80 + 56) = g_class[i].menu[0] ? (u64)g_class[i].menu_w : 0;
        *(u64 *)(out80 + 64) = (u64)g_class[i].name_w;
        *(u64 *)(out80 + 72) = g_class[i].hicon_sm;
        return g_class[i].atom;
    }
    return 0;
}

static w32k_class_t *w32k_class_of_hwnd(u64 hwnd)
{
    const char *cls = NULL;
    u32 i;
    if (!w32k_window_info(hwnd, &cls, NULL, NULL, NULL) || !cls) return NULL;
    for (i = 0; i < W32K_CLASS_MAX; i++)
        if (g_class[i].in_use && wu_ieq(g_class[i].name, cls)) return &g_class[i];
    return NULL;
}

u64 w32k_class_get_long(u64 hwnd, i32 idx)
{
    w32k_class_t *c = w32k_class_of_hwnd(hwnd);
    if (!c) return 0;
    switch (idx) {
    case -8:  return (u64)c->menu_w;           /* GCL_MENUNAME */
    case -10: return c->hbr_background;        /* GCL_HBRBACKGROUND */
    case -12: return c->hcursor;               /* GCL_HCURSOR */
    case -14: return c->hicon;                 /* GCL_HICON */
    case -16: return c->hinstance;             /* GCL_HMODULE */
    case -18: return c->cb_wnd_extra;          /* GCL_CBWNDEXTRA */
    case -20: return c->cb_cls_extra;          /* GCL_CBCLSEXTRA */
    case -24: return (u64)c->proc;             /* GCL_WNDPROC */
    case -26: return c->style;                 /* GCL_STYLE */
    case -32: return c->atom;                  /* GCW_ATOM */
    case -34: return c->hicon_sm;              /* GCL_HICONSM */
    default:  return 0;
    }
}

u64 w32k_class_set_long(u64 hwnd, i32 idx, u64 val)
{
    w32k_class_t *c = w32k_class_of_hwnd(hwnd);
    u64 old;
    if (!c) return 0;
    old = w32k_class_get_long(hwnd, idx);
    switch (idx) {
    case -10: c->hbr_background = val; break;
    case -12: c->hcursor = val; break;
    case -14: c->hicon = val; break;
    case -16: c->hinstance = val; break;
    case -18: c->cb_wnd_extra = (u32)val; break;
    case -20: c->cb_cls_extra = (u32)val; break;
    case -24: c->proc = (w32k_wndproc_t)val; break;
    case -26: c->style = (u32)val; break;
    case -34: c->hicon_sm = val; break;
    default: return 0;
    }
    return old;
}

int w32k_unregister_class(const char *name)
{
    u32 i;
    w32k_user_init();
    if (!name) return 0;
    for (i = 0; i < W32K_CLASS_MAX; i++) {
        if (g_class[i].in_use && wu_ieq(g_class[i].name, name)) {
            memset(&g_class[i], 0, sizeof(g_class[i]));
            return 1;
        }
    }
    return 0;
}

static w32k_wndproc_t w32k_find_proc(const char *cls)
{
    u32 i;
    if (!cls) return NULL;
    for (i = 0; i < W32K_CLASS_MAX; i++)
        if (g_class[i].in_use && wu_ieq(g_class[i].name, cls))
            return g_class[i].proc;
    return NULL;
}

/* Per-window icons from WM_SETICON (DefaultProc props in ntuser/defwnd.c
 * atomIconProp / atomIconSmProp).  Windowless handles still act as opaque
 * HICON values so apps can round-trip them through WM_GETICON. */
#define W32K_WINICON_MAX 64
typedef struct {
    u64 hwnd;
    u64 big;
    u64 small;
} w32k_winicon_t;
static w32k_winicon_t g_winicon[W32K_WINICON_MAX];

static w32k_winicon_t *w32k_icon_slot(u64 hwnd, int create)
{
    u32 i, free_i = W32K_WINICON_MAX;
    if (!hwnd) return NULL;
    for (i = 0; i < W32K_WINICON_MAX; i++) {
        if (g_winicon[i].hwnd == hwnd) return &g_winicon[i];
        if (!g_winicon[i].hwnd && free_i == W32K_WINICON_MAX) free_i = i;
    }
    if (!create || free_i == W32K_WINICON_MAX) return NULL;
    memset(&g_winicon[free_i], 0, sizeof(g_winicon[free_i]));
    g_winicon[free_i].hwnd = hwnd;
    return &g_winicon[free_i];
}

static void w32k_def_icon_forget(u64 hwnd)
{
    u32 i;
    for (i = 0; i < W32K_WINICON_MAX; i++)
        if (g_winicon[i].hwnd == hwnd) memset(&g_winicon[i], 0, sizeof(g_winicon[i]));
}

static void defwnd_invalidate_tree(u64 hwnd, u32 depth)
{
    u64 kids[128];
    u32 n, i;
    if (!hwnd || depth > 8) return;
    w32k_window_invalidate(hwnd, 0, 0, 0, 0, 1);
    n = w32k_enum_children(hwnd, kids, 128);
    for (i = 0; i < n; i++) defwnd_invalidate_tree(kids[i], depth + 1);
}

static void defwnd_print(u64 hwnd, u64 hdc, u32 flags, u32 depth)
{
    u32 vis = 0, mini = 0, maxi = 0;
    u64 kids[128];
    u32 n, i;
    if (!hwnd || !hdc || depth > 16) return;
    if ((flags & PRF_CHECKVISIBLE) && w32k_window_get_visible(hwnd, &vis, &mini, &maxi) && !vis)
        return;
    /* ntuser/defwnd.c DefWndPrint: erase background then client.  We also
     * honor PRF_CHILDREN recursively (ReactOS logs that flag as unsupported);
     * PRF_NONCLIENT/PRF_OWNED remain TODO in both implementations. */
    if (flags & PRF_ERASEBKGND)
        w32k_send_message(hwnd, WM_ERASEBKGND, hdc, 0, NULL);
    if (flags & PRF_CLIENT)
        w32k_send_message(hwnd, WM_PRINTCLIENT, hdc, (i64)flags, NULL);
    if (flags & PRF_CHILDREN) {
        n = w32k_enum_children(hwnd, kids, 128);
        for (i = 0; i < n; i++)
            w32k_send_message(kids[i], WM_PRINT, hdc, (i64)flags, NULL);
    }
}

i64 w32k_def_window_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    const char *cls = NULL, *title = NULL;
    (void)cls;
    switch (msg) {
    case WM_ERASEBKGND:
        /* ReactOS ntuser/defwnd.c: fill the paint clip box with the window
         * class background brush; return 0 when the class has none/invalid. */
        if (wparam && w32k_window_info(hwnd, &cls, NULL, NULL, NULL) && cls) {
            u64 hbr = 0;
            u32 color = 0;
            i32 cl, ct, cr, cb;
            if (w32k_class_query(cls, NULL, NULL, NULL, NULL, &hbr, NULL, 0, NULL) &&
                hbr && gdi_brush_color(hbr, &color) &&
                w32k_window_client_rect(hwnd, &cl, &ct, &cr, &cb) &&
                cr > cl && cb > ct) {
                gdi_dc_fill_rect(wparam, 0, 0, cr - cl, cb - ct, color);
                return 1;
            }
        }
        return 0;
    case 0x0084: /* WM_NCHITTEST: ReactOS DefWindowProc -> GetNCHitEx */
        {
            i32 sx = (i32)(short)(lparam & 0xffff);
            i32 sy = (i32)(short)((lparam >> 16) & 0xffff);
            return (i64)w32k_window_hit_test(hwnd, sx, sy);
        }
    case 0x0021: /* WM_MOUSEACTIVATE: ReactOS defwnd.c returns MA_NOACTIVATE
                  * for caption left-button clicks, otherwise MA_ACTIVATE. */
        if ((u32)((lparam >> 16) & 0xffff) == 0x0201u /* WM_LBUTTONDOWN */ &&
            (u32)(lparam & 0xffff) == 2u /* HTCAPTION */)
            return 3; /* MA_NOACTIVATE */
        return 1; /* MA_ACTIVATE */
    case WM_SETTEXT:
        if (lparam)
            w32k_set_window_title(hwnd, (const char *)(u64)lparam);
        return 1;
    case WM_GETTEXTLENGTH:
        if (w32k_window_info(hwnd, NULL, &title, NULL, NULL) && title) {
            u32 n = 0;
            while (title[n]) n++;
            return (i64)n;
        }
        return 0;
    case WM_GETTEXT:
        if (wparam && lparam && w32k_window_info(hwnd, NULL, &title, NULL, NULL) && title) {
            char *dst = (char *)(u64)lparam;
            u32 cap = (u32)wparam, i = 0;
            if (!cap) return 0;
            while (title[i] && i + 1 < cap) { dst[i] = title[i]; i++; }
            dst[i] = 0;
            return (i64)i;
        }
        return 0;
    case WM_CLOSE:
        /* DefWindowProc destroys the window on WM_CLOSE (ntuser/defwnd.c). */
        w32k_user_destroy_window(hwnd);
        return 0;
    case WM_SYSCOMMAND: {
        /* ntuser/defwnd.c DefWndHandleSysCommand: low 4 bits carry hit-test
         * details, system commands match on wParam & 0xfff0. */
        u32 sc = (u32)wparam & 0xfff0u;
        switch (sc) {
        case SC_MINIMIZE:
            w32k_user_show_window(hwnd, 6 /* SW_MINIMIZE */);
            return 0;
        case SC_MAXIMIZE:
            w32k_user_show_window(hwnd, 3 /* SW_MAXIMIZE */);
            return 0;
        case SC_RESTORE:
            w32k_user_show_window(hwnd, 9 /* SW_RESTORE */);
            return 0;
        case SC_CLOSE: {
            i64 r = 0;
            w32k_send_message(hwnd, WM_CLOSE, 0, 0, &r);
            return r;
        }
        case SC_SIZE:
        case SC_MOVE:
            /* DefWndDoSizeMove modal loop is not modeled; input/caption
             * routing owns live mouse moves. */
            return 0;
        default:
            return 0;
        }
    }
    case WM_GETICON: {
        /* ntuser/defwnd.c DefWndGetIcon + class icon fallback. */
        u32 which = (u32)wparam;
        u64 big = 0, sm = 0;
        w32k_winicon_t *wi;
        if (which > 2) return 0;
        wi = w32k_icon_slot(hwnd, 0);
        if (wi) {
            if (which == 1) return (i64)(wi->big ? wi->big : wi->small);
            return (i64)(wi->small ? wi->small : wi->big);
        }
        if (w32k_window_info(hwnd, &cls, NULL, NULL, NULL) && cls &&
            w32k_class_query(cls, NULL, NULL, &big, NULL, NULL, NULL, 0, &sm)) {
            if (which == 1) return (i64)(big ? big : sm);
            return (i64)(sm ? sm : big);
        }
        return 0;
    }
    case WM_SETICON: {
        /* ntuser/defwnd.c DefWndSetIcon: ICON_SMALL=0, ICON_BIG=1,
         * ICON_SMALL2=2; invalid index returns 0 (ERROR_INVALID_PARAMETER).
         * A window that has no per-window property yet reports the class
         * icon as the previous icon, then stores the new handle. */
        u32 which = (u32)wparam;
        u64 old = 0, cbig = 0, csm = 0;
        w32k_winicon_t *wi;
        if (which > 2 || !w32k_window_info(hwnd, NULL, NULL, NULL, NULL)) return 0;
        if (w32k_window_info(hwnd, &cls, NULL, NULL, NULL) && cls)
            w32k_class_query(cls, NULL, NULL, &cbig, NULL, NULL, NULL, 0, &csm);
        wi = w32k_icon_slot(hwnd, 1);
        if (!wi) return 0;
        if (which == 1) {
            old = wi->big ? wi->big : (cbig ? cbig : csm);
            wi->big = (u64)lparam;
        } else if (which == 0) {
            old = wi->small ? wi->small : (csm ? csm : cbig);
            wi->small = (u64)lparam;
        } else {
            old = wi->small ? wi->small : (csm ? csm : cbig);
        }
        return (i64)old;
    }
    case WM_NCLBUTTONDBLCLK:
        /* ntuser/nonclient.c NC_HandleNCLButtonDblClk: caption double click
         * toggles maximize/restore when the caption and maximize box exist. */
        if ((u32)wparam == 2 /* HTCAPTION */) {
            u32 style = 0;
            if (w32k_window_get_style(hwnd, &style) &&
                (style & 0x00C00000u) == 0x00C00000u /* WS_CAPTION */ &&
                (style & 0x00010000u) /* WS_MAXIMIZEBOX */) {
                u32 l = 0, t = 0, r = 0, b = 0;
                w32k_window_get_rect(hwnd, &l, &t, &r, &b);
                w32k_send_message(hwnd, WM_SYSCOMMAND,
                                  (style & (0x20000000u | 0x01000000u)) ? SC_RESTORE : SC_MAXIMIZE,
                                  0, NULL);
            }
        }
        return 0;
    case WM_NCLBUTTONDOWN:
        /* ntuser/nonclient.c NC_HandleNCLButtonDown: caption press issues
         * SC_MOVE+HTCAPTION so apps/msg hooks observe the standard command. */
        if ((u32)wparam == 2 /* HTCAPTION */)
            w32k_send_message(hwnd, WM_SYSCOMMAND, SC_MOVE + 2, lparam, NULL);
        return 0;
    case WM_PRINT:
        if (wparam) {
            u32 flags = (u32)lparam;
            if (flags & (PRF_NONCLIENT | PRF_OWNED)) {
                /* Same TODO boundary as ReactOS DefWndPrint. */
            }
            defwnd_print(hwnd, wparam, flags, 0);
        }
        return 0;
    case WM_SYSCOLORCHANGE:
        /* ntuser/defwnd.c: repaint non-client caption and invalidate the
         * window plus all children with erase. */
        defwnd_invalidate_tree(hwnd, 0);
        return 0;
    case WM_DEVICECHANGE:
        return 1;
    case WM_NCDESTROY:
        w32k_def_icon_forget(hwnd);
        return 0;
    case WM_DESTROY:
    default:
        return 0;
    }
}

/* ---------- per-thread posted message queues (ntuser/message.c) ---------- */
u32 w32k_get_tick_count(void) { return g_tick_ms; }
void w32k_advance_tick(u32 ms) { g_tick_ms += ms; }

static int w32k_valid_hwnd(u64 hwnd)
{
    return hwnd && w32k_window_info(hwnd, NULL, NULL, NULL, NULL);
}

static u32 w32k_target_tid(u64 hwnd)
{
    u32 tid, wt;
    w32k_user_init();
    tid = g_cur_tid;
    if (hwnd && w32k_valid_hwnd(hwnd)) {
        wt = w32k_window_thread(hwnd);
        if (wt < W32K_THREADS) tid = wt;
    }
    return tid;
}

int w32k_post_thread_message(u32 tid, u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    w32k_tq_t *tq;
    w32k_msg_t *m;
    w32k_user_init();
    if (tid >= W32K_THREADS) return 0;
    if (hwnd && !w32k_valid_hwnd(hwnd)) return 0;
    tq = &g_tq[tid];
    if (tq->count >= W32K_MSG_MAX) return 0;
    m = &tq->m[tq->count++];
    m->hwnd = hwnd;
    m->msg = msg;
    m->wparam = wparam;
    m->lparam = lparam;
    m->time = g_tick_ms;
    m->x = (i32)(lparam & 0xffff);
    m->y = (i32)((lparam >> 16) & 0xffff);
    m->posted = 1;
    m->seq = g_msg_seq++;
    tq->wake_bits = 1;
    return 1;
}

int w32k_post_message(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    w32k_user_init();
    return w32k_post_thread_message(w32k_target_tid(hwnd), hwnd, msg, wparam, lparam);
}

int w32k_post_thread_quit(u32 tid, i32 exit_code)
{
    w32k_tq_t *tq;
    w32k_user_init();
    if (tid >= W32K_THREADS) return 0;
    tq = &g_tq[tid];
    tq->quit_code = (u32)exit_code;
    tq->has_quit = 1;
    if (tq->count < W32K_MSG_MAX) {
        w32k_msg_t *m = &tq->m[tq->count++];
        memset(m, 0, sizeof(*m));
        m->hwnd = 0;
        m->msg = WM_QUIT;
        m->wparam = (u64)(u32)exit_code;
        m->seq = g_msg_seq++;
        m->posted = 1;
        tq->wake_bits = 1;
    }
    return 1;
}

void w32k_post_quit_message(i32 exit_code)
{
    w32k_user_init();
    g_quit_code = (u32)exit_code;
    w32k_post_thread_quit(g_cur_tid, exit_code);
}

u32 w32k_quit_code(void) { return g_quit_code; }
u32 w32k_thread_quit_code(u32 tid)
{
    w32k_user_init();
    return tid < W32K_THREADS ? g_tq[tid].quit_code : 0;
}

static int w32k_msg_match(const w32k_msg_t *m, u64 hwnd, u32 min, u32 max)
{
    if (hwnd && m->hwnd != hwnd) return 0;
    if (min || max) {
        if (m->msg < min || (max && m->msg > max)) return 0;
    }
    return 1;
}

static int w32k_tq_peek(u32 tid, u64 hwnd, u32 min, u32 max, w32k_msg_t *out, u32 flags)
{
    w32k_tq_t *tq;
    u32 i;
    w32k_user_init();
    if (tid >= W32K_THREADS) return 0;
    tq = &g_tq[tid];
    for (i = 0; i < tq->count; i++) {
        if (w32k_msg_match(&tq->m[i], hwnd, min, max)) {
            if (out) *out = tq->m[i];
            if (flags & W32K_PM_REMOVE) {
                if (i + 1 < tq->count)
                    memmove(&tq->m[i], &tq->m[i + 1], (tq->count - i - 1) * sizeof(w32k_msg_t));
                tq->count--;
            }
            return 1;
        }
    }
    return 0;
}

int w32k_peek_message(u64 hwnd, u32 min, u32 max, w32k_msg_t *out, u32 flags)
{
    return w32k_tq_peek(w32k_target_tid(hwnd), hwnd, min, max, out, flags);
}

int w32k_get_message(u64 hwnd, u32 min, u32 max, w32k_msg_t *out)
{
    return w32k_tq_peek(w32k_target_tid(hwnd), hwnd, min, max, out, W32K_PM_REMOVE | W32K_PM_NOYIELD);
}

int w32k_tq_count(u32 tid)
{
    w32k_user_init();
    return tid < W32K_THREADS ? (int)g_tq[tid].count : 0;
}

u32 w32k_thread_queue_status(u32 tid)
{
    u32 qs = 0, i;
    w32k_user_init();
    if (tid >= W32K_THREADS) return 0;
    if (g_tq[tid].count) {
        qs |= W32K_QS_POSTMESSAGE;
        for (i = 0; i < g_tq[tid].count; i++) {
            if (g_tq[tid].m[i].msg == WM_PAINT) qs |= W32K_QS_PAINT;
            if (g_tq[tid].m[i].msg == WM_TIMER) qs |= W32K_QS_TIMER;
        }
    }
    return qs;
}

i64 w32k_dispatch_message(const w32k_msg_t *msg)
{
    const char *cls = NULL;
    w32k_wndproc_t proc;
    if (!msg) return 0;
    if (msg->msg == WM_QUIT) return (i64)(i32)msg->wparam;
    if (!msg->hwnd || !w32k_window_info(msg->hwnd, &cls, NULL, NULL, NULL))
        return 0;
    proc = w32k_find_proc(cls);
    if (!proc) return w32k_def_window_proc(msg->hwnd, msg->msg, msg->wparam, msg->lparam);
    return proc(msg->hwnd, msg->msg, msg->wparam, msg->lparam);
}

i64 w32k_user_send_message_sync(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    const char *cls = NULL;
    w32k_wndproc_t proc;
    w32k_user_init();
    if (!w32k_valid_hwnd(hwnd)) return 0;
    w32k_window_info(hwnd, &cls, NULL, NULL, NULL);
    proc = w32k_find_proc(cls);
    return proc ? proc(hwnd, msg, wparam, lparam)
                : w32k_def_window_proc(hwnd, msg, wparam, lparam);
}

int w32k_send_message(u64 hwnd, u32 msg, u64 wparam, i64 lparam, i64 *result)
{
    i64 r;
    w32k_user_init();
    if (!w32k_valid_hwnd(hwnd)) return 0;
    r = w32k_user_send_message_sync(hwnd, msg, wparam, lparam);
    if (result) *result = r;
    return 1;
}

/* ---------- window timers (ntuser/timer.c semantics) ---------- */
int w32k_set_timer(u64 hwnd, u32 id, u32 elapse_ms, u32 *existing)
{
    u32 i, free_i = W32K_TIMER_MAX;
    w32k_user_init();
    if (!w32k_valid_hwnd(hwnd) || !id) return 0;
    for (i = 0; i < W32K_TIMER_MAX; i++) {
        if (g_timer[i].in_use && g_timer[i].hwnd == hwnd && g_timer[i].id == id) {
            if (existing) *existing = g_timer[i].interval;
            g_timer[i].interval = elapse_ms ? elapse_ms : 1;
            g_timer[i].next_tick = g_tick_ms + g_timer[i].interval;
            return 1;
        }
        if (!g_timer[i].in_use && free_i == W32K_TIMER_MAX) free_i = i;
    }
    if (free_i == W32K_TIMER_MAX) return 0;
    g_timer[free_i].in_use = 1;
    g_timer[free_i].hwnd = hwnd;
    g_timer[free_i].id = id;
    g_timer[free_i].interval = elapse_ms ? elapse_ms : 1;
    g_timer[free_i].next_tick = g_tick_ms + g_timer[free_i].interval;
    if (existing) *existing = 0;
    return 1;
}

int w32k_kill_timer(u64 hwnd, u32 id)
{
    u32 i;
    for (i = 0; i < W32K_TIMER_MAX; i++) {
        if (g_timer[i].in_use && g_timer[i].hwnd == hwnd && g_timer[i].id == id) {
            memset(&g_timer[i], 0, sizeof(g_timer[i]));
            return 1;
        }
    }
    return 0;
}

u32 w32k_pump_timers(void)
{
    u32 i, posted = 0;
    w32k_user_init();
    for (i = 0; i < W32K_TIMER_MAX; i++) {
        if (g_timer[i].in_use && (i32)(g_tick_ms - g_timer[i].next_tick) >= 0) {
            u32 tid = w32k_target_tid(g_timer[i].hwnd);
            if (w32k_post_thread_message(tid, g_timer[i].hwnd, WM_TIMER, g_timer[i].id, 0))
                posted++;
            g_timer[i].next_tick = g_tick_ms + g_timer[i].interval;
        }
    }
    return posted;
}

/* ---------- activation / focus / foreground ---------- */
u64 w32k_get_focus(void) { w32k_user_init(); return g_focus_hwnd; }
u64 w32k_get_active_window(void) { w32k_user_init(); return g_active_hwnd; }
u64 w32k_get_foreground_window(void) { w32k_user_init(); return g_fg_hwnd; }

int w32k_set_focus(u64 hwnd)
{
    w32k_user_init();
    if (hwnd && !w32k_valid_hwnd(hwnd)) return 0;
    if (g_focus_hwnd == hwnd) return 1;
    {
        u64 old = g_focus_hwnd;
        g_focus_hwnd = hwnd;
        if (old) w32k_user_send_message_sync(old, WM_KILLFOCUS, hwnd, 0);
        if (hwnd) w32k_user_send_message_sync(hwnd, WM_SETFOCUS, old, 0);
    }
    return 1;
}

int w32k_set_active_window(u64 hwnd)
{
    w32k_user_init();
    if (hwnd && !w32k_valid_hwnd(hwnd)) return 0;
    if (g_active_hwnd == hwnd) return 1;
    {
        u64 old = g_active_hwnd;
        g_active_hwnd = hwnd;
        if (old) {
            w32k_user_send_message_sync(old, WM_NCACTIVATE, 0, 0);
            w32k_user_send_message_sync(old, WM_ACTIVATE, WA_INACTIVE, (i64)hwnd);
        }
        if (hwnd) {
            w32k_user_send_message_sync(hwnd, WM_NCACTIVATE, 1, 0);
            w32k_user_send_message_sync(hwnd, WM_ACTIVATE, WA_ACTIVE, (i64)old);
            w32k_user_send_message_sync(hwnd, WM_SETFOCUS, old, 0);
        }
    }
    return 1;
}

int w32k_set_foreground_window(u64 hwnd)
{
    u64 old;
    u32 vis = 0, mini = 0, maxi = 0;
    w32k_user_init();
    if (hwnd && !w32k_valid_hwnd(hwnd)) return 0;
    old = g_fg_hwnd;
    if (hwnd) {
        if (w32k_window_get_visible(hwnd, &vis, &mini, &maxi)) {
            if (mini) w32k_window_show(hwnd, 9 /* SW_RESTORE */);
            else if (!vis) w32k_window_show(hwnd, 5 /* SW_SHOW */);
        }
        w32k_window_set_z_top(hwnd);
    }
    g_fg_hwnd = hwnd;
    if (g_active_hwnd != hwnd) w32k_set_active_window(hwnd);
    if (g_focus_hwnd != hwnd) w32k_set_focus(hwnd);
    return (int)old;
}

/* ---------- window lifecycle helpers ---------- */
static void w32k_clear_hwnd_messages(u64 hwnd)
{
    u32 t, i, w;
    for (t = 0; t < W32K_THREADS; t++) {
        w32k_tq_t *tq = &g_tq[t];
        w = 0;
        for (i = 0; i < tq->count; i++) {
            if (tq->m[i].hwnd == hwnd) continue;
            if (w != i) tq->m[w] = tq->m[i];
            w++;
        }
        tq->count = w;
    }
}

static int w32k_paint_slot_find(u64 hwnd)
{
    u32 i;
    for (i = 0; i < W32K_PAINT_SLOTS; i++)
        if (g_paint[i].active && g_paint[i].hwnd == hwnd) return (int)i;
    return -1;
}

u64 w32k_user_create_window(u64 desktop, u64 parent, const char *cls, const char *title,
                            u32 style, u32 exstyle, i32 x, i32 y, i32 w, i32 h,
                            u32 tid, u32 pid)
{
    u64 hwnd;
    i32 cl, ct, cr, cb;
    w32k_user_init();
    if (tid >= W32K_THREADS) tid = g_cur_tid;
    hwnd = w32k_create_window_ex(desktop, parent, cls, title, style, exstyle, x, y, w, h, tid, pid);
    if (!hwnd) return 0;
    w32k_user_send_message_sync(hwnd, WM_CREATE, 0, 0);
    if (style & 0x10000000u /* WS_VISIBLE */) {
        w32k_window_show(hwnd, 5 /* SW_SHOW */);
        w32k_user_send_message_sync(hwnd, WM_SHOWWINDOW, 1, 0);
        if (w32k_window_client_rect(hwnd, &cl, &ct, &cr, &cb))
            w32k_user_send_message_sync(hwnd, WM_SIZE, SIZE_RESTORED,
                                        (i64)(((u64)(u32)(cr - cl) & 0xffff) | (((u64)(u32)(cb - ct) & 0xffff) << 16)));
        w32k_window_invalidate(hwnd, 0, 0, 0, 0, 1);
    }
    return hwnd;
}

int w32k_user_show_window(u64 hwnd, int cmd)
{
    u32 was_vis = 0, mini = 0, maxi = 0, now_vis = 0;
    u32 size_wp = SIZE_RESTORED;
    i32 cl, ct, cr, cb;
    if (!w32k_window_get_visible(hwnd, &was_vis, &mini, &maxi)) return 0;
    w32k_window_show(hwnd, cmd);
    w32k_window_get_visible(hwnd, &now_vis, &mini, &maxi);
    if (now_vis != was_vis)
        w32k_user_send_message_sync(hwnd, WM_SHOWWINDOW, now_vis ? 1 : 0, 0);
    if (now_vis) {
        if (mini) size_wp = SIZE_MINIMIZED;
        else if (maxi) size_wp = SIZE_MAXIMIZED;
        if (w32k_window_client_rect(hwnd, &cl, &ct, &cr, &cb))
            w32k_user_send_message_sync(hwnd, WM_SIZE, (u64)size_wp,
                                        (i64)(((u64)(u32)(cr - cl) & 0xffff) | (((u64)(u32)(cb - ct) & 0xffff) << 16)));
    }
    w32k_window_invalidate(hwnd, 0, 0, 0, 0, 1);
    return (int)was_vis;
}

int w32k_user_destroy_window(u64 hwnd)
{
    u64 kids[128];
    u32 n, i;
    if (!w32k_window_info(hwnd, NULL, NULL, NULL, NULL)) return 0;
    n = w32k_enum_children(hwnd, kids, 128);
    for (i = 0; i < n; i++) w32k_user_destroy_window(kids[i]);
    /* clear any in-progress paint slot for this window */
    for (i = 0; i < W32K_PAINT_SLOTS; i++)
        if (g_paint[i].active && g_paint[i].hwnd == hwnd) g_paint[i].active = 0;
    w32k_user_send_message_sync(hwnd, WM_DESTROY, 0, 0);
    w32k_user_send_message_sync(hwnd, WM_NCDESTROY, 0, 0);
    if (g_focus_hwnd == hwnd) g_focus_hwnd = 0;
    if (g_active_hwnd == hwnd) g_active_hwnd = 0;
    if (g_fg_hwnd == hwnd) g_fg_hwnd = 0;
    w32k_def_icon_forget(hwnd);
    w32k_clear_hwnd_messages(hwnd);
    win32k_display_detach_window(hwnd);
    return w32k_destroy_window(hwnd);
}

int w32k_user_set_window_pos(u64 hwnd, i32 x, i32 y, i32 cx, i32 cy, u32 flags, u64 insert_after)
{
    u32 vis = 0, mini = 0, maxi = 0;
    i32 l, t, r, b;
    u32 ex = 0;
    if (!w32k_window_get_visible(hwnd, &vis, &mini, &maxi)) return 0;
    if (!w32k_window_get_rect(hwnd, &l, &t, &r, &b)) return 0;
    {
        i32 ow = r - l, oh = b - t;
        if (!(flags & 0x0002u /* SWP_NOMOVE */)) { l = x; t = y; }
        if (flags & 0x0001u /* SWP_NOSIZE */) { r = l + ow; b = t + oh; }
        else if (cx > 0 && cy > 0) { r = l + cx; b = t + cy; }
        else { r = l + ow; b = t + oh; }
    }
    if (!maxi) w32k_window_set_rect(hwnd, l, t, r, b);
    /* Z-order / topmost insertion (HWND_TOPMOST=-1, HWND_NOTOPMOST=-2, HWND_TOP=0). */
    if (w32k_window_get_exstyle(hwnd, &ex)) {
        if (insert_after == (u64)-1) {
            ex |= 0x00000008u; w32k_window_set_exstyle(hwnd, ex); w32k_window_set_z_top(hwnd);
        } else if (insert_after == (u64)-2) {
            ex &= ~0x00000008u; w32k_window_set_exstyle(hwnd, ex);
        } else if (insert_after == 0 && !(flags & 0x0004u /* SWP_NOZORDER */)) {
            w32k_window_set_z_top(hwnd);
        }
    }
    if (flags & 0x0040u /* SWP_SHOWWINDOW */) w32k_user_show_window(hwnd, 5);
    if (flags & 0x0080u /* SWP_HIDEWINDOW */) w32k_user_show_window(hwnd, 0);
    if (!(flags & 0x0008u /* SWP_NOREDRAW */))
        w32k_window_invalidate(hwnd, 0, 0, 0, 0, 1);
    return 1;
}

int w32k_user_move_window(u64 hwnd, i32 x, i32 y, i32 cx, i32 cy)
{
    if (!w32k_window_set_rect(hwnd, x, y, x + cx, y + cy)) return 0;
    w32k_window_invalidate(hwnd, 0, 0, 0, 0, 1);
    return 1;
}

int w32k_user_set_window_text(u64 hwnd, const char *text)
{
    if (!w32k_valid_hwnd(hwnd)) return 0;
    w32k_user_send_message_sync(hwnd, WM_SETTEXT, 0, (i64)(u64)text);
    w32k_window_invalidate(hwnd, 0, 0, 0, 0, 0);
    return 1;
}

int w32k_user_get_window_text(u64 hwnd, char *buf, u32 cap)
{
    const char *title = NULL;
    u32 i = 0;
    if (!buf || !cap) return 0;
    buf[0] = 0;
    if (!w32k_window_info(hwnd, NULL, &title, NULL, NULL) || !title) return 0;
    while (title[i] && i + 1 < cap) { buf[i] = title[i]; i++; }
    buf[i] = 0;
    return (int)i;
}

/* ---------- painting / invalidation ---------- */
int w32k_user_invalidate_rect(u64 hwnd, i32 l, i32 t, i32 r, i32 b, int erase)
{
    i32 cl, ct, cr, cb, wl, wt;
    if (!w32k_window_client_rect(hwnd, &cl, &ct, &cr, &cb)) return 0;
    if (!w32k_window_get_rect(hwnd, &wl, &wt, NULL, NULL)) return 0;
    if (l == 0 && t == 0 && r == 0 && b == 0) {
        w32k_window_invalidate(hwnd, 0, 0, 0, 0, erase);
        return 1;
    }
    /* client rect -> window surface coordinates */
    return w32k_window_invalidate(hwnd, l + (cl - wl), t + (ct - wt),
                                  r + (cl - wl), b + (ct - wt), erase);
}

int w32k_user_begin_paint(u64 hwnd, u64 *hdc_out, i32 *l_out, i32 *t_out, i32 *r_out, i32 *b_out, u32 *erase_out)
{
    u32 i, erase = 0;
    i32 dl = 0, dt = 0, dr = 0, db = 0;
    i32 cl, ct, cr, cb, wl, wt, cw, ch, dx, dy;
    u64 dc;
    w32k_user_init();
    if (!w32k_window_dirty_rect(hwnd, &dl, &dt, &dr, &db, &erase)) {
        /* nothing dirty: still return a valid DC with an empty paint rect */
        dc = win32k_display_window_dc(hwnd);
        if (!dc) return 0;
    } else {
        dc = win32k_display_window_dc(hwnd);
        if (!dc) return 0;
    }
    /* dirty rect is stored in window-surface coordinates; convert to client */
    if (w32k_window_client_rect(hwnd, &cl, &ct, &cr, &cb) &&
        w32k_window_get_rect(hwnd, &wl, &wt, NULL, NULL)) {
        dx = cl - wl; dy = ct - wt;
        cw = cr - cl; ch = cb - ct;
        if (cw < 0) cw = 0;
        if (ch < 0) ch = 0;
        dl -= dx; dt -= dy; dr -= dx; db -= dy;
        if (dl < 0) dl = 0;
        if (dt < 0) dt = 0;
        if (dr > cw) dr = cw;
        if (db > ch) db = ch;
        if (dr < dl) dr = dl;
        if (db < dt) db = dt;
    }
    for (i = 0; i < W32K_PAINT_SLOTS; i++) {
        if (!g_paint[i].active) {
            g_paint[i].active = 1;
            g_paint[i].hwnd = hwnd;
            g_paint[i].hdc = dc;
            g_paint[i].erase = erase;
            g_paint[i].l = dl; g_paint[i].t = dt; g_paint[i].r = dr; g_paint[i].b = db;
            break;
        }
    }
    if (hdc_out) *hdc_out = dc;
    if (l_out) *l_out = dl;
    if (t_out) *t_out = dt;
    if (r_out) *r_out = dr;
    if (b_out) *b_out = db;
    if (erase_out) *erase_out = erase;
    return 1;
}

int w32k_user_end_paint(u64 hwnd)
{
    int s = w32k_paint_slot_find(hwnd);
    if (s >= 0) g_paint[s].active = 0;
    w32k_window_validate(hwnd);
    return 1;
}

u64 w32k_user_get_dc(u64 hwnd)
{
    return win32k_display_window_dc(hwnd);
}

int w32k_user_paint_dirty_windows(void)
{
    u64 wins[128];
    u32 n, i, painted = 0;
    u64 fg = w32k_get_foreground_window();
    u64 act = w32k_get_active_window();
    w32k_user_init();
    n = w32k_enum_desktop_windows(w32k_current_desktop(), wins, 128);
    for (i = 0; i < n; i++) {
        u32 vis = 0, mini = 0, maxi = 0;
        int is_active;
        if (!w32k_window_get_visible(wins[i], &vis, &mini, &maxi)) continue;
        if (!vis || mini) continue;
        if (!w32k_window_dirty_rect(wins[i], NULL, NULL, NULL, NULL, NULL)) continue;
        is_active = (wins[i] == fg || wins[i] == act);
        if (!win32k_display_paint_window(wins[i], is_active)) continue;
        w32k_window_validate(wins[i]);
        painted++;
    }
    return (int)painted;
}

/* ---------- syscall bridge helpers (win32k_syscall.c) ---------- */
int w32k_user_fetch_message(u64 hwnd, u32 min, u32 max, void *out48, u32 remove)
{
    w32k_msg_t m;
    u32 *w32;
    memset(&m, 0, sizeof(m));
    if (!w32k_tq_peek(w32k_target_tid(hwnd), hwnd, min, max, &m, remove ? W32K_PM_REMOVE : 0))
        return 0;
    if (out48) {
        w32 = (u32 *)out48;
        memset(out48, 0, 48);
        *(u64 *)(out48) = m.hwnd;
        *(u64 *)((u8 *)out48 + 8) = (u64)m.msg;
        *(u64 *)((u8 *)out48 + 16) = m.wparam;
        *(u64 *)((u8 *)out48 + 24) = (u64)m.lparam;
        w32[8] = m.time;      /* offset 32: time */
        *(i32 *)((u8 *)out48 + 36) = m.x;
        *(i32 *)((u8 *)out48 + 40) = m.y;
        w32[11] = 0;          /* lPrivate */
    }
    return 1;
}

i64 w32k_user_dispatch_msg48(const void *in48)
{
    w32k_msg_t m;
    if (!in48) return 0;
    memset(&m, 0, sizeof(m));
    m.hwnd = *(const u64 *)(in48);
    m.msg = (u32)(*(const u64 *)((const u8 *)in48 + 8));
    m.wparam = *(const u64 *)((const u8 *)in48 + 16);
    m.lparam = (i64)(*(const u64 *)((const u8 *)in48 + 24));
    m.time = *(const u32 *)((const u8 *)in48 + 32);
    m.x = *(const i32 *)((const u8 *)in48 + 36);
    m.y = *(const i32 *)((const u8 *)in48 + 40);
    return w32k_dispatch_message(&m);
}

/* ---------------- kernel selftest ---------------- */
static u32 ut_create_cnt, ut_paint_cnt, ut_click_cnt, ut_destroy_cnt;
static u32 ut_show_cnt, ut_size_cnt, ut_focus_cnt, ut_kill_cnt, ut_act_cnt, ut_ncact_cnt;
static u32 ut_pc_cnt, ut_erase_cnt;
static u64 ut_last_wparam, ut_last_lparam, ut_pc_hdc;
static u32 ut_pc_flags;
static i64 ut_defproc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    return w32k_def_window_proc(hwnd, msg, wparam, lparam);
}
static i64 ut_print_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    switch (msg) {
    case WM_ERASEBKGND:
        ut_erase_cnt++;
        return 1;
    case WM_PRINTCLIENT:
        ut_pc_cnt++;
        ut_pc_hdc = wparam;
        ut_pc_flags = (u32)lparam;
        return 0x77;
    default:
        return w32k_def_window_proc(hwnd, msg, wparam, lparam);
    }
}
static i64 ut_wndproc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    switch (msg) {
    case WM_CREATE:
        ut_create_cnt++;
        ut_last_wparam = wparam; ut_last_lparam = lparam;
        return 42;
    case WM_PAINT:
        ut_paint_cnt++;
        ut_last_wparam = wparam; ut_last_lparam = lparam;
        return 99;
    case WM_LBUTTONDOWN:
        ut_click_cnt++;
        return 7;
    case WM_DESTROY:
        ut_destroy_cnt++;
        return 1;
    case WM_TIMER:
        ut_last_wparam = wparam;
        return 3;
    case WM_SHOWWINDOW:
        ut_show_cnt++; ut_last_wparam = wparam;
        return 0;
    case WM_SIZE:
        ut_size_cnt++; ut_last_lparam = lparam;
        return 0;
    case WM_SETFOCUS:
        ut_focus_cnt++; ut_last_wparam = wparam;
        return 0;
    case WM_KILLFOCUS:
        ut_kill_cnt++; ut_last_wparam = wparam;
        return 0;
    case WM_ACTIVATE:
        ut_act_cnt++; ut_last_wparam = wparam;
        return 0;
    case WM_NCACTIVATE:
        ut_ncact_cnt++; ut_last_wparam = wparam;
        return 0;
    default:
        return w32k_def_window_proc(hwnd, msg, wparam, lparam);
    }
}

int win32k_user_selftest(void)
{
    int ok = 1;
    u64 ws, desk, top, child;
    w32k_msg_t m;
    i64 r = 0;
    char buf[32];
    u32 old = 0;
    const char *title = NULL;
    u32 n;

    ut_create_cnt = ut_paint_cnt = ut_click_cnt = ut_destroy_cnt = 0;
    ut_show_cnt = ut_size_cnt = ut_focus_cnt = ut_kill_cnt = ut_act_cnt = ut_ncact_cnt = 0;
    ut_pc_cnt = ut_erase_cnt = 0; ut_pc_hdc = 0; ut_pc_flags = 0;

    w32k_user_init();
    ws = w32k_create_winsta("WinSta0");
    desk = w32k_create_desktop(ws, "Default");
    top = w32k_create_window(desk, 0, "Chrome_WidgetWin_1", "NT10 Browser Shell",
                             0x00CF0000u, 10, 20, 640, 480);
    child = w32k_create_window(desk, top, "Chrome_RenderWidgetHostHWND", "content",
                               0x50000000u, 0, 0, 640, 440);
    if (!ws || !desk || !top || !child) ok = 0;

    if (!w32k_register_class("Chrome_WidgetWin_1", ut_wndproc)) ok = 0;
    if (!w32k_register_class("Chrome_RenderWidgetHostHWND", ut_wndproc)) ok = 0;
    /* round 27: WNDCLASSEXW metadata + case-insensitive class lookup */
    {
        u32 cstyle = 0; u64 chinst = 0, chicon = 0, chcur = 0, chbr = 0, chsm = 0;
        char cmenu[32];
        if (!w32k_register_class_ex("NT10MetaCls", ut_wndproc, 0x0023u,
                                    0x1111222233334444ull, 0xaa, 0xbb, 0xcc,
                                    "NT10Menu", 0xdd)) ok = 0;
        memset(cmenu, 0, sizeof(cmenu));
        if (!w32k_class_query("nt10metacls", &cstyle, &chinst, &chicon, &chcur,
                              &chbr, cmenu, sizeof(cmenu), &chsm)) ok = 0;
        if (cstyle != 0x0023u || chinst != 0x1111222233334444ull ||
            chicon != 0xaa || chcur != 0xbb || chbr != 0xcc || chsm != 0xdd ||
            !wu_streq(cmenu, "NT10Menu")) ok = 0;
        /* re-registering updates proc/metadata, keeping one entry */
        if (!w32k_register_class_ex("NT10METACLS", ut_wndproc, 0x0040u,
                                    0, 0, 0, 0, NULL, 0)) ok = 0;
        if (!w32k_class_query("NT10MetaCls", &cstyle, NULL, NULL, NULL, NULL,
                              NULL, 0, NULL) || cstyle != 0x0040u) ok = 0;
        if (w32k_unregister_class("nt10METACls") != 1) ok = 0;
        if (w32k_class_query("NT10MetaCls", NULL, NULL, NULL, NULL, NULL,
                             NULL, 0, NULL)) ok = 0;
    }

    if (!w32k_send_message(top, WM_CREATE, 0x1234, 0x5678, &r) || r != 42) ok = 0;
    if (ut_create_cnt != 1 || ut_last_wparam != 0x1234 || ut_last_lparam != 0x5678) ok = 0;

    if (!w32k_send_message(top, WM_SETTEXT, 0, (i64)(u64)"NT10 User Core", &r)) ok = 0;
    if (!w32k_window_info(top, NULL, &title, NULL, NULL) || !title ||
        title[0] != 'N' || title[5] != 'U') ok = 0;
    if (!w32k_send_message(top, WM_GETTEXTLENGTH, 0, 0, &r) || r != 14) ok = 0;
    memset(buf, 0, sizeof(buf));
    if (!w32k_send_message(top, WM_GETTEXT, sizeof(buf), (i64)(u64)buf, &r) || r != 14) ok = 0;
    if (buf[0] != 'N' || buf[4] != ' ' || buf[13] != 'e' || buf[14] != 0) ok = 0;

    if (!w32k_post_message(top, WM_PAINT, 7, 8)) ok = 0;
    if (!w32k_post_message(child, WM_LBUTTONDOWN, 1, 2)) ok = 0;
    if (!w32k_post_message(top, WM_USER + 5, 3, 4)) ok = 0;

    memset(&m, 0, sizeof(m));
    if (!w32k_peek_message(top, WM_PAINT, WM_PAINT, &m, 0)) ok = 0;
    if (m.msg != WM_PAINT || m.wparam != 7 || m.lparam != 8 || !m.posted) ok = 0;
    if (!w32k_get_message(top, WM_PAINT, WM_PAINT, &m)) ok = 0;
    if (m.msg != WM_PAINT) ok = 0;
    if (w32k_dispatch_message(&m) != 99 || ut_paint_cnt != 1) ok = 0;

    /* child message remains queued while filtering for top fails */
    if (w32k_get_message(top, WM_LBUTTONDOWN, WM_LBUTTONDOWN, &m)) ok = 0;
    if (!w32k_send_message(child, WM_LBUTTONDOWN, 0, 0, &r) || r != 7) ok = 0;
    if (!w32k_get_message(child, 0, 0, &m) || m.msg != WM_LBUTTONDOWN || m.wparam != 1) ok = 0;
    if (ut_click_cnt != 1) ok = 0;

    /* timer: not due -> 0; after advancing -> WM_TIMER posted */
    if (!w32k_set_timer(top, 1, 100, &old) || old != 0) ok = 0;
    w32k_advance_tick(50);
    if (w32k_pump_timers() != 0) ok = 0;
    w32k_advance_tick(60);
    if (w32k_pump_timers() != 1) ok = 0;
    if (!w32k_get_message(top, WM_TIMER, WM_TIMER, &m) || m.wparam != 1) ok = 0;
    if (!w32k_send_message(top, WM_TIMER, m.wparam, m.lparam, &r) || r != 3) ok = 0;
    if (!w32k_set_timer(top, 1, 250, &old) || old != 100) ok = 0;
    if (!w32k_kill_timer(top, 1)) ok = 0;

    /* posted WM_USER+5 was behind WM_PAINT and must still be retrievable */
    if (!w32k_get_message(top, WM_USER + 5, WM_USER + 5, &m) || m.wparam != 3 || m.lparam != 4) ok = 0;

    /* PostQuitMessage -> WM_QUIT with hwnd 0 and exit code in wParam */
    w32k_post_quit_message(7);
    if (!w32k_get_message(0, 0, 0, &m) || m.msg != WM_QUIT || m.hwnd != 0 || m.wparam != 7) ok = 0;
    if (w32k_dispatch_message(&m) != 7 || w32k_quit_code() != 7) ok = 0;

    /* ---- round 23 additions: per-thread queues, activation, lifecycle ---- */
    /* thread 1 has an independent queue */
    if (!w32k_post_thread_message(1, 0, WM_USER + 9, 0xaa, 0xbb)) ok = 0;
    if (w32k_post_thread_message(99, 0, WM_USER + 9, 0, 0)) ok = 0; /* invalid tid */
    if (w32k_tq_count(1) != 1 || w32k_tq_count(0) != 0) ok = 0;
    w32k_set_current_tid(1);
    if (w32k_tq_count(1) != 1) ok = 0;
    if (!w32k_get_message(0, WM_USER + 9, WM_USER + 9, &m) || m.wparam != 0xaa) ok = 0;
    if ((w32k_thread_queue_status(1) & W32K_QS_POSTMESSAGE) != 0) ok = 0;
    w32k_set_current_tid(0);

    /* window lifecycle through USER helper (register a fresh class) */
    if (!w32k_register_class("NT10TestLife", ut_wndproc)) ok = 0;
    {
        u64 lw = w32k_user_create_window(w32k_current_desktop(), 0, "NT10TestLife", "Life",
                                         0x10CF0000u, 0, 100, 100, 200, 150, 0, 1);
        if (!lw) ok = 0;
        if (ut_create_cnt != 2 || ut_show_cnt != 1 || ut_size_cnt != 1) ok = 0;
        /* foreground activation sends NCACTIVATE/ACTIVATE/FOCUS */
        w32k_set_foreground_window(lw);
        if (w32k_get_foreground_window() != lw || w32k_get_active_window() != lw ||
            w32k_get_focus() != lw) ok = 0;
        if (ut_act_cnt != 1 || ut_ncact_cnt != 1 || ut_focus_cnt < 1) ok = 0;
        if (!w32k_user_show_window(lw, 0 /* SW_HIDE */)) ok = 0;
        if (ut_show_cnt != 2) ok = 0;
        w32k_user_show_window(lw, 5 /* SW_SHOW */);
        if (ut_show_cnt != 3) ok = 0;
        /* BeginPaint/EndPaint */
        w32k_user_invalidate_rect(lw, 0, 0, 0, 0, 1);
        {
            u64 hdc = 0; i32 pl = 0, pt = 0, pr = 0, pb = 0; u32 er = 0;
            if (!w32k_user_begin_paint(lw, &hdc, &pl, &pt, &pr, &pb, &er) || !hdc || !er) ok = 0;
            if (pl != 0 || pt != 0 || pr != 198 || pb != 118) ok = 0;
            if (!w32k_user_end_paint(lw)) ok = 0;
            if (w32k_window_dirty_rect(lw, NULL, NULL, NULL, NULL, NULL)) ok = 0;
        }
        w32k_user_destroy_window(lw);
        if (ut_destroy_cnt != 1) ok = 0;
    }

    /* ---- round 34: ReactOS defwnd.c remainder (WM_SYSCOMMAND, icons,
     * WM_PRINT/PRINTCLIENT, WM_SYSCOLORCHANGE, NC caption double click) ---- */
    if (!w32k_register_class_ex("NT10IconCls", ut_defproc, 0x1000u, 0,
                                0x111u, 0, 0, NULL, 0x222u)) ok = 0;
    if (!w32k_register_class("NT10PrintCls", ut_print_proc)) ok = 0;
    {
        u64 iw = w32k_create_window(desk, 0, "NT10IconCls", "Icon window",
                                    0x10CF0000u, 100, 100, 240, 160);
        u32 vis = 0, mini = 0, maxi = 0;
        if (!iw) ok = 0;
        if (!w32k_send_message(iw, WM_GETICON, 1, 0, &r) || r != 0x111) ok = 0;
        if (!w32k_send_message(iw, WM_GETICON, 0, 0, &r) || r != 0x222) ok = 0;
        if (!w32k_send_message(iw, WM_SETICON, 1, 0x3333, &r) || r != 0x111) ok = 0;
        if (!w32k_send_message(iw, WM_SETICON, 0, 0x4444, &r) || r != 0x222) ok = 0;
        if (!w32k_send_message(iw, WM_GETICON, 1, 0, &r) || r != 0x3333) ok = 0;
        if (!w32k_send_message(iw, WM_GETICON, 0, 0, &r) || r != 0x4444) ok = 0;
        if (!w32k_send_message(iw, WM_GETICON, 2, 0, &r) || r != 0x4444) ok = 0;
        if (!w32k_send_message(iw, WM_SETICON, 3, 0x5555, &r) || r != 0) ok = 0;
        if (!w32k_send_message(iw, WM_GETICON, 3, 0, &r) || r != 0) ok = 0;
        if (!w32k_send_message(iw, WM_SYSCOMMAND, SC_MINIMIZE, 0, &r)) ok = 0;
        if (!w32k_window_get_visible(iw, &vis, &mini, &maxi) || !mini) ok = 0;
        if (!w32k_send_message(iw, WM_SYSCOMMAND, SC_RESTORE, 0, &r)) ok = 0;
        if (!w32k_window_get_visible(iw, &vis, &mini, &maxi) || mini || maxi) ok = 0;
        if (!w32k_send_message(iw, WM_NCLBUTTONDBLCLK, 2, 0, &r)) ok = 0;
        if (!w32k_window_get_visible(iw, &vis, &mini, &maxi) || !maxi) ok = 0;
        if (!w32k_send_message(iw, WM_NCLBUTTONDBLCLK, 2, 0, &r)) ok = 0;
        if (!w32k_window_get_visible(iw, &vis, &mini, &maxi) || maxi) ok = 0;
        if (!w32k_send_message(iw, WM_DEVICECHANGE, 0, 0, &r) || r != 1) ok = 0;
        if (!w32k_send_message(iw, WM_SYSCOMMAND, SC_CLOSE, 0, &r)) ok = 0;
        if (w32k_window_info(iw, NULL, NULL, NULL, NULL)) ok = 0;
    }
    {
        u64 pw = w32k_create_window(desk, 0, "NT10PrintCls", "Print window",
                                    0x10CF0000u, 100, 100, 240, 160);
        u64 pc = pw ? w32k_create_window(desk, pw, "NT10PrintCls", "Print child",
                                          0x50000000u | 0x10000000u, 0, 0, 100, 50) : 0;
        i32 dl = 0, dt = 0, dr = 0, db = 0;
        u32 er = 0;
        if (!pw || !pc) ok = 0;
        ut_pc_cnt = ut_erase_cnt = 0;
        if (!w32k_send_message(pw, WM_PRINT, 0x9000,
                               PRF_ERASEBKGND | PRF_CLIENT | PRF_CHECKVISIBLE, &r)) ok = 0;
        if (ut_erase_cnt != 1 || ut_pc_cnt != 1 || ut_pc_hdc != 0x9000 ||
            (ut_pc_flags & PRF_CLIENT) == 0) ok = 0;
        ut_pc_cnt = ut_erase_cnt = 0;
        if (!w32k_send_message(pw, WM_PRINT, 0x9000, PRF_CLIENT | PRF_CHILDREN, &r)) ok = 0;
        if (ut_pc_cnt != 2) ok = 0; /* parent + one child via PRF_CHILDREN */
        ut_pc_cnt = ut_erase_cnt = 0;
        w32k_user_show_window(pw, 0 /* SW_HIDE */);
        if (!w32k_send_message(pw, WM_PRINT, 0x9000, PRF_CLIENT | PRF_CHECKVISIBLE, &r)) ok = 0;
        if (ut_pc_cnt != 0) ok = 0; /* invisible window skipped */
        w32k_window_validate(pw);
        w32k_window_validate(pc);
        if (!w32k_send_message(pw, WM_SYSCOLORCHANGE, 0, 0, &r)) ok = 0;
        if (!w32k_window_dirty_rect(pw, &dl, &dt, &dr, &db, &er)) ok = 0;
        if (!w32k_window_dirty_rect(pc, NULL, NULL, NULL, NULL, NULL)) ok = 0;
        w32k_user_destroy_window(pw);
    }
    if (!w32k_send_message(top, WM_DESTROY, 0, 0, &r) || ut_destroy_cnt != 2) ok = 0;
    if (!w32k_send_message(top, WM_NCDESTROY, 0, 0, &r)) ok = 0;
    if (w32k_unregister_class("Chrome_WidgetWin_1") != 1) ok = 0;
    if (w32k_unregister_class("Chrome_RenderWidgetHostHWND") != 1) ok = 0;
    if (w32k_unregister_class("NT10TestLife") != 1) ok = 0;
    if (w32k_unregister_class("NT10IconCls") != 1) ok = 0;
    if (w32k_unregister_class("NT10PrintCls") != 1) ok = 0;
    if (w32k_destroy_window(child) != 1 || w32k_destroy_window(top) != 1) ok = 0;

    /* queue capacity/error handling */
    n = 0;
    while (w32k_post_message(top, WM_NULL, 0, 0)) n++;  /* top destroyed -> must reject */
    if (n != 0) ok = 0;

    kprintf("[win32k-user] class/WndProc + post/get/peek/dispatch + SendMessage + timer + WM_QUIT + per-thread queue/focus/activation/paint : %s (fail=%d)\n",
            ok ? "PASS" : "FAIL", ok ? 0 : 1);
    return ok ? 0 : 1;
}
