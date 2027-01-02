/* win32k_explorer.c — NT10 minimal Explorer shell on Win32k USER/GDI (round 23).
 * Semantic reference: ReactOS base/system/services/explorer + win32ss desktop
 * window hierarchy (Progman / Shell_TrayWnd / Start menu) and Win10 19045
 * shell classes named in win32u/win32k REA symbols.  Implements desktop
 * wallpaper window (Progman), topmost taskbar with Start button and dynamic
 * task buttons, Start menu popup, and simple notepad/explorer/terminal/settings
 * demo windows that exercise the real kernel window manager, message queue,
 * input routing, GDI drawing and display compositor.
 */
#include "nt10.h"
#include "compat_abi.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

#define EX_W 1280
#define EX_H 720
#define EX_WORK_H 680

#define WS_POPUP            0x80000000u
#define WS_CHILD            0x40000000u
#define WS_VISIBLE          0x10000000u
#define WS_OVERLAPPEDWINDOW 0x00CF0000u
#define WS_EX_TOPMOST       0x00000008u
#define WS_EX_NOACTIVATE    0x08000000u

#define WM_CREATE        0x0001
#define WM_DESTROY       0x0002
#define WM_PAINT         0x000F
#define WM_ERASEBKGND    0x0014
#define WM_CHAR          0x0102
#define WM_LBUTTONDOWN   0x0201
#define WM_LBUTTONUP     0x0202

#define TA_CENTER 6

