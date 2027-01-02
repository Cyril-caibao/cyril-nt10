/* win32k_input.c — NT10 Win32k input routing (round 23).
 * Semantic reference: ReactOS win32ss/user/ntuser/{input.c,mouse.c,keyboard.c,
 * focus.c} and Win10 19045 win32u!NtUserSendInput/GetKeyState/
 * GetAsyncKeyState/SetCursorPos/SetCapture syscall map (REA).
 * Routes mouse moves/buttons through the Z-order hit-test in win32k_core.c:
 * client clicks activate the top-level window and focus the target, caption
 * buttons generate WM_SYSCOMMAND SC_CLOSE/SC_MINIMIZE/SC_MAXIMIZE (handled by
 * DefWindowProc-equivalent logic in this module), keyboard events go to the
 * focused window as WM_KEYDOWN/CHAR/KEYUP.  WS_EX_NOACTIVATE popups (taskbar,
 * start menu) receive clicks without stealing foreground/focus.
 */
#include "nt10.h"
#include "compat_abi.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

#define IN_VK_MAX 256
#define MK_LBUTTON 0x0001
#define MK_RBUTTON 0x0002
#define MK_MBUTTON 0x0010

#define WM_MOUSEMOVE   0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP   0x0202
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP   0x0205
#define WM_MBUTTONDOWN 0x0207
#define WM_MBUTTONUP   0x0208
#define WM_NCMOUSEMOVE 0x00A0
#define WM_NCLBUTTONDOWN 0x00A1
#define WM_NCLBUTTONUP   0x00A2
#define WM_KEYDOWN     0x0100
#define WM_KEYUP       0x0101
#define WM_CHAR        0x0102
#define WM_SYSKEYDOWN  0x0104
#define WM_SYSKEYUP    0x0105
#define WM_SYSCOMMAND  0x0112

#define SC_CLOSE    0xF060
#define SC_MAXIMIZE 0xF030
#define SC_MINIMIZE 0xF020

#define HTCLIENT 1

extern int w32k_window_info(u64 hwnd, const char **cls, const char **title, u64 *parent, u32 *style);
extern int w32k_window_get_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b);
extern int w32k_window_get_exstyle(u64 hwnd, u32 *exstyle);
extern int w32k_window_screen_to_client(u64 hwnd, i32 sx, i32 sy, i32 *cx, i32 *cy);
extern u64 w32k_window_at_point(i32 x, i32 y, int *ht_out);
extern int w32k_window_hit_test(u64 hwnd, i32 sx, i32 sy);
extern int w32k_window_show(u64 hwnd, int cmd);
extern int w32k_window_get_visible(u64 hwnd, u32 *visible, u32 *minimized, u32 *maximized);

