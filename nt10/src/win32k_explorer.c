/* win32k_explorer.c — NT10 Explorer desktop shell on Win32k USER/GDI (round 28).
 * Semantic reference: ReactOS base/system/services/explorer + win32ss desktop
 * window hierarchy (Progman / Shell_TrayWnd / Start menu) plus Win10 22H2
 * shell visuals: real default wallpaper, Recycle Bin desktop icon, dark
 * taskbar with Start logo / search box / Task View / pinned icons / tray and
 * two-line clock, dark Start menu with icon rail, app list and live tiles,
 * and light-theme Notepad / File Explorer / Settings / Terminal windows.
 * Everything is still drawn by the real kernel window manager, message queue,
 * GDI primitives and software compositor — no compatibility layer. */
#include "nt10.h"

extern int nt10_ros_win32ss_eng_muldiv(int a, int b, int c);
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

#define TA_RIGHT  2
#define TA_CENTER 6

/* Win10 taskbar + Start menu metrics */
#define EX_TASKBAR_Y      680
#define EX_TASKBAR_H      40
#define EX_START_BTN_W    48
#define EX_START_BTN_X    0
#define EX_START_MENU_X   0
#define EX_START_MENU_Y   80
#define EX_MENU_W         560
#define EX_MENU_H         600
#define EX_MENU_ITEM_Y0   48
#define EX_MENU_ITEM_H    38
#define EX_MENU_LIST_X0   48
#define EX_MENU_LIST_W    184
#define EX_MENU_TILES_X   232
#define EX_TASK_BTN_X0    468
#define EX_TASK_BTN_STEP  152
#define EX_TASK_BTN_W     148
#define EX_TASK_BTN_Y     682
#define EX_TASK_BTN_H     36

/* Notepad window geometry (Win10 light theme demo app) */
#define EX_NP_X 260
#define EX_NP_Y 100
#define EX_NP_W 640
#define EX_NP_H 480

#define COL_TASKBAR       0x001f1f1fu
#define COL_TASKBAR_HOT   0x00333333u
#define COL_SEARCH_BG     0x00ffffffu   /* Win10 22H2 light search field */
#define COL_SEARCH_BORDER 0x000078d7u   /* Win10 accent blue focus border */
#define COL_SEARCH_FG     0x006b6b6bu   /* placeholder text gray */
#define COL_SEARCH_ICON   0x00404040u   /* magnifier gray */
#define COL_MENU_BG       0x00242424u
#define COL_MENU_TILES    0x00191919u
#define COL_MENU_RAIL     0x001b1b1bu
#define COL_MENU_BORDER   0x00434343u
#define COL_MENU_HOT      0x003d3d3du
#define COL_TASK_HOT      0x003c3c3cu
#define COL_TASK_NORMAL   0x002a2a2au
#define COL_ACCENT        0x000078d7u
#define COL_ACCENT_LIGHT  0x0076b9edu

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
extern u32 win32k_display_wallpaper_pixel(i32 x, i32 y);
extern int win32k_display_paint_wallpaper_dc(u64 dc);
extern u32 win32k_display_window_bg(u64 hwnd);

extern int win32k_input_inject_click(i32 x, i32 y);
extern int win32k_input_inject_key(u32 vk, int down, int up);
extern void win32k_input_mouse_move(i32 x, i32 y);
extern i32 win32k_input_cursor_x(void);
extern i32 win32k_input_cursor_y(void);

extern int gdi_dc_fill_rect(u64 hdc, i32 x, i32 y, i32 w, i32 h, u32 color);
extern u32 gdi_dc_get_pixel(u64 hdc, i32 x, i32 y);
extern int gdi_dc_rectangle(u64 hdc, i32 l, i32 t, i32 r, i32 b);
extern int gdi_dc_draw_line(u64 hdc, i32 x1, i32 y1, i32 x2, i32 y2, u32 color);
extern int gdi_dc_fill_polygon(u64 hdc, const i32 *pts, u32 n, u32 color);
extern int gdi_dc_fill_ellipse(u64 hdc, i32 cx, i32 cy, i32 rx, i32 ry, u32 color);
extern int gdi_dc_frame_ellipse(u64 hdc, i32 cx, i32 cy, i32 rx, i32 ry, u32 color);
extern u64 gdi_create_font(i32 height, i32 width, u32 weight, u32 italic, u32 underline, u32 strike, const char *face);
extern int gdi_delete_object(u64 obj);
extern u64 gdi_select_object(u64 hdc, u64 obj);
extern u64 gdi_get_stock_object(int id);
extern u32 gdi_set_text_color(u64 hdc, u32 color);
extern int gdi_set_bk_mode(u64 hdc, int mode);
extern u32 gdi_set_text_align(u64 hdc, u32 align);
extern int gdi_dc_text_out(u64 hdc, i32 x, i32 y, const char *text, u32 count);
extern i32 gdi_dc_text_extent(u64 hdc, const char *text, u32 count, i32 *h_out, i32 *cy_out);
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
static u64 g_font_ui;
static char g_np_text[512];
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

static void ex_format_clock(char *clock_buf, char *date_buf)
{
    u32 t = w32k_get_tick_count();
    u32 total_s = t / 1000u;
    u32 hours24 = 9u + (total_s / 3600u) % 24u;
    u32 hh = hours24 % 12u;
    u32 mm = (total_s / 60u) % 60u;
    const char *ap;
    if (hh == 0) hh = 12;
    ap = hours24 >= 12u ? "PM" : "AM";
    {
        int p = 0;
        if (hh >= 10) clock_buf[p++] = (char)('0' + (hh / 10) % 10);
        clock_buf[p++] = (char)('0' + hh % 10);
        clock_buf[p++] = ':';
        clock_buf[p++] = (char)('0' + mm / 10);
        clock_buf[p++] = (char)('0' + mm % 10);
        clock_buf[p++] = ' ';
        clock_buf[p++] = ap[0];
        clock_buf[p++] = ap[1];
        clock_buf[p] = 0;
    }
    date_buf[0] = '1'; date_buf[1] = '/'; date_buf[2] = '2'; date_buf[3] = '/';
    date_buf[4] = '2'; date_buf[5] = '0'; date_buf[6] = '2'; date_buf[7] = '7'; date_buf[8] = 0;
}