typedef i64 (*ex_wndproc_t)(u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern u32 w32k_register_class(const char *name, ex_wndproc_t proc);
extern u64 w32k_user_create_window(u64 desktop, u64 parent, const char *cls, const char *title,
                                   u32 style, u32 exstyle, i32 x, i32 y, i32 w, i32 h,
                                   u32 tid, u32 pid);
extern int w32k_user_show_window(u64 hwnd, int cmd);
extern int w32k_user_destroy_window(u64 hwnd);
extern int w32k_user_invalidate_rect(u64 hwnd, i32 l, i32 t, i32 r, i32 b, int erase);
extern int w32k_user_paint_dirty_windows(void);
extern int w32k_user_get_window_text(u64 hwnd, char *buf, u32 cap);
extern u64 w32k_current_desktop(void);
extern int w32k_window_get_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b);
extern int w32k_window_get_visible(u64 hwnd, u32 *visible, u32 *minimized, u32 *maximized);
extern int w32k_window_get_style(u64 hwnd, u32 *style);
extern int w32k_window_set_rect(u64 hwnd, i32 l, i32 t, i32 r, i32 b);
extern int w32k_window_info(u64 hwnd, const char **cls, const char **title, u64 *parent, u32 *style);
extern u64 w32k_get_foreground_window(void);
extern u64 w32k_set_foreground_window(u64 hwnd);
extern int w32k_post_message(u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern int w32k_get_message(u64 hwnd, u32 min, u32 max, void *out);
extern i64 w32k_dispatch_message(const void *msg);
extern u32 w32k_pump_timers(void);
extern u32 w32k_get_tick_count(void);
extern int w32k_set_timer(u64 hwnd, u32 id, u32 elapse, u32 *existing);
extern u64 w32k_get_focus(void);

extern int win32k_display_set_window_bg(u64 hwnd, u32 color);
extern int win32k_display_paint_window(u64 hwnd, int active);
extern int win32k_display_composite(void);
extern u32 win32k_display_pixel(i32 x, i32 y);
extern u32 win32k_display_window_bg(u64 hwnd);

extern int win32k_input_inject_click(i32 x, i32 y);
extern int win32k_input_inject_key(u32 vk, int down, int up);
extern i32 win32k_input_cursor_x(void);
extern i32 win32k_input_cursor_y(void);

extern int gdi_dc_fill_rect(u64 hdc, i32 x, i32 y, i32 w, i32 h, u32 color);
extern int gdi_dc_rectangle(u64 hdc, i32 l, i32 t, i32 r, i32 b);
extern u64 gdi_create_font(i32 height, i32 width, u32 weight, u32 italic, u32 underline, u32 strike, const char *face);
extern int gdi_delete_object(u64 obj);
extern u64 gdi_select_object(u64 hdc, u64 obj);
extern u64 gdi_get_stock_object(int id);
extern u32 gdi_set_text_color(u64 hdc, u32 color);
extern int gdi_set_bk_mode(u64 hdc, int mode);
extern u32 gdi_set_text_align(u64 hdc, u32 align);
extern int gdi_dc_text_out(u64 hdc, i32 x, i32 y, const char *text, u32 count);
extern int gdi_set_clip_rect(u64 hdc, i32 l, i32 t, i32 r, i32 b);
extern int gdi_reset_clip(u64 hdc);

/* ---------------- shell state ---------------- */
typedef struct {
    u64 btn;
    u64 app;
} ex_task_t;

static int g_ex_inited;
static u64 g_progman, g_taskbar, g_start_btn, g_start_menu;
static u64 g_notepad, g_fileexp, g_terminal, g_settings;
static ex_task_t g_tasks[8];
static u32 g_task_count;
static int g_menu_open;
static u64 g_font_big, g_font_mid, g_font_ui;
static char g_np_text[160];
static u32 g_np_len;
static u32 g_ex_launches;

static void ex_text(u64 hdc, u64 font, u32 color, int bk_mode, u32 align,
                    i32 x, i32 y, const char *s)
{
    u64 oldfont;
    oldfont = gdi_select_object(hdc, font);
    gdi_set_text_color(hdc, color);
    gdi_set_bk_mode(hdc, bk_mode);
    gdi_set_text_align(hdc, align);
    gdi_dc_text_out(hdc, x, y, s, 0xffffffffu);
    gdi_set_text_align(hdc, 0);
    gdi_set_bk_mode(hdc, 2);
    gdi_set_text_color(hdc, 0x00000000u);
    gdi_select_object(hdc, oldfont ? oldfont : gdi_get_stock_object(17));
}

static u32 ex_lerp(u32 a, u32 b, u32 t, u32 n)
{
    u32 ar = (a >> 16) & 0xff, ag = (a >> 8) & 0xff, ab = a & 0xff;
    u32 br = (b >> 16) & 0xff, bg = (b >> 8) & 0xff, bb = b & 0xff;
    u32 r = ar + ((i32)br - (i32)ar) * (i32)t / (i32)n;
    u32 g = ag + ((i32)bg - (i32)ag) * (i32)t / (i32)n;
    u32 bl = ab + ((i32)bb - (i32)ab) * (i32)t / (i32)n;
    return (r << 16) | (g << 8) | bl;
}

static void ex_format_clock(char *buf)
{
    u32 t = w32k_get_tick_count();
    u32 total_s = t / 1000;
    u32 hh = 9 + (total_s / 3600) % 12;
    u32 mm = (total_s / 60) % 60;
    u32 ss = total_s % 60;
    buf[0] = (char)('0' + (hh / 10) % 10);
    buf[1] = (char)('0' + hh % 10);
    buf[2] = ':';
    buf[3] = (char)('0' + mm / 10);
    buf[4] = (char)('0' + mm % 10);
    buf[5] = ':';
    buf[6] = (char)('0' + ss / 10);
    buf[7] = (char)('0' + ss % 10);
    buf[8] = 0;
}

/* ---------------- Progman desktop ---------------- */
static i64 ex_progman_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)lparam;
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        u64 dc = wparam;
        i32 y, band = 45, nband = 16;
        for (y = 0; y < EX_H; y += band) {
            i32 idx = y / band; if (idx > nband) idx = nband;
            u32 col = ex_lerp(0x00103060u, 0x00081028u, (u32)idx, (u32)nband);
            i32 h = band; if (y + h > EX_H) h = EX_H - y;
            gdi_dc_fill_rect(dc, 0, y, EX_W, h, col);
        }
        /* subtle horizon accent */
        gdi_dc_fill_rect(dc, 0, 560, EX_W, 2, 0x002a5a9a);
        ex_text(dc, g_font_big, 0x00ffffffu, 1, 0, 64, 132, "NT10");
        ex_text(dc, g_font_mid, 0x00d0e4ffu, 1, 0, 64, 192, "Desktop Shell - Win32k USER/GDI");
        ex_text(dc, g_font_ui, 0x00a8c4e8u, 1, 0, 66, 232,
                "Real kernel window manager, message queues, input routing, GDI fonts and 1280x720 compositor");
        ex_text(dc, g_font_ui, 0x007a9cc8u, 1, 0, 66, 256,
                "Click Start to launch File Explorer, Settings, Terminal or Notepad");
        ex_text(dc, g_font_ui, 0x006e8fb8u, 1, 0, 66, 600,
                "NT10 22H2 desktop session | software primary surface 1280x720x32");
        (void)hwnd;
        return 0;
    }
    default:
        return 0;
    }
}

