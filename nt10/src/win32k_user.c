/* win32k_user.c — NT10 Win32k USER message/class/timer core (round 22).
 * Semantic reference: ReactOS win32ss/user/ntuser/{message.c,queue.c,
 * class.c,timer.c}.  Keeps NT10's self-contained kernel object layer:
 * window classes with WndProc dispatch, posted message queue, SendMessage,
 * Get/Peek/DispatchMessage, PostQuitMessage and window timers.  This is the
 * kernel-side USER core; user-mode user32/explorer and input queues still
 * attach on top through the functions below.
 */
#include "nt10.h"
#include "compat_abi.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

#define W32K_CLASS_MAX   32
#define W32K_MSG_MAX     128
#define W32K_TIMER_MAX   32

#define WM_NULL          0x0000
#define WM_CREATE        0x0001
#define WM_DESTROY       0x0002
#define WM_SIZE          0x0005
#define WM_SETFOCUS      0x0007
#define WM_PAINT         0x000F
#define WM_CLOSE         0x0010
#define WM_QUIT          0x0012
#define WM_ERASEBKGND    0x0014
#define WM_SETTEXT       0x000C
#define WM_GETTEXT       0x000D
#define WM_GETTEXTLENGTH 0x000E
#define WM_KEYDOWN       0x0100
#define WM_KEYUP         0x0101
#define WM_CHAR          0x0102
#define WM_TIMER         0x0113
#define WM_MOUSEMOVE     0x0200
#define WM_LBUTTONDOWN   0x0201
#define WM_LBUTTONUP     0x0202
#define WM_USER          0x0400
#define WM_NCDESTROY     0x0082

#define W32K_PM_REMOVE    0x0001
#define W32K_PM_NOYIELD   0x0002

typedef i64 (*w32k_wndproc_t)(u64 hwnd, u32 msg, u64 wparam, i64 lparam);

extern u64 w32k_create_winsta(const char *name);
extern u64 w32k_create_desktop(u64 winsta, const char *name);
extern u64 w32k_create_window(u64 desktop, u64 parent, const char *cls, const char *title, u32 style, i32 x, i32 y, i32 w, i32 h);
extern int w32k_set_window_title(u64 hwnd, const char *title);
extern int w32k_window_info(u64 hwnd, const char **cls, const char **title, u64 *parent, u32 *style);
extern int w32k_destroy_window(u64 hwnd);

typedef struct {
    u32 in_use;
    char name[64];
    w32k_wndproc_t proc;
} w32k_class_t;

typedef struct {
    u64 hwnd;
    u32 msg;
    u64 wparam;
    i64 lparam;
    u32 time;
    i32 x, y;
    u32 posted;
} w32k_msg_t;

typedef struct {
    u32 in_use;
    u64 hwnd;
    u32 id;
    u32 interval;
    u32 next_tick;
} w32k_timer_t;

static w32k_class_t g_class[W32K_CLASS_MAX];
static w32k_msg_t g_queue[W32K_MSG_MAX];
static u32 g_qcount;
static w32k_timer_t g_timer[W32K_TIMER_MAX];
static u32 g_tick_ms;
static u32 g_msg_seq;
static u32 g_quit_code;
static u32 g_user_inited;

static int wu_streq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

void w32k_user_init(void)
{
    if (g_user_inited) return;
    memset(g_class, 0, sizeof(g_class));
    memset(g_queue, 0, sizeof(g_queue));
    memset(g_timer, 0, sizeof(g_timer));
    g_qcount = 0;
    g_tick_ms = 0;
    g_msg_seq = 1;
    g_quit_code = 0;
    g_user_inited = 1;
}

/* ---------- window class registry (ntuser/class.c semantics) ---------- */
u32 w32k_register_class(const char *name, w32k_wndproc_t proc)
{
    u32 i;
    w32k_user_init();
    if (!name || !name[0] || !proc) return 0;
    for (i = 0; i < W32K_CLASS_MAX; i++) {
        if (g_class[i].in_use && wu_streq(g_class[i].name, name)) {
            g_class[i].proc = proc;
            return i + 1;
        }
    }
    for (i = 0; i < W32K_CLASS_MAX; i++) {
        if (!g_class[i].in_use) {
            u32 j = 0;
            g_class[i].in_use = 1;
            while (name[j] && j + 1 < sizeof(g_class[i].name)) {
                g_class[i].name[j] = name[j]; j++;
            }
            g_class[i].name[j] = 0;
            g_class[i].proc = proc;
            return i + 1;
        }
    }
    return 0;
}

int w32k_unregister_class(const char *name)
{
    u32 i;
    if (!name) return 0;
    for (i = 0; i < W32K_CLASS_MAX; i++) {
        if (g_class[i].in_use && wu_streq(g_class[i].name, name)) {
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
        if (g_class[i].in_use && wu_streq(g_class[i].name, cls))
            return g_class[i].proc;
    return NULL;
}

i64 w32k_def_window_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    const char *cls = NULL, *title = NULL;
    (void)cls;
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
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
        return 0;
    case WM_NCDESTROY:
    case WM_DESTROY:
    default:
        return 0;
    }
}