/* Reusable 16x16 app icons drawn with GDI rectangles/polygons. */
static void ex_draw_app_icon(u64 dc, i32 kind, i32 x, i32 y)
{
    switch (kind) {
    case 0: /* File Explorer folder */
        gdi_dc_fill_rect(dc, x + 1, y + 2, 7, 3, 0x00e0a020u);
        gdi_dc_fill_rect(dc, x + 1, y + 4, 14, 10, 0x00ffcf4au);
        gdi_dc_fill_rect(dc, x + 1, y + 4, 14, 1, 0x00ffe08au);
        gdi_dc_fill_rect(dc, x + 1, y + 13, 14, 1, 0x00d49a1eu);
        gdi_dc_fill_rect(dc, x + 3, y + 7, 10, 3, 0x00fff3c8u);
        break;
    case 1: /* Settings gear */
        gdi_dc_fill_rect(dc, x + 7, y + 1, 2, 4, 0x003a6ea5u);
        gdi_dc_fill_rect(dc, x + 7, y + 11, 2, 4, 0x003a6ea5u);
        gdi_dc_fill_rect(dc, x + 1, y + 7, 4, 2, 0x003a6ea5u);
        gdi_dc_fill_rect(dc, x + 11, y + 7, 4, 2, 0x003a6ea5u);
        gdi_dc_fill_rect(dc, x + 3, y + 3, 2, 2, 0x003a6ea5u);
        gdi_dc_fill_rect(dc, x + 11, y + 3, 2, 2, 0x003a6ea5u);
        gdi_dc_fill_rect(dc, x + 3, y + 11, 2, 2, 0x003a6ea5u);
        gdi_dc_fill_rect(dc, x + 11, y + 11, 2, 2, 0x003a6ea5u);
        gdi_dc_fill_rect(dc, x + 4, y + 4, 8, 8, 0x003a6ea5u);
        gdi_dc_fill_rect(dc, x + 6, y + 6, 4, 4, 0x00ffffffu);
        break;
    case 2: /* Terminal */
        gdi_dc_fill_rect(dc, x + 1, y + 1, 14, 14, 0x001c1c1cu);
        gdi_dc_fill_rect(dc, x + 1, y + 1, 14, 1, 0x00404040u);
        gdi_dc_fill_rect(dc, x + 3, y + 4, 2, 2, 0x00e0e0e0u);
        gdi_dc_fill_rect(dc, x + 5, y + 6, 2, 2, 0x00e0e0e0u);
        gdi_dc_fill_rect(dc, x + 7, y + 8, 2, 2, 0x00e0e0e0u);
        gdi_dc_fill_rect(dc, x + 9, y + 4, 4, 2, 0x00e0e0e0u);
        gdi_dc_fill_rect(dc, x + 10, y + 10, 4, 1, 0x00e0e0e0u);
        break;
    case 3: /* Notepad */
        gdi_dc_fill_rect(dc, x + 1, y, 13, 16, 0x002b6cb0u);
        gdi_dc_fill_rect(dc, x + 1, y, 13, 2, 0x001e4f8au);
        gdi_dc_fill_rect(dc, x + 3, y + 3, 9, 10, 0x00ffffffu);
        gdi_dc_fill_rect(dc, x + 4, y + 5, 7, 1, 0x005b9bd5u);
        gdi_dc_fill_rect(dc, x + 4, y + 8, 7, 1, 0x005b9bd5u);
        gdi_dc_fill_rect(dc, x + 4, y + 11, 5, 1, 0x005b9bd5u);
        gdi_dc_fill_rect(dc, x + 1, y + 1, 1, 14, 0x003a7bd5u);
        break;
    default:
        gdi_dc_fill_rect(dc, x + 2, y + 2, 12, 12, 0x000078d7u);
        gdi_dc_fill_rect(dc, x + 4, y + 4, 8, 8, 0x00ffffffu);
        gdi_dc_fill_rect(dc, x + 6, y + 6, 4, 4, 0x000078d7u);
        break;
    }
}

static i32 ex_icon_for_title(const char *title)
{
    if (!title) return -1;
    if (title[0] == 'U' && title[1] == 'n') return 3;      /* Untitled - Notepad */
    if (title[0] == 'N' && title[1] == 'T') return 2;      /* NT10 Terminal */
    if (title[0] == 'F') return 0;                         /* File Explorer */
    if (title[0] == 'S') return 1;                         /* Settings */
    return -1;
}

/* ---------------- Progman desktop ---------------- */
static void ex_draw_recycle_icon(u64 dc, i32 x, i32 y)
{
    i32 body[8];
    body[0] = x + 7;  body[1] = y + 9;
    body[2] = x + 25; body[3] = y + 9;
    body[4] = x + 23; body[5] = y + 31;
    body[6] = x + 9;  body[7] = y + 31;
    gdi_dc_fill_polygon(dc, body, 4, 0x00b8cde0u);
    gdi_dc_fill_rect(dc, x + 4, y + 5, 24, 3, 0x008faac4u);   /* bin lid */
    gdi_dc_fill_rect(dc, x + 11, y + 2, 10, 3, 0x008faac4u);  /* lid handle */
    gdi_dc_fill_rect(dc, x + 10, y + 11, 1, 18, 0x008faac4u);
    gdi_dc_fill_rect(dc, x + 21, y + 11, 1, 18, 0x008faac4u);
    /* recycle arrows on the bin front */
    gdi_dc_fill_rect(dc, x + 12, y + 18, 8, 2, 0x002f7fc4u);
    gdi_dc_fill_rect(dc, x + 18, y + 15, 3, 4, 0x002f7fc4u);
    gdi_dc_fill_rect(dc, x + 11, y + 20, 2, 3, 0x002f7fc4u);
    gdi_dc_fill_rect(dc, x + 14, y + 24, 8, 2, 0x002f7fc4u);
    gdi_dc_fill_rect(dc, x + 12, y + 22, 2, 4, 0x002f7fc4u);
    gdi_dc_fill_rect(dc, x + 21, y + 26, 2, 3, 0x002f7fc4u);
}

static i64 ex_progman_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)lparam;
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        u64 dc = wparam;
        win32k_display_paint_wallpaper_dc(dc);
        /* Default Windows 10 desktop: Recycle Bin in the top-left corner. */
        ex_draw_recycle_icon(dc, 20, 20);
        /* subtle text shadow then white label centered under the icon */
        ex_text(dc, g_font_ui, 0x00101010u, 1, TA_CENTER, 65, 61, "Recycle Bin");
        ex_text(dc, g_font_ui, 0x00ffffffu, 1, TA_CENTER, 64, 60, "Recycle Bin");
        (void)hwnd;
        return 0;
    }
    default:
        return 0;
    }
}

/* ---------------- taskbar / start button / task buttons ---------------- */
static i32 ex_task_button_x(u32 slot) { return EX_TASK_BTN_X0 + (i32)slot * EX_TASK_BTN_STEP; }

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
                                          WS_CHILD | WS_VISIBLE, 0,
                                          x0, EX_TASK_BTN_Y, EX_TASK_BTN_W, EX_TASK_BTN_H, 0, 0);
        if (!btn) return;
        win32k_display_set_window_bg(btn, COL_TASK_NORMAL);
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
        i32 ix;
        for (i = 0; i < 8; i++) if (g_tasks[i].btn == hwnd) { app = g_tasks[i].app; break; }
        if (app && w32k_window_get_visible(app, &vis, &mini, &maxi)) active = (app == w32k_get_foreground_window());
        gdi_dc_fill_rect(dc, 0, 0, EX_TASK_BTN_W, EX_TASK_BTN_H, active ? COL_TASK_HOT : COL_TASK_NORMAL);
        if (active) gdi_dc_fill_rect(dc, 0, EX_TASK_BTN_H - 2, EX_TASK_BTN_W, 2, COL_ACCENT_LIGHT);
        title[0] = 0;
        if (app) w32k_user_get_window_text(app, title, sizeof(title));
        ix = ex_icon_for_title(title);
        ex_draw_app_icon(dc, ix, 12, 10);
        if (!title[0]) title[0] = 'A', title[1] = 0;
        gdi_set_clip_rect(dc, 36, 0, EX_TASK_BTN_W - 8, EX_TASK_BTN_H);
        ex_text(dc, g_font_ui, mini ? 0x00a0a0a0u : 0x00f0f0f0u, 1, 0, 36, 10, title);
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

/* Draw the Windows 10 22H2 Start glyph (four perspective panes).  Size and
 * proportions are measured from the real Win10 22H2 reference screenshots
 * assets/ref_win10_desktop_baike.png (100%, 40px taskbar: ink x16..31,
 * y12..27 = 16x16px, pure white #ffffff) and assets/ref_win10_desktop_kdacg.png
 * (150%): the left column is narrower (6px vs 9px) and vertically shorter
 * (14px vs 16px) than the right column, pane gaps are ~1.25px, and the top
 * and bottom outer edges slant outward toward the right.  Fixed-point 8x8
 * supersampling gives smooth anti-aliased edges like the original Segoe MDL2
 * glyph. */