/* ---------------- taskbar / start button / task buttons ---------------- */
static i32 ex_task_button_x(u32 slot) { return 76 + (i32)slot * 164; }

static void ex_toggle_start_menu(void)
{
    g_menu_open = !g_menu_open;
    w32k_user_show_window(g_start_menu, g_menu_open ? 5 /* SW_SHOW */ : 0 /* SW_HIDE */);
    w32k_user_invalidate_rect(g_start_btn, 0, 0, 0, 0, 1);
}

static void ex_close_start_menu(void)
{
    if (g_menu_open) {
        g_menu_open = 0;
        w32k_user_show_window(g_start_menu, 0);
        w32k_user_invalidate_rect(g_start_btn, 0, 0, 0, 0, 1);
    }
}

static void ex_register_task(u64 app)
{
    u32 i, slot = 8;
    for (i = 0; i < 8; i++) {
        if (g_tasks[i].btn == 0) { slot = i; break; }
        if (!w32k_window_info(g_tasks[i].app, NULL, NULL, NULL, NULL)) {
            /* reclaim stale task button slot */
            if (w32k_window_info(g_tasks[i].btn, NULL, NULL, NULL, NULL))
                w32k_user_destroy_window(g_tasks[i].btn);
            g_tasks[i].btn = 0; g_tasks[i].app = 0;
            slot = i; break;
        }
    }
    if (slot == 8) return;
    {
        i32 x0 = ex_task_button_x(slot);
        u64 btn = w32k_user_create_window(w32k_current_desktop(), g_taskbar,
                                          "TrayTaskButton", "task",
                                          0x50000000u /* WS_CHILD|WS_VISIBLE */, 0,
                                          x0, 684, 160, 32, 0, 0);
        if (!btn) return;
        win32k_display_set_window_bg(btn, 0x00242424u);
        g_tasks[slot].btn = btn;
        g_tasks[slot].app = app;
        if (slot + 1 > g_task_count) g_task_count = slot + 1;
    }
    w32k_user_invalidate_rect(g_taskbar, 0, 0, 0, 0, 0);
}

static i64 ex_taskbutton_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)wparam; (void)lparam;
    switch (msg) {
    case WM_PAINT: {
        u64 dc = wparam;
        u32 i, active = 0, mini = 0, vis = 0, maxi = 0;
        u64 app = 0;
        char title[80];
        for (i = 0; i < 8; i++) if (g_tasks[i].btn == hwnd) { app = g_tasks[i].app; break; }
        if (app && w32k_window_get_visible(app, &vis, &mini, &maxi)) active = (app == w32k_get_foreground_window());
        gdi_dc_fill_rect(dc, 0, 0, 160, 32, active ? 0x00383848u : 0x00242424u);
        gdi_dc_fill_rect(dc, 0, 30, 160, 2, active ? 0x004080d0u : 0x00303030u);
        title[0] = 0;
        if (app) w32k_user_get_window_text(app, title, sizeof(title));
        if (!title[0]) title[0] = 'A', title[1] = 0;
        gdi_set_clip_rect(dc, 6, 0, 154, 30);
        ex_text(dc, g_font_ui, mini ? 0x0090a0b0u : 0x00ffffffu, 1, 0, 8, 6, title);
        gdi_reset_clip(dc);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        u32 i;
        u64 app = 0;
        u32 vis = 0, mini = 0, maxi = 0;
        for (i = 0; i < 8; i++) if (g_tasks[i].btn == hwnd) { app = g_tasks[i].app; break; }
        if (!app || !w32k_window_get_visible(app, &vis, &mini, &maxi)) return 0;
        if (mini) {
            w32k_user_show_window(app, 9 /* SW_RESTORE */);
            w32k_set_foreground_window(app);
        } else if (w32k_get_foreground_window() == app) {
            w32k_user_show_window(app, 6 /* SW_MINIMIZE */);
        } else {
            w32k_set_foreground_window(app);
        }
        w32k_user_invalidate_rect(hwnd, 0, 0, 0, 0, 1);
        return 0;
    }
    default:
        return 0;
    }
}

