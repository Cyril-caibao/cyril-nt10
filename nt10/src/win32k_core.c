/* win32k_core.c — NT10 Win32k kernel-side object layer (round 23).
 * Semantic reference: ReactOS win32ss/user/ntuser/{winsta,desktop,window}.c
 * and Win10 19045 win32kfull.sys window/NC hit-test behaviour recovered with
 * REA (analysis/rea_win32u_analyze.json, analysis/win32k_win10_22h2_x64.csv).
 * Supplies session/window-station/desktop/window objects, Z-order, window
 * placement/show state, client metrics, NC hit-testing and dirty-region state
 * used by win32k_user/win32k_input/win32k_display/win32k_explorer.
 * Coordinates: every window/child rect is stored in desktop screen space.
 */
#include "nt10.h"
#include "compat_abi.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

#define W32K_WS_MAX      8
#define W32K_DESK_MAX    16
#define W32K_WIN_MAX     128
#define W32K_WS_BASE     0x00010100ULL
#define W32K_DESK_BASE   0x00020100ULL
#define W32K_HWND_BASE   0x00030100ULL
#define W32K_HANDLE_STEP 4ULL

/* Window styles (WinUser.h values used by Win10 user32/win32k). */
#define WS_POPUP            0x80000000u
#define WS_CHILD            0x40000000u
#define WS_MINIMIZE         0x20000000u
#define WS_MAXIMIZE         0x01000000u
#define WS_VISIBLE          0x10000000u
#define WS_DISABLED         0x08000000u
#define WS_CAPTION          0x00C00000u
#define WS_BORDER           0x00800000u
#define WS_DLGFRAME         0x00400000u
#define WS_SYSMENU          0x00080000u
#define WS_THICKFRAME       0x00040000u
#define WS_MINIMIZEBOX      0x00020000u
#define WS_MAXIMIZEBOX      0x00010000u
#define WS_OVERLAPPEDWINDOW 0x00CF0000u
#define WS_EX_TOPMOST       0x00000008u

/* Hit-test codes (WinUser.h). */
#define HTNOWHERE     0
#define HTCLIENT      1
#define HTCAPTION     2
#define HTSYSMENU     3
#define HTMINBUTTON   8
#define HTMAXBUTTON   9
#define HTLEFT        10
#define HTRIGHT       11
#define HTTOP         12
#define HTTOPLEFT     13
#define HTTOPRIGHT    14
#define HTBOTTOM      15
#define HTBOTTOMLEFT  16
#define HTBOTTOMRIGHT 17
#define HTBORDER      18
#define HTCLOSE       20

/* ShowWindow commands. */
#define SW_HIDE              0
#define SW_SHOWNORMAL        1
#define SW_SHOWMINIMIZED     2
#define SW_SHOWMAXIMIZED     3
#define SW_SHOW              5
#define SW_MINIMIZE          6
#define SW_SHOWMINNOACTIVE   7
#define SW_SHOWNA            8
#define SW_RESTORE           9

#define W32K_STATE_VISIBLE   0x01u
#define W32K_STATE_MINIMIZED 0x02u
#define W32K_STATE_MAXIMIZED 0x04u
#define W32K_STATE_ENABLED   0x08u
#define W32K_STATE_DIRTY     0x10u

/* Default 1280x720 desktop / work area used by win32k_display.c. */
#define W32K_SCREEN_W 1280
#define W32K_SCREEN_H 720
#define W32K_TASKBAR_H 40
#define W32K_NC_BORDER 1
#define W32K_NC_CAPTION 31
#define W32K_BTN_W 46

typedef struct {
    u32 in_use, id;
    char name[32];
} w32k_winsta_t;
typedef struct {
    u32 in_use, id, winsta_idx;
    char name[32];
} w32k_desktop_t;
typedef struct {
    u32 in_use, id, desktop_idx;
    u64 parent;
    u32 style, exstyle;
    i32 left, top, right, bottom;
    i32 restore_l, restore_t, restore_r, restore_b;
    char cls[64];
    char title[128];
    u32 visible, minimized, maximized, enabled;
    u32 z;
    u32 thread_id, pid;
    u32 dirty, dirty_erase;
    i32 dl, dt, dr, db;
    /* round30: window user-object state queried by Edge USER/GDI dependencies. */
    u64 region;                 /* HRGN owned by the window (SetWindowRgn) */
    u32 layered_flags;          /* LWA_COLORKEY/LWA_ALPHA */
    u32 layered_color;
    u32 layered_alpha;
    u32 display_affinity;       /* WDA_NONE/WDA_MONITOR/WDA_EXCLUDEFROMCAPTURE */
} w32k_window_t;

static w32k_winsta_t g_w32k_ws[W32K_WS_MAX];
static w32k_desktop_t g_w32k_desk[W32K_DESK_MAX];
static w32k_window_t g_w32k_win[W32K_WIN_MAX];
static u32 g_w32k_next_id = 1;
static u32 g_w32k_inited;
static u32 g_w32k_z_counter;
static u32 g_w32k_cur_desktop_idx;
static u32 g_w32k_cur_desktop_valid;
static u32 g_w32k_thread_desk[8];