static void ex_draw_win10_start_logo(u64 dc, u32 bg)
{
    i32 px, py, sx, sy;
    const i32 W = 16 * 64;       /* 1024 subpixels = 16px ink box */
    for (py = 12; py <= 27; py++) {
        for (px = 16; px <= 31; px++) {
            i32 cov = 0;
            for (sy = 0; sy < 8; sy++) {
                for (sx = 0; sx < 8; sx++) {
                    i32 u = (px - 16) * 64 + sx * 8 + 4;
                    i32 v = (py - 12) * 64 + sy * 8 + 4;
                    i32 ytop, ybot, ys1, ys2;
                    if (u < 0 || u >= W || v < 0 || v >= W) continue;
                    /* perspective outer trapezoid: right side full 16px,
                     * left side shrinks 1px at top and 1px at bottom */
                    ytop = 64 * (W - u) / W;
                    ybot = 960 + 64 * u / W;
                    if (v < ytop || v > ybot) continue;
                    /* vertical pane gap x = 6.25px .. 7.25px (left pane
                     * 6.25px wide, right pane 8.75px wide) */
                    if (u >= 400 && u <= 464) continue;
                    /* horizontal pane gap: ~44%..54% of local outer height
                     * (~1.3px at 100%), top/bottom panes near-square */
                    /* ReactOS GDI engine EngMulDiv (round 32 bridge) */
                    ys1 = ytop + nt10_ros_win32ss_eng_muldiv(ybot - ytop, 451, 1024);
                    ys2 = ytop + nt10_ros_win32ss_eng_muldiv(ybot - ytop, 553, 1024);
                    if (v >= ys1 && v <= ys2) continue;
                    cov++;
                }
            }
            if (cov > 0) {
                u32 fg = 0x00ffffffu;
                u32 r = (((fg >> 16) & 0xff) * (u32)cov + ((bg >> 16) & 0xff) * (u32)(64 - cov) + 32) / 64;
                u32 g = (((fg >> 8) & 0xff) * (u32)cov + ((bg >> 8) & 0xff) * (u32)(64 - cov) + 32) / 64;
                u32 b = ((fg & 0xff) * (u32)cov + (bg & 0xff) * (u32)(64 - cov) + 32) / 64;
                gdi_dc_fill_rect(dc, px, py, 1, 1, (r << 16) | (g << 8) | b);
            }
        }
    }
}

static i64 ex_startbutton_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)wparam; (void)lparam;
    switch (msg) {
    case WM_PAINT: {
        u64 dc = wparam;
        u32 bg = g_menu_open ? COL_TASKBAR_HOT : COL_TASKBAR;
        gdi_dc_fill_rect(dc, 0, 0, EX_START_BTN_W, EX_TASKBAR_H, bg);
        ex_draw_win10_start_logo(dc, bg);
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

static void ex_draw_pinned_icons(u64 dc)
{
    i32 cy = 20;
    /* Microsoft Edge: blue disc with white "e" */
    gdi_dc_fill_ellipse(dc, 338, cy, 11, 11, 0x000078d7u);
    ex_text(dc, g_font_ui, 0x00ffffffu, 1, TA_CENTER, 338, cy - 8, "e");
    /* File Explorer folder */
    ex_draw_app_icon(dc, 0, 366, 12);
    /* Microsoft Store shopping bag */
    gdi_dc_fill_rect(dc, 410, 14, 16, 13, 0x00e8e8e8u);
    gdi_dc_fill_rect(dc, 413, 15, 10, 11, COL_TASKBAR);
    gdi_dc_fill_rect(dc, 413, 14, 10, 2, 0x00e8e8e8u);
    gdi_dc_draw_line(dc, 414, 14, 414, 11, 0x00e8e8e8u);
    gdi_dc_draw_line(dc, 415, 11, 421, 11, 0x00e8e8e8u);
    gdi_dc_draw_line(dc, 421, 11, 422, 14, 0x00e8e8e8u);
    /* Mail envelope */
    gdi_dc_fill_rect(dc, 444, 14, 16, 12, 0x00e8e8e8u);
    gdi_dc_fill_rect(dc, 446, 16, 12, 8, COL_TASKBAR);
    gdi_dc_draw_line(dc, 446, 16, 452, 20, 0x00e8e8e8u);
    gdi_dc_draw_line(dc, 452, 20, 458, 16, 0x00e8e8e8u);
}

static void ex_draw_tray_icons(u64 dc)
{
    char clock_buf[16], date_buf[16];
    i32 cx = 1101, cy = 18;
    /* hidden icons chevron */
    gdi_dc_draw_line(dc, 1066, 22, 1072, 16, 0x00e8e8e8u);
    gdi_dc_draw_line(dc, 1072, 16, 1078, 22, 0x00e8e8e8u);
    /* network globe */
    gdi_dc_frame_ellipse(dc, cx, cy, 8, 8, 0x00e8e8e8u);
    gdi_dc_draw_line(dc, cx - 8, cy, cx + 8, cy, 0x00e8e8e8u);
    gdi_dc_draw_line(dc, cx, cy - 8, cx, cy + 8, 0x00e8e8e8u);
    gdi_dc_draw_line(dc, cx - 4, cy - 4, cx + 4, cy - 4, 0x00e8e8e8u);
    gdi_dc_draw_line(dc, cx - 4, cy + 4, cx + 4, cy + 4, 0x00e8e8e8u);
    /* volume speaker */
    {
        static const i32 spk[12] = { 1124, 18, 1128, 18, 1133, 14, 1133, 26, 1128, 22, 1124, 22 };
        gdi_dc_fill_polygon(dc, spk, 6, 0x00e8e8e8u);
        gdi_dc_draw_line(dc, 1136, 15, 1138, 17, 0x00e8e8e8u);
        gdi_dc_draw_line(dc, 1138, 17, 1139, 20, 0x00e8e8e8u);
        gdi_dc_draw_line(dc, 1139, 20, 1138, 23, 0x00e8e8e8u);
        gdi_dc_draw_line(dc, 1138, 23, 1136, 25, 0x00e8e8e8u);
    }
    ex_text(dc, g_font_ui, 0x00e8e8e8u, 1, 0, 1148, 10, "ENG");
    ex_format_clock(clock_buf, date_buf);
    ex_text(dc, g_font_ui, 0x00f0f0f0u, 1, TA_RIGHT, 1256, 3, clock_buf);
    ex_text(dc, g_font_ui, 0x00f0f0f0u, 1, TA_RIGHT, 1256, 21, date_buf);
    /* notification center speech bubble */
    gdi_dc_fill_rect(dc, 1262, 10, 14, 12, 0x00e8e8e8u);
    gdi_dc_fill_rect(dc, 1264, 21, 3, 4, 0x00e8e8e8u);
    gdi_dc_fill_rect(dc, 1265, 13, 8, 1, COL_TASKBAR);
    gdi_dc_fill_rect(dc, 1265, 16, 8, 1, COL_TASKBAR);
}

static i64 ex_taskbar_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)lparam;
    switch (msg) {
    case WM_PAINT: {
        u64 dc = wparam;
        gdi_dc_fill_rect(dc, 0, 0, EX_W, EX_TASKBAR_H, COL_TASKBAR);
        /* Search box: magnifier + "Type here to search" */
        gdi_dc_fill_rect(dc, 52, 4, 228, 32, COL_SEARCH_BG);
        gdi_dc_fill_rect(dc, 52, 4, 228, 1, COL_SEARCH_BORDER);
        gdi_dc_fill_rect(dc, 52, 35, 228, 1, COL_SEARCH_BORDER);
        gdi_dc_fill_rect(dc, 52, 4, 1, 32, COL_SEARCH_BORDER);
        gdi_dc_fill_rect(dc, 279, 4, 1, 32, COL_SEARCH_BORDER);
        gdi_dc_frame_ellipse(dc, 68, 17, 6, 6, COL_SEARCH_ICON);
        gdi_dc_draw_line(dc, 72, 22, 76, 26, COL_SEARCH_ICON);
        ex_text(dc, g_font_ui, COL_SEARCH_FG, 1, 0, 86, 10, "Type here to search");
        /* Task View button (two overlapping rectangles) */
        gdi_dc_draw_line(dc, 304, 10, 318, 10, 0x00e8e8e8u);
        gdi_dc_draw_line(dc, 318, 10, 318, 25, 0x00e8e8e8u);
        gdi_dc_draw_line(dc, 304, 10, 304, 18, 0x00e8e8e8u);
        gdi_dc_fill_rect(dc, 300, 15, 15, 12, 0x00e8e8e8u);
        gdi_dc_fill_rect(dc, 302, 17, 11, 8, COL_TASKBAR);
        gdi_dc_fill_rect(dc, 306, 20, 3, 1, 0x00e8e8e8u);
        ex_draw_pinned_icons(dc);
        ex_draw_tray_icons(dc);
        (void)hwnd;
        return 0;
    }
    default:
        return 0;
    }
}