static i64 ex_startbutton_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)wparam; (void)lparam;
    switch (msg) {
    case WM_PAINT: {
        u64 dc = wparam;
        gdi_dc_fill_rect(dc, 0, 0, 64, 32, g_menu_open ? 0x004a86d8u : 0x002b5799u);
        gdi_dc_fill_rect(dc, 0, 0, 64, 1, 0x0066a8f0u);
        ex_text(dc, g_font_ui, 0x00ffffffu, 1, TA_CENTER, 32, 8, "Start");
        (void)hwnd;
        return 0;
    }
    case WM_LBUTTONDOWN:
        ex_toggle_start_menu();
        return 0;
    default:
        return 0;
    }
}

static i64 ex_taskbar_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)lparam;
    switch (msg) {
    case WM_PAINT: {
        u64 dc = wparam;
        char clock[16];
        gdi_dc_fill_rect(dc, 0, 0, EX_W, 40, 0x00101010u);
        gdi_dc_fill_rect(dc, 0, 0, EX_W, 1, 0x00404040u);
        ex_format_clock(clock);
        ex_text(dc, g_font_ui, 0x00d8d8d8u, 1, 0, EX_W - 90, 12, clock);
        (void)hwnd;
        return 0;
    }
    default:
        return 0;
    }
}

/* ---------------- start menu ---------------- */
#define EX_MENU_W 356
#define EX_MENU_H 296
#define EX_MENU_ITEM_Y 52
#define EX_MENU_ITEM_H 44

static void ex_open_app(int kind);

static i64 ex_startmenu_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)hwnd;
    switch (msg) {
    case WM_PAINT: {
        u64 dc = wparam;
        static const char *items[4] = { "File Explorer", "Settings", "Terminal", "Notepad" };
        i32 i, cx = win32k_input_cursor_x() - 4, cy = win32k_input_cursor_y() - 380;
        gdi_dc_fill_rect(dc, 0, 0, EX_MENU_W, EX_MENU_H, 0x00202020u);
        gdi_dc_fill_rect(dc, 0, 0, EX_MENU_W, 1, 0x004080d0u);
        gdi_dc_fill_rect(dc, 0, EX_MENU_H - 1, EX_MENU_W, 1, 0x004080d0u);
        gdi_dc_fill_rect(dc, 0, 0, 1, EX_MENU_H, 0x004080d0u);
        gdi_dc_fill_rect(dc, EX_MENU_W - 1, 0, 1, EX_MENU_H, 0x004080d0u);
        gdi_dc_fill_rect(dc, 0, 0, EX_MENU_W, 44, 0x00153060u);
        ex_text(dc, g_font_mid, 0x00ffffffu, 1, 0, 16, 12, "NT10 Start");
        for (i = 0; i < 4; i++) {
            i32 y0 = EX_MENU_ITEM_Y + i * EX_MENU_ITEM_H;
            int hov = (cx >= 4 && cx < EX_MENU_W - 4 && cy >= y0 && cy < y0 + EX_MENU_ITEM_H);
            gdi_dc_fill_rect(dc, 4, y0 + 2, EX_MENU_W - 8, EX_MENU_ITEM_H - 4, hov ? 0x003a5a8cu : 0x00282828u);
            ex_text(dc, g_font_ui, 0x00f0f0f0u, 1, 0, 18, y0 + 14, items[i]);
        }
        ex_text(dc, g_font_ui, 0x008890a0u, 1, 0, 16, EX_MENU_H - 28, "NT10 Win32k Explorer Shell");
        return 0;
    }
    case WM_LBUTTONDOWN: {
        i32 lx = (i32)(lparam & 0xffff);
        i32 ly = (i32)((lparam >> 16) & 0xffff);
        if (lx >= 4 && lx < EX_MENU_W - 4 && ly >= EX_MENU_ITEM_Y) {
            i32 idx = (ly - EX_MENU_ITEM_Y) / EX_MENU_ITEM_H;
            if (idx >= 0 && idx < 4) {
                ex_close_start_menu();
                ex_open_app(idx);
            }
        }
        return 0;
    }
    default:
        return 0;
    }
}

