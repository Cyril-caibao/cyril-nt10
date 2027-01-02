/* win32k_syscall.c — NT10 Win32k USER/GDI syscall dispatcher (round 23).
 * Syscall numbers 0x1000..0x1523 are the real Win10 19045 win32u.dll stub
 * numbers recovered from the original win32u.dll with REA
 * (analysis/win32u_syscall_map.csv, 1316 entries).  The dispatcher maps the
 * subset implementable with the NT10 kernel's 6-register syscall ABI onto
 * win32k_core/user/display/input/explorer/gdi modules.
 *
 * Bridge v1 ABI notes (documented in docs/HANDOFF_DESKTOP_USER_20270102.md):
 *  - Pointers are accessed directly (NT10 has a single kernel-mapped address
 *    space on this branch; ProbeForRead/copy-in must be added when user CR3
 *    isolation lands).
 *  - APIs whose Win10 stubs take more than 6 arguments (CreateWindowExW 12,
 *    BitBlt 9, ExtTextOutW 8, CreateDIBSection 6+, SetWindowPos 7, ...) either
 *    use the first 6 register arguments or get NT10-private bridge syscall
 *    numbers in 0x1F00..0x1F3F (no win32u stub exists for those internal
 *    operations); nt10_user32.dll / nt10_gdi32.dll are built against this
 *    table and the numbering is listed below.
 *  - 0x1F00..0x1F1F: GDI private bridge calls.
 *  - 0x1F20..0x1F3F: USER private bridge calls.
 * Hooking: win32k_syscall_install(1) enables dispatch through
 * reactos_desktop_syscall (see src/reactos_desktop.c); syscall.c's
 * `if (nr >= 0x1000 && nr < 0x2000) return reactos_desktop_syscall(...)`
 * stays untouched.
 */
#include "nt10.h"
#include "compat_abi.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

#define STATUS_NOT_IMPLEMENTED 0xC0000002u
#define STATUS_INVALID_PARAMETER 0xC000000Du

/* ---- core ---- */
extern u64 w32k_create_rect_rgn(i32 l, i32 t, i32 r, i32 b);
extern int w32k_window_info(u64 hwnd, const char **cls, const char **title, u64 *parent, u32 *style);
extern int w32k_window_get_style(u64 hwnd, u32 *style);
extern int w32k_window_set_style(u64 hwnd, u32 style);
extern int w32k_window_get_exstyle(u64 hwnd, u32 *exstyle);
extern int w32k_window_set_exstyle(u64 hwnd, u32 exstyle);
extern int w32k_window_set_thread(u64 hwnd, u32 tid, u32 pid);
extern u32 w32k_window_thread(u64 hwnd);
extern u32 w32k_window_pid(u64 hwnd);
extern int w32k_window_get_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b);
extern int w32k_window_client_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b);
extern int w32k_window_get_visible(u64 hwnd, u32 *visible, u32 *minimized, u32 *maximized);
extern int w32k_window_get_z(u64 hwnd);
extern int w32k_window_validate(u64 hwnd);
extern int w32k_window_dirty_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b, u32 *erase);
extern int w32k_window_set_z_top(u64 hwnd);
extern u32 w32k_enum_desktop_windows(u64 desktop, u64 *out, u32 cap);
extern u64 w32k_current_desktop(void);
extern u64 w32k_current_winsta(void);
extern int w32k_window_set_parent(u64 hwnd, u64 new_parent, u64 *old_parent);
extern u64 w32k_child_window_from_point_ex(u64 parent, i32 x, i32 y, u32 flags);
extern u64 w32k_window_at_point(i32 x, i32 y, int *ht_out);
extern u64 w32k_switch_desktop(u64 desktop);
extern u64 w32k_desktop_by_name(u64 winsta, const char *name);
extern u64 w32k_thread_desktop(u32 tid);
extern int w32k_set_thread_desktop(u32 tid, u64 desktop);
extern u64 w32k_create_desktop(u64 winsta, const char *name);
extern u64 w32k_create_winsta(const char *name);

/* ---- user ---- */
extern int w32k_register_class(const char *name, void *proc);
extern int w32k_register_class_ex(const char *name, void *proc, u32 style,
                                  u64 hinstance, u64 hicon, u64 hcursor,
                                  u64 hbr_background, const char *menu, u64 hicon_sm);
extern int w32k_class_query(const char *name, u32 *style, u64 *hinstance, u64 *hicon,
                            u64 *hcursor, u64 *hbr_background, char *menu, u32 menucap,
                            u64 *hicon_sm);