extern int w32k_post_thread_message(u32 tid, u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern int w32k_post_message(u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern int w32k_user_send_message_sync(u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern int w32k_user_destroy_window(u64 hwnd);
extern int w32k_user_show_window(u64 hwnd, int cmd);
typedef i64 (*in_wndproc_t)(u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern u32 w32k_register_class(const char *name, in_wndproc_t proc);
extern int w32k_unregister_class(const char *name);
extern u64 w32k_create_winsta(const char *name);
extern u64 w32k_create_desktop(u64 winsta, const char *name);
extern u64 w32k_switch_desktop(u64 desktop);
extern u64 w32k_create_window_ex(u64 desktop, u64 parent, const char *cls, const char *title,
                                 u32 style, u32 exstyle, i32 x, i32 y, i32 w, i32 h,
                                 u32 thread_id, u32 pid);
extern u32 w32k_get_current_tid(void);
extern u64 w32k_set_foreground_window(u64 hwnd);
extern u64 w32k_get_foreground_window(void);
extern int w32k_set_focus(u64 hwnd);
extern u64 w32k_get_focus(void);
extern int w32k_set_active_window(u64 hwnd);
extern u32 w32k_window_thread(u64 hwnd);

static i32 g_mx, g_my;
static u32 g_btn_l, g_btn_r, g_btn_m;
static u8 g_key_down[IN_VK_MAX];
static u8 g_async_pressed[IN_VK_MAX];
static u8 g_async_down[IN_VK_MAX];
static u64 g_capture;
static u64 g_press_hwnd;
static int g_press_ht, g_press_btn;
static int g_show_count;   /* ShowCursor display counter: >= 0 means visible */
static int g_inited;
static u32 g_input_events;

void win32k_input_init(void)
{
    if (g_inited) return;
    g_mx = 640; g_my = 360;
    g_btn_l = g_btn_r = g_btn_m = 0;
    memset(g_key_down, 0, sizeof(g_key_down));
    memset(g_async_pressed, 0, sizeof(g_async_pressed));
    memset(g_async_down, 0, sizeof(g_async_down));
    g_capture = 0;
    g_press_hwnd = 0; g_press_ht = 0; g_press_btn = 0;
    g_show_count = 0;
    g_input_events = 0;
    g_inited = 1;
}

static int in_screen_w(void) { return 1280; }
static int in_screen_h(void) { return 720; }

static u64 in_top_level(u64 hwnd)
{
    u64 cur = hwnd, parent = 0;
    int depth = 0;
    while (cur && depth++ < 16) {
        if (!w32k_window_info(cur, NULL, NULL, &parent, NULL)) return cur;
        if (!parent) return cur;
        cur = parent;
    }
    return cur;
}

static int in_is_noactivate(u64 hwnd)
{
    u32 ex = 0;
    if (!w32k_window_get_exstyle(hwnd, &ex)) return 0;
    return (ex & 0x08000000u /* WS_EX_NOACTIVATE */) != 0;
}

static u64 in_make_lparam(i32 x, i32 y)
{
    u64 lx = (u64)(u32)(x & 0xffff);
    u64 ly = (u64)(u32)(y & 0xffff);
    return lx | (ly << 16);
}

static u64 in_btn_wparam(void)
{
    u64 wp = 0;
    if (g_btn_l) wp |= MK_LBUTTON;
    if (g_btn_r) wp |= MK_RBUTTON;
    if (g_btn_m) wp |= MK_MBUTTON;
    return wp;
}

static void in_post_client_msg(u64 hwnd, u32 msg, u64 wparam)
{
    i32 cx = 0, cy = 0;
    if (!w32k_window_screen_to_client(hwnd, g_mx, g_my, &cx, &cy)) return;
    w32k_post_message(hwnd, msg, wparam, (i64)in_make_lparam(cx, cy));
}

i32 win32k_input_cursor_x(void) { win32k_input_init(); return g_mx; }
i32 win32k_input_cursor_y(void) { win32k_input_init(); return g_my; }

/* NtUserShowCursor(bShow): display counter semantics documented for ShowCursor.
 * The cursor is visible while the counter is >= 0; ShowCursor(FALSE) decrements
 * and ShowCursor(TRUE) increments, returning the new counter value. */
int win32k_input_show_cursor(int bshow)
{
    win32k_input_init();
    if (bshow) {
        if (g_show_count < 0x7fff) g_show_count++;
    } else {
        if (g_show_count > -0x7fff) g_show_count--;
    }
    return g_show_count;
}

int win32k_input_cursor_visible(void)
{
    win32k_input_init();
    return g_show_count >= 0;
}

int win32k_input_show_count(void)
{
    return g_show_count;
}

int win32k_input_set_cursor_pos(i32 x, i32 y)
{
    win32k_input_init();
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= in_screen_w()) x = in_screen_w() - 1;
    if (y >= in_screen_h()) y = in_screen_h() - 1;
    g_mx = x; g_my = y;
    return 1;
}

void win32k_input_mouse_move(i32 x, i32 y)
{
    u64 target;
    int ht = 0;
    win32k_input_init();
    win32k_input_set_cursor_pos(x, y);
    g_input_events++;
    if (g_capture) {
        in_post_client_msg(g_capture, WM_MOUSEMOVE, in_btn_wparam());
        return;
    }
    target = w32k_window_at_point(g_mx, g_my, &ht);
    if (!target) return;
    {
        u64 top = in_top_level(target);
        if (target == top && ht != HTCLIENT) {
            w32k_post_message(target, WM_NCMOUSEMOVE, (u64)ht, (i64)in_make_lparam(g_mx, g_my));
        } else {
            in_post_client_msg(target, WM_MOUSEMOVE, in_btn_wparam());
        }
    }
}

static void in_perform_nc_command(u64 top, int ht)
{
    u32 sc = 0;
    if (!top) return;
    if (ht == 20 /* HTCLOSE */) sc = SC_CLOSE;
    else if (ht == 8 /* HTMINBUTTON */) sc = SC_MINIMIZE;
    else if (ht == 9 /* HTMAXBUTTON */) sc = SC_MAXIMIZE;
    if (!sc) return;
    w32k_user_send_message_sync(top, WM_SYSCOMMAND, sc, 0);
    if (sc == SC_CLOSE) {
        w32k_user_destroy_window(top);
    } else if (sc == SC_MINIMIZE) {
        w32k_user_show_window(top, 6 /* SW_MINIMIZE */);
    } else if (sc == SC_MAXIMIZE) {
        w32k_window_show(top, 3 /* SW_SHOWMAXIMIZED */);
        w32k_post_message(top, 0x0005u /* WM_SIZE */, 0, 0);
    }
}

void win32k_input_mouse_button(int btn, int down)
{
    u64 target, top;
    int ht = 0;
    win32k_input_init();
    g_input_events++;
    if (btn == 0) g_btn_l = down ? 1 : 0;
    else if (btn == 1) g_btn_r = down ? 1 : 0;
    else g_btn_m = down ? 1 : 0;

    if (down) {
        if (g_capture) {
            target = g_capture;
            ht = HTCLIENT;
        } else {
            target = w32k_window_at_point(g_mx, g_my, &ht);
        }
        if (!target) return;
        top = in_top_level(target);
        if (btn == 0 && (!g_capture) && target == top && ht != HTCLIENT) {
            /* non-client caption/border press */
            if (!in_is_noactivate(top)) w32k_set_foreground_window(top);
            g_press_hwnd = top; g_press_ht = ht; g_press_btn = btn;
            w32k_post_message(top, WM_NCLBUTTONDOWN, (u64)ht, (i64)in_make_lparam(g_mx, g_my));
            return;
        }
        if (!in_is_noactivate(top)) {
            w32k_set_foreground_window(top);
            if (target != top || w32k_get_focus() != target)
                w32k_set_focus(target);
        }
        if (btn == 0) in_post_client_msg(target, WM_LBUTTONDOWN, in_btn_wparam());
        else if (btn == 1) in_post_client_msg(target, WM_RBUTTONDOWN, in_btn_wparam());
        else in_post_client_msg(target, WM_MBUTTONDOWN, in_btn_wparam());
        return;
    }

    /* button up */
    if (g_press_hwnd && btn == 0) {
        u64 t2 = w32k_window_at_point(g_mx, g_my, &ht);
        u64 top = in_top_level(t2);
        if (t2 == g_press_hwnd && ht == g_press_ht) {
            w32k_post_message(g_press_hwnd, WM_NCLBUTTONUP, (u64)ht, (i64)in_make_lparam(g_mx, g_my));
            {
                u64 ph = g_press_hwnd;
                int pht = g_press_ht;
                g_press_hwnd = 0; g_press_ht = 0;
                (void)top;
                in_perform_nc_command(ph, pht);
                return;
            }
        }
        g_press_hwnd = 0; g_press_ht = 0;
    }
    {
        u64 cap = g_capture;
        if (cap) {
            if (btn == 0) in_post_client_msg(cap, WM_LBUTTONUP, in_btn_wparam());
            else if (btn == 1) in_post_client_msg(cap, WM_RBUTTONUP, in_btn_wparam());
            else in_post_client_msg(cap, WM_MBUTTONUP, in_btn_wparam());
            if (btn == 0) g_capture = 0;
            return;
        }
        target = w32k_window_at_point(g_mx, g_my, &ht);
        if (!target) return;
        top = in_top_level(target);
        if (target == top && ht != HTCLIENT) {
            w32k_post_message(top, WM_NCLBUTTONUP, (u64)ht, (i64)in_make_lparam(g_mx, g_my));
            return;
        }
        if (btn == 0) in_post_client_msg(target, WM_LBUTTONUP, in_btn_wparam());
        else if (btn == 1) in_post_client_msg(target, WM_RBUTTONUP, in_btn_wparam());
        else in_post_client_msg(target, WM_MBUTTONUP, in_btn_wparam());
    }
}

void win32k_input_key_event(u32 vk, int down)
{
    win32k_input_init();
    if (vk >= IN_VK_MAX) return;
    g_input_events++;
    if (down) {
        int was_down = g_key_down[vk];
        g_key_down[vk] = 1;
        g_async_down[vk] = 1;
        if (!was_down) g_async_pressed[vk] = 1;
    } else {
        g_key_down[vk] = 0;
        g_async_down[vk] = 0;
    }
    {
        u64 focus = w32k_get_focus();
        u64 lp = 1 | ((u64)(vk & 0xff) << 16);
        if (!focus) return;
        if (down) {
            int alt = (g_key_down[0x12] != 0);
            w32k_post_message(focus, alt ? WM_SYSKEYDOWN : WM_KEYDOWN, vk, (i64)lp);
            {
                char ch = 0;
                if (vk >= 0x41 && vk <= 0x5A) ch = (char)('a' + (vk - 0x41)); /* no shift tracking in default map */
                else if (vk >= 0x30 && vk <= 0x39) ch = (char)('0' + (vk - 0x30));
                else if (vk == 0x20) ch = ' ';
                else if (vk == 0x0D) ch = '\r';
                else if (vk == 0x08) ch = '\b';
                else if (vk == 0x09) ch = '\t';
                if (ch) w32k_post_message(focus, WM_CHAR, (u64)(u8)ch, (i64)lp);
            }
        } else {
            int alt = (g_key_down[0x12] != 0);
            w32k_post_message(focus, alt ? WM_SYSKEYUP : WM_KEYUP, vk, (i64)(lp | (1ULL << 30) | (1ULL << 31)));
        }
    }
}

i32 win32k_input_get_key_state(int vk)
{
    win32k_input_init();
    if (vk < 0 || vk >= IN_VK_MAX) return 0;
    return g_key_down[vk] ? (i32)0x8000 : 0;
}

i32 win32k_input_get_async_key_state(int vk)
{
    i32 r = 0;
    win32k_input_init();
    if (vk < 0 || vk >= IN_VK_MAX) return 0;
    if (g_async_down[vk]) r |= (i32)0x8000;
    if (g_async_pressed[vk]) { r |= 1; g_async_pressed[vk] = 0; }
    return r;
}

u64 win32k_input_get_capture(void) { win32k_input_init(); return g_capture; }
u64 win32k_input_set_capture(u64 hwnd)
{
    u64 old;
    win32k_input_init();
    old = g_capture;
    if (hwnd && !w32k_window_info(hwnd, NULL, NULL, NULL, NULL)) return old;
    g_capture = hwnd;
    return old;
}

int win32k_input_mouse_down(int btn)
{
    win32k_input_init();
    if (btn == 0) return (int)g_btn_l;
    if (btn == 1) return (int)g_btn_r;
    return (int)g_btn_m;
}

int win32k_input_inject_click(i32 x, i32 y)
{
    win32k_input_init();
    win32k_input_set_cursor_pos(x, y);
    win32k_input_mouse_move(x, y);
    win32k_input_mouse_button(0, 1);
    win32k_input_mouse_button(0, 0);
    return 1;
}

int win32k_input_inject_key(u32 vk, int with_down, int with_up)
{
    if (with_down) win32k_input_key_event(vk, 1);
    if (with_up) win32k_input_key_event(vk, 0);
    return 1;
}

u32 win32k_input_event_count(void) { win32k_input_init(); return g_input_events; }

/* ---------------- selftest ---------------- */
static u32 it_down, it_up, it_move, it_keydown, it_char, it_syscmd, it_ncdown;
static i64 it_last_lparam, it_last_char;
static i64 it_nc_lparam;

static i64 it_wndproc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)hwnd; (void)wparam;
    switch (msg) {
    case WM_LBUTTONDOWN: it_down++; it_last_lparam = lparam; return 0;
    case WM_LBUTTONUP: it_up++; it_last_lparam = lparam; return 0;
    case WM_MOUSEMOVE: it_move++; return 0;
    case WM_KEYDOWN: it_keydown++; return 0;
    case WM_CHAR: it_char++; it_last_char = (i64)wparam; return 0;
    case WM_SYSCOMMAND: it_syscmd++; return 0;
    case 0x00A1: /* WM_NCLBUTTONDOWN */ it_ncdown++; it_nc_lparam = lparam; return 0;
    default:
        return 0;
    }
}

static int it_drain(void)
{
    /* dispatch queued messages on the default thread (all test windows use tid 0) */
    extern int w32k_get_message(u64 hwnd, u32 min, u32 max, void *out);
    extern i64 w32k_dispatch_message(const void *msg);
    int n = 0;
    unsigned char buf[128];
    while (w32k_get_message(0, 0, 0, buf)) { w32k_dispatch_message(buf); n++; if (n > 1000) break; }
    return n;
}

int win32k_input_selftest(void)
{
    int ok = 1;
    u64 ws, desk, oldd, top, child, top2;

    win32k_input_init();
    if (!w32k_register_class("InputTestCls", it_wndproc)) ok = 0;
    if (!w32k_register_class("InputTestChild", it_wndproc)) ok = 0;
    ws = w32k_create_winsta("InputSta");
    desk = w32k_create_desktop(ws, "InputDesk");
    if (!ws || !desk) ok = 0;
    oldd = w32k_switch_desktop(desk);
    it_down = it_up = it_move = it_keydown = it_char = it_syscmd = it_ncdown = 0;

    top = w32k_create_window_ex(desk, 0, "InputTestCls", "Input Top", 0x00CF0000u | 0x10000000u,
                                0, 100, 100, 300, 200, 0, 1);
    child = w32k_create_window_ex(desk, top, "InputTestChild", "btn", 0x50000000u,
                                  0, 120, 130, 60, 30, 0, 1);
    w32k_window_show(top, 5);
    if (!top || !child) ok = 0;

    /* cursor positioning */
    win32k_input_set_cursor_pos(333, 222);
    if (win32k_input_cursor_x() != 333 || win32k_input_cursor_y() != 222) ok = 0;
    win32k_input_set_cursor_pos(9999, -5);
    if (win32k_input_cursor_x() != 1279 || win32k_input_cursor_y() != 0) ok = 0;

    /* click child button center: WM_LBUTTONDOWN/UP with child client coords, focus child */
    win32k_input_inject_click(150, 145);
    it_drain();
    if (it_down != 1 || it_up != 1) ok = 0;
    if ((it_last_lparam & 0xffff) != 30 || ((it_last_lparam >> 16) & 0xffff) != 15) ok = 0;
    if (w32k_get_focus() != child) ok = 0;
    if (w32k_get_foreground_window() != top) ok = 0;

    /* click caption: WM_NCLBUTTONDOWN received, window becomes foreground */
    win32k_input_inject_click(250, 112);
    it_drain();
    if (it_ncdown != 1) ok = 0;
    if (((it_nc_lparam >> 16) & 0xffff) != 112) ok = 0;
    if (it_syscmd != 0) ok = 0;

    /* mouse move over client: WM_MOUSEMOVE */
    win32k_input_mouse_move(260, 200);
    it_drain();
    if (it_move < 1) ok = 0;

    /* key events to focus: move focus to top, inject 'A' */
    w32k_set_focus(top);
    win32k_input_key_event(0x41, 1);
    if (win32k_input_get_key_state(0x41) == 0) ok = 0;
    if ((win32k_input_get_async_key_state(0x41) & 1) == 0) ok = 0;
    win32k_input_key_event(0x41, 0);
    it_drain();
    if (it_keydown != 1 || it_char != 1 || (i64)it_last_char != (i64)'a') ok = 0;
    if (win32k_input_get_async_key_state(0x41) & 0x8000) ok = 0;

    /* capture routes mouse moves to captured window even outside its rect */
    if (win32k_input_set_capture(child) != 0 || win32k_input_get_capture() != child) ok = 0;
    it_move = 0;
    win32k_input_mouse_move(900, 600);
    it_drain();
    if (it_move != 1) ok = 0;
    win32k_input_mouse_button(0, 1);
    win32k_input_mouse_button(0, 0);
    it_drain();
    if (win32k_input_get_capture() != 0) ok = 0;
    if (it_up < 1) ok = 0;

    /* close button click on caption destroys the window */
    {
        i32 l, t, r, b;
        w32k_window_get_rect(top, &l, &t, &r, &b); /* 100,100,400,300 */
        win32k_input_inject_click(r - 1 - 23, t + 15); /* Win10 46x30 close button center */
        it_drain();
        if (w32k_window_info(top, NULL, NULL, NULL, NULL)) ok = 0;
        if (w32k_window_info(child, NULL, NULL, NULL, NULL)) ok = 0;
    }

    /* minimize button click on a second window: minimized but still alive */
    top2 = w32k_create_window_ex(desk, 0, "InputTestCls", "Input Top 2", 0x00CF0000u | 0x10000000u,
                                 0, 200, 150, 320, 220, 0, 1);
    w32k_window_show(top2, 5);
    it_syscmd = 0;
    win32k_input_inject_click(200 + 320 - 1 - 92 - 23, 150 + 15); /* Win10 46px minimize button center */
    it_drain();
    {
        u32 vis = 0, mini = 0, maxi = 0;
        if (!w32k_window_get_visible(top2, &vis, &mini, &maxi) || !mini) ok = 0;
        if (it_syscmd < 1) ok = 0;
    }
    w32k_user_destroy_window(top2);

    if (oldd) w32k_switch_desktop(oldd);
    w32k_unregister_class("InputTestCls");
    w32k_unregister_class("InputTestChild");

    kprintf("[win32k-input] cursor/button routing + caption NC close/minimize + WM_SYSCOMMAND + focus key/char + capture : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