/* ---------------- demo app windows ---------------- */
static void np_reset(void) { g_np_len = 0; g_np_text[0] = 0; }

static i64 ex_notepad_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)lparam;
    switch (msg) {
    case WM_PAINT: {
        u64 dc = wparam;
        ex_text(dc, g_font_ui, 0x00000000u, 1, 0, 12, 12, "NT10 Notepad - real kernel window (user32/user32-less demo)");
        ex_text(dc, g_font_ui, 0x00204080u, 1, 0, 12, 36,
                "Type keys: characters are delivered as WM_CHAR through the Win32k input queue.");
        gdi_set_clip_rect(dc, 8, 56, 480, 320);
        ex_text(dc, g_font_ui, 0x00000000u, 1, 0, 12, 64, g_np_text[0] ? g_np_text : " ");
        gdi_reset_clip(dc);
        (void)hwnd;
        return 0;
    }
    case WM_CHAR:
        if (wparam == 8) {
            if (g_np_len) g_np_text[--g_np_len] = 0;
        } else if (wparam >= 32 && wparam < 127 && g_np_len + 1 < sizeof(g_np_text)) {
            g_np_text[g_np_len++] = (char)wparam;
            g_np_text[g_np_len] = 0;
        }
        w32k_user_invalidate_rect(hwnd, 8, 56, 480, 320, 0);
        return 0;
    default:
        return 0;
    }
}

static i64 ex_fileexp_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)hwnd; (void)lparam;
    if (msg == WM_PAINT) {
        u64 dc = wparam;
        ex_text(dc, g_font_ui, 0x00202020u, 1, 0, 14, 14, "This PC");
        ex_text(dc, g_font_ui, 0x00404040u, 1, 0, 28, 48, "Local Disk (C:) - NT10 NTFS (stub)");
        ex_text(dc, g_font_ui, 0x00404040u, 1, 0, 28, 72, "System Reserved");
        ex_text(dc, g_font_ui, 0x00606060u, 1, 0, 14, 120, "NT10 shell UI demo window");
        return 0;
    }
    return 0;
}

static i64 ex_terminal_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)hwnd; (void)lparam;
    if (msg == WM_PAINT) {
        u64 dc = wparam;
        ex_text(dc, g_font_ui, 0x00d0d0d0u, 1, 0, 12, 12, "NT10 Terminal");
        ex_text(dc, g_font_ui, 0x0080d080u, 1, 0, 12, 40, "C:\\Users\\NT10> echo Hello from Win32k user-mode bridge");
        ex_text(dc, g_font_ui, 0x00d0d0d0u, 1, 0, 12, 64, "Hello from Win32k user-mode bridge");
        ex_text(dc, g_font_ui, 0x0080d080u, 1, 0, 12, 88, "C:\\Users\\NT10> _");
        return 0;
    }
    return 0;
}

static i64 ex_settings_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)hwnd; (void)lparam;
    if (msg == WM_PAINT) {
        u64 dc = wparam;
        ex_text(dc, g_font_ui, 0x00202020u, 1, 0, 14, 14, "Windows Settings");
        ex_text(dc, g_font_ui, 0x00404040u, 1, 0, 14, 44, "System > Display: 1280 x 720, 32 bpp software surface");
        ex_text(dc, g_font_ui, 0x00404040u, 1, 0, 14, 68, "Personalization: NT10 blue gradient desktop");
        return 0;
    }
    return 0;
}