static void w32k_copy(char *d, const char *s, u32 cap)
{
    u32 i = 0;
    if (!d || !cap) return;
    if (s) while (s[i] && i + 1 < cap) { d[i] = s[i]; i++; }
    d[i] = 0;
}
int w32k_streq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static u64 w32k_ws_handle(u32 idx) { return W32K_WS_BASE + (u64)idx * W32K_HANDLE_STEP; }
static u64 w32k_desk_handle(u32 idx) { return W32K_DESK_BASE + (u64)idx * W32K_HANDLE_STEP; }
static u64 w32k_hwnd_handle(u32 idx) { return W32K_HWND_BASE + (u64)idx * W32K_HANDLE_STEP; }
static int w32k_ws_idx(u64 h, u32 *idx)
{
    u64 d;
    if (h < W32K_WS_BASE) return 0;
    d = h - W32K_WS_BASE;
    if (d % W32K_HANDLE_STEP || d / W32K_HANDLE_STEP >= W32K_WS_MAX) return 0;
    *idx = (u32)(d / W32K_HANDLE_STEP); return 1;
}
static int w32k_desk_idx(u64 h, u32 *idx)
{
    u64 d;
    if (h < W32K_DESK_BASE) return 0;
    d = h - W32K_DESK_BASE;
    if (d % W32K_HANDLE_STEP || d / W32K_HANDLE_STEP >= W32K_DESK_MAX) return 0;
    *idx = (u32)(d / W32K_HANDLE_STEP); return 1;
}
int w32k_win_idx(u64 h, u32 *idx)
{
    u64 d;
    if (h < W32K_HWND_BASE) return 0;
    d = h - W32K_HWND_BASE;
    if (d % W32K_HANDLE_STEP || d / W32K_HANDLE_STEP >= W32K_WIN_MAX) return 0;
    *idx = (u32)(d / W32K_HANDLE_STEP); return 1;
}
static w32k_window_t *w32k_win_ptr(u64 hwnd)
{
    u32 i;
    if (!w32k_win_idx(hwnd, &i) || !g_w32k_win[i].in_use) return NULL;
    return &g_w32k_win[i];
}

void w32k_core_init(void)
{
    if (g_w32k_inited) return;
    memset(g_w32k_ws, 0, sizeof(g_w32k_ws));
    memset(g_w32k_desk, 0, sizeof(g_w32k_desk));
    memset(g_w32k_win, 0, sizeof(g_w32k_win));
    memset(g_w32k_thread_desk, 0, sizeof(g_w32k_thread_desk));
    g_w32k_next_id = 1;
    g_w32k_z_counter = 0;
    g_w32k_cur_desktop_idx = 0;
    g_w32k_cur_desktop_valid = 0;
    g_w32k_inited = 1;
}

u64 w32k_create_winsta(const char *name)
{
    u32 i;
    w32k_core_init();
    for (i = 0; i < W32K_WS_MAX; i++) {
        if (!g_w32k_ws[i].in_use) {
            g_w32k_ws[i].in_use = 1;
            g_w32k_ws[i].id = g_w32k_next_id++;
            w32k_copy(g_w32k_ws[i].name, name, sizeof(g_w32k_ws[i].name));
            return w32k_ws_handle(i);
        }
    }
    return 0;
}

u64 w32k_create_desktop(u64 winsta, const char *name)
{
    u32 i, wi;
    w32k_core_init();
    if (!w32k_ws_idx(winsta, &wi) || !g_w32k_ws[wi].in_use) return 0;
    for (i = 0; i < W32K_DESK_MAX; i++) {
        if (!g_w32k_desk[i].in_use) {
            g_w32k_desk[i].in_use = 1;
            g_w32k_desk[i].id = g_w32k_next_id++;
            g_w32k_desk[i].winsta_idx = wi;
            w32k_copy(g_w32k_desk[i].name, name, sizeof(g_w32k_desk[i].name));
            if (!g_w32k_cur_desktop_valid) {
                g_w32k_cur_desktop_idx = i;
                g_w32k_cur_desktop_valid = 1;
            }
            return w32k_desk_handle(i);
        }
    }
    return 0;
}

u64 w32k_current_winsta(void)
{
    u32 i;
    w32k_core_init();
    for (i = 0; i < W32K_WS_MAX; i++)
        if (g_w32k_ws[i].in_use) return w32k_ws_handle(i);
    return 0;
}

u64 w32k_current_desktop(void)
{
    w32k_core_init();
    if (!g_w32k_cur_desktop_valid) return 0;
    return w32k_desk_handle(g_w32k_cur_desktop_idx);
}

u64 w32k_switch_desktop(u64 desktop)
{
    u32 di, old;
    w32k_core_init();
    if (!w32k_desk_idx(desktop, &di) || !g_w32k_desk[di].in_use) return 0;
    old = g_w32k_cur_desktop_valid ? w32k_desk_handle(g_w32k_cur_desktop_idx) : 0;
    g_w32k_cur_desktop_idx = di;
    g_w32k_cur_desktop_valid = 1;
    return old;
}

u64 w32k_desktop_by_name(u64 winsta, const char *name)
{
    u32 i, wi;
    w32k_core_init();
    if (winsta && (!w32k_ws_idx(winsta, &wi) || !g_w32k_ws[wi].in_use)) return 0;
    for (i = 0; i < W32K_DESK_MAX; i++) {
        if (!g_w32k_desk[i].in_use) continue;
        if (winsta && g_w32k_desk[i].winsta_idx != wi) continue;
        if (w32k_streq(g_w32k_desk[i].name, name)) return w32k_desk_handle(i);
    }
    return 0;
}

u64 w32k_thread_desktop(u32 tid)
{
    w32k_core_init();
    if (tid < 8 && g_w32k_thread_desk[tid]) return g_w32k_thread_desk[tid];
    return w32k_current_desktop();
}