/* ---------------- start menu ---------------- */
static i32 ex_menu_item_y(i32 idx) { return EX_MENU_ITEM_Y0 + idx * EX_MENU_ITEM_H; }

static void ex_open_app(int kind);

static void ex_draw_tile_icon(u64 dc, i32 kind, i32 x, i32 y, u32 bg)
{
    u32 w = 0x00ffffffu;
    i32 cx = x + 16, cy = y + 16;
    switch (kind) {
    case 0: /* Edge */
        ex_text(dc, g_font_ui, w, 1, 0, x + 9, y + 8, "e");
        break;
    case 1: /* Mail envelope */
        gdi_dc_fill_rect(dc, x + 8, y + 10, 17, 13, w);
        gdi_dc_fill_rect(dc, x + 10, y + 12, 13, 9, bg);
        gdi_dc_draw_line(dc, x + 10, y + 12, x + 16, y + 17, w);
        gdi_dc_draw_line(dc, x + 16, y + 17, x + 22, y + 12, w);
        break;
    case 2: /* Calendar */
        ex_text(dc, g_font_ui, w, 1, 0, x + 10, y + 8, "31");
        break;
    case 3: /* File Explorer */
        ex_draw_app_icon(dc, 0, x + 8, y + 8);
        break;
    case 4: /* Settings gear */
        gdi_dc_frame_ellipse(dc, cx, cy, 7, 7, w);
        gdi_dc_fill_rect(dc, cx - 2, cy - 2, 5, 5, w);
        gdi_dc_fill_rect(dc, cx - 1, y + 6, 3, 4, w);
        gdi_dc_fill_rect(dc, cx - 1, y + 22, 3, 4, w);
        gdi_dc_fill_rect(dc, x + 6, cy - 1, 4, 3, w);
        gdi_dc_fill_rect(dc, x + 22, cy - 1, 4, 3, w);
        break;
    case 5: /* Notepad */
        ex_draw_app_icon(dc, 3, x + 8, y + 8);
        break;
    case 6: /* Microsoft Store bag */
        gdi_dc_fill_rect(dc, x + 8, y + 11, 17, 13, w);
        gdi_dc_fill_rect(dc, x + 11, y + 9, 2, 4, w);
        gdi_dc_fill_rect(dc, x + 20, y + 9, 2, 4, w);
        gdi_dc_fill_rect(dc, x + 13, y + 8, 7, 2, w);
        gdi_dc_fill_rect(dc, x + 10, y + 14, 13, 8, bg);
        gdi_dc_draw_line(dc, x + 11, y + 15, x + 16, y + 19, w);
        gdi_dc_draw_line(dc, x + 16, y + 19, x + 21, y + 15, w);
        break;
    case 7: /* Photos */
        gdi_dc_draw_line(dc, x + 8, y + 10, x + 24, y + 10, w);
        gdi_dc_draw_line(dc, x + 24, y + 10, x + 24, y + 23, w);
        gdi_dc_draw_line(dc, x + 24, y + 23, x + 8, y + 23, w);
        gdi_dc_draw_line(dc, x + 8, y + 23, x + 8, y + 10, w);
        {
            i32 pts[6];
            pts[0] = x + 10; pts[1] = y + 22;
            pts[2] = x + 16; pts[3] = y + 15;
            pts[4] = x + 22; pts[5] = y + 22;
            gdi_dc_fill_polygon(dc, pts, 3, w);
        }
        gdi_dc_fill_rect(dc, x + 19, y + 12, 3, 3, w);
        break;
    case 8: /* Calculator */
        gdi_dc_fill_rect(dc, x + 9, y + 8, 15, 17, w);
        gdi_dc_fill_rect(dc, x + 11, y + 10, 11, 4, bg);
        gdi_dc_fill_rect(dc, x + 11, y + 16, 3, 2, bg);
        gdi_dc_fill_rect(dc, x + 16, y + 16, 3, 2, bg);
        gdi_dc_fill_rect(dc, x + 11, y + 20, 3, 2, bg);
        gdi_dc_fill_rect(dc, x + 16, y + 20, 3, 2, bg);
        break;
    case 9: /* Xbox */
        ex_text(dc, g_font_ui, w, 1, 0, x + 10, y + 8, "X");
        break;
    case 10: /* Groove Music note */
        gdi_dc_fill_rect(dc, x + 18, y + 7, 2, 14, w);
        gdi_dc_fill_rect(dc, x + 19, y + 7, 5, 2, w);
        gdi_dc_fill_ellipse(dc, x + 14, y + 21, 4, 3, w);
        break;
    case 11: /* Movies & TV play triangle */
        {
            i32 pts[6];
            pts[0] = x + 12; pts[1] = y + 9;
            pts[2] = x + 24; pts[3] = y + 16;
            pts[4] = x + 12; pts[5] = y + 23;
            gdi_dc_fill_polygon(dc, pts, 3, w);
        }
        break;
    case 12: /* Weather sun */
        gdi_dc_fill_ellipse(dc, cx, cy, 5, 5, w);
        gdi_dc_fill_rect(dc, cx - 1, y + 5, 3, 4, w);
        gdi_dc_fill_rect(dc, cx - 1, y + 23, 3, 4, w);
        gdi_dc_fill_rect(dc, x + 5, cy - 1, 4, 3, w);
        gdi_dc_fill_rect(dc, x + 23, cy - 1, 4, 3, w);
        break;
    case 13: /* OneNote */
        ex_text(dc, g_font_ui, w, 1, 0, x + 10, y + 8, "N");
        break;
    default: /* Paint 3D */
        ex_text(dc, g_font_ui, w, 1, 0, x + 10, y + 8, "P");
        break;
    }
}

static void ex_draw_tile(u64 dc, i32 x, i32 y, u32 color, i32 icon,
                         const char *l1, const char *l2)
{
    gdi_dc_fill_rect(dc, x, y, 84, 84, color);
    gdi_dc_fill_rect(dc, x, y, 84, 1, 0x00ffffffu);
    gdi_dc_fill_rect(dc, x, y + 83, 84, 1, 0x00000000u);
    ex_draw_tile_icon(dc, icon, x, y, color);
    if (l1 && l1[0]) ex_text(dc, g_font_ui, 0x00ffffffu, 1, 0, x + 8, y + 42, l1);
    if (l2 && l2[0]) ex_text(dc, g_font_ui, 0x00ffffffu, 1, 0, x + 8, y + 60, l2);
}

