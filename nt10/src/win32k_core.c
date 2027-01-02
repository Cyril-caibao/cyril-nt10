/* win32k_core.c — NT10 Win32k kernel-side core object layer (round 17).
 * Semantic reference: ReactOS win32ss/user/ntuser/{winsta,desktop,window}.c.
 * Provides session/window-station/desktop/window handle tables and basic
 * object lifecycle only.  It is NOT GDI/USER/explorer: no message loop,
 * no DC/surface, no input/display driver, no syscall exposure yet.
 * Kept self-contained so future Win32k port work can attach to real handles.
 */
#include "nt10.h"
#include "compat_abi.h"

#define W32K_WS_MAX      8
#define W32K_DESK_MAX    16
#define W32K_WIN_MAX     64
#define W32K_WS_BASE     0x00010100ULL
#define W32K_DESK_BASE   0x00020100ULL
#define W32K_HWND_BASE   0x00030100ULL
#define W32K_HANDLE_STEP 4ULL

#define W32K_WSF_VISIBLE 0x0001
#define W32K_WS_OVERLAPPEDWINDOW 0x00CF0000U
#define W32K_WS_CHILD 0x40000000U
#define W32K_WS_VISIBLE 0x10000000U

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
    char cls[64];
    char title[128];
} w32k_window_t;

static w32k_winsta_t g_w32k_ws[W32K_WS_MAX];
static w32k_desktop_t g_w32k_desk[W32K_DESK_MAX];
static w32k_window_t g_w32k_win[W32K_WIN_MAX];
static u32 g_w32k_next_id = 1;
static u32 g_w32k_inited;

static void w32k_copy(char *d, const char *s, u32 cap)
{
    u32 i = 0;
    if (!d || !cap) return;
    if (s) while (s[i] && i + 1 < cap) { d[i] = s[i]; i++; }
    d[i] = 0;
}
static int w32k_streq(const char *a, const char *b)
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
static int w32k_win_idx(u64 h, u32 *idx)
{
    u64 d;
    if (h < W32K_HWND_BASE) return 0;
    d = h - W32K_HWND_BASE;
    if (d % W32K_HANDLE_STEP || d / W32K_HANDLE_STEP >= W32K_WIN_MAX) return 0;
    *idx = (u32)(d / W32K_HANDLE_STEP); return 1;
}

void w32k_core_init(void)
{
    if (g_w32k_inited) return;
    memset(g_w32k_ws, 0, sizeof(g_w32k_ws));
    memset(g_w32k_desk, 0, sizeof(g_w32k_desk));
    memset(g_w32k_win, 0, sizeof(g_w32k_win));
    g_w32k_next_id = 1;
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
            return w32k_desk_handle(i);
        }
    }
    return 0;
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
            wn->in_use = 1; wn->id = g_w32k_next_id++; wn->desktop_idx = di;
            wn->parent = parent; wn->style = style; wn->exstyle = 0;
            wn->left = x; wn->top = y; wn->right = x + w; wn->bottom = y + h;
            w32k_copy(wn->cls, cls, sizeof(wn->cls));
            w32k_copy(wn->title, title, sizeof(wn->title));
            return w32k_hwnd_handle(i);
        }
    }
    return 0;
}

int w32k_set_window_title(u64 hwnd, const char *title)
{
    u32 i;
    if (!w32k_win_idx(hwnd, &i) || !g_w32k_win[i].in_use) return 0;
    w32k_copy(g_w32k_win[i].title, title, sizeof(g_w32k_win[i].title));
    return 1;
}

int w32k_window_info(u64 hwnd, const char **cls, const char **title, u64 *parent, u32 *style)
{
    u32 i;
    if (!w32k_win_idx(hwnd, &i) || !g_w32k_win[i].in_use) return 0;
    if (cls) *cls = g_w32k_win[i].cls;
    if (title) *title = g_w32k_win[i].title;
    if (parent) *parent = g_w32k_win[i].parent;
    if (style) *style = g_w32k_win[i].style;
    return 1;
}

int w32k_window_rect(u64 hwnd, i32 *left, i32 *top, i32 *right, i32 *bottom)
{
    u32 i;
    if (!w32k_win_idx(hwnd, &i) || !g_w32k_win[i].in_use) return 0;
    if (left) *left = g_w32k_win[i].left;
    if (top) *top = g_w32k_win[i].top;
    if (right) *right = g_w32k_win[i].right;
    if (bottom) *bottom = g_w32k_win[i].bottom;
    return 1;
}

int w32k_set_window_rect(u64 hwnd, i32 left, i32 top, i32 right, i32 bottom)
{
    u32 i;
    if (!w32k_win_idx(hwnd, &i) || !g_w32k_win[i].in_use) return 0;
    if (right < left) right = left;
    if (bottom < top) bottom = top;
    g_w32k_win[i].left = left;
    g_w32k_win[i].top = top;
    g_w32k_win[i].right = right;
    g_w32k_win[i].bottom = bottom;
    return 1;
}

int w32k_destroy_window(u64 hwnd)
{
    u32 i;
    if (!w32k_win_idx(hwnd, &i) || !g_w32k_win[i].in_use) return 0;
    g_w32k_win[i].in_use = 0;
    g_w32k_win[i].id = 0;
    return 1;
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

int win32k_core_selftest(void)
{
    u64 ws, desk, top, child;
    const char *cls = 0, *title = 0;
    u64 parent = 0, hwnds[4];
    u32 style = 0, n;
    int ok = 1;

    w32k_core_init();
    ws = w32k_create_winsta("WinSta0");
    if (!ws) ok = 0;
    desk = w32k_create_desktop(ws, "Default");
    if (!desk) ok = 0;
    top = w32k_create_window(desk, 0, "Chrome_WidgetWin_1", "NT10 Browser Shell",
                             W32K_WS_OVERLAPPEDWINDOW | W32K_WS_VISIBLE,
                             20, 30, 1280, 720);
    child = w32k_create_window(desk, top, "Chrome_RenderWidgetHostHWND", "content",
                               W32K_WS_CHILD | W32K_WS_VISIBLE, 0, 0, 1264, 660);
    if (!top || !child) ok = 0;
    if (!w32k_set_window_title(top, "NT10 Edge Shell")) ok = 0;
    if (!w32k_window_info(top, &cls, &title, &parent, &style)) ok = 0;
    if (!w32k_streq(cls, "Chrome_WidgetWin_1") || !w32k_streq(title, "NT10 Edge Shell")) ok = 0;
    if (style != (W32K_WS_OVERLAPPEDWINDOW | W32K_WS_VISIBLE)) ok = 0;
    if (!w32k_window_info(child, 0, 0, &parent, 0) || parent != top) ok = 0;
    n = w32k_enum_desktop_windows(desk, hwnds, 4);
    if (n != 2 || hwnds[0] != top || hwnds[1] != child) ok = 0;
    if (!w32k_destroy_window(child) || !w32k_destroy_window(top)) ok = 0;
    if (w32k_enum_desktop_windows(desk, 0, 0) != 0) ok = 0;

    kprintf("[win32k-core] session/winsta/desktop/window object table (Chrome_WidgetWin_1 top+child) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