int w32k_set_thread_desktop(u32 tid, u64 desktop)
{
    u32 di;
    w32k_core_init();
    if (tid >= 8) return 0;
    if (desktop && (!w32k_desk_idx(desktop, &di) || !g_w32k_desk[di].in_use)) return 0;
    g_w32k_thread_desk[tid] = desktop ? desktop : 0;
    return 1;
}

u64 w32k_create_window(u64 desktop, u64 parent, const char *cls, const char *title,
                       u32 style, i32 x, i32 y, i32 w, i32 h)
{
    u32 i, di;
    w32k_core_init();
    if (!w32k_desk_idx(desktop, &di) || !g_w32k_desk[di].in_use) return 0;
    if (parent) {
        u32 pi;
        if (!w32k_win_idx(parent, &pi) || !g_w32k_win[pi].in_use) return 0;
    }
    for (i = 0; i < W32K_WIN_MAX; i++) {
        if (!g_w32k_win[i].in_use) {
            w32k_window_t *wn = &g_w32k_win[i];
            memset(wn, 0, sizeof(*wn));
            wn->in_use = 1; wn->id = g_w32k_next_id++; wn->desktop_idx = di;
            wn->parent = parent; wn->style = style; wn->exstyle = 0;
            wn->left = x; wn->top = y; wn->right = x + w; wn->bottom = y + h;
            wn->restore_l = x; wn->restore_t = y;
            wn->restore_r = x + w; wn->restore_b = y + h;
            wn->enabled = (style & WS_DISABLED) ? 0 : 1;
            wn->z = ++g_w32k_z_counter;
            wn->visible = (style & WS_VISIBLE) ? 1 : 0;
            w32k_copy(wn->cls, cls, sizeof(wn->cls));
            w32k_copy(wn->title, title, sizeof(wn->title));
            return w32k_hwnd_handle(i);
        }
    }
    return 0;
}

u64 w32k_create_window_ex(u64 desktop, u64 parent, const char *cls, const char *title,
                          u32 style, u32 exstyle, i32 x, i32 y, i32 w, i32 h,
                          u32 thread_id, u32 pid)
{
    u64 hwnd = w32k_create_window(desktop, parent, cls, title, style, x, y, w, h);
    u32 i;
    if (!hwnd) return 0;
    if (w32k_win_idx(hwnd, &i)) {
        g_w32k_win[i].exstyle = exstyle;
        g_w32k_win[i].thread_id = thread_id;
        g_w32k_win[i].pid = pid;
    }
    return hwnd;
}

int w32k_set_window_title(u64 hwnd, const char *title)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    w32k_copy(wn->title, title, sizeof(wn->title));
    wn->dirty = 1; wn->dl = 0; wn->dt = 0;
    wn->dr = wn->right - wn->left; wn->db = wn->bottom - wn->top;
    return 1;
}

int w32k_window_info(u64 hwnd, const char **cls, const char **title, u64 *parent, u32 *style)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (cls) *cls = wn->cls;
    if (title) *title = wn->title;
    if (parent) *parent = wn->parent;
    if (style) *style = wn->style;
    return 1;
}

int w32k_window_set_style(u64 hwnd, u32 style)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    wn->style = style;
    wn->enabled = (style & WS_DISABLED) ? 0 : 1;
    wn->dirty = 1;
    return 1;
}

int w32k_window_get_style(u64 hwnd, u32 *style)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (style) *style = wn->style;
    return 1;
}

int w32k_window_get_exstyle(u64 hwnd, u32 *exstyle)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (exstyle) *exstyle = wn->exstyle;
    return 1;
}

int w32k_window_set_exstyle(u64 hwnd, u32 exstyle)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    wn->exstyle = exstyle;
    wn->dirty = 1;
    return 1;
}

int w32k_window_set_thread(u64 hwnd, u32 tid, u32 pid)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    wn->thread_id = tid;
    wn->pid = pid;
    return 1;
}

u32 w32k_window_thread(u64 hwnd)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    return wn ? wn->thread_id : 0;
}

u32 w32k_window_pid(u64 hwnd)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    return wn ? wn->pid : 0;
}

int w32k_window_set_rect(u64 hwnd, i32 l, i32 t, i32 r, i32 b)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (r < l) r = l;
    if (b < t) b = t;
    wn->left = l; wn->top = t; wn->right = r; wn->bottom = b;
    wn->dirty = 1; wn->dl = 0; wn->dt = 0;
    wn->dr = r - l; wn->db = b - t; wn->dirty_erase = 1;
    return 1;
}

int w32k_window_get_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (l) *l = wn->left;
    if (t) *t = wn->top;
    if (r) *r = wn->right;
    if (b) *b = wn->bottom;
    return 1;
}

/* Compatibility aliases added by the remote AFD/display round (kept in the
 * merged desktop core alongside w32k_window_get_rect/set_rect). */
int w32k_window_rect(u64 hwnd, i32 *left, i32 *top, i32 *right, i32 *bottom)
{
    return w32k_window_get_rect(hwnd, left, top, right, bottom);
}

int w32k_set_window_rect(u64 hwnd, i32 left, i32 top, i32 right, i32 bottom)
{
    return w32k_window_set_rect(hwnd, left, top, right, bottom);
}

int w32k_window_set_parent(u64 hwnd, u64 new_parent, u64 *old_parent)
{
    u32 pi;
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (new_parent) {
        if (!w32k_win_idx(new_parent, &pi) || !g_w32k_win[pi].in_use) return 0;
        if (new_parent == hwnd) return 0;
    }
    if (old_parent) *old_parent = wn->parent;
    wn->parent = new_parent;
    return 1;
}

int w32k_window_is_child(u64 hwnd)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    return (wn->style & WS_CHILD) != 0;
}