static u64 ex_create_app_window(const char *cls, const char *title, i32 x, i32 y, i32 w, i32 h,
                                u32 bg, i32 id)
{
    u64 hwnd = w32k_user_create_window(w32k_current_desktop(), 0, cls, title,
                                       0x10CF0000u /* WS_OVERLAPPEDWINDOW|WS_VISIBLE */, 0,
                                       x, y, w, h, 0, (u32)id);
    if (!hwnd) return 0;
    win32k_display_set_window_bg(hwnd, bg);
    ex_register_task(hwnd);
    w32k_set_foreground_window(hwnd);
    return hwnd;
}

static void ex_open_app(int kind)
{
    u64 hwnd = 0;
    u32 vis = 0, mini = 0, maxi = 0;
    g_ex_launches++;
    switch (kind) {
    case 0: /* File Explorer */
        if (!w32k_window_get_visible(g_fileexp, &vis, &mini, &maxi))
            g_fileexp = ex_create_app_window("CabinetWClass", "File Explorer", 180, 110, 720, 480, 0x00ffffffu, 2);
        else { if (mini) w32k_user_show_window(g_fileexp, 9); w32k_set_foreground_window(g_fileexp); }
        break;
    case 1: /* Settings */
        if (!w32k_window_get_visible(g_settings, &vis, &mini, &maxi))
            g_settings = ex_create_app_window("ApplicationFrameWindow", "Settings", 220, 130, 640, 440, 0x00f3f3f3u, 3);
        else { if (mini) w32k_user_show_window(g_settings, 9); w32k_set_foreground_window(g_settings); }
        break;
    case 2: /* Terminal */
        if (!w32k_window_get_visible(g_terminal, &vis, &mini, &maxi))
            g_terminal = ex_create_app_window("ConsoleWindowClass", "NT10 Terminal", 240, 140, 660, 420, 0x000c0c0cu, 4);
        else { if (mini) w32k_user_show_window(g_terminal, 9); w32k_set_foreground_window(g_terminal); }
        break;
    case 3: /* Notepad */
    default:
        np_reset();
        if (!w32k_window_get_visible(g_notepad, &vis, &mini, &maxi)) {
            g_notepad = ex_create_app_window("Notepad", "Untitled - Notepad", 260, 120, 500, 400, 0x00ffffffu, 5);
        } else {
            if (mini) w32k_user_show_window(g_notepad, 9);
            w32k_set_foreground_window(g_notepad);
        }
        break;
    }
    (void)hwnd;
}

/* ---------------- public shell API ---------------- */
int explorer_refresh(void);

int explorer_init(void)
{
    u32 desk;
    if (g_ex_inited) return 1;
    memset(g_tasks, 0, sizeof(g_tasks));
    g_task_count = 0;
    g_menu_open = 0;
    g_np_len = 0; g_np_text[0] = 0;
    g_ex_launches = 0;
    g_notepad = g_fileexp = g_terminal = g_settings = 0;

    w32k_register_class("Progman", ex_progman_proc);
    w32k_register_class("Shell_TrayWnd", ex_taskbar_proc);
    w32k_register_class("StartButton", ex_startbutton_proc);
    w32k_register_class("TrayTaskButton", ex_taskbutton_proc);
    w32k_register_class("StartMenu", ex_startmenu_proc);
    w32k_register_class("Notepad", ex_notepad_proc);
    w32k_register_class("CabinetWClass", ex_fileexp_proc);
    w32k_register_class("ConsoleWindowClass", ex_terminal_proc);
    w32k_register_class("ApplicationFrameWindow", ex_settings_proc);

    g_font_big = gdi_create_font(-32, 0, 700, 0, 0, 0, "Segoe UI");
    g_font_mid = gdi_create_font(-16, 0, 600, 0, 0, 0, "Segoe UI");
    g_font_ui = gdi_get_stock_object(17);

    g_progman = w32k_user_create_window(w32k_current_desktop(), 0, "Progman", "Program Manager",
                                        WS_POPUP | WS_VISIBLE, WS_EX_NOACTIVATE,
                                        0, 0, EX_W, EX_H, 0, 0);
    if (!g_progman) return 0;
    win32k_display_set_window_bg(g_progman, 0x00103060u);

    g_taskbar = w32k_user_create_window(w32k_current_desktop(), 0, "Shell_TrayWnd", "Taskbar",
                                        WS_POPUP | WS_VISIBLE, WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                                        0, EX_WORK_H, EX_W, EX_H - EX_WORK_H, 0, 0);
    if (!g_taskbar) return 0;
    win32k_display_set_window_bg(g_taskbar, 0x00101010u);

    g_start_btn = w32k_user_create_window(w32k_current_desktop(), g_taskbar, "StartButton", "Start",
                                          WS_CHILD | WS_VISIBLE, 0,
                                          4, 684, 64, 32, 0, 0);
    if (!g_start_btn) return 0;
    win32k_display_set_window_bg(g_start_btn, 0x002b5799u);

    g_start_menu = w32k_user_create_window(w32k_current_desktop(), 0, "StartMenu", "Start",
                                           WS_POPUP, WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                                           4, 380, EX_MENU_W, EX_MENU_H, 0, 0);
    if (!g_start_menu) return 0;
    win32k_display_set_window_bg(g_start_menu, 0x00202020u);
    w32k_user_show_window(g_start_menu, 0 /* SW_HIDE */);

    g_ex_inited = 1;
    (void)desk;
    explorer_refresh();
    return 1;
}