static i32 ex_menu_tile_action(i32 lx, i32 ly)
{
    static const i32 row_y[3] = { 40, 136, 232 };
    static const i32 col_x[3] = { 244, 342, 440 };
    i32 r, c;
    for (r = 0; r < 3; r++) {
        if (ly < row_y[r] || ly >= row_y[r] + 84) continue;
        for (c = 0; c < 3; c++) {
            if (lx < col_x[c] || lx >= col_x[c] + 84) continue;
            if (r == 1 && c == 0) return 0; /* File Explorer tile */
            if (r == 1 && c == 1) return 1; /* Settings tile */
            if (r == 1 && c == 2) return 3; /* Notepad tile */
            if (r == 0 && c == 0) return 0; /* Edge tile -> File Explorer shell stub */
            return -1;
        }
    }
    return -1;
}

static i64 ex_startmenu_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)hwnd;
    switch (msg) {
    case WM_PAINT: {
        u64 dc = wparam;
        static const char *items[4] = { "File Explorer", "Settings", "Terminal", "Notepad" };
        static const char *allapps[12] = {
            "Calculator", "Calendar", "Camera", "Groove Music", "Mail", "Microsoft Edge",
            "Microsoft Store", "Movies & TV", "OneNote", "Paint", "Photos", "Weather"
        };
        i32 i, cx = win32k_input_cursor_x() - EX_START_MENU_X;
        i32 cy = win32k_input_cursor_y() - EX_START_MENU_Y;
        i32 tx, ty;

        /* panel base + border */
        gdi_dc_fill_rect(dc, 0, 0, EX_MENU_W, EX_MENU_H, COL_MENU_BG);
        gdi_dc_fill_rect(dc, 0, 0, 48, EX_MENU_H, COL_MENU_RAIL);
        gdi_dc_fill_rect(dc, EX_MENU_TILES_X, 0, EX_MENU_W - EX_MENU_TILES_X, EX_MENU_H, COL_MENU_TILES);
        gdi_dc_fill_rect(dc, 0, 0, EX_MENU_W, 1, COL_MENU_BORDER);
        gdi_dc_fill_rect(dc, 0, EX_MENU_H - 1, EX_MENU_W, 1, COL_MENU_BORDER);
        gdi_dc_fill_rect(dc, 0, 0, 1, EX_MENU_H, COL_MENU_BORDER);
        gdi_dc_fill_rect(dc, EX_MENU_W - 1, 0, 1, EX_MENU_H, COL_MENU_BORDER);
        gdi_dc_fill_rect(dc, EX_MENU_TILES_X - 1, 1, 1, EX_MENU_H - 2, 0x00343434u);

        /* left rail: hamburger + bottom icon stack */
        for (i = 0; i < 3; i++) gdi_dc_fill_rect(dc, 15, 16 + i * 5, 18, 2, 0x00e8e8e8u);
        /* user icon */
        gdi_dc_fill_ellipse(dc, 24, 402, 7, 7, 0x00d0d0d0u);
        gdi_dc_fill_ellipse(dc, 24, 423, 12, 8, 0x00d0d0d0u);
        gdi_dc_fill_rect(dc, 4, 430, 40, 8, COL_MENU_RAIL);
        /* documents */
        gdi_dc_fill_rect(dc, 16, 454, 16, 18, 0x00c8c8c8u);
        gdi_dc_fill_rect(dc, 19, 458, 10, 1, COL_MENU_RAIL);
        gdi_dc_fill_rect(dc, 19, 461, 10, 1, COL_MENU_RAIL);
        gdi_dc_fill_rect(dc, 19, 464, 8, 1, COL_MENU_RAIL);
        /* pictures */
        gdi_dc_fill_rect(dc, 15, 490, 18, 14, 0x00c8c8c8u);
        {
            static const i32 m[6] = { 17, 501, 23, 494, 28, 501 };
            gdi_dc_fill_polygon(dc, m, 3, COL_MENU_RAIL);
        }
        gdi_dc_fill_rect(dc, 27, 493, 3, 3, COL_MENU_RAIL);
        /* settings */
        ex_draw_app_icon(dc, 1, 16, 522);
        /* power */
        gdi_dc_frame_ellipse(dc, 24, 566, 7, 7, 0x00d8d8d8u);
        gdi_dc_fill_rect(dc, 23, 556, 2, 8, 0x00d8d8d8u);
        gdi_dc_fill_rect(dc, 18, 564, 12, 3, COL_MENU_RAIL);

        /* app list column */
        ex_text(dc, g_font_ui, 0x00b8b8b8u, 1, 0, 60, 12, "Recently added");
        for (i = 0; i < 4; i++) {
            i32 y0 = ex_menu_item_y(i);
            int hov = (cx >= EX_MENU_LIST_X0 && cx < EX_MENU_TILES_X &&
                       cy >= y0 && cy < y0 + EX_MENU_ITEM_H);
            if (hov) gdi_dc_fill_rect(dc, 48, y0, 183, EX_MENU_ITEM_H, COL_MENU_HOT);
            ex_draw_app_icon(dc, i == 0 ? 0 : (i == 1 ? 1 : (i == 2 ? 2 : 3)),
                             58, y0 + 11);
            ex_text(dc, g_font_ui, 0x00f0f0f0u, 1, 0, 82, y0 + 11, items[i]);
        }
        ex_text(dc, g_font_ui, 0x00b8b8b8u, 1, 0, 60, 210, "All apps");
        for (i = 0; i < 12; i++) {
            i32 yy = 236 + i * 34;
            if (yy + 18 > EX_MENU_H - 6) break;
            ex_text(dc, g_font_ui, 0x00e0e0e0u, 1, 0, 60, yy, allapps[i]);
        }

        /* live tile area */
        ex_text(dc, g_font_ui, 0x00d8d8d8u, 1, 0, 244, 12, "Life at a glance");
        tx = 244; ty = 40;
        ex_draw_tile(dc, tx, ty, 0x000078d7u, 0, "Microsoft", "Edge");
        ex_draw_tile(dc, tx + 98, ty, 0x000078d7u, 1, "Mail", "");
        ex_draw_tile(dc, tx + 196, ty, 0x000078d7u, 2, "Calendar", "");
        ty = 136;
        ex_draw_tile(dc, tx, ty, 0x00d49a1eu, 3, "File", "Explorer");
        ex_draw_tile(dc, tx + 98, ty, 0x003a6ea5u, 4, "Settings", "");
        ex_draw_tile(dc, tx + 196, ty, 0x002b6cb0u, 5, "Notepad", "");
        ty = 232;
        ex_draw_tile(dc, tx, ty, 0x000078d7u, 6, "Microsoft", "Store");
        ex_draw_tile(dc, tx + 98, ty, 0x000078d7u, 7, "Photos", "");
        ex_draw_tile(dc, tx + 196, ty, 0x000078d7u, 8, "Calculator", "");
        ex_text(dc, g_font_ui, 0x00d8d8d8u, 1, 0, 244, 332, "Play");
        ty = 358;
        ex_draw_tile(dc, tx, ty, 0x00107c10u, 9, "Xbox", "");
        ex_draw_tile(dc, tx + 98, ty, 0x00e3008cu, 10, "Groove", "Music");
        ex_draw_tile(dc, tx + 196, ty, 0x005c2d91u, 11, "Movies & TV", "");
        ex_text(dc, g_font_ui, 0x00d8d8d8u, 1, 0, 244, 460, "Explore");
        ty = 486;
        ex_draw_tile(dc, tx, ty, 0x002b7cd3u, 12, "Weather", "");
        ex_draw_tile(dc, tx + 98, ty, 0x007b2a8au, 13, "OneNote", "");
        ex_draw_tile(dc, tx + 196, ty, 0x0000b7c3u, 14, "Paint 3D", "");
        return 0;
    }
    case WM_LBUTTONDOWN: {
        i32 lx = (i32)(lparam & 0xffff);
        i32 ly = (i32)((lparam >> 16) & 0xffff);
        i32 idx = -1;
        if (lx >= EX_MENU_LIST_X0 && lx < EX_MENU_TILES_X &&
            ly >= EX_MENU_ITEM_Y0 && ly < EX_MENU_ITEM_Y0 + 4 * EX_MENU_ITEM_H) {
            idx = (ly - EX_MENU_ITEM_Y0) / EX_MENU_ITEM_H;
        } else {
            idx = ex_menu_tile_action(lx, ly);
        }
        if (idx >= 0 && idx < 4) {
            ex_close_start_menu();
            ex_open_app(idx);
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
        i32 cw = EX_NP_W - 2, ch = EX_NP_H - 32; /* client size under Win10 1px frame + 31px caption */
        i32 i, line_y = 34, caret_x = 8, caret_y = 34;
        static const char *menus[5] = { "File", "Edit", "Format", "View", "Help" };
        static const i32 mx[5] = { 8, 48, 88, 148, 196 };
        const char *text = g_np_text;

        gdi_dc_fill_rect(dc, 0, 0, cw, ch, 0x00ffffffu);
        /* menu bar */
        for (i = 0; i < 5; i++)
            ex_text(dc, g_font_ui, 0x00000000u, 1, 0, mx[i], 4, menus[i]);
        gdi_dc_fill_rect(dc, 0, 25, cw, 1, 0x00e3e3e3u);

        /* text edit area */
        gdi_set_clip_rect(dc, 0, 27, cw - 17, ch - 24);
        if (text[0]) {
            i32 len = 0, sx = 8, sy = line_y;
            for (i = 0; ; i++) {
                char lb[128];
                int ch2 = (unsigned char)text[i];
                if (ch2 == 0 || ch2 == '\n') {
                    i32 k, tw;
                    if (len > 126) len = 126;
                    for (k = 0; k < len; k++) lb[k] = text[i - len + k];
                    lb[len] = 0;
                    ex_text(dc, g_font_ui, 0x00000000u, 1, 0, sx, sy, lb);
                    tw = gdi_dc_text_extent(dc, lb, 0xffffffffu, NULL, NULL);
                    caret_x = sx + tw;
                    if (caret_x > cw - 20) caret_x = cw - 20;
                    caret_y = sy;
                    len = 0; sy += 20;
                    if (ch2 == 0) break;
                } else {
                    len++;
                }
            }
        }
        /* text caret */
        gdi_dc_fill_rect(dc, caret_x, caret_y, 1, 18, 0x00000000u);
        gdi_reset_clip(dc);

        /* vertical scrollbar */
        {
            i32 sbx = cw - 17, total_h = ch - 24 - 27;
            gdi_dc_fill_rect(dc, sbx, 27, 17, total_h, 0x00f0f0f0u);
            gdi_dc_fill_rect(dc, sbx, 27, 1, total_h, 0x00e0e0e0u);
            /* up arrow */
            gdi_dc_fill_rect(dc, sbx, 27, 17, 17, 0x00f0f0f0u);
            gdi_dc_fill_rect(dc, sbx + 8, 33, 1, 1, 0x00606060u);
            gdi_dc_fill_rect(dc, sbx + 7, 34, 3, 2, 0x00606060u);
            gdi_dc_fill_rect(dc, sbx + 6, 36, 5, 2, 0x00606060u);
            /* down arrow */
            gdi_dc_fill_rect(dc, sbx, ch - 24 - 17, 17, 17, 0x00f0f0f0u);
            gdi_dc_fill_rect(dc, sbx + 6, ch - 24 - 15, 5, 2, 0x00606060u);
            gdi_dc_fill_rect(dc, sbx + 7, ch - 24 - 13, 3, 2, 0x00606060u);
            gdi_dc_fill_rect(dc, sbx + 8, ch - 24 - 11, 1, 1, 0x00606060u);
            /* thumb near top */
            gdi_dc_fill_rect(dc, sbx + 2, 48, 13, 148, 0x00c8c8c8u);
            gdi_dc_fill_rect(dc, sbx + 2, 48, 13, 1, 0x00b0b0b0u);
            gdi_dc_fill_rect(dc, sbx + 2, 195, 13, 1, 0x00b0b0b0u);
            gdi_dc_fill_rect(dc, sbx, ch - 24 - 17, 1, 17, 0x00e0e0e0u);
        }

        /* status bar */
        gdi_dc_fill_rect(dc, 0, ch - 24, cw, 24, 0x00f0f0f0u);
        gdi_dc_fill_rect(dc, 0, ch - 24, cw, 1, 0x00dededeu);
        ex_text(dc, g_font_ui, 0x00333333u, 1, 0, 10, ch - 20, "Ln 1, Col 1");
        ex_text(dc, g_font_ui, 0x00333333u, 1, 0, 190, ch - 20, "100%");
        ex_text(dc, g_font_ui, 0x00333333u, 1, TA_RIGHT, 460, ch - 20, "Windows (CRLF)");
        ex_text(dc, g_font_ui, 0x00333333u, 1, TA_RIGHT, cw - 8, ch - 20, "UTF-8");
        (void)hwnd;
        return 0;
    }
    case WM_CHAR:
        if (wparam == 8) {
            if (g_np_len) g_np_text[--g_np_len] = 0;
        } else if (wparam == 13) {
            if (g_np_len + 2 < sizeof(g_np_text)) { g_np_text[g_np_len++] = '\n'; g_np_text[g_np_len] = 0; }
        } else if (wparam >= 32 && wparam < 127 && g_np_len + 1 < sizeof(g_np_text)) {
            g_np_text[g_np_len++] = (char)wparam;
            g_np_text[g_np_len] = 0;
        }
        w32k_user_invalidate_rect(hwnd, 0, 0, 0, 0, 0);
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
        i32 cw = 720 - 2, ch = 480 - 32;
        static const char *nav[6] = { "Quick access", "Desktop", "Downloads", "Documents", "This PC", "Network" };
        static const char *files[4] = { "Local Disk (C:)", "System Reserved", "Users", "Windows" };
        i32 i;
        gdi_dc_fill_rect(dc, 0, 0, cw, ch, 0x00ffffffu);
        /* top ribbon / address bar */
        gdi_dc_fill_rect(dc, 0, 0, cw, 64, 0x00f7f7f7u);
        gdi_dc_fill_rect(dc, 0, 0, 76, 24, 0x000078d7u);
        ex_text(dc, g_font_ui, 0x00ffffffu, 1, 0, 12, 4, "File");
        ex_text(dc, g_font_ui, 0x00202020u, 1, 0, 92, 4, "Home");
        ex_text(dc, g_font_ui, 0x00202020u, 1, 0, 150, 4, "Share");
        ex_text(dc, g_font_ui, 0x00202020u, 1, 0, 214, 4, "View");
        gdi_dc_fill_rect(dc, 0, 28, cw, 1, 0x00e0e0e0u);
        gdi_dc_fill_rect(dc, 8, 36, cw - 16, 24, 0x00ffffffu);
        gdi_dc_fill_rect(dc, 8, 36, cw - 16, 1, 0x00c8c8c8u);
        gdi_dc_fill_rect(dc, 8, 59, cw - 16, 1, 0x00c8c8c8u);
        gdi_dc_fill_rect(dc, 8, 36, 1, 24, 0x00c8c8c8u);
        gdi_dc_fill_rect(dc, cw - 9, 36, 1, 24, 0x00c8c8c8u);
        ex_text(dc, g_font_ui, 0x00202020u, 1, 0, 18, 40, "> This PC > Local Disk (C:)");
        gdi_dc_fill_rect(dc, 0, 64, cw, 1, 0x00e0e0e0u);
        /* left navigation pane */
        gdi_dc_fill_rect(dc, 0, 65, 178, ch - 65, 0x00f2f2f2u);
        gdi_dc_fill_rect(dc, 178, 65, 1, ch - 65, 0x00e0e0e0u);
        for (i = 0; i < 6; i++) {
            if (i == 0) gdi_dc_fill_rect(dc, 4, 74 + i * 30, 170, 26, 0x00e5f1fbu);
            ex_text(dc, g_font_ui, 0x00202020u, 1, 0, 16, 78 + i * 30, nav[i]);
        }
        /* file list */
        ex_text(dc, g_font_ui, 0x00303030u, 1, 0, 192, 74, "Name");
        gdi_dc_fill_rect(dc, 190, 96, cw - 202, 1, 0x00e5e5e5u);
        for (i = 0; i < 4; i++) {
            if (i == 0) gdi_dc_fill_rect(dc, 190, 102 + i * 32, cw - 202, 28, 0x00e5f1fbu);
            ex_draw_app_icon(dc, 0, 196, 108 + i * 32);
            ex_text(dc, g_font_ui, 0x00202020u, 1, 0, 220, 108 + i * 32, files[i]);
        }
        return 0;
    }
    return 0;
}