int w32k_window_has_caption(u64 hwnd)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (wn->style & WS_CHILD) return 0;
    return (wn->style & WS_CAPTION) != 0;
}

static void w32k_nc_metrics(w32k_window_t *wn, i32 *border, i32 *caption)
{
    i32 bd = 0, cap = 0;
    if (wn->style & WS_CHILD) {
        bd = 0; cap = 0;
    } else {
        if ((wn->style & WS_CAPTION) != 0) cap = W32K_NC_CAPTION;
        if (wn->style & WS_THICKFRAME) bd = W32K_NC_BORDER;
        else if (wn->style & WS_BORDER) bd = 1;
    }
    *border = bd;
    *caption = cap;
}

int w32k_window_client_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    i32 bd, cap;
    if (!wn) return 0;
    w32k_nc_metrics(wn, &bd, &cap);
    if (l) *l = wn->left + bd;
    if (t) *t = wn->top + cap;
    if (r) *r = wn->right - bd;
    if (b) *b = wn->bottom - bd;
    return 1;
}

int w32k_window_screen_to_client(u64 hwnd, i32 sx, i32 sy, i32 *cx, i32 *cy)
{
    i32 l, t, r, b;
    if (!w32k_window_client_rect(hwnd, &l, &t, &r, &b)) return 0;
    if (cx) *cx = sx - l;
    if (cy) *cy = sy - t;
    return 1;
}

int w32k_window_get_visible(u64 hwnd, u32 *visible, u32 *minimized, u32 *maximized)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (visible) *visible = wn->visible;
    if (minimized) *minimized = wn->minimized;
    if (maximized) *maximized = wn->maximized;
    return 1;
}

u32 w32k_window_state_flags(u64 hwnd)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    u32 f = 0;
    if (!wn) return 0;
    if (wn->visible) f |= W32K_STATE_VISIBLE;
    if (wn->minimized) f |= W32K_STATE_MINIMIZED;
    if (wn->maximized) f |= W32K_STATE_MAXIMIZED;
    if (wn->enabled) f |= W32K_STATE_ENABLED;
    if (wn->dirty) f |= W32K_STATE_DIRTY;
    return f;
}

/* ShowWindow core state transition; returns previous visible state. */
int w32k_window_show(u64 hwnd, int cmd)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    int was_visible;
    if (!wn) return 0;
    was_visible = (int)wn->visible;
    switch (cmd) {
    case SW_HIDE:
        wn->visible = 0;
        break;
    case SW_SHOWMINIMIZED:
    case SW_MINIMIZE:
    case SW_SHOWMINNOACTIVE:
        wn->minimized = 1;
        wn->visible = 1;
        wn->style |= WS_MINIMIZE;
        wn->style &= ~WS_MAXIMIZE;
        break;
    case SW_SHOWMAXIMIZED:
        if (!wn->maximized) {
            wn->restore_l = wn->left; wn->restore_t = wn->top;
            wn->restore_r = wn->right; wn->restore_b = wn->bottom;
        }
        wn->minimized = 0;
        wn->maximized = 1;
        wn->visible = 1;
        wn->style |= WS_MAXIMIZE;
        wn->style &= ~WS_MINIMIZE;
        wn->left = 0; wn->top = 0;
        wn->right = W32K_SCREEN_W; wn->bottom = W32K_SCREEN_H - W32K_TASKBAR_H;
        break;
    case SW_RESTORE:
        wn->minimized = 0;
        if (wn->maximized) {
            wn->maximized = 0;
            wn->left = wn->restore_l; wn->top = wn->restore_t;
            wn->right = wn->restore_r; wn->bottom = wn->restore_b;
        }
        wn->visible = 1;
        wn->style &= ~(WS_MINIMIZE | WS_MAXIMIZE);
        break;
    case SW_SHOWNORMAL:
    case SW_SHOW:
    case SW_SHOWNA:
    default:
        wn->minimized = 0;
        if (wn->maximized) {
            wn->maximized = 0;
            wn->left = wn->restore_l; wn->top = wn->restore_t;
            wn->right = wn->restore_r; wn->bottom = wn->restore_b;
        }
        wn->visible = 1;
        wn->style &= ~(WS_MINIMIZE | WS_MAXIMIZE);
        break;
    }
    wn->dirty = 1; wn->dl = 0; wn->dt = 0;
    wn->dr = wn->right - wn->left; wn->db = wn->bottom - wn->top;
    wn->dirty_erase = 1;
    return was_visible;
}

int w32k_window_set_z_top(u64 hwnd)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    wn->z = ++g_w32k_z_counter;
    return 1;
}

u32 w32k_window_get_z(u64 hwnd)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    return wn ? wn->z : 0;
}

int w32k_window_invalidate(u64 hwnd, i32 l, i32 t, i32 r, i32 b, int erase)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    i32 cw, ch;
    if (!wn) return 0;
    cw = wn->right - wn->left;
    ch = wn->bottom - wn->top;
    if (cw < 0) cw = 0;
    if (ch < 0) ch = 0;
    if (l == 0 && t == 0 && r == 0 && b == 0) {
        l = 0; t = 0; r = cw; b = ch;
    }
    if (l < 0) l = 0;
    if (t < 0) t = 0;
    if (r > cw) r = cw;
    if (b > ch) b = ch;
    if (r <= l || b <= t) return 1;
    if (!wn->dirty) {
        wn->dl = l; wn->dt = t; wn->dr = r; wn->db = b;
    } else {
        if (l < wn->dl) wn->dl = l;
        if (t < wn->dt) wn->dt = t;
        if (r > wn->dr) wn->dr = r;
        if (b > wn->db) wn->db = b;
    }
    wn->dirty = 1;
    if (erase) wn->dirty_erase = 1;
    return 1;
}