/* ---------- posted message queue (ntuser/message.c semantics) ---------- */
u32 w32k_get_tick_count(void) { return g_tick_ms; }
void w32k_advance_tick(u32 ms) { g_tick_ms += ms; }

static int w32k_valid_hwnd(u64 hwnd)
{
    return hwnd && w32k_window_info(hwnd, NULL, NULL, NULL, NULL);
}

int w32k_post_message(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    w32k_msg_t *m;
    w32k_user_init();
    if (hwnd && !w32k_valid_hwnd(hwnd)) return 0;
    if (g_qcount >= W32K_MSG_MAX) return 0;
    m = &g_queue[g_qcount++];
    m->hwnd = hwnd;
    m->msg = msg;
    m->wparam = wparam;
    m->lparam = lparam;
    m->time = g_tick_ms;
    m->x = (i32)(lparam & 0xffff);
    m->y = (i32)((lparam >> 16) & 0xffff);
    m->posted = 1;
    m->time = g_msg_seq++;
    return 1;
}

static int w32k_msg_match(const w32k_msg_t *m, u64 hwnd, u32 min, u32 max)
{
    if (hwnd && m->hwnd != hwnd) return 0;
    if (min || max) {
        if (m->msg < min || (max && m->msg > max)) return 0;
    }
    return 1;
}

int w32k_peek_message(u64 hwnd, u32 min, u32 max, w32k_msg_t *out, u32 flags)
{
    u32 i;
    w32k_user_init();
    for (i = 0; i < g_qcount; i++) {
        if (w32k_msg_match(&g_queue[i], hwnd, min, max)) {
            if (out) *out = g_queue[i];
            if (flags & W32K_PM_REMOVE) {
                if (i + 1 < g_qcount)
                    memmove(&g_queue[i], &g_queue[i + 1], (g_qcount - i - 1) * sizeof(w32k_msg_t));
                g_qcount--;
            }
            return 1;
        }
    }
    return 0;
}

int w32k_get_message(u64 hwnd, u32 min, u32 max, w32k_msg_t *out)
{
    return w32k_peek_message(hwnd, min, max, out, W32K_PM_REMOVE | W32K_PM_NOYIELD);
}

void w32k_post_quit_message(i32 exit_code)
{
    w32k_user_init();
    g_quit_code = (u32)exit_code;
    /* WM_QUIT has hwnd = 0 and wParam = exit code, as in USER. */
    if (g_qcount < W32K_MSG_MAX) {
        w32k_msg_t *m = &g_queue[g_qcount++];
        memset(m, 0, sizeof(*m));
        m->hwnd = 0;
        m->msg = WM_QUIT;
        m->wparam = (u64)(u32)exit_code;
        m->time = g_msg_seq++;
        m->posted = 1;
    }
}

u32 w32k_quit_code(void) { return g_quit_code; }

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

int w32k_send_message(u64 hwnd, u32 msg, u64 wparam, i64 lparam, i64 *result)
{
    const char *cls = NULL;
    w32k_wndproc_t proc;
    i64 r;
    w32k_user_init();
    if (!w32k_valid_hwnd(hwnd)) return 0;
    w32k_window_info(hwnd, &cls, NULL, NULL, NULL);
    proc = w32k_find_proc(cls);
    r = proc ? proc(hwnd, msg, wparam, lparam)
             : w32k_def_window_proc(hwnd, msg, wparam, lparam);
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
            if (w32k_post_message(g_timer[i].hwnd, WM_TIMER, g_timer[i].id, 0))
                posted++;
            g_timer[i].next_tick = g_tick_ms + g_timer[i].interval;
        }
    }
    return posted;
}

/* ---------------- kernel selftest ---------------- */
static u32 ut_create_cnt, ut_paint_cnt, ut_click_cnt, ut_destroy_cnt;
static u64 ut_last_wparam, ut_last_lparam;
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

    if (!w32k_send_message(top, WM_DESTROY, 0, 0, &r) || ut_destroy_cnt != 1) ok = 0;
    if (!w32k_send_message(top, WM_NCDESTROY, 0, 0, &r)) ok = 0;
    if (w32k_unregister_class("Chrome_WidgetWin_1") != 1) ok = 0;
    if (w32k_unregister_class("Chrome_RenderWidgetHostHWND") != 1) ok = 0;
    if (w32k_destroy_window(child) != 1 || w32k_destroy_window(top) != 1) ok = 0;

    /* queue capacity/error handling */
    n = 0;
    while (w32k_post_message(top, WM_NULL, 0, 0)) n++;  /* top destroyed -> must reject */
    if (n != 0) ok = 0;

    kprintf("[win32k-user] class/WndProc + post/get/peek/dispatch + SendMessage + timer + WM_QUIT : %s (fail=%d)\n",
            ok ? "PASS" : "FAIL", ok ? 0 : 1);
    return ok ? 0 : 1;
}