static i64 ex_terminal_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)hwnd; (void)lparam;
    if (msg == WM_PAINT) {
        u64 dc = wparam;
        i32 cw = 660 - 2, ch = 420 - 32;
        gdi_dc_fill_rect(dc, 0, 0, cw, ch, 0x000c0c0cu);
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
        i32 cw = 640 - 2, ch = 440 - 32;
        static const char *nav[5] = { "System", "Devices", "Network & Internet", "Personalization", "Accounts" };
        i32 i;
        gdi_dc_fill_rect(dc, 0, 0, cw, ch, 0x00f3f3f3u);
        ex_text(dc, g_font_ui, 0x00202020u, 1, 0, 14, 14, "Settings");
        gdi_dc_fill_rect(dc, 0, 52, 168, ch - 52, 0x00ffffffu);
        gdi_dc_fill_rect(dc, 168, 52, 1, ch - 52, 0x00e0e0e0u);
        for (i = 0; i < 5; i++) {
            if (i == 0) gdi_dc_fill_rect(dc, 4, 70 + i * 40, 160, 34, 0x00e5f1fbu);
            ex_text(dc, g_font_ui, 0x00202020u, 1, 0, 16, 78 + i * 40, nav[i]);
        }
        ex_text(dc, g_font_ui, 0x00202020u, 1, 0, 190, 84, "Display");
        ex_text(dc, g_font_ui, 0x00505050u, 1, 0, 190, 120, "Display information");
        ex_text(dc, g_font_ui, 0x00505050u, 1, 0, 206, 154, "Display: 1280 x 720 (32 bpp software surface)");
        ex_text(dc, g_font_ui, 0x00505050u, 1, 0, 206, 182, "Scale and layout: 100% (recommended)");
        ex_text(dc, g_font_ui, 0x00505050u, 1, 0, 206, 210, "Orientation: Landscape");
        ex_text(dc, g_font_ui, 0x00505050u, 1, 0, 206, 238, "Multiple displays: Windows 10 hero wallpaper");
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
            g_notepad = ex_create_app_window("Notepad", "Untitled - Notepad",
                                             EX_NP_X, EX_NP_Y, EX_NP_W, EX_NP_H, 0x00ffffffu, 5);
        } else {
            if (mini) w32k_user_show_window(g_notepad, 9);
            w32k_set_foreground_window(g_notepad);
        }
        break;
    }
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

    g_font_ui = gdi_get_stock_object(17);

    g_progman = w32k_user_create_window(w32k_current_desktop(), 0, "Progman", "Program Manager",
                                        WS_POPUP | WS_VISIBLE, WS_EX_NOACTIVATE,
                                        0, 0, EX_W, EX_H, 0, 0);
    if (!g_progman) return 0;
    win32k_display_set_window_bg(g_progman, 0x000839u);

    g_taskbar = w32k_user_create_window(w32k_current_desktop(), 0, "Shell_TrayWnd", "Taskbar",
                                        WS_POPUP | WS_VISIBLE, WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                                        0, EX_TASKBAR_Y, EX_W, EX_TASKBAR_H, 0, 0);
    if (!g_taskbar) return 0;
    win32k_display_set_window_bg(g_taskbar, COL_TASKBAR);

    g_start_btn = w32k_user_create_window(w32k_current_desktop(), g_taskbar, "StartButton", "Start",
                                          WS_CHILD | WS_VISIBLE, 0,
                                          EX_START_BTN_X, EX_TASKBAR_Y, EX_START_BTN_W, EX_TASKBAR_H, 0, 0);
    if (!g_start_btn) return 0;
    win32k_display_set_window_bg(g_start_btn, COL_TASKBAR);

    g_start_menu = w32k_user_create_window(w32k_current_desktop(), 0, "StartMenu", "Start",
                                           WS_POPUP, WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                                           EX_START_MENU_X, EX_START_MENU_Y, EX_MENU_W, EX_MENU_H, 0, 0);
    if (!g_start_menu) return 0;
    win32k_display_set_window_bg(g_start_menu, COL_MENU_BG);
    w32k_user_show_window(g_start_menu, 0 /* SW_HIDE */);

    g_ex_inited = 1;
    (void)desk;
    explorer_refresh();
    return 1;
}