int w32k_window_validate(u64 hwnd)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    wn->dirty = 0;
    wn->dl = wn->dt = wn->dr = wn->db = 0;
    wn->dirty_erase = 0;
    return 1;
}

int w32k_window_dirty_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b, u32 *erase)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (!wn->dirty) return 0;
    if (l) *l = wn->dl;
    if (t) *t = wn->dt;
    if (r) *r = wn->dr;
    if (b) *b = wn->db;
    if (erase) *erase = wn->dirty_erase;
    return 1;
}

/* Non-client/caption hit-test within one window (Win10 behaviour: caption
 * buttons are only active when the corresponding system-menu style bits exist). */
/* ReactOS nonclient.c GetNCHitEx layout: check caption before client/child,
 * with caption button strip from right to left (close/max/min). */
int w32k_window_hit_test(u64 hwnd, i32 sx, i32 sy)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    i32 bd, cap;
    if (!wn) return HTNOWHERE;
    if (sx < wn->left || sx >= wn->right || sy < wn->top || sy >= wn->bottom) return HTNOWHERE;
    if (wn->style & WS_CHILD) return HTCLIENT;
    w32k_nc_metrics(wn, &bd, &cap);
    if (cap > 0 && sy < wn->top + cap) {
        i32 rx = wn->right - bd;
        if ((wn->style & WS_SYSMENU) && sx >= rx - W32K_BTN_W && sx < rx) return HTCLOSE;
        if ((wn->style & WS_MAXIMIZEBOX) && sx >= rx - 2 * W32K_BTN_W && sx < rx - W32K_BTN_W) return HTMAXBUTTON;
        if ((wn->style & WS_MINIMIZEBOX) && sx >= rx - 3 * W32K_BTN_W && sx < rx - 2 * W32K_BTN_W) return HTMINBUTTON;
        if ((wn->style & WS_SYSMENU) && sx < wn->left + 24) return HTSYSMENU;
        return HTCAPTION;
    }
    if (bd > 0) {
        int left = sx < wn->left + bd, right = sx >= wn->right - bd;
        int top = sy < wn->top + bd, bot = sy >= wn->bottom - bd;
        if (top && left) return HTTOPLEFT;
        if (top && right) return HTTOPRIGHT;
        if (bot && left) return HTBOTTOMLEFT;
        if (bot && right) return HTBOTTOMRIGHT;
        if (left) return HTLEFT;
        if (right) return HTRIGHT;
        if (top) return HTTOP;
        if (bot) return HTBOTTOM;
    }
    return HTCLIENT;
}

u32 w32k_enum_desktop_windows(u64 desktop, u64 *out, u32 cap)
{
    u32 i, di, n = 0;
    if (!w32k_desk_idx(desktop, &di) || !g_w32k_desk[di].in_use) return 0;
    for (i = 0; i < W32K_WIN_MAX; i++) {
        if (g_w32k_win[i].in_use && g_w32k_win[i].desktop_idx == di) {
            if (out && n < cap) out[n] = w32k_hwnd_handle(i);
            n++;
        }
    }
    return n;
}

/* Top-level windows of a desktop in Z-order, bottom-most first (topmost last),
 * which is the blit order used by win32k_display_composite(). */
static int w32k_w32k_z_cmp(const w32k_window_t *a, const w32k_window_t *b)
{
    int at = (a->exstyle & WS_EX_TOPMOST) ? 1 : 0;
    int bt = (b->exstyle & WS_EX_TOPMOST) ? 1 : 0;
    if (at != bt) return at - bt;
    if (a->z < b->z) return -1;
    if (a->z > b->z) return 1;
    return 0;
}