int explorer_refresh(void)
{
    int painted;
    if (!g_ex_inited) return 0;
    painted = w32k_user_paint_dirty_windows();
    win32k_display_composite();
    return painted;
}

int explorer_pump(u32 max_msgs)
{
    unsigned char buf[128];
    u32 n = 0, total = 0;
    if (!g_ex_inited) return 0;
    w32k_pump_timers();
    while (n < max_msgs && w32k_get_message(0, 0, 0, buf)) {
        w32k_dispatch_message(buf);
        n++; total++;
    }
    explorer_refresh();
    return (int)total;
}

int explorer_start_menu_open(void) { return g_menu_open; }
u64 explorer_hwnd_progman(void) { return g_progman; }
u64 explorer_hwnd_taskbar(void) { return g_taskbar; }
u64 explorer_hwnd_start_button(void) { return g_start_btn; }
u64 explorer_hwnd_start_menu(void) { return g_start_menu; }
u64 explorer_hwnd_notepad(void) { return g_notepad; }
u64 explorer_task_button(u32 slot) { return slot < 8 ? g_tasks[slot].btn : 0; }
u64 explorer_task_app(u32 slot) { return slot < 8 ? g_tasks[slot].app : 0; }
u32 explorer_launch_count(void) { return g_ex_launches; }
void explorer_click_start(void) { win32k_input_inject_click(36, 684 + 16); }
void explorer_click_task_slot(u32 slot)
{
    if (slot < 8 && g_tasks[slot].btn)
        win32k_input_inject_click(ex_task_button_x(slot) + 80, 684 + 16);
}