static void ex_sync_tasks(void)
{
    u32 i;
    for (i = 0; i < 8; i++) {
        if (g_tasks[i].app && !w32k_window_info(g_tasks[i].app, NULL, NULL, NULL, NULL)) {
            if (g_tasks[i].btn && w32k_window_info(g_tasks[i].btn, NULL, NULL, NULL, NULL))
                w32k_user_destroy_window(g_tasks[i].btn);
            g_tasks[i].btn = 0;
            g_tasks[i].app = 0;
        }
    }
    while (g_task_count && !g_tasks[g_task_count - 1].app) g_task_count--;
}

int explorer_refresh(void)
{
    int painted;
    static u64 last_fg = 0;
    static u32 last_mini = 0;
    u64 fg;
    u32 i, mini_mask = 0;
    if (!g_ex_inited) return 0;
    ex_sync_tasks();
    /* Task buttons show foreground (accent bar) and minimized (dim title)
     * state, like Win10 taskbar; repaint them when either state changes. */
    fg = w32k_get_foreground_window();
    for (i = 0; i < 8; i++) {
        u32 vis = 0, mini = 0, maxi = 0;
        if (g_tasks[i].app &&
            w32k_window_get_visible(g_tasks[i].app, &vis, &mini, &maxi) && mini)
            mini_mask |= (1u << i);
    }
    if (fg != last_fg || mini_mask != last_mini) {
        last_fg = fg;
        last_mini = mini_mask;
        for (i = 0; i < 8; i++)
            if (g_tasks[i].btn)
                w32k_user_invalidate_rect(g_tasks[i].btn, 0, 0, 0, 0, 1);
    }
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

/* Deterministic shell showcase used by the desktop screenshot probe.
 * mode 1: Notepad (Win10 light theme) with sample text + cursor in client.
 * mode 2: Notepad behind the opened Start menu + cursor on Start button.
 * mode 3: File Explorer window open in front (Win10 shell showcase). */
int explorer_showcase(u32 mode)
{
    static const char demo[] =
        "Hello NT10! Real Win32k USER/GDI desktop - Windows 10 22H2 shell.\n"
        "This document is rendered by the NT10 kernel GDI engine in a real window.\n"
        "Compositor: 1280 x 720 32bpp software surface, Win10 caption metrics.\n"
        "Windows 10 shell: hero wallpaper, dark taskbar, Start tiles and light Notepad.";
    u32 i;
    if (!explorer_init()) return 0;
    if (mode == 1) {
        ex_close_start_menu();
        if (!w32k_window_info(g_notepad, NULL, NULL, NULL, NULL)) ex_open_app(3);
        else w32k_set_foreground_window(g_notepad);
        for (i = 0; demo[i] && i + 1 < sizeof(g_np_text); i++) g_np_text[i] = demo[i];
        g_np_len = i;
        g_np_text[i] = 0;
        w32k_user_invalidate_rect(g_notepad, 0, 0, 0, 0, 0);
        win32k_input_mouse_move(620, 300);
        explorer_refresh();
        return 1;
    }
    if (mode == 2) {
        if (!w32k_window_info(g_notepad, NULL, NULL, NULL, NULL)) ex_open_app(3);
        if (!g_menu_open) ex_toggle_start_menu();
        win32k_input_mouse_move(24, 700);
        explorer_refresh();
        return 1;
    }
    if (mode == 3) {
        ex_close_start_menu();
        if (w32k_window_info(g_notepad, NULL, NULL, NULL, NULL))
            w32k_user_show_window(g_notepad, 6 /* SW_MINIMIZE */);
        if (!w32k_window_info(g_fileexp, NULL, NULL, NULL, NULL)) ex_open_app(0);
        else w32k_set_foreground_window(g_fileexp);
        win32k_input_mouse_move(420, 280);
        explorer_refresh();
        return 1;
    }
    return 0;
}

void explorer_click_start(void) { win32k_input_inject_click(24, 700); }
void explorer_click_task_slot(u32 slot)
{
    if (slot < 8 && g_tasks[slot].btn)
        win32k_input_inject_click(ex_task_button_x(slot) + EX_TASK_BTN_W / 2,
                                  EX_TASK_BTN_Y + EX_TASK_BTN_H / 2);
}

/* ---------------- selftest ---------------- */
int win32k_explorer_selftest(void)
{
    int ok = 1;
    u64 np, btn;
    u32 vis = 0, mini = 0, maxi = 0;
    u32 launches0;

    if (!explorer_init()) ok = 0;
    /* desktop: real Win10 wallpaper from Progman, Recycle Bin not covering (2,2) */
    if (win32k_display_pixel(2, 2) != win32k_display_wallpaper_pixel(2, 2)) ok = 0;
    /* taskbar: dark #1f1f1f background top + body */
    if (win32k_display_pixel(600, 700) != 0x001f1f1fu) ok = 0;
    if (win32k_display_pixel(600, 680) != 0x001f1f1fu) ok = 0;
    /* start button background near its left edge (outside the white logo) */
    if (win32k_display_pixel(4, 686) != 0x001f1f1fu) ok = 0;
    if (explorer_start_menu_open() != 0) ok = 0;

    /* click Start: dark Win10 Start menu opens with app list + tile area colors */
    explorer_click_start();
    explorer_pump(64);
    if (explorer_start_menu_open() != 1) ok = 0;
    if (win32k_display_pixel(200, 420) != 0x00242424u) ok = 0;
    if (win32k_display_pixel(304, 665) != 0x00191919u) ok = 0;

    /* click Start again: menu closes, desktop wallpaper shows through */
    explorer_click_start();
    explorer_pump(64);
    if (explorer_start_menu_open() != 0) ok = 0;
    if (win32k_display_pixel(200, 420) != win32k_display_wallpaper_pixel(200, 420)) ok = 0;

    /* open menu, launch Notepad (app list item 3 center) */
    launches0 = explorer_launch_count();
    explorer_click_start();
    explorer_pump(64);
    win32k_input_inject_click(140, EX_START_MENU_Y + ex_menu_item_y(3) + EX_MENU_ITEM_H / 2);
    explorer_pump(64);
    np = explorer_hwnd_notepad();
    if (!np) ok = 0;
    if (explorer_launch_count() != launches0 + 1) ok = 0;
    if (explorer_start_menu_open() != 0) ok = 0;
    if (!w32k_window_get_visible(np, &vis, &mini, &maxi) || !vis || mini || maxi) ok = 0;
    if (w32k_get_foreground_window() != np) ok = 0;
    /* Notepad: white client, white active Win10 caption, accent-blue 1px frame */
    if (win32k_display_pixel(500, 300) != 0x00ffffffu) ok = 0;
    if (win32k_display_pixel(500, 104) != 0x00ffffffu) ok = 0;
    if (win32k_display_pixel(260, 300) != 0x000078d7u) ok = 0;
    btn = explorer_task_button(0);
    if (!btn || explorer_task_app(0) != np) ok = 0;

    /* keyboard input to notepad through focus + WM_CHAR */
    w32k_set_foreground_window(np);
    win32k_input_inject_key(0x41, 1, 0);
    win32k_input_inject_key(0x41, 0, 1);
    explorer_pump(64);
    if (explorer_launch_count() != launches0 + 1) ok = 0;

    /* minimize Notepad via Win10 46px caption minimize button: rect 260,100,900,580 */
    win32k_input_inject_click(EX_NP_X + EX_NP_W - 1 - 92 - 23, EX_NP_Y + 1 + 15);
    explorer_pump(64);
    if (!w32k_window_get_visible(np, &vis, &mini, &maxi) || !mini) ok = 0;
    /* minimized window is not composited: its area shows desktop wallpaper */
    if (win32k_display_pixel(500, 300) != win32k_display_wallpaper_pixel(500, 300)) ok = 0;

    /* click its task button: restores + foregrounds the window */
    explorer_click_task_slot(0);
    explorer_pump(64);
    if (!w32k_window_get_visible(np, &vis, &mini, &maxi) || !vis || mini) ok = 0;
    if (w32k_get_foreground_window() != np) ok = 0;
    if (win32k_display_pixel(500, 300) != 0x00ffffffu) ok = 0;

    /* close Notepad via Win10 caption close X: window and task mapping cleaned */
    win32k_input_inject_click(EX_NP_X + EX_NP_W - 1 - 23, EX_NP_Y + 1 + 15);
    explorer_pump(64);
    if (w32k_window_info(np, NULL, NULL, NULL, NULL)) ok = 0;
    if (win32k_display_pixel(500, 300) != win32k_display_wallpaper_pixel(500, 300)) ok = 0;
    /* stale task button click removes it and does not crash */
    explorer_click_task_slot(0);
    explorer_pump(64);

    /* open Terminal (app list item 2) to verify menu launch path of a 2nd class */
    explorer_click_start();
    explorer_pump(64);
    win32k_input_inject_click(140, EX_START_MENU_Y + ex_menu_item_y(2) + EX_MENU_ITEM_H / 2);
    explorer_pump(64);
    if (!w32k_window_get_visible(explorer_task_app(0), &vis, &mini, &maxi) || !vis) ok = 0;
    if (win32k_display_pixel(360, 300) != 0x000c0c0cu) ok = 0;
    {
        u64 term = explorer_task_app(0);
        w32k_user_destroy_window(term);
        explorer_pump(64);
    }

    kprintf("[win32k-explorer] Win10 wallpaper/RecycleBin + taskbar/search/tray + StartMenu tiles + Win10 Notepad/caption + task buttons : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