u32 w32k_enum_top_windows_z(u64 desktop, u64 *out, u32 cap, int visible_only)
{
    u32 i, di, n = 0, k;
    u64 tmp[W32K_WIN_MAX];
    if (!w32k_desk_idx(desktop, &di) || !g_w32k_desk[di].in_use) return 0;
    for (i = 0; i < W32K_WIN_MAX && n < W32K_WIN_MAX; i++) {
        w32k_window_t *wn = &g_w32k_win[i];
        if (!wn->in_use || wn->desktop_idx != di) continue;
        if (wn->style & WS_CHILD) continue;
        if (wn->parent) continue;
        if (visible_only && (!wn->visible || wn->minimized)) continue;
        tmp[n++] = w32k_hwnd_handle(i);
    }
    for (k = 1; k < n; k++) {
        u64 key = tmp[k];
        u32 ki;
        int j = (int)k - 1;
        w32k_win_idx(key, &ki);
        while (j >= 0) {
            u32 ji;
            w32k_win_idx(tmp[j], &ji);
            if (w32k_w32k_z_cmp(&g_w32k_win[ki], &g_w32k_win[ji]) >= 0) break;
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = key;
    }
    for (k = 0; k < n && k < cap; k++) if (out) out[k] = tmp[k];
    return n;
}

u32 w32k_enum_children(u64 parent, u64 *out, u32 cap)
{
    u32 i, n = 0;
    w32k_window_t *pw = w32k_win_ptr(parent);
    if (!pw) return 0;
    for (i = 0; i < W32K_WIN_MAX; i++) {
        w32k_window_t *wn = &g_w32k_win[i];
        if (!wn->in_use || wn->parent != parent) continue;
        if (out && n < cap) out[n] = w32k_hwnd_handle(i);
        n++;
    }
    return n;
}

static u64 w32k_child_at(u64 parent, i32 x, i32 y, int *ht)
{
    u64 kids[W32K_WIN_MAX];
    u32 n, i, j;
    n = w32k_enum_children(parent, kids, W32K_WIN_MAX);
    for (i = 0; i < n; i++) {
        for (j = i + 1; j < n; j++) {
            if (w32k_window_get_z(kids[j]) > w32k_window_get_z(kids[i])) {
                u64 t = kids[i]; kids[i] = kids[j]; kids[j] = t;
            }
        }
    }
    for (i = 0; i < n; i++) {
        w32k_window_t *wn = w32k_win_ptr(kids[i]);
        if (!wn || !wn->visible || wn->minimized) continue;
        if (x < wn->left || x >= wn->right || y < wn->top || y >= wn->bottom) continue;
        {
            u64 deeper = w32k_child_at(kids[i], x, y, ht);
            if (deeper) return deeper;
        }
        if (ht) *ht = HTCLIENT;
        return kids[i];
    }
    return 0;
}

/* Topmost visible window (and child) under a screen point on the current desktop. */
u64 w32k_window_at_point(i32 x, i32 y, int *ht_out)
{
    u64 tops[W32K_WIN_MAX];
    u32 n, i;
    int ht = HTNOWHERE;
    w32k_core_init();
    if (!g_w32k_cur_desktop_valid) return 0;
    n = w32k_enum_top_windows_z(w32k_current_desktop(), tops, W32K_WIN_MAX, 1);
    for (i = n; i > 0; i--) {
        w32k_window_t *wn = w32k_win_ptr(tops[i - 1]);
        u64 child;
        if (!wn) continue;
        if (x < wn->left || x >= wn->right || y < wn->top || y >= wn->bottom) continue;
        child = w32k_child_at(tops[i - 1], x, y, &ht);
        if (child) {
            if (ht_out) *ht_out = HTCLIENT;
            return child;
        }
        ht = w32k_window_hit_test(tops[i - 1], x, y);
        if (ht_out) *ht_out = ht;
        return tops[i - 1];
    }
    if (ht_out) *ht_out = HTNOWHERE;
    return 0;
}

u64 w32k_child_window_from_point_ex(u64 parent, i32 x, i32 y, u32 flags)
{
    w32k_window_t *pw = w32k_win_ptr(parent);
    u64 kids[W32K_WIN_MAX];
    i32 cl, ct, cr, cb, sx, sy;
    u32 n, i, best_idx = 0;
    int best = -1;
    if (!pw) return 0;
    if (!w32k_window_client_rect(parent, &cl, &ct, &cr, &cb)) return 0;
    sx = cl + x; sy = ct + y;
    n = w32k_enum_children(parent, kids, W32K_WIN_MAX);
    for (i = 0; i < n; i++) {
        w32k_window_t *wn = w32k_win_ptr(kids[i]);
        if (!wn || !wn->in_use) continue;
        if ((flags & 0x1u) && !wn->visible) continue;          /* CWP_SKIPINVISIBLE */
        if ((flags & 0x2u) && !wn->enabled) continue;          /* CWP_SKIPDISABLED */
        if (wn->minimized) continue;
        if (sx < wn->left || sx >= wn->right || sy < wn->top || sy >= wn->bottom) continue;
        if ((int)wn->z > best) { best = (int)wn->z; best_idx = i; }
    }
    if (best < 0) return 0;
    return kids[best_idx];
}

int w32k_window_any_dirty(void)
{
    u32 i;
    for (i = 0; i < W32K_WIN_MAX; i++)
        if (g_w32k_win[i].in_use && g_w32k_win[i].dirty) return 1;
    return 0;
}

int w32k_window_set_enabled(u64 hwnd, int enable)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    wn->enabled = enable ? 1 : 0;
    if (enable) wn->style &= ~WS_DISABLED;
    else wn->style |= WS_DISABLED;
    return 1;
}

int w32k_destroy_window(u64 hwnd)
{
    u32 i;
    if (!w32k_win_idx(hwnd, &i) || !g_w32k_win[i].in_use) return 0;
    memset(&g_w32k_win[i], 0, sizeof(g_w32k_win[i]));
    return 1;
}


/* ---------------- round30 window/desktop extensions ---------------- */
int w32k_window_get_state_flags(u64 hwnd, u32 *flags)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn || !flags) return 0;
    *flags = (wn->visible ? W32K_STATE_VISIBLE : 0) |
             (wn->minimized ? W32K_STATE_MINIMIZED : 0) |
             (wn->maximized ? W32K_STATE_MAXIMIZED : 0) |
             (wn->enabled ? W32K_STATE_ENABLED : 0);
    return 1;
}

int w32k_window_set_region(u64 hwnd, u64 hrgn)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    wn->region = hrgn;
    wn->dirty = 1;
    return 1;
}

int w32k_window_get_region(u64 hwnd, u64 *hrgn)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (hrgn) *hrgn = wn->region;
    return 1;
}

int w32k_window_set_layered(u64 hwnd, u32 flags, u32 color, u32 alpha)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    wn->layered_flags = flags & 3u;
    wn->layered_color = color & 0x00ffffffu;
    wn->layered_alpha = alpha > 255u ? 255u : alpha;
    wn->dirty = 1;
    return 1;
}

int w32k_window_get_layered(u64 hwnd, u32 *flags, u32 *color, u32 *alpha)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (flags) *flags = wn->layered_flags;
    if (color) *color = wn->layered_color;
    if (alpha) *alpha = wn->layered_alpha;
    return 1;
}