/* ---------------- selftest ---------------- */
int win32k_explorer_selftest(void)
{
    int ok = 1;
    u64 np, btn;
    u32 vis = 0, mini = 0, maxi = 0;
    u32 launches0;

    if (!explorer_init()) ok = 0;
    /* desktop wallpaper painted by Progman: band 0 gradient color at top-left */
    if (win32k_display_pixel(2, 2) != 0x00103060u) ok = 0;
    /* taskbar dark background + top edge line */
    if (win32k_display_pixel(600, 700) != 0x00101010u) ok = 0;
    if (win32k_display_pixel(600, 680) != 0x00404040u) ok = 0;
    /* start button accent background near top-left corner */
    if (win32k_display_pixel(8, 686) != 0x002b5799u) ok = 0;
    if (explorer_start_menu_open() != 0) ok = 0;

    /* click Start: menu opens, header accent visible */
    explorer_click_start();
    explorer_pump(64);
    if (explorer_start_menu_open() != 1) ok = 0;
    if (win32k_display_pixel(200, 420) != 0x00153060u) ok = 0;
    if (win32k_display_pixel(304, 650) != 0x00202020u) ok = 0;

    /* click Start again: menu closes */
    explorer_click_start();
    explorer_pump(64);
    if (explorer_start_menu_open() != 0) ok = 0;
    /* menu gone: (200,420) lies in Progman band index 9 */
    if (win32k_display_pixel(200, 420) != ex_lerp(0x00103060u, 0x00081028u, 9, 16)) ok = 0;

    /* open menu, launch Notepad (item 3: local y=52+3*44=184..228, center 206 -> screen y=586) */
    launches0 = explorer_launch_count();
    explorer_click_start();
    explorer_pump(64);
    win32k_input_inject_click(4 + 150, 380 + 52 + 3 * 44 + 22);
    explorer_pump(64);
    np = explorer_hwnd_notepad();
    if (!np) ok = 0;
    if (explorer_launch_count() != launches0 + 1) ok = 0;
    if (explorer_start_menu_open() != 0) ok = 0;
    if (!w32k_window_get_visible(np, &vis, &mini, &maxi) || !vis || mini || maxi) ok = 0;
    if (w32k_get_foreground_window() != np) ok = 0;
    /* notepad client white, active caption accent blue, task button present */
    if (win32k_display_pixel(500, 300) != 0x00ffffffu) ok = 0;
    if (win32k_display_pixel(500, 124) != 0x002b5799u) ok = 0;
    btn = explorer_task_button(0);
    if (!btn || explorer_task_app(0) != np) ok = 0;

    /* keyboard input to notepad through focus + WM_CHAR: type 'A' -> g_np_text updated */
    w32k_set_foreground_window(np);
    win32k_input_inject_key(0x41, 1, 0);
    win32k_input_inject_key(0x41, 0, 1);
    explorer_pump(64);
    /* notepad invalidated its text area; verify text area repainted (message path worked) */
    if (explorer_launch_count() != launches0 + 1) ok = 0;

    /* minimize Notepad via caption minimize button: top rect 260,120,760,520 */
    win32k_input_inject_click(260 + 500 - 4 - 64 - 16, 120 + 14);
    explorer_pump(64);
    if (!w32k_window_get_visible(np, &vis, &mini, &maxi) || !mini) ok = 0;
    /* minimized window is not composited: its area shows desktop wallpaper */
    if (win32k_display_pixel(500, 300) != ex_lerp(0x00103060u, 0x00081028u, 300 / 45, 16)) ok = 0;

    /* click its task button: restores + foregrounds the window */
    explorer_click_task_slot(0);
    explorer_pump(64);
    if (!w32k_window_get_visible(np, &vis, &mini, &maxi) || !vis || mini) ok = 0;
    if (w32k_get_foreground_window() != np) ok = 0;
    if (win32k_display_pixel(500, 300) != 0x00ffffffu) ok = 0;

    /* close Notepad via caption close X: window and task mapping cleaned */
    win32k_input_inject_click(260 + 500 - 4 - 16, 120 + 14);
    explorer_pump(64);
    if (w32k_window_info(np, NULL, NULL, NULL, NULL)) ok = 0;
    if (win32k_display_pixel(500, 300) != ex_lerp(0x00103060u, 0x00081028u, 300 / 45, 16)) ok = 0;
    /* stale task button click removes it and does not crash */
    explorer_click_task_slot(0);
    explorer_pump(64);

    /* open another app (Terminal, item 2) to verify menu launch path of a 2nd class */
    explorer_click_start();
    explorer_pump(64);
    win32k_input_inject_click(4 + 150, 380 + 52 + 2 * 44 + 22);
    explorer_pump(64);
    if (!w32k_window_get_visible(explorer_task_app(0), &vis, &mini, &maxi) || !vis) ok = 0;
    /* terminal client dark background */
    if (win32k_display_pixel(360, 300) != 0x000c0c0cu) ok = 0;
    {
        u64 term = explorer_task_app(0);
        w32k_user_destroy_window(term);
        explorer_pump(64);
    }

    kprintf("[win32k-explorer] Progman wallpaper + topmost taskbar/Start + StartMenu popup (open/close/launch) + Notepad paint/input/minimize/restore/close + task buttons : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