extern int w32k_unregister_class(const char *name);
extern i64 w32k_def_window_proc(u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern u64 w32k_user_create_window(u64 desktop, u64 parent, const char *cls, const char *title,
                                   u32 style, u32 exstyle, i32 x, i32 y, i32 w, i32 h,
                                   u32 tid, u32 pid);
extern int w32k_user_show_window(u64 hwnd, int cmd);
extern int w32k_user_destroy_window(u64 hwnd);
extern int w32k_user_set_window_pos(u64 hwnd, i32 x, i32 y, i32 cx, i32 cy, u32 flags, u64 insert_after);
extern int w32k_user_move_window(u64 hwnd, i32 x, i32 y, i32 cx, i32 cy);
extern int w32k_user_set_window_text(u64 hwnd, const char *text);
extern int w32k_user_get_window_text(u64 hwnd, char *buf, u32 cap);
extern int w32k_user_invalidate_rect(u64 hwnd, i32 l, i32 t, i32 r, i32 b, int erase);
extern int w32k_user_begin_paint(u64 hwnd, u64 *hdc, i32 *l, i32 *t, i32 *r, i32 *b, u32 *erase);
extern int w32k_user_end_paint(u64 hwnd);
extern int w32k_user_paint_dirty_windows(void);
extern int w32k_post_message(u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern int w32k_send_message(u64 hwnd, u32 msg, u64 wparam, i64 lparam, i64 *result);
extern int w32k_post_thread_message(u32 tid, u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern void w32k_post_quit_message(i32 exit_code);
extern int w32k_user_fetch_message(u64 hwnd, u32 min, u32 max, void *out48, u32 remove);
extern i64 w32k_user_dispatch_msg48(const void *in48);
extern int w32k_set_timer(u64 hwnd, u32 id, u32 elapse, u32 *existing);
extern int w32k_kill_timer(u64 hwnd, u32 id);
extern u32 w32k_pump_timers(void);
extern u32 w32k_thread_queue_status(u32 tid);
extern u32 w32k_get_current_tid(void);
extern u64 w32k_get_focus(void);
extern int w32k_set_focus(u64 hwnd);
extern u64 w32k_get_active_window(void);
extern int w32k_set_active_window(u64 hwnd);
extern u64 w32k_get_foreground_window(void);
extern int w32k_set_foreground_window(u64 hwnd);
extern int w32k_window_set_enabled(u64 hwnd, int enable);
extern u64 w32k_user_get_dc(u64 hwnd);

/* ---- display ---- */
extern int win32k_display_init(void);
extern int win32k_display_composite(void);
extern u64 win32k_display_primary_dc(void);
extern u64 win32k_display_window_dc(u64 hwnd);
extern u32 win32k_display_window_pixel(u64 hwnd, i32 x, i32 y);
extern u32 win32k_display_pixel(i32 x, i32 y);
extern u32 win32k_display_wallpaper_pixel(i32 x, i32 y);
extern int win32k_display_dump_serial(u32 tag);

/* ---- input ---- */
extern void win32k_input_init(void);
extern int win32k_input_set_cursor_pos(i32 x, i32 y);
extern i32 win32k_input_cursor_x(void);
extern i32 win32k_input_cursor_y(void);
extern int win32k_input_show_cursor(int bshow);
extern int win32k_input_cursor_visible(void);
extern int win32k_input_show_count(void);
extern void win32k_input_mouse_move(i32 x, i32 y);
extern void win32k_input_mouse_button(int btn, int down);
extern void win32k_input_key_event(u32 vk, int down);
extern i32 win32k_input_get_key_state(int vk);
extern i32 win32k_input_get_async_key_state(int vk);
extern u64 win32k_input_get_capture(void);
extern u64 win32k_input_set_capture(u64 hwnd);

/* ---- explorer ---- */
extern int explorer_init(void);
extern int explorer_refresh(void);
extern int explorer_showcase(u32 mode);
extern u64 explorer_hwnd_progman(void);
extern u64 explorer_hwnd_notepad(void);

/* ---- gdi ---- */
extern u64 gdi_create_rect_rgn(i32 l, i32 t, i32 r, i32 b);
extern u64 gdi_combine_rgn(u64 dst, u64 src1, u64 src2, int mode);
extern int gdi_delete_object(u64 obj);
extern u64 gdi_create_solid_brush(u32 color);
extern u64 gdi_create_pen(u32 style, i32 width, u32 color);
extern u64 gdi_create_font(i32 height, i32 width, u32 weight, u32 italic, u32 underline, u32 strike, const char *face);
extern u64 gdi_get_stock_object(int id);
extern u64 gdi_select_object(u64 hdc, u64 obj);
extern u64 gdi_create_dib(u32 w, u32 h, u32 bpp, void **bits_out);
extern u64 gdi_create_dc(u64 bitmap);
extern int gdi_delete_dc(u64 hdc);
extern int gdi_delete_bitmap(u64 hbmp);
extern int gdi_dc_fill_rect(u64 hdc, i32 x, i32 y, i32 w, i32 h, u32 color);
extern int gdi_dc_fill_rect_brush(u64 hdc, i32 x, i32 y, i32 w, i32 h);
extern int gdi_dc_rectangle(u64 hdc, i32 l, i32 t, i32 r, i32 b);
extern int gdi_dc_ellipse(u64 hdc, i32 l, i32 t, i32 r, i32 b);
extern int gdi_dc_move_to_ex(u64 hdc, i32 x, i32 y, i32 *ox, i32 *oy);
extern int gdi_dc_line_to(u64 hdc, i32 x, i32 y);
extern int gdi_dc_text_out(u64 hdc, i32 x, i32 y, const char *text, u32 count);
extern int gdi_dc_ext_text_out(u64 hdc, i32 x, i32 y, u32 opts, const i32 *rect,
                               const char *text, u32 count);
extern i32 gdi_dc_text_extent(u64 hdc, const char *text, u32 count, i32 *h_out, i32 *cy_out);
extern int gdi_dc_bitblt(u64 hdc, i32 dx, i32 dy, i32 w, i32 h, u64 src_dc, i32 sx, i32 sy);
extern u32 gdi_set_text_color(u64 hdc, u32 color);
extern u32 gdi_set_bk_color(u64 hdc, u32 color);
extern int gdi_set_bk_mode(u64 hdc, int mode);
extern u32 gdi_set_text_align(u64 hdc, u32 align);
extern int gdi_dc_get_bitmap(u64 hdc, u64 *bmp);
extern u32 gdi_dc_get_pixel(u64 hdc, i32 x, i32 y);
extern int gdi_dc_set_clip_client(u64 hdc, i32 l, i32 t, i32 r, i32 b);
extern int gdi_dc_reset_clip(u64 hdc);

static u32 g_ws_calls, g_ws_unhandled, g_ws_last_nr;
static int g_ws_installed;
static int g_ws_inited;

void win32k_syscall_init(void)
{
    if (g_ws_inited) return;
    win32k_display_init();
    win32k_input_init();
    g_ws_calls = 0; g_ws_unhandled = 0; g_ws_last_nr = 0;
    g_ws_inited = 1;
}

int win32k_syscall_install(int enable)
{
    g_ws_installed = enable ? 1 : 0;
    return g_ws_installed;
}
int win32k_syscall_installed(void) { return g_ws_installed; }
u32 win32k_syscall_call_count(void) { return g_ws_calls; }
u32 win32k_syscall_unhandled_count(void) { return g_ws_unhandled; }
u32 win32k_syscall_last_nr(void) { return g_ws_last_nr; }

/* ---------------- small memory/string helpers (bridge v1: direct) ---------- */
static u32 ws_rd_u32(u64 p) { return p ? *(const u32 *)(p) : 0; }
static i32 ws_rd_i32(u64 p) { return p ? *(const i32 *)(p) : 0; }
static u64 ws_rd_u64(u64 p) { return p ? *(const u64 *)(p) : 0; }
static void ws_wr_u32(u64 p, u32 v) { if (p) *(u32 *)p = v; }
static void ws_wr_i32(u64 p, i32 v) { if (p) *(i32 *)p = v; }
static void ws_wr_u64(u64 p, u64 v) { if (p) *(u64 *)p = v; }

static void ws_rd_rect(u64 p, i32 *l, i32 *t, i32 *r, i32 *b)
{
    if (!p) { *l = *t = *r = *b = 0; return; }
    *l = *(const i32 *)(p + 0); *t = *(const i32 *)(p + 4);
    *r = *(const i32 *)(p + 8); *b = *(const i32 *)(p + 12);
}
static void ws_wr_rect(u64 p, i32 l, i32 t, i32 r, i32 b)
{
    if (!p) return;
    *(i32 *)(p + 0) = l; *(i32 *)(p + 4) = t;
    *(i32 *)(p + 8) = r; *(i32 *)(p + 12) = b;
}

static u32 ws_wcs_to_ascii(u64 wptr, char *out, u32 cap, i32 count)
{
    u32 i = 0;
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!wptr) return 0;
    if (count < 0) {
        const u16 *w = (const u16 *)wptr;
        while (i + 1 < cap && w[i]) { out[i] = (char)(w[i] & 0x7f); i++; }
    } else {
        const u16 *w = (const u16 *)wptr;
        u32 n = (u32)count;
        while (i < n && i + 1 < cap) { out[i] = (char)(w[i] & 0x7f); i++; }
    }
    out[i] = 0;
    return i;
}

static u32 ws_ascii_to_wcs(const char *s, u64 wptr, u32 maxc)
{
    u32 i = 0;
    if (!wptr || !maxc) return 0;
    if (!s) s = "";
    while (i + 1 < maxc && s[i]) { ((u16 *)wptr)[i] = (u16)(u8)s[i]; i++; }
    ((u16 *)wptr)[i] = 0;
    return i;
}

/* ---------------- message helpers ---------------- */
static i64 ws_get_message(u64 msgptr, u64 hwnd, u32 min, u32 max)
{
    u8 buf[64];
    memset(buf, 0, sizeof(buf));
    if (!msgptr) return 0;
    if (!w32k_user_fetch_message(hwnd, min, max, buf, 1)) return 0;
    memcpy((void *)msgptr, buf, 48);
    if (*(u64 *)(msgptr + 8) == 0x0012u /* WM_QUIT */) return 0;
    return 1;
}

/* ---------------- prop table for GetProp/SetProp/RemoveProp ---------- */
typedef struct {
    u32 used;
    u64 hwnd;
    char name[32];
    u64 data;
} ws_prop_t;
static ws_prop_t g_props[32];

static int ws_streq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static void ws_strcpy(char *d, const char *s, u32 cap)
{
    u32 i = 0;
    if (!d || !cap) return;
    if (s) while (s[i] && i + 1 < cap) { d[i] = s[i]; i++; }
    d[i] = 0;
}

/* ---------------- USER dispatch ---------------- */
static u64 ws_user_get_window_long(u64 hwnd, i32 index)
{
    u32 st = 0;
    if (index == -16 /* GWL_STYLE */) {
        if (w32k_window_get_style(hwnd, &st)) return (u64)st;
        return 0;
    }
    if (index == -20 /* GWL_EXSTYLE */) {
        if (w32k_window_get_exstyle(hwnd, &st)) return (u64)st;
        return 0;
    }
    return 0;
}

static u64 ws_set_window_long(u64 hwnd, i32 index, u64 val)
{
    u64 old = ws_user_get_window_long(hwnd, index);
    if (index == -16) w32k_window_set_style(hwnd, (u32)val);
    else if (index == -20) w32k_window_set_exstyle(hwnd, (u32)val);
    return old;
}

static u64 ws_find_window(u64 parent, u64 after, u64 clsptr, u64 titleptr)
{
    u64 wins[128];
    u32 n, i, start = 0, found_after = (after == 0);
    const char *cls = 0, *title = 0, *pcls = 0, *ptitle = 0;
    const char *want_cls = clsptr ? (const char *)clsptr : NULL;
    const char *want_title = titleptr ? (const char *)titleptr : NULL;
    u64 wparent = 0;
    n = w32k_enum_desktop_windows(w32k_current_desktop(), wins, 128);
    for (i = 0; i < n; i++) {
        u64 p = 0;
        if (!w32k_window_info(wins[i], &pcls, &ptitle, &p, NULL)) continue;
        if (!found_after) {
            if (wins[i] == after) found_after = 1;
            continue;
        }
        if (parent == 0) { if (p != 0) continue; }
        else { if (p != parent) continue; }
        if (want_cls && want_cls[0] && !ws_streq(want_cls, pcls)) continue;
        if (want_title && want_title[0] && !ws_streq(want_title, ptitle)) continue;
        (void)cls; (void)title; (void)start; (void)wparent;
        return wins[i];
    }
    return 0;
}

static u64 ws_user_dispatch(u32 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6)
{
    switch (nr) {
    case 0x1000: /* NtUserGetThreadState */
        return 0;
    case 0x1001: /* NtUserPeekMessage(msg, hwnd, min, max, flags) */
        if (!a1) return 0;
        return w32k_user_fetch_message(a2, (u32)a3, (u32)a4, (void *)a1, (a5 & 1) ? 1 : 0);
    case 0x1007: { /* NtUserMessageCall(hwnd,msg,wp,lp,resultOut,type) */
        i64 res = 0;
        if (!w32k_send_message(a1, (u32)a2, a3, (i64)a4, &res)) return 0;
        if (a5) ws_wr_u64(a5, (u64)res);
        return (u64)res;
    }
    case 0x1006: /* NtUserGetMessage(msg, hwnd, min, max) */
        return ws_get_message(a1, a2, (u32)a3, (u32)a4);
    case 0x100f: /* NtUserPostMessage(hwnd, msg, wp, lp) */
        return w32k_post_message(a1, (u32)a2, a3, (i64)a4);
    case 0x1014: { /* NtUserWindowFromPoint(x, y) */
        return w32k_window_at_point((i32)a1, (i32)a2, 0);
    }
    case 0x1022: /* NtUserGetProcessWindowStation() */
        return w32k_current_winsta();
    case 0x1055: { /* NtUserGetClipboardSequenceNumber() */
        static u32 seq = 0;
        return (u64)seq;
    }
    case 0x1058: { /* NtUserGetKeyboardLayoutList(n, list) */
        if (a2 && a1) ((u32 *)a2)[0] = 0x04090409u; /* en-US HKL */
        return 1;
    }
    case 0x1075: { /* NtUserSetParent(hwnd, newParent) */
        u64 oldp = 0;
        if (!w32k_window_set_parent(a1, a2, &oldp)) return 0;
        return oldp;
    }
    case 0x13b1: /* NtUserChildWindowFromPointEx(hwnd, x, y, flags) */
        return w32k_child_window_from_point_ex(a1, (i32)a2, (i32)a3, (u32)a4);
    case 0x13fe: /* NtUserGetCursor() -> stock arrow handle */
        return 1;
    case 0x1108: /* NtUserPaintDesktop(hdc): composite display */
        win32k_display_composite();
        return 1;
    case 0x1036: /* NtUserDispatchMessage(msg*) */
        return (u64)w32k_user_dispatch_msg48((const void *)a1);
    case 0x100d: /* NtUserTranslateMessage */
        return 0;
    case 0x100c: /* NtUserWaitMessage */
        w32k_pump_timers();
        return 1;
    case 0x1486: { /* MsgWaitForMultipleObjectsEx(n, handles, timeout, mask, flags) */
        u32 qs;
        w32k_pump_timers();
        qs = w32k_thread_queue_status(w32k_get_current_tid());
        if (qs & ((u32)a4 ? (u32)a4 : 0xffu)) return 0; /* WAIT_OBJECT_0 */
        return 0x102; /* WAIT_TIMEOUT */
    }
    case 0x1432: /* NtUserGetQueueStatus(flags) */
    case 0x1433: {
        u32 qs = w32k_thread_queue_status(w32k_get_current_tid());
        return (u64)(qs & (u32)a1);
    }
    case 0x1017: { /* NtUserBeginPaint(hwnd, PAINTSTRUCT*) */
        u64 hdc = 0;
        i32 l = 0, t = 0, r = 0, b = 0;
        u32 er = 0;
        if (!w32k_user_begin_paint(a1, &hdc, &l, &t, &r, &b, &er)) return 0;
        if (a2) {
            u8 *ps = (u8 *)a2;
            memset(ps, 0, 72);
            *(u64 *)(ps + 0) = hdc;
            *(u32 *)(ps + 8) = er;
            *(i32 *)(ps + 12) = l; *(i32 *)(ps + 16) = t;
            *(i32 *)(ps + 20) = r; *(i32 *)(ps + 24) = b;
        }
        return hdc;
    }
    case 0x1019: /* NtUserEndPaint(hwnd, ps) */
        return (u64)w32k_user_end_paint(a1);
    case 0x1004: { /* NtUserInvalidateRect(hwnd, rect*, erase) */
        i32 l, t, r, b;
        if (!a1) return 0;
        ws_rd_rect(a2, &l, &t, &r, &b);
        return (u64)w32k_user_invalidate_rect(a1, l, t, r, b, (int)a3);
    }
    case 0x10c1: /* NtUserValidateRect */
        return (u64)w32k_window_validate(a1);
    case 0x1053: { /* NtUserGetUpdateRect(hwnd, rect*, erase) */
        i32 wl, wt, wr, wb, cl, ct, cr, cb, dl, dt, dr, db;
        u32 er = 0;
        if (!a1) return 0;
        if (!w32k_window_dirty_rect(a1, &dl, &dt, &dr, &db, &er)) {
            if (a2) ws_wr_rect(a2, 0, 0, 0, 0);
            return 0;
        }
        if (!w32k_window_get_rect(a1, &wl, &wt, &wr, &wb)) return 0;
        if (!w32k_window_client_rect(a1, &cl, &ct, &cr, &cb)) { cl = wl; ct = wt; cr = wr; cb = wb; }
        /* dirty rect is stored in window-surface coords; report client coords */
        dl -= (cl - wl); dr -= (cl - wl);
        dt -= (ct - wt); db -= (ct - wt);
        if (dl < 0) dl = 0;
        if (dt < 0) dt = 0;
        if (dr > cr - cl) dr = cr - cl;
        if (db > cb - ct) db = cb - ct;
        if (dr < dl) dr = dl;
        if (db < dt) db = dt;
        if (a2) ws_wr_rect(a2, dl, dt, dr, db);
        (void)a3; /* bErase only affects background erase on the next WM_PAINT */
        return 1;
    }
    case 0x1060: /* NtUserGetSystemMenu(hwnd, bRevert) -> window menu proxy */
        return a1;
    case 0x10ae: /* NtUserGetDoubleClickTime */
        return 500;
    case 0x1013: /* NtUserRedrawWindow */
        if (!a1) return 0;
        w32k_user_invalidate_rect(a1, 0, 0, 0, 0, 1);
        return 1;
    case 0x100a: /* NtUserGetDC(hwnd) */
        return a1 ? win32k_display_window_dc(a1) : win32k_display_primary_dc();
    case 0x1063: /* NtUserGetWindowDC(hwnd) */
        return win32k_display_window_dc(a1);
    case 0x108f: /* NtUserGetDCEx */
        return a1 ? win32k_display_window_dc(a1) : win32k_display_primary_dc();
    case 0x14ac: /* NtUserReleaseDC */
        return 1;
    case 0x1057: /* NtUserShowWindow */
    case 0x110e: /* NtUserShowWindowAsync */
        return (u64)w32k_user_show_window(a1, (int)a2);
    case 0x109a: /* NtUserDestroyWindow */
        return (u64)w32k_user_destroy_window(a1);
    case 0x1024: /* NtUserSetWindowPos(hwnd, after, x, y, cx, cy, flags) */
        return (u64)w32k_user_set_window_pos(a1, (i32)a3, (i32)a4, (i32)a5, (i32)a6, 0, a2);
    case 0x105d: /* NtUserMoveWindow(hwnd, x, y, w, h, repaint) */
        return (u64)w32k_user_move_window(a1, (i32)a2, (i32)a3, (i32)a4, (i32)a5);
    case 0x1051: { /* NtUserSetFocus */
        u64 old = w32k_get_focus();
        w32k_set_focus(a1);
        return old;
    }
    case 0x103c: /* NtUserGetForegroundWindow */
        return w32k_get_foreground_window();
    case 0x10d3: { /* NtUserSetActiveWindow */
        u64 old = w32k_get_active_window();
        w32k_set_active_window(a1);
        return old;
    }
    case 0x14d0: /* NtUserSetForegroundWindowForApplication */
        w32k_set_foreground_window(a1);
        return 1;
    case 0x1049: /* NtUserSetCapture */
        return win32k_input_set_capture(a1);
    case 0x1018: { /* NtUserSetTimer(hwnd, id, elapse, proc) */
        u32 id = (u32)a2, old = 0;
        if (!a1) return 0;
        if (id == 0) {
            for (id = 1; id < 64; id++) if (w32k_set_timer(a1, id, (u32)a3, &old)) return id;
            return 0;
        }
        if (!w32k_set_timer(a1, id, (u32)a3, &old)) return 0;
        return id;
    }
    case 0x101b: /* NtUserKillTimer */
        return (u64)w32k_kill_timer(a1, (u32)a2);
    case 0x1003: /* NtUserGetKeyState */
        return (u64)(u32)win32k_input_get_key_state((int)(a1 & 0xff));
    case 0x1044: /* NtUserGetAsyncKeyState */
        return (u64)(u32)win32k_input_get_async_key_state((int)(a1 & 0xff));
    case 0x14c7: /* NtUserSetCursorPos */
        return (u64)win32k_input_set_cursor_pos((i32)a1, (i32)a2);
    case 0x13ff: { /* NtUserGetCursorInfo(CURSORINFO*) */
        if (!a1) return 0;
        memset((void *)a1, 0, 24);
        ws_wr_u32(a1 + 0, 24);
        ws_wr_u32(a1 + 4, win32k_input_cursor_visible() ? 1u /* CURSOR_SHOWING */ : 0u);
        ws_wr_u64(a1 + 8, 1);
        ws_wr_i32(a1 + 16, win32k_input_cursor_x());
        ws_wr_i32(a1 + 20, win32k_input_cursor_y());
        return 1;
    }
    case 0x107f: { /* NtUserSendInput(cInputs, pInputs, cbSize) */
        u32 count = (u32)a1, sz = (u32)a3, i, done = 0;
        u64 base = a2;
        if (!base || sz < 40) return 0;
        for (i = 0; i < count && i < 16; i++) {
            u64 p = base + (u64)i * 40;
            u32 type = ws_rd_u32(p + 0);
            if (type == 0) { /* mouse */
                i32 dx = ws_rd_i32(p + 8), dy = ws_rd_i32(p + 12);
                u32 flags = ws_rd_u32(p + 20);
                if (flags & 0x0001u /* MOVE */) {
                    if (flags & 0x8000u /* ABSOLUTE */) {
                        i32 nx = (i32)((u64)(u32)dx * 1279 / 65535);
                        i32 ny = (i32)((u64)(u32)dy * 719 / 65535);
                        win32k_input_mouse_move(nx, ny);
                    } else {
                        win32k_input_mouse_move(win32k_input_cursor_x() + dx,
                                                win32k_input_cursor_y() + dy);
                    }
                }
                if (flags & 0x0002u) win32k_input_mouse_button(0, 1);
                if (flags & 0x0004u) win32k_input_mouse_button(0, 0);
                if (flags & 0x0008u) win32k_input_mouse_button(1, 1);
                if (flags & 0x0010u) win32k_input_mouse_button(1, 0);
                done++;
            } else if (type == 1) { /* keyboard */
                u32 vk = (u32)*(const u16 *)(p + 8);
                u32 flags = ws_rd_u32(p + 12);
                win32k_input_key_event(vk, (flags & 0x0002u) ? 0 : 1);
                done++;
            }
        }
        return done;
    }
    case 0x1042: /* NtUserSystemParametersInfo(action, param, pv, winini) */
        if ((u32)a1 == 0x0030) { /* SPI_GETWORKAREA */
            ws_wr_rect(a3, 0, 0, 1280, 680);
            return 1;
        }
        if ((u32)a1 == 0x0004) return 1; /* SPI_GETBEEP */
        return 0;
    case 0x106c: /* NtUserFindWindowEx(parent, after, cls, title, flags) */
        return ws_find_window(a1, a2, a3, a4);
    case 0x10a8: { /* NtUserRegisterClassExWOW(WNDCLASSEXW*, PUNICODE_STRING ClassName,
                    * PUNICODE_STRING ClsVersion, PCLSMENUNAME, fnID, Flags)
                    * Real win32u syscall number; parameter validation and
                    * UNICODE_STRING/CLSMENUNAME capture follow ReactOS
                    * win32ss/user/ntuser/class.c NtUserRegisterClassExWOW. */
        u32 cb, style, cls_extra, wnd_extra;
        u64 hinst, hicon, hcursor, hbr, menuptr, nameptr, hiconsm;
        u64 procptr;
        char name[64], menu[64];
        if (!a1) return 0;
        cb = ws_rd_u32(a1 + 0);
        if (cb != 0x50u) return 0;
        procptr = ws_rd_u64(a1 + 8);
        cls_extra = ws_rd_u32(a1 + 16);
        wnd_extra = ws_rd_u32(a1 + 20);
        hinst = ws_rd_u64(a1 + 24);
        if (!procptr || !hinst || (i32)cls_extra < 0 || (i32)wnd_extra < 0) return 0;
        /* ReactOS rejects unsupported registration flags (CSF_ANSIPROC=1). */
        if (a6 & ~0x1u) return 0;
        style = ws_rd_u32(a1 + 4);
        hicon = ws_rd_u64(a1 + 32);
        hcursor = ws_rd_u64(a1 + 40);
        hbr = ws_rd_u64(a1 + 48);
        menuptr = ws_rd_u64(a1 + 56);
        nameptr = ws_rd_u64(a1 + 64);
        hiconsm = ws_rd_u64(a1 + 72);
        name[0] = 0; menu[0] = 0;
        if (a2) { /* explicit UNICODE_STRING ClassName */
            u32 len = ws_rd_u32(a2 + 0) & 0xffffu;
            ws_wcs_to_ascii(ws_rd_u64(a2 + 8), name, sizeof(name), (i32)(len / 2));
        } else {
            ws_wcs_to_ascii(nameptr, name, sizeof(name), -1);
        }
        if (!name[0]) return 0;
        if (a4) { /* CLSMENUNAME { PUNICODE_STRING pusMenuName; } */
            u64 pus = ws_rd_u64(a4);
            if (pus) {
                u32 len = ws_rd_u32(pus + 0) & 0xffffu;
                ws_wcs_to_ascii(ws_rd_u64(pus + 8), menu, sizeof(menu), (i32)(len / 2));
            }
        } else {
            ws_wcs_to_ascii(menuptr, menu, sizeof(menu), -1);
        }
        (void)a3; /* ClsVersion (ReactOS captures it for class versioning) */
        (void)a5; /* fnID (CallProc handle flag; not used by NT10 bridge) */
        return (u64)w32k_register_class_ex(name, (void *)w32k_def_window_proc, style,
                                           hinst, hicon, hcursor, hbr, menu, hiconsm);
    }
    case 0x10b3: { /* NtUserUnregisterClass(UNICODE_STRING*, HINSTANCE, out) */
        char name[64];
        u32 len;
        int ok;
        if (!a1) return 0;
        len = ws_rd_u32(a1 + 0) & 0xffffu; /* USHORT Length (bytes) */
        ws_wcs_to_ascii(ws_rd_u64(a1 + 8), name, sizeof(name), (i32)(len / 2));
        ok = w32k_unregister_class(name);
        if (a3) ws_wr_u64(a3, 0);
        return ok ? 1 : 0;
    }
    case 0x1062: { /* NtUserInternalGetWindowText(hwnd, WCHAR*, cch) */
        char buf[128];
        if (!w32k_user_get_window_text(a1, buf, sizeof(buf))) return 0;
        return ws_ascii_to_wcs(buf, a2, (u32)a3);
    }
    case 0x1079: { /* NtUserGetClassName(hwnd, WCHAR*, cch) */
        const char *cls = 0;
        if (!w32k_window_info(a1, &cls, NULL, NULL, NULL) || !cls) return 0;
        return ws_ascii_to_wcs(cls, a2, (u32)a3);
    }
    case 0x10aa: { /* NtUserGetAncestor(hwnd, flags) */
        u64 cur = a1, parent = 0;
        u32 flags = (u32)a2;
        if (flags == 1 /* GA_PARENT */) {
            if (!w32k_window_info(cur, NULL, NULL, &parent, NULL)) return 0;
            return parent;
        }
        while (cur) {
            if (!w32k_window_info(cur, NULL, NULL, &parent, NULL)) return 0;
            if (!parent) return cur;
            cur = parent;
        }
        return cur;
    }
    case 0x1523: /* NtUserSetWindowLongPtr */
    case 0x105b: /* NtUserSetWindowLong */
        return ws_set_window_long(a1, (i32)a2, a3);
    case 0x1080: { /* NtUserGetThreadDesktop(tid) */
        u32 tid = (u32)a1;
        if (tid == 0) tid = w32k_get_current_tid();
        return w32k_thread_desktop(tid);
    }
    case 0x108e: /* NtUserSetThreadDesktop(desk) */
        return (u64)w32k_set_thread_desktop(w32k_get_current_tid(), a1);
    case 0x10a0: { /* NtUserOpenDesktop(name ascii, flags, access, inherit) */
        if (!a1) return 0;
        return w32k_desktop_by_name(0, (const char *)a1);
    }
    case 0x13bb: /* NtUserCreateDesktopEx */
        return 0;
    case 0x1505: /* NtUserSwitchDesktop */
        return w32k_switch_desktop(a1) ? 1 : 0;
    case 0x10c8: { /* NtUserGetWindowPlacement(hwnd, WINDOWPLACEMENT*) */
        u32 vis = 0, mini = 0, maxi = 0;
        i32 l, t, r, b;
        if (!a2 || !w32k_window_get_visible(a1, &vis, &mini, &maxi)) return 0;
        w32k_window_get_rect(a1, &l, &t, &r, &b);
        memset((void *)a2, 0, 44);
        ws_wr_u32(a2 + 0, 44);
        ws_wr_u32(a2 + 4, 0);
        ws_wr_u32(a2 + 8, mini ? 2u : (maxi ? 3u : 1u));
        ws_wr_rect(a2 + 28, l, t, r, b);
        return 1;
    }
    case 0x10d5: { /* NtUserSetWindowPlacement(hwnd, WINDOWPLACEMENT*) */
        u32 cmd = 1;
        if (!a2) return 0;
        cmd = ws_rd_u32(a2 + 8);
        w32k_user_show_window(a1, cmd == 2 ? 6 : (cmd == 3 ? 3 : 9));
        return 1;
    }
    case 0x14fc: /* NtUserShowCursor(bShow): display counter, >=0 visible */
        return (u64)(i32)win32k_input_show_cursor((int)a1);
    case 0x1076: { /* NtUserGetKeyboardState(pbKeys) */
        u32 i;
        if (!a1) return 0;
        for (i = 0; i < 256; i++) {
            i32 ks = win32k_input_get_key_state((int)i);
            ((u8 *)a1)[i] = (u8)((ks & 0x8000) ? 0x80 : 0);
        }
        return 1;
    }
    case 0x10e2: /* NtUserSetKeyboardState */
        return 1;
    case 0x100e: { /* NtUserGetProp */
        const char *name = (const char *)a2;
        u32 i;
        for (i = 0; i < 32; i++)
            if (g_props[i].used && g_props[i].hwnd == a1 && ws_streq(g_props[i].name, name)) return g_props[i].data;
        return 0;
    }
    case 0x104c: { /* NtUserSetProp */
        const char *name = (const char *)a2;
        u32 i, free_i = 32;
        for (i = 0; i < 32; i++) {
            if (g_props[i].used && g_props[i].hwnd == a1 && ws_streq(g_props[i].name, name)) {
                g_props[i].data = a3; return 1;
            }
            if (!g_props[i].used && free_i == 32) free_i = i;
        }
        if (free_i == 32) return 0;
        g_props[free_i].used = 1; g_props[free_i].hwnd = a1; g_props[free_i].data = a3;
        ws_strcpy(g_props[free_i].name, name ? name : "", sizeof(g_props[free_i].name));
        return 1;
    }
    case 0x1046: { /* NtUserRemoveProp */
        const char *name = (const char *)a2;
        u32 i;
        for (i = 0; i < 32; i++) {
            if (g_props[i].used && g_props[i].hwnd == a1 && ws_streq(g_props[i].name, name)) {
                u64 d = g_props[i].data;
                memset(&g_props[i], 0, sizeof(g_props[i]));
                return d;
            }
        }
        return 0;
    }
    case 0x1089: /* SetWindowsHookEx */ return 1;
    case 0x106e: /* UnhookWindowsHookEx */ return 1;
    case 0x101e: /* CallNextHookEx */ return 0;
    case 0x10ad: /* CloseWindowStation */ return 1;
    case 0x10a1: /* SetProcessWindowStation */ return 1;
    case 0x101a: /* SetCursor */ return 0;
    case 0x10ea: { /* EnumDisplayDevices(dev, idx, dd, flags) */
        u32 idx = (u32)a2;
        u8 *dd = (u8 *)a3;
        u32 i;
        static const char name[] = "\\\\.\\DISPLAY1";
        static const char desc[] = "NT10 Win32k Software Display";
        if (idx != 0 || !dd) return 0;
        memset(dd, 0, 840);
        ws_wr_u32((u64)dd + 0, 840);
        for (i = 0; name[i]; i++) ((u16 *)(dd + 4))[i] = (u16)(u8)name[i];
        for (i = 0; desc[i]; i++) ((u16 *)(dd + 68))[i] = (u16)(u8)desc[i];
        ws_wr_u32((u64)dd + 324, 1 /* ATTACHED_TO_DESKTOP */);
        return 1;
    }
    /* ---- NT10 private USER bridge calls 0x1F20..0x1F3F ---- */
    case 0x1F20: { /* GetWindowRect */
        i32 l, t, r, b;
        if (!w32k_window_get_rect(a1, &l, &t, &r, &b)) return 0;
        ws_wr_rect(a2, l, t, r, b);
        return 1;
    }
    case 0x1F21: { /* GetClientRect (0,0,w,h) */
        i32 l, t, r, b;
        if (!a2 || !w32k_window_client_rect(a1, &l, &t, &r, &b)) return 0;
        ws_wr_rect(a2, 0, 0, r - l, b - t);
        return 1;
    }
    case 0x1F22: { /* SetWindowTextW */
        char buf[128];
        ws_wcs_to_ascii(a2, buf, sizeof(buf), -1);
        return (u64)w32k_user_set_window_text(a1, buf);
    }
    case 0x1F23: { /* GetWindowTextW */
        char buf[128];
        if (!a2) return 0;
        if (!w32k_user_get_window_text(a1, buf, sizeof(buf))) return 0;
        return ws_ascii_to_wcs(buf, a2, (u32)a3);
    }
    case 0x1F24: { /* GetClassNameW */
        const char *cls = 0;
        if (!a2 || !w32k_window_info(a1, &cls, NULL, NULL, NULL) || !cls) return 0;
        return ws_ascii_to_wcs(cls, a2, (u32)a3);
    }
    case 0x1F25: /* IsWindow */
        return w32k_window_info(a1, NULL, NULL, NULL, NULL) ? 1 : 0;
    case 0x1F26: { /* GetWindowThreadProcessId */
        u32 pid = w32k_window_pid(a1), tid = w32k_window_thread(a1);
        if (a2) ws_wr_u32(a2, pid);
        return tid;
    }
    case 0x1F27: { /* GetCursorPos(POINT*) */
        if (!a1) return 0;
        ws_wr_i32(a1 + 0, win32k_input_cursor_x());
        ws_wr_i32(a1 + 4, win32k_input_cursor_y());
        return 1;
    }
    case 0x1F28: return win32k_input_get_capture();
    case 0x1F29: win32k_input_set_capture(0); return 1;
    case 0x1F2A: return w32k_get_focus();
    case 0x1F2B: return w32k_get_active_window();
    case 0x1F2C: return explorer_hwnd_progman();
    case 0x1F2D: return explorer_hwnd_progman();
    case 0x1F2E: /* SetWindowPosEx(hwnd,x,y,cx,cy,flags) */
        return (u64)w32k_user_set_window_pos(a1, (i32)a2, (i32)a3, (i32)a4, (i32)a5, (u32)a6, 0);
    case 0x1F2F: /* EnableWindow */
        return (u64)w32k_window_set_enabled(a1, (int)a2);
    case 0x1F30: { /* IsWindowVisible */
        u32 vis = 0, mini = 0, maxi = 0;
        if (!w32k_window_get_visible(a1, &vis, &mini, &maxi)) return 0;
        return vis ? 1 : 0;
    }
    case 0x1F31: /* UpdateWindow */
        w32k_user_paint_dirty_windows();
        win32k_display_composite();
        return 1;
    case 0x1F32: /* GetWindowLongPtr */
        return ws_user_get_window_long(a1, (i32)a2);
    case 0x1F34: { /* GetWindowTextLengthW */
        char buf[128];
        return (u64)w32k_user_get_window_text(a1, buf, sizeof(buf));
    }
    case 0x1F35: /* GetWindowLongPtr alias for GetWindowLong */
        return ws_user_get_window_long(a1, (i32)a2);
    case 0x1F36: { /* SendMessageW(hwnd,msg,wp,lp) packed bridge */
        i64 res = 0;
        if (!w32k_send_message(a1, (u32)a2, a3, (i64)a4, &res)) return 0;
        return (u64)res;
    }
    case 0x1F37: { /* WindowFromPoint(POINT packed x|y<<32) */
        i32 x = (i32)(a1 & 0xffffffffu);
        i32 y = (i32)(a1 >> 32);
        return w32k_window_at_point(x, y, 0);
    }
    case 0x1F38: { /* ChildWindowFromPointEx(hwnd, POINT packed, flags) */
        i32 x = (i32)(a2 & 0xffffffffu);
        i32 y = (i32)(a2 >> 32);
        return w32k_child_window_from_point_ex(a1, x, y, (u32)a3);
    }
    case 0x1F39: /* GetSystemMenu(hwnd, revert) -> window handle proxy */
        return a1;
    case 0x1F3A: { /* CreateWindowExW packed descriptor (12 Win32 args -> 96B):
                    * +0 exstyle u32, +8 class WCHAR*, +16 title WCHAR*,
                    * +24 style u32, +32 x, +40 y, +48 w, +56 h,
                    * +64 parent, +72 menu, +80 instance, +88 param. */
        char cls[64], title[128];
        u64 clsptr, titleptr, parent;
        u32 style, exstyle;
        i32 x, y, w, h;
        if (!a1) return 0;
        exstyle = ws_rd_u32(a1 + 0);
        clsptr = ws_rd_u64(a1 + 8);
        titleptr = ws_rd_u64(a1 + 16);
        style = ws_rd_u32(a1 + 24);
        x = ws_rd_i32(a1 + 32);
        y = ws_rd_i32(a1 + 40);
        w = ws_rd_i32(a1 + 48);
        h = ws_rd_i32(a1 + 56);
        parent = ws_rd_u64(a1 + 64);
        ws_wcs_to_ascii(clsptr, cls, sizeof(cls), -1);
        ws_wcs_to_ascii(titleptr, title, sizeof(title), -1);
        if (!cls[0] || w <= 0 || h <= 0) return 0;
        return w32k_user_create_window(w32k_current_desktop(), parent, cls, title,
                                       style, exstyle, x, y, w, h,
                                       w32k_get_current_tid(), 1);
    }
    case 0x1F3B: /* Desktop screenshot showcase scene (1=Notepad, 2=Start menu) */
        return (u64)explorer_showcase((u32)a1);
    case 0x1F3C: /* Serial RLE dump of primary software surface (tag) */
        return (u64)win32k_display_dump_serial((u32)a1);
    default:
        return STATUS_NOT_IMPLEMENTED;
    }
}

/* NtGdiGetDeviceCaps(HDC, int index) — indices and return formulas follow
 * REA decompilation of Win10 19045 win32kbase!NtGdiGetDeviceCaps ->
 * GreGetDeviceCaps -> FUN_1c00cf804 (analysis/rea_round29_win32kbase_*.json).
 * Values describe the real NT10 1280x720 32bpp display GDI device. */
static u64 ws_gdi_get_device_caps(u64 hdc, i32 idx)
{
    u64 bmp = 0;
    if (!hdc || !gdi_dc_get_bitmap(hdc, &bmp)) return 0;
    switch (idx) {
    case 0:   return 0x000a0000u; /* DRIVERVERSION */
    case 2:   return 1u;          /* TECHNOLOGY = DT_RASDISPLAY */
    case 4:   return 339u;        /* HORZSIZE mm = round(1280*25.4/96) */
    case 6:   return 191u;        /* VERTSIZE mm = round(720*25.4/96) */
    case 8:   return 1280u;       /* HORZRES */
    case 10:  return 720u;        /* VERTRES */
    case 12:  return 32u;         /* BITSPIXEL */
    case 14:  return 1u;          /* PLANES */
    case 16:  return 0u;          /* NUMBRUSHES: no device brushes */
    case 18:  return 0xffffffffu; /* NUMPENS: -1 (no device color table) */
    case 20:  return 0u;          /* NUMMARKERS */
    case 22:  return 2u;          /* NUMFONTS: NT10 stock UI fonts */
    case 24:  return 0xffffffffu; /* NUMCOLORS: -1 for >8bpp (REA path) */
    case 26:  return 0u;          /* PDEVICESIZE reserved */
    case 28:  return 0x1ffu;      /* CURVECAPS (REA constant) */
    case 30:  return 0xfeu;       /* LINECAPS (REA constant) */
    case 32:  return 0xffu;       /* POLYGONALCAPS (REA constant) */
    case 34:  return 0x5800u;     /* TEXTCAPS (REA 0x1800 | 0x4000) */
    case 36:  return 1u;          /* CLIPCAPS = CP_RECTANGLE */
    case 38:  return 0x00000001u; /* RASTERCAPS = RC_BITBLT (honest subset) */
    case 40:  return 1u;          /* ASPECTX */
    case 42:  return 1u;          /* ASPECTY */
    case 44:  return 1u;          /* ASPECTXY */
    case 88:  return 96u;         /* LOGPIXELSX */
    case 90:  return 96u;         /* LOGPIXELSY */
    case 104: return 0u;          /* SIZEPALETTE: no palette */
    case 106: return 20u;         /* NUMRESERVED (REA 0x14) */
    case 108: return 24u;         /* COLORRES */
    case 110: return 1280u;       /* PHYSICALWIDTH */
    case 111: return 720u;        /* PHYSICALHEIGHT */
    case 112: return 0u;          /* PHYSICALOFFSETX */
    case 113: return 0u;          /* PHYSICALOFFSETY */
    case 114: return 1u;          /* SCALINGFACTORX */
    case 115: return 1u;          /* SCALINGFACTORY */
    case 116: return 60u;         /* VREFRESH */
    case 117: return 720u;        /* DESKTOPVERTRES */
    case 118: return 1280u;       /* DESKTOPHORZRES */
    case 119: return 0u;          /* BLTALIGNMENT */
    case 120: return 0u;          /* SHADEBLENDCAPS: none implemented yet */
    case 121: return 0u;          /* COLORMGMTCAPS */
    default:  return 0u;
    }
}

/* ---------------- GDI dispatch ---------------- */
static u64 ws_gdi_dispatch(u32 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6)
{
    switch (nr) {
    case 0x1081: /* NtGdiCreateRectRgn */
        return gdi_create_rect_rgn((i32)a1, (i32)a2, (i32)a3, (i32)a4);
    case 0x1034: /* NtGdiCombineRgn */
        return gdi_combine_rgn(a1, a2, a3, (int)a4);
    case 0x1023: /* NtGdiDeleteObjectApp */
        return (u64)gdi_delete_object(a1);
    case 0x10b0: /* NtGdiCreateSolidBrush(color, hbr) */
        return gdi_create_solid_brush((u32)a1);
    case 0x1056: /* NtGdiCreatePen(style, width, color, hbr) */
        return gdi_create_pen((u32)a1, (i32)a2, (u32)a3);
    case 0x1054: /* NtGdiCreateCompatibleDC(hdc) */
        return gdi_create_dc(0);
    case 0x104b: /* NtGdiCreateCompatibleBitmap(hdc, cx, cy) */
        if ((i32)a2 <= 0 || (i32)a3 <= 0) return 0;
        return gdi_create_dib((u32)a2, (u32)a3, 32, NULL);
    case 0x106b: /* NtGdiCreateBitmap(w,h,planes,bpp,bits) */
        if ((i32)a1 <= 0 || (i32)a2 <= 0) return 0;
        return gdi_create_dib((u32)a1, (u32)a2, (u32)a4 ? (u32)a4 : 32, NULL);
    case 0x1097: { /* NtGdiCreateDIBSection(hdc, pbmi, usage, ppvBits, hSection, offset) */
        const u8 *p = (const u8 *)a2;
        i32 w, h;
        u32 bpp;
        u64 bmp;
        void *bits = NULL;
        if (!p) return 0;
        w = *(const i32 *)(p + 4);
        h = *(const i32 *)(p + 8);
        bpp = (u32)*(const u16 *)(p + 14);
        if (w <= 0 || h == 0 || bpp == 0) return 0;
        if (h < 0) h = -h;
        bmp = gdi_create_dib((u32)w, (u32)h, bpp, &bits);
        if (bmp && a4) ws_wr_u64(a4, (u64)bits);
        return bmp;
    }
    case 0x100b: /* NtGdiSelectBitmap */
        return gdi_select_object(a1, a2);
    case 0x1039: /* NtGdiSelectFont */
        return gdi_select_object(a1, a2);
    case 0x1306: /* NtGdiSelectBrush */
        return gdi_select_object(a1, a2);
    case 0x1308: /* NtGdiSelectPen */
        return gdi_select_object(a1, a2);
    case 0x108d: /* NtGdiRectangle(hdc,l,t,r,b) */
        return (u64)gdi_dc_rectangle(a1, (i32)a2, (i32)a3, (i32)a4, (i32)a5);
    case 0x1270: /* NtGdiEllipse(hdc,l,t,r,b) */
        return (u64)gdi_dc_ellipse(a1, (i32)a2, (i32)a3, (i32)a4, (i32)a5);
    case 0x1041: /* NtGdiLineTo(hdc,x,y) */
        return (u64)gdi_dc_line_to(a1, (i32)a2, (i32)a3);
    case 0x12ea: { /* NtGdiMoveTo(hdc,x,y,oldpt) */
        i32 ox = 0, oy = 0;
        int r = gdi_dc_move_to_ex(a1, (i32)a2, (i32)a3, &ox, &oy);
        if (a4) { ws_wr_i32(a4 + 0, ox); ws_wr_i32(a4 + 4, oy); }
        return (u64)r;
    }
    case 0x1059: /* NtGdiPatBlt(hdc,x,y,w,h,rop) */
        return (u64)gdi_dc_fill_rect_brush(a1, (i32)a2, (i32)a3, (i32)a4, (i32)a5);
    case 0x10a7: /* NtGdiSetPixel(hdc,x,y,color) */
        gdi_dc_fill_rect(a1, (i32)a2, (i32)a3, 1, 1, (u32)a4);
        return a4;
    case 0x10b7: /* NtGdiGetPixel(hdc,x,y) */
        return (u64)gdi_dc_get_pixel(a1, (i32)a2, (i32)a3);
    case 0x1091: { /* NtGdiGetTextExtent(hdc, wide, cwc, psize, flOpts) */
        char buf[256];
        i32 th = 0, cy = 0;
        i32 cnt = (i32)a3;
        i32 tw;
        if (!a4) return 0;
        ws_wcs_to_ascii(a2, buf, sizeof(buf), cnt);
        tw = gdi_dc_text_extent(a1, buf, 0xffffffffu, &th, &cy);
        ws_wr_i32(a4 + 0, tw);
        ws_wr_i32(a4 + 4, th);
        return 1;
    }
    case 0x1073: { /* NtGdiGetTextMetricsW(hdc, ptm) */
        u8 *tm = (u8 *)a2;
        if (!tm) return 0;
        memset(tm, 0, 60);
        *(i32 *)(tm + 0) = 16;  /* tmHeight */
        *(i32 *)(tm + 4) = 12;  /* tmAscent */
        *(i32 *)(tm + 8) = 4;   /* tmDescent */
        *(i32 *)(tm + 20) = 8;  /* tmAveCharWidth */
        *(i32 *)(tm + 24) = 16; /* tmMaxCharWidth */
        *(i32 *)(tm + 28) = 400;
        *(u16 *)(tm + 44) = 32;
        *(u16 *)(tm + 46) = 126;
        *(u16 *)(tm + 48) = 63;
        *(u16 *)(tm + 50) = 32;
        tm[56] = 0; /* ANSI_CHARSET */
        return 1;
    }
    case 0x1009: /* NtGdiGetCharSet(hdc) -> DEFAULT_CHARSET */
        return 1;
    case 0x103b: /* NtGdiSaveDC */
        return 1;
    case 0x103a: /* NtGdiRestoreDC */
        return 1;
    case 0x1020: /* NtGdiIntersectClipRect(hdc,l,t,r,b) */
        return (u64)gdi_dc_set_clip_client(a1, (i32)a2, (i32)a3, (i32)a4, (i32)a5);
    /* ---- NT10 private GDI bridge calls 0x1F00..0x1F1F ---- */
    case 0x1F00: /* SetTextColor */
        return gdi_set_text_color(a1, (u32)a2);
    case 0x1F01: /* SetBkColor */
        return gdi_set_bk_color(a1, (u32)a2);
    case 0x1F02: /* SetBkMode */
        return (u64)(u32)gdi_set_bk_mode(a1, (int)a2);
    case 0x1F03: /* SetTextAlign */
        return gdi_set_text_align(a1, (u32)a2);
    case 0x1F04: { /* CreateFont(height,width,weight,flags,face) */
        char face[32];
        ws_wcs_to_ascii(a5, face, sizeof(face), -1);
        return gdi_create_font((i32)a1, (i32)a2, (u32)a3,
                               (u32)a4 & 1, ((u32)a4 >> 1) & 1, ((u32)a4 >> 2) & 1, face);
    }
    case 0x1F05: /* GetStockObject */
        return gdi_get_stock_object((int)a1);
    case 0x1F06: /* SelectObject(any GDI object by handle) */
        return gdi_select_object(a1, a2);
    case 0x12b3: /* NtGdiGetDeviceCaps(hdc, index) */
        return ws_gdi_get_device_caps(a1, (i32)a2);
    case 0x1F3D: { /* ExtTextOutW full descriptor (8 Win32 args packed):
                    * +0 hdc, +8 x i32, +12 y i32, +16 opts u32, +24 rect*,
                    * +32 wide*, +40 count i32, +48 lpDx* (ignored for now). */
        char buf[512];
        i32 cnt, n;
        u32 opts;
        u64 rect, wide;
        i32 r4[4];
        if (!a1) return 0;
        opts = ws_rd_u32(a1 + 16);
        rect = ws_rd_u64(a1 + 24);
        wide = ws_rd_u64(a1 + 32);
        cnt = ws_rd_i32(a1 + 40);
        if (!ws_rd_u64(a1 + 0) || !wide) return 0;
        if (cnt < 0) cnt = -1; /* NUL-terminated */
        n = (i32)ws_wcs_to_ascii(wide, buf, sizeof(buf), cnt);
        if (rect) ws_rd_rect(rect, &r4[0], &r4[1], &r4[2], &r4[3]);
        return (u64)gdi_dc_ext_text_out(ws_rd_u64(a1 + 0), ws_rd_i32(a1 + 8),
                                        ws_rd_i32(a1 + 12), opts,
                                        rect ? r4 : 0, buf, (u32)n);
    }
    case 0x1F08: { /* ExtTextOutW simplified: (hdc,x,y,opts,wide,count) */
        char buf[512];
        i32 n = (i32)ws_wcs_to_ascii(a5, buf, sizeof(buf), (i32)a6);
        return (u64)gdi_dc_ext_text_out(a1, (i32)a2, (i32)a3, (u32)a4, 0,
                                        buf, (u32)n);
    }
    case 0x1F09: { /* GetTextExtentWide(hdc, wide, count, int out[2]) */
        char buf[256];
        i32 th = 0, cy = 0, tw;
        ws_wcs_to_ascii(a2, buf, sizeof(buf), (i32)a3);
        tw = gdi_dc_text_extent(a1, buf, 0xffffffffu, &th, &cy);
        if (a4) { ws_wr_i32(a4 + 0, tw); ws_wr_i32(a4 + 4, th); }
        return (u64)(u32)tw;
    }
    case 0x1F0A: /* GetTextMetrics */
        return ws_gdi_dispatch(0x1073, a1, a2, 0, 0, 0, 0);
    case 0x1F0B: /* SetClipRect client coords */
        return (u64)gdi_dc_set_clip_client(a1, (i32)a2, (i32)a3, (i32)a4, (i32)a5);
    case 0x1F0C: /* ResetClip */
        return (u64)gdi_dc_reset_clip(a1);
    case 0x1F0D: /* GetPixel app coords */
        return (u64)gdi_dc_get_pixel(a1, (i32)a2, (i32)a3);
    case 0x1F10: { /* BitBlt packed: dst, xy, cxcy, src, sxsy, rop */
        i32 x = (i32)(a2 & 0xffffffffu), y = (i32)((a2 >> 32) & 0xffffffffu);
        i32 cx = (i32)(a3 & 0xffffffffu), cy = (i32)((a3 >> 32) & 0xffffffffu);
        i32 sx = (i32)(a5 & 0xffffffffu), sy = (i32)((a5 >> 32) & 0xffffffffu);
        return (u64)gdi_dc_bitblt(a1, x, y, cx, cy, a4, sx, sy);
    }
    default:
        return STATUS_NOT_IMPLEMENTED;
    }
}

i64 win32k_syscall_dispatch(u32 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6)
{
    u64 r;
    win32k_syscall_init();
    g_ws_calls++;
    g_ws_last_nr = nr;
    if (nr >= 0x1000 && nr < 0x1006) r = ws_user_dispatch(nr, a1, a2, a3, a4, a5, a6);
    else if (nr >= 0x1006 && nr < 0x2000) {
        /* GDI numbers in win32u map are 0x1008..0x131e, interleaved with USER */
        switch (nr) {
        case 0x1008: case 0x1023: case 0x1029: case 0x1031: case 0x1034: case 0x1038:
        case 0x1009: case 0x103a: case 0x103b: case 0x1041: case 0x104b: case 0x1054: case 0x1056:
        case 0x1059: case 0x106b: case 0x1073: case 0x1081: case 0x1082: case 0x1091:
        case 0x1097: case 0x10a7: case 0x10b0: case 0x10b7: case 0x1270: case 0x12b3:
        case 0x12d9: case 0x12ea: case 0x1306: case 0x1308: case 0x1039: case 0x100b:
        case 0x1020: case 0x108d: case 0x1F3D:
            r = ws_gdi_dispatch(nr, a1, a2, a3, a4, a5, a6);
            break;
        default:
            if (nr >= 0x1F00 && nr < 0x1F20) r = ws_gdi_dispatch(nr, a1, a2, a3, a4, a5, a6);
            else r = ws_user_dispatch(nr, a1, a2, a3, a4, a5, a6);
            break;
        }
    } else {
        r = STATUS_NOT_IMPLEMENTED;
    }
    if (r == STATUS_NOT_IMPLEMENTED) g_ws_unhandled++;
    return (i64)r;
}

/* ---------------- selftest ---------------- */
int win32k_syscall_selftest(void)
{
    int ok = 1;
    u64 ws, desk, oldd, hwnd = 0;
    u64 bmp = 0, dc = 0, brush = 0, pen = 0;
    i32 w = 0;
    i64 r = 0;
    u64 msg[6];
    u8 ps[80];
    u8 ci[24];
    i32 ur[4], ir[4];
    u16 wtitle[32];
    u32 calls0;

    win32k_syscall_init();
    /* 0x1000 GetThreadState */
    if (win32k_syscall_dispatch(0x1000, 0, 0, 0, 0, 0, 0) != 0) ok = 0;
    /* GetForegroundWindow via real syscall number 0x103c */
    win32k_syscall_dispatch(0x103c, 0, 0, 0, 0, 0, 0);

    /* GDI syscalls: 0x104b CreateCompatibleBitmap, 0x1054 CreateCompatibleDC,
     * 0x10b0 CreateSolidBrush, 0x1056 CreatePen, 0x1F06 SelectObject,
     * 0x108d Rectangle, 0x10a7 SetPixel, 0x1F0D GetPixel, 0x1023 DeleteObject */
    bmp = (u64)win32k_syscall_dispatch(0x104b, 0, 64, 32, 0, 0, 0);
    dc = (u64)win32k_syscall_dispatch(0x1054, 0, 0, 0, 0, 0, 0);
    brush = (u64)win32k_syscall_dispatch(0x10b0, 0x0000ff00u, 0, 0, 0, 0, 0);
    pen = (u64)win32k_syscall_dispatch(0x1056, 0, 1, 0x00ff0000u, 0, 0, 0);
    if (!bmp || !dc || !brush || !pen) ok = 0;
    if (!win32k_syscall_dispatch(0x100b, dc, bmp, 0, 0, 0, 0)) ok = 0; /* SelectBitmap */
    (void)win32k_syscall_dispatch(0x1F06, dc, brush, 0, 0, 0, 0);
    win32k_syscall_dispatch(0x1F06, dc, pen, 0, 0, 0, 0);
    /* NtGdiRectangle(hdc, 2,2, 20,12) */
    if (win32k_syscall_dispatch(0x108d, dc, 2, 2, 20, 12, 0) != 1) ok = 0;
    /* inside pixel = green brush, border = red pen */
    if (win32k_syscall_dispatch(0x1F0D, dc, 8, 6, 0, 0, 0) != 0x0000ff00u) ok = 0;
    if (win32k_syscall_dispatch(0x1F0D, dc, 2, 2, 0, 0, 0) != 0x00ff0000u) ok = 0;
    /* SetPixel/GetPixel */
    if (win32k_syscall_dispatch(0x10a7, dc, 30, 20, 0x00123456u, 0, 0) != 0x00123456u) ok = 0;
    if (win32k_syscall_dispatch(0x10b7, dc, 30, 20, 0, 0, 0) != 0x00123456u) ok = 0;
    /* text methods through bridge: SetTextColor(black), GetTextExtentWide */
    win32k_syscall_dispatch(0x1F00, dc, 0x00000000u, 0, 0, 0, 0);
    win32k_syscall_dispatch(0x1F02, dc, 1, 0, 0, 0, 0);
    {
        u16 wtext[8];
        const char *s = "Hi";
        u32 i;
        for (i = 0; s[i]; i++) wtext[i] = (u16)s[i];
        wtext[i] = 0;
        r = win32k_syscall_dispatch(0x1F09, dc, (u64)wtext, 2, (u64)&w, 0, 0);
        if (r <= 0) ok = 0;
    }
    if (win32k_syscall_dispatch(0x1023, pen, 0, 0, 0, 0, 0) != 1) ok = 0;
    if (win32k_syscall_dispatch(0x1023, brush, 0, 0, 0, 0, 0) != 1) ok = 0;

    /* USER syscalls on a private desktop */
    ws = w32k_create_winsta("SysSta");
    desk = w32k_create_desktop(ws, "SysDesk");
    if (!ws || !desk) ok = 0;
    oldd = w32k_switch_desktop(desk);
    /* bridge v1 class registration is done in-kernel (win32k_user table) */
    hwnd = w32k_user_create_window(desk, 0, "SysTestCls", "Sys Test",
                                   0x00CF0000u | 0x10000000u, 0, 50, 60, 200, 120, 0, 0);
    if (!hwnd) ok = 0;
    /* IsWindow 0x1F25, GetWindowRect 0x1F20, GetClientRect 0x1F21 */
    if (win32k_syscall_dispatch(0x1F25, hwnd, 0, 0, 0, 0, 0) != 1) ok = 0;
    if (win32k_syscall_dispatch(0x1F25, 0x12345, 0, 0, 0, 0, 0) != 0) ok = 0;
    {
        i32 rc[4] = {0,0,0,0}, cr[4] = {0,0,0,0};
        if (!win32k_syscall_dispatch(0x1F20, hwnd, (u64)rc, 0, 0, 0, 0) ||
            rc[0] != 50 || rc[1] != 60 || rc[2] != 250 || rc[3] != 180) ok = 0;
        if (!win32k_syscall_dispatch(0x1F21, hwnd, (u64)cr, 0, 0, 0, 0) ||
            cr[0] != 0 || cr[2] != 198 || cr[3] != 88) ok = 0;
    }
    /* NtUserGetProcessWindowStation 0x1022, MessageCall 0x1007, GetCharSet 0x1009 */
    if (!win32k_syscall_dispatch(0x1022, 0, 0, 0, 0, 0, 0)) ok = 0;
    if (win32k_syscall_dispatch(0x1009, dc, 0, 0, 0, 0, 0) != 1) ok = 0;
    {
        i64 out = 0x55;
        r = win32k_syscall_dispatch(0x1007, hwnd, 0x000Cu /* WM_SETTEXT */, 0,
                                    (u64)"MsgCall Title", (u64)&out, 0);
        if (r != 1 || out != 1) ok = 0;
    }
    /* SetWindowTextW 0x1F22 / GetWindowTextW 0x1F23 */
    {
        u16 wt[16];
        const char *s = "Sys Title";
        u32 i;
        for (i = 0; s[i]; i++) wt[i] = (u16)s[i];
        wt[i] = 0;
        if (!win32k_syscall_dispatch(0x1F22, hwnd, (u64)wt, 0, 0, 0, 0)) ok = 0;
        memset(wtitle, 0, sizeof(wtitle));
        if (win32k_syscall_dispatch(0x1F23, hwnd, (u64)wtitle, 16, 0, 0, 0) != 9) ok = 0;
        if (wtitle[0] != 'S' || wtitle[4] != 'T') ok = 0;
    }
    /* WindowFromPoint 0x1014, ChildWindowFromPointEx 0x13b1, SetParent 0x1075,
     * GetCursor 0x13fe, GetClipboardSequenceNumber 0x1055, GetKeyboardLayoutList 0x1058,
     * PaintDesktop 0x1108 */
    if ((u64)win32k_syscall_dispatch(0x1014, 150, 120, 0, 0, 0, 0) != hwnd) ok = 0;
    if (!win32k_syscall_dispatch(0x13fe, 0, 0, 0, 0, 0, 0)) ok = 0;
    if (win32k_syscall_dispatch(0x1055, 0, 0, 0, 0, 0, 0) != 0) ok = 0;
    {
        u32 hkl = 0;
        if (win32k_syscall_dispatch(0x1058, 1, (u64)&hkl, 0, 0, 0, 0) != 1 ||
            hkl != 0x04090409u) ok = 0;
    }
    if (!win32k_syscall_dispatch(0x1108, 0, 0, 0, 0, 0, 0)) ok = 0;
    {
        u64 child = w32k_user_create_window(desk, hwnd, "SysChild", "Child",
                                            0x40000000u | 0x10000000u, 0, 57, 91, 40, 30, 0, 0);
        if (!child) ok = 0;
        /* SetParent returns old parent: first call hwnd, restore returns 0 */
        if ((u64)win32k_syscall_dispatch(0x1075, child, 0, 0, 0, 0, 0) != hwnd) ok = 0;
        if ((u64)win32k_syscall_dispatch(0x1075, child, hwnd, 0, 0, 0, 0) != 0) ok = 0;
        /* Win10 parent client origin = (51,91); child at screen (57,91) => client (6,0) */
        if ((u64)win32k_syscall_dispatch(0x13b1, hwnd, 6, 0, 1 /* CWP_SKIPINVISIBLE */, 0, 0) != child) ok = 0;
        /* private packed bridge: WindowFromPoint 0x1F37 / ChildWindowFromPointEx 0x1F38 */
        {
            u64 pt = (u64)(u32)150 | ((u64)(u32)120 << 32);
            u64 cpt = (u64)(u32)6 | ((u64)(u32)0 << 32);
            if ((u64)win32k_syscall_dispatch(0x1F37, pt, 0, 0, 0, 0, 0) != hwnd) ok = 0;
            if ((u64)win32k_syscall_dispatch(0x1F38, hwnd, cpt, 1, 0, 0, 0) != child) ok = 0;
        }
        if ((u64)win32k_syscall_dispatch(0x1F39, hwnd, 0, 0, 0, 0, 0) != hwnd) ok = 0;
        if (win32k_syscall_dispatch(0x109a, child, 0, 0, 0, 0, 0) != 1) ok = 0;
    }
    /* SendMessageW bridge 0x1F36: WM_GETTEXTLENGTH after SetWindowTextW */
    if ((u64)win32k_syscall_dispatch(0x1F36, hwnd, 0x000Eu /* WM_GETTEXTLENGTH */, 0, 0, 0, 0) != 9) ok = 0;
    /* GetForegroundWindow 0x103c, SetFocus 0x1051, GetFocus 0x1F2A */
    win32k_syscall_dispatch(0x14d0, hwnd, 0, 0, 0, 0, 0); /* SetForegroundWindowForApplication */
    if ((u64)win32k_syscall_dispatch(0x103c, 0, 0, 0, 0, 0, 0) != hwnd) ok = 0;
    if ((u64)win32k_syscall_dispatch(0x1F2A, 0, 0, 0, 0, 0, 0) != hwnd) ok = 0;
    /* GetDC 0x100a valid, InvalidateRect 0x1004, GetUpdateRect 0x1053,
     * BeginPaint 0x1017, EndPaint 0x1019 */
    if (!win32k_syscall_dispatch(0x100a, hwnd, 0, 0, 0, 0, 0)) ok = 0;
    if (!win32k_syscall_dispatch(0x10c1, hwnd, 0, 0, 0, 0, 0)) ok = 0; /* start clean */
    if (win32k_syscall_dispatch(0x1053, hwnd, (u64)ur, 0, 0, 0, 0) != 0) ok = 0;
    if (!win32k_syscall_dispatch(0x1004, hwnd, 0, 1, 0, 0, 0)) ok = 0;
    ur[0] = ur[1] = ur[2] = ur[3] = -1;
    if (win32k_syscall_dispatch(0x1053, hwnd, (u64)ur, 0, 0, 0, 0) != 1) ok = 0;
    if (ur[0] != 0 || ur[1] != 0 || ur[2] != 198 || ur[3] != 88) ok = 0;
    /* partial client invalidate -> GetUpdateRect reports client coords */
    if (!win32k_syscall_dispatch(0x10c1, hwnd, 0, 0, 0, 0, 0)) ok = 0;
    ir[0] = 10; ir[1] = 20; ir[2] = 30; ir[3] = 40;
    if (!win32k_syscall_dispatch(0x1004, hwnd, (u64)ir, 1, 0, 0, 0)) ok = 0;
    if (win32k_syscall_dispatch(0x1053, hwnd, (u64)ur, 0, 0, 0, 0) != 1) ok = 0;
    if (ur[0] != 10 || ur[1] != 20 || ur[2] != 30 || ur[3] != 40) ok = 0;
    if (!win32k_syscall_dispatch(0x10c1, hwnd, 0, 0, 0, 0, 0)) ok = 0;
    ur[0] = ur[1] = ur[2] = ur[3] = -1;
    if (win32k_syscall_dispatch(0x1053, hwnd, (u64)ur, 0, 0, 0, 0) != 0) ok = 0;
    if (ur[0] != 0 || ur[1] != 0 || ur[2] != 0 || ur[3] != 0) ok = 0;
    if (!win32k_syscall_dispatch(0x1004, hwnd, 0, 1, 0, 0, 0)) ok = 0;
    memset(ps, 0, sizeof(ps));
    r = win32k_syscall_dispatch(0x1017, hwnd, (u64)ps, 0, 0, 0, 0);
    if (!r) ok = 0;
    if (*(u64 *)(ps + 0) != (u64)r) ok = 0;
    if (*(u32 *)(ps + 8) != 1) ok = 0;
    if (*(i32 *)(ps + 12) != 0 || *(i32 *)(ps + 20) != 198) ok = 0;
    if (!win32k_syscall_dispatch(0x1019, hwnd, (u64)ps, 0, 0, 0, 0)) ok = 0;
    /* GetQueueStatus 0x1432 / PostMessage 0x100f / PeekMessage 0x1001 (remove) / Dispatch */
    if (win32k_syscall_dispatch(0x100f, hwnd, 0x0400u + 1u, 0x1111, 0x2222, 0, 0) != 1) ok = 0;
    if ((win32k_syscall_dispatch(0x1432, 0xff, 0, 0, 0, 0, 0) & 0x0008u) == 0) ok = 0;
    memset(msg, 0, sizeof(msg));
    if (win32k_syscall_dispatch(0x1001, (u64)msg, hwnd, 0x401, 0x401, 1 /* PM_REMOVE */, 0) != 1) ok = 0;
    if (msg[0] != hwnd || (u32)msg[1] != 0x401u || msg[2] != 0x1111u || msg[3] != 0x2222u) ok = 0;
    /* queue empty now */
    if (win32k_syscall_dispatch(0x1001, (u64)msg, hwnd, 0, 0, 0, 0) != 0) ok = 0;
    /* FindWindowEx 0x106c finds by class ascii (bridge v1) */
    if ((u64)win32k_syscall_dispatch(0x106c, 0, 0, (u64)"SysTestCls", 0, 0, 0) != hwnd) ok = 0;
    /* GetWindowLongPtr 0x1F32 style & SetWindowLongPtr 0x1523 */
    if ((u32)win32k_syscall_dispatch(0x1F32, hwnd, (u64)(i32)-16, 0, 0, 0, 0) != (0x00CF0000u | 0x10000000u)) ok = 0;
    /* GetSystemMenu 0x1060 / GetDoubleClickTime 0x10ae */
    if ((u64)win32k_syscall_dispatch(0x1060, hwnd, 0, 0, 0, 0, 0) != hwnd) ok = 0;
    if (win32k_syscall_dispatch(0x10ae, 0, 0, 0, 0, 0, 0) != 500) ok = 0;
    /* round 27: real 0x10A8 NtUserRegisterClassExWOW + 0x10B3
     * NtUserUnregisterClass with WNDCLASSEXW metadata / UNICODE_STRING */
    {
        u8 wc[0x50];
        u32 cstyle = 0; u64 chinst = 0, chbr = 0, hsm = 0;
        char cmenu[32];
        u16 cname_w[] = { 'S','y','s','R','e','g','C','l','s',0 };
        u16 cmenu_w[] = { 'S','y','s','M','e','n','u',0 };
        u8 ustr[16];
        memset(wc, 0, sizeof(wc));
        *(u32 *)(wc + 0) = 0x50;
        *(u32 *)(wc + 4) = 0x0020u;
        *(u64 *)(wc + 8) = 0x12345678ull; /* lpfnWndProc */
        *(u64 *)(wc + 24) = 0x1111ull;    /* hInstance */
        *(u64 *)(wc + 32) = 0x2222ull;    /* hIcon */
        *(u64 *)(wc + 40) = 0x3333ull;    /* hCursor */
        *(u64 *)(wc + 48) = 0x4444ull;    /* hbrBackground */
        *(u64 *)(wc + 56) = (u64)cmenu_w; /* lpszMenuName */
        *(u64 *)(wc + 64) = (u64)cname_w; /* lpszClassName */
        *(u64 *)(wc + 72) = 0x5555ull;    /* hIconSm */
        if (!win32k_syscall_dispatch(0x10a8, (u64)wc, 0, 0, 0, 0, 0)) ok = 0;
        memset(cmenu, 0, sizeof(cmenu));
        if (!w32k_class_query("sysregcls", &cstyle, &chinst, NULL, NULL, &chbr,
                              cmenu, sizeof(cmenu), &hsm)) ok = 0;
        if (cstyle != 0x0020u || chinst != 0x1111ull || chbr != 0x4444ull ||
            hsm != 0x5555ull || cmenu[0] != 'S' || cmenu[3] != 'M') ok = 0;
        /* ReactOS NtUserRegisterClassExWOW real signature: class/menu names
         * come from a2 UNICODE_STRING and a4 CLSMENUNAME with lpwcx string
         * fields NULL; invalid hInstance/flags/cbClsExtra are rejected. */
        {
            u16 altname_w[] = { 'A','l','t','C','l','s',0 };
            u16 altmenu_w[] = { 'A','l','t','M','e','n','u',0 };
            u8 nus[16], mus[16], cm[8];
            char qmenu[32];
            memset(nus, 0, sizeof(nus)); memset(mus, 0, sizeof(mus));
            *(u16 *)(nus + 0) = (u16)(sizeof(altname_w) - 2);
            *(u16 *)(nus + 2) = (u16)sizeof(altname_w);
            *(u64 *)(nus + 8) = (u64)altname_w;
            *(u16 *)(mus + 0) = (u16)(sizeof(altmenu_w) - 2);
            *(u16 *)(mus + 2) = (u16)sizeof(altmenu_w);
            *(u64 *)(mus + 8) = (u64)altmenu_w;
            *(u64 *)(cm + 0) = (u64)mus;
            *(u64 *)(wc + 56) = 0; /* lpszMenuName NULL -> a4 CLSMENUNAME */
            *(u64 *)(wc + 64) = 0; /* lpszClassName NULL -> a2 UNICODE_STRING */
            *(u32 *)(wc + 4) = 0x0030u;
            /* invalid registration flags (only CSF_ANSIPROC=1 allowed) */
            if (win32k_syscall_dispatch(0x10a8, (u64)wc, (u64)nus, 0, (u64)cm, 0, 2)) ok = 0;
            /* NULL hInstance rejected */
            *(u64 *)(wc + 24) = 0;
            if (win32k_syscall_dispatch(0x10a8, (u64)wc, (u64)nus, 0, (u64)cm, 0, 0)) ok = 0;
            *(u64 *)(wc + 24) = 0x1111ull;
            /* negative cbClsExtra rejected */
            *(i32 *)(wc + 16) = -1;
            if (win32k_syscall_dispatch(0x10a8, (u64)wc, (u64)nus, 0, (u64)cm, 0, 0)) ok = 0;
            *(i32 *)(wc + 16) = 0;
            if (!win32k_syscall_dispatch(0x10a8, (u64)wc, (u64)nus, 0, (u64)cm, 0, 0)) ok = 0;
            memset(qmenu, 0, sizeof(qmenu));
            if (!w32k_class_query("altcls", &cstyle, NULL, NULL, NULL, NULL,
                                  qmenu, sizeof(qmenu), NULL) ||
                qmenu[0] != 'A' || qmenu[3] != 'M') ok = 0;
            if (win32k_syscall_dispatch(0x10b3, (u64)nus, 0, 0, 0, 0, 0) != 1) ok = 0;
            /* restore lpwcx fields for the remaining lpwcx-path checks */
            *(u64 *)(wc + 56) = (u64)cmenu_w;
            *(u64 *)(wc + 64) = (u64)cname_w;
            *(u32 *)(wc + 4) = 0x0020u;
            if (win32k_syscall_dispatch(0x10a8, (u64)wc, 0, 0, 0, 0, 0) == 0) ok = 0;
        }
        /* invalid cbSize must be rejected */
        *(u32 *)(wc + 0) = 0x40;
        if (win32k_syscall_dispatch(0x10a8, (u64)wc, 0, 0, 0, 0, 0)) ok = 0;
        memset(ustr, 0, sizeof(ustr));
        *(u16 *)(ustr + 0) = (u16)(sizeof(cname_w) - 2);
        *(u16 *)(ustr + 2) = (u16)sizeof(cname_w);
        *(u64 *)(ustr + 8) = (u64)cname_w;
        if (win32k_syscall_dispatch(0x10b3, (u64)ustr, 0, (u64)&ustr[0], 0, 0, 0) != 1) ok = 0;
        if (w32k_class_query("SysRegCls", NULL, NULL, NULL, NULL, NULL, NULL, 0, NULL)) ok = 0;
        if (win32k_syscall_dispatch(0x10b3, (u64)ustr, 0, 0, 0, 0, 0) != 0) ok = 0;
    }
    /* round 27: DefWindowProc WM_ERASEBKGND class hbrBackground fill
     * (ReactOS defwnd.c): real solid brush handle stored in WNDCLASSEXW,
     * real window DC, WM_ERASEBKGND -> surface pixel equals brush color. */
    {
        u16 bcls_w[] = { 'S','y','s','B','r','u','s','h','C','l','s',0 };
        u16 btitle_w[] = { 'B',0 };
        u16 bmenu_w[] = { 0 };
        u8 wc2[0x50], desc[96], ustr2[16];
        u64 br = gdi_create_solid_brush(0x00123456u);
        u64 winhwnd = 0;
        if (!br) ok = 0;
        memset(wc2, 0, sizeof(wc2));
        *(u32 *)(wc2 + 0) = 0x50;
        *(u64 *)(wc2 + 8) = 0x1234ull;
        *(u64 *)(wc2 + 24) = 0x1111ull;
        *(u64 *)(wc2 + 48) = br;
        *(u64 *)(wc2 + 64) = (u64)bcls_w;
        if (win32k_syscall_dispatch(0x10a8, (u64)wc2, 0, 0, 0, 0, 0) == 0) ok = 0;
        memset(desc, 0, sizeof(desc));
        *(u64 *)(desc + 8) = (u64)bcls_w;
        *(u64 *)(desc + 16) = (u64)btitle_w;
        *(u32 *)(desc + 24) = 0x90000000u; /* WS_POPUP|WS_VISIBLE */
        *(i32 *)(desc + 48) = 50;
        *(i32 *)(desc + 56) = 40;
        winhwnd = (u64)win32k_syscall_dispatch(0x1F3A, (u64)desc, 0, 0, 0, 0, 0);
        if (!winhwnd) ok = 0;
        if (winhwnd) {
            u64 wdc = win32k_display_window_dc(winhwnd);
            if (!wdc) ok = 0;
            if ((i64)win32k_syscall_dispatch(0x1F36, winhwnd, 0x0014u,
                                             wdc, 0, 0, 0) != 1) ok = 0;
            if (win32k_display_window_pixel(winhwnd, 5, 5) != 0x00123456u) ok = 0;
            win32k_syscall_dispatch(0x109a, winhwnd, 0, 0, 0, 0, 0);
        }
        memset(ustr2, 0, sizeof(ustr2));
        *(u16 *)(ustr2 + 0) = (u16)(sizeof(bcls_w) - 2);
        *(u16 *)(ustr2 + 2) = (u16)sizeof(bcls_w);
        *(u64 *)(ustr2 + 8) = (u64)bcls_w;
        win32k_syscall_dispatch(0x10b3, (u64)ustr2, 0, 0, 0, 0, 0);
        if (br) gdi_delete_object(br);
        (void)bmenu_w;
    }
    /* DestroyWindow 0x109a */
    if (win32k_syscall_dispatch(0x109a, hwnd, 0, 0, 0, 0, 0) != 1) ok = 0;
    if (win32k_syscall_dispatch(0x1F25, hwnd, 0, 0, 0, 0, 0) != 0) ok = 0;
    /* Software cursor compositing + NtUserShowCursor 0x14fc display counter +
     * GetCursorInfo 0x13ff showing flag */
    if (win32k_syscall_dispatch(0x14c7, 600, 500, 0, 0, 0, 0) != 1) ok = 0;
    win32k_display_composite();
    if (win32k_display_pixel(600, 500) != 0x00000000u) ok = 0; /* outline */
    if (win32k_display_pixel(601, 502) != 0x00ffffffu) ok = 0; /* fill */
    if ((i64)win32k_syscall_dispatch(0x14fc, 0 /* FALSE */, 0, 0, 0, 0, 0) != -1) ok = 0;
    memset(ci, 0, sizeof(ci));
    if (!win32k_syscall_dispatch(0x13ff, (u64)ci, 0, 0, 0, 0, 0)) ok = 0;
    if (*(u32 *)(ci + 4) != 0) ok = 0;
    win32k_display_composite();
    if (win32k_display_pixel(600, 500) != win32k_display_wallpaper_pixel(600, 500)) ok = 0; /* Win10 wallpaper restored */
    if ((i64)win32k_syscall_dispatch(0x14fc, 1 /* TRUE */, 0, 0, 0, 0, 0) != 0) ok = 0;
    memset(ci, 0, sizeof(ci));
    if (!win32k_syscall_dispatch(0x13ff, (u64)ci, 0, 0, 0, 0, 0)) ok = 0;
    if (*(u32 *)(ci + 4) != 1 || *(i32 *)(ci + 16) != 600 || *(i32 *)(ci + 20) != 500) ok = 0;
    win32k_display_composite();
    if (win32k_display_pixel(600, 500) != 0x00000000u) ok = 0;
    win32k_syscall_dispatch(0x14c7, 640, 360, 0, 0, 0, 0);
    win32k_display_composite();
    /* unsupported syscall returns STATUS_NOT_IMPLEMENTED */
    calls0 = win32k_syscall_unhandled_count();
    r = win32k_syscall_dispatch(0x1404, 0, 0, 0, 0, 0, 0);
    if ((u32)r != STATUS_NOT_IMPLEMENTED || win32k_syscall_unhandled_count() != calls0 + 1) ok = 0;
    if (win32k_syscall_call_count() < 20) ok = 0;

    /* online switch off by default; turning it on/off toggles installed() */
    if (win32k_syscall_installed() != 0) ok = 0;
    win32k_syscall_install(1);
    if (win32k_syscall_installed() != 1) ok = 0;
    win32k_syscall_install(0);
    if (win32k_syscall_installed() != 0) ok = 0;

    if (oldd) w32k_switch_desktop(oldd);
    if (dc) gdi_delete_dc(dc);
    if (bmp) gdi_delete_bitmap(bmp);

    kprintf("[win32k-syscall] real win32u numbers dispatch (Peek/Post/GetDC/BeginPaint/SetWindowText/FindWindowEx/Rectangle/SetPixel/GetPixel) + private bridge 0x1Fxx + unhandled=%u : %s\n",
            win32k_syscall_unhandled_count(), ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