int w32k_window_set_display_affinity(u64 hwnd, u32 affinity)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    /* Win10 22H2 accepts WDA_NONE(0), WDA_MONITOR(1), WDA_EXCLUDEFROMCAPTURE(0x11). */
    if (affinity != 0u && affinity != 1u && affinity != 0x11u) return 0;
    wn->display_affinity = affinity;
    return 1;
}

int w32k_window_get_display_affinity(u64 hwnd, u32 *affinity)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    if (!wn) return 0;
    if (affinity) *affinity = wn->display_affinity;
    return 1;
}

static int w32k_sibling_index_of(u64 hwnd, u64 *list, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) if (list[i] == hwnd) return (int)i;
    return -1;
}

/* GW_HWNDFIRST..GW_ENABLEDPOPUP (WinUser.h values 0..6); sibling order is
 * bottom-to-top by Z for top-level windows and creation/Z order for children. */
u64 w32k_window_related(u64 hwnd, u32 cmd)
{
    w32k_window_t *wn = w32k_win_ptr(hwnd);
    u64 list[W32K_WIN_MAX];
    u32 n = 0, i;
    int idx;
    if (!wn) return 0;
    if (cmd == 4u) return wn->parent;           /* GW_OWNER */
    if (cmd == 5u) {                            /* GW_CHILD */
        u64 kids[W32K_WIN_MAX];
        u32 k = w32k_enum_children(hwnd, kids, W32K_WIN_MAX);
        return k ? kids[0] : 0;
    }
    if (cmd == 6u) {                            /* GW_ENABLEDPOPUP */
        if (wn->enabled) return hwnd;
        return 0;
    }
    if (cmd > 3u) return 0;
    if (wn->style & WS_CHILD) {
        n = w32k_enum_children(wn->parent ? wn->parent : 0, list, W32K_WIN_MAX);
    } else if (g_w32k_cur_desktop_valid) {
        n = w32k_enum_top_windows_z(w32k_current_desktop(), list, W32K_WIN_MAX, 0);
    } else {
        n = 0;
    }
    idx = w32k_sibling_index_of(hwnd, list, n);
    if (idx < 0) return 0;
    switch (cmd) {
    case 0: return list[0];                      /* GW_HWNDFIRST (bottom-most) */
    case 1: return list[n - 1];                  /* GW_HWNDLAST (top-most) */
    case 2: return (idx + 1 < (int)n) ? list[idx + 1] : 0; /* GW_HWNDNEXT */
    case 3: return (idx > 0) ? list[idx - 1] : 0;          /* GW_HWNDPREV */
    default: return 0;
    }
}

int w32k_window_is_child_of(u64 parent, u64 hwnd)
{
    u32 depth = 0;
    while (hwnd && depth++ < 32) {
        w32k_window_t *wn = w32k_win_ptr(hwnd);
        if (!wn) return 0;
        if (wn->parent == parent) return 1;
        hwnd = wn->parent;
    }
    return 0;
}

u32 w32k_window_count(void)
{
    u32 i, n = 0;
    for (i = 0; i < W32K_WIN_MAX; i++) if (g_w32k_win[i].in_use) n++;
    return n;
}

int w32k_object_query(u64 h, char *name_out, u32 cap, u32 *type_out)
{
    u32 i;
    w32k_core_init();
    if (w32k_ws_idx(h, &i) && g_w32k_ws[i].in_use) {
        if (type_out) *type_out = 1; /* UserObject type: window station */
        if (name_out && cap) {
            u32 k = 0;
            while (k + 1 < cap && g_w32k_ws[i].name[k]) { name_out[k] = g_w32k_ws[i].name[k]; k++; }
            name_out[k] = 0;
        }
        return 1;
    }
    if (w32k_desk_idx(h, &i) && g_w32k_desk[i].in_use) {
        if (type_out) *type_out = 2; /* desktop */
        if (name_out && cap) {
            u32 k = 0;
            while (k + 1 < cap && g_w32k_desk[i].name[k]) { name_out[k] = g_w32k_desk[i].name[k]; k++; }
            name_out[k] = 0;
        }
        return 1;
    }
    return 0;
}

int w32k_close_desktop(u64 desktop)
{
    u32 di, i;
    w32k_core_init();
    if (!w32k_desk_idx(desktop, &di) || !g_w32k_desk[di].in_use) return 0;
    if (g_w32k_cur_desktop_valid && g_w32k_cur_desktop_idx == di) return 0;
    for (i = 0; i < W32K_WIN_MAX; i++)
        if (g_w32k_win[i].in_use && g_w32k_win[i].desktop_idx == di)
            memset(&g_w32k_win[i], 0, sizeof(g_w32k_win[i]));
    for (i = 0; i < 8; i++)
        if (g_w32k_thread_desk[i] == desktop) g_w32k_thread_desk[i] = 0;
    memset(&g_w32k_desk[di], 0, sizeof(g_w32k_desk[di]));
    return 1;
}

int w32k_close_winsta(u64 winsta)
{
    u32 wi, i;
    w32k_core_init();
    if (!w32k_ws_idx(winsta, &wi) || !g_w32k_ws[wi].in_use) return 0;
    if (w32k_current_winsta() == winsta) return 0;
    for (i = 0; i < W32K_DESK_MAX; i++)
        if (g_w32k_desk[i].in_use && g_w32k_desk[i].winsta_idx == wi)
            return 0; /* caller closes desktops first */
    memset(&g_w32k_ws[wi], 0, sizeof(g_w32k_ws[wi]));
    return 1;
}

int win32k_core_selftest(void)
{
    u64 ws, desk, top, child, popup;
    const char *cls = 0, *title = 0;
    u64 parent = 0, hwnds[8];
    u32 style = 0, n, vis = 0, mini = 0, maxi = 0;
    i32 l, t, r, b, cx, cy;
    int ht = 0;
    int ok = 1;
    u64 hit;

    w32k_core_init();
    ws = w32k_create_winsta("WinSta0");
    if (!ws) ok = 0;
    desk = w32k_create_desktop(ws, "Default");
    if (!desk) ok = 0;
    top = w32k_create_window(desk, 0, "Chrome_WidgetWin_1", "NT10 Browser Shell",
                             WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                             20, 30, 1280, 720);
    child = w32k_create_window(desk, top, "Chrome_RenderWidgetHostHWND", "content",
                               WS_CHILD | WS_VISIBLE, 24, 58, 1264, 660);
    if (!top || !child) ok = 0;
    if (!w32k_set_window_title(top, "NT10 Edge Shell")) ok = 0;
    if (!w32k_window_info(top, &cls, &title, &parent, &style)) ok = 0;
    if (!w32k_streq(cls, "Chrome_WidgetWin_1") || !w32k_streq(title, "NT10 Edge Shell")) ok = 0;
    if (style != (WS_OVERLAPPEDWINDOW | WS_VISIBLE)) ok = 0;
    if (!w32k_window_info(child, 0, 0, &parent, 0) || parent != top) ok = 0;
    n = w32k_enum_desktop_windows(desk, hwnds, 4);
    if (n != 2 || hwnds[0] != top || hwnds[1] != child) ok = 0;

    /* client metrics: Win10 1px visible frame + 31px caption on the overlapped top level */
    if (!w32k_window_client_rect(top, &l, &t, &r, &b) ||
        l != 21 || t != 61 || r != 1299 || b != 749) ok = 0;
    if (!w32k_window_screen_to_client(top, 30, 70, &cx, &cy) || cx != 9 || cy != 9) ok = 0;

    /* show state machine: hide/show/minimize/restore/maximize */
    if (w32k_window_show(top, SW_SHOW) != 1) ok = 0;
    if (!w32k_window_get_visible(top, &vis, &mini, &maxi) || !vis || mini || maxi) ok = 0;
    if (w32k_window_show(top, SW_MINIMIZE) != 1) ok = 0;
    if (!w32k_window_get_visible(top, &vis, &mini, &maxi) || !vis || !mini) ok = 0;
    if (w32k_window_show(top, SW_RESTORE) != 1) ok = 0;
    if (!w32k_window_get_visible(top, &vis, &mini, &maxi) || mini || maxi) ok = 0;
    if (w32k_window_show(top, SW_SHOWMAXIMIZED) != 1) ok = 0;
    if (!w32k_window_get_rect(top, &l, &t, &r, &b) || l != 0 || t != 0 || r != 1280 || b != 680) ok = 0;
    if (w32k_window_show(top, SW_RESTORE) != 1) ok = 0;
    if (!w32k_window_get_rect(top, &l, &t, &r, &b) || l != 20 || t != 30 || r != 1300 || b != 750) ok = 0;

    /* hit-test: Win10 46px caption buttons (right=1300, 1px border) */
    if (w32k_window_hit_test(top, 1300 - 1 - 23, 30 + 15) != HTCLOSE) ok = 0;
    if (w32k_window_hit_test(top, 1300 - 1 - 46 - 23, 30 + 15) != HTMAXBUTTON) ok = 0;
    if (w32k_window_hit_test(top, 1300 - 1 - 92 - 23, 30 + 15) != HTMINBUTTON) ok = 0;
    if (w32k_window_hit_test(top, 600, 30 + 15) != HTCAPTION) ok = 0;
    if (w32k_window_hit_test(top, 600, 300) != HTCLIENT) ok = 0;
    hit = w32k_window_at_point(600, 300, &ht);
    if (hit != child || ht != HTCLIENT) ok = 0;
    hit = w32k_window_at_point(600, 40, &ht);
    if (hit != top || ht != HTCAPTION) ok = 0;

    /* Z-order: topmost popup above, then newly shown window above older */
    w32k_window_show(top, SW_SHOW);
    popup = w32k_create_window_ex(desk, 0, "Shell_TrayWnd", "Taskbar",
                                  WS_POPUP | WS_VISIBLE, WS_EX_TOPMOST, 0, 680, 1280, 40, 0, 0);
    if (!popup) ok = 0;
    w32k_window_show(popup, SW_SHOW);
    n = w32k_enum_top_windows_z(desk, hwnds, 8, 0);
    if (n < 2 || hwnds[n - 1] != popup) ok = 0;
    /* switching desktops selects a disjoint desktop */
    {
        u64 desk2 = w32k_create_desktop(ws, "NT10Second");
        u64 oldd;
        if (!desk2) ok = 0;
        oldd = w32k_switch_desktop(desk2);
        if (oldd != desk) ok = 0;
        if (w32k_enum_desktop_windows(desk2, 0, 0) != 0) ok = 0;
        if (w32k_window_at_point(600, 300, &ht) != 0) ok = 0;
        if (w32k_switch_desktop(desk) != desk2) ok = 0;
    }

    if (!w32k_destroy_window(child) || !w32k_destroy_window(top) || !w32k_destroy_window(popup)) ok = 0;
    if (w32k_enum_desktop_windows(desk, 0, 0) != 0) ok = 0;

    kprintf("[win32k-core] winsta/desktop/window + client metrics + show/Z-order + NC hit-test : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
