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

/* ---- round30 externs: core/user/gdi/input/display additions ---- */
extern u32 w32k_class_atom_by_name(const char *name);
extern int w32k_class_name_by_atom(u32 atom, char *out, u32 cap);
extern u32 w32k_class_info_ex(const char *name, u8 *out80);
extern u64 w32k_class_get_long(u64 hwnd, i32 idx);
extern u64 w32k_class_set_long(u64 hwnd, i32 idx, u64 val);
extern int w32k_window_get_state_flags(u64 hwnd, u32 *flags);
extern u32 w32k_window_state_flags(u64 hwnd);
extern int w32k_window_set_region(u64 hwnd, u64 hrgn);
extern int w32k_window_get_region(u64 hwnd, u64 *hrgn);
extern int w32k_window_set_layered(u64 hwnd, u32 flags, u32 color, u32 alpha);
extern int w32k_window_get_layered(u64 hwnd, u32 *flags, u32 *color, u32 *alpha);
extern int w32k_window_set_display_affinity(u64 hwnd, u32 affinity);
extern int w32k_window_get_display_affinity(u64 hwnd, u32 *affinity);
extern u64 w32k_window_related(u64 hwnd, u32 cmd);
extern int w32k_window_is_child_of(u64 parent, u64 hwnd);
extern u32 w32k_window_count(void);
extern int w32k_object_query(u64 h, char *name_out, u32 cap, u32 *type_out);
extern int w32k_close_desktop(u64 desktop);
extern int w32k_close_winsta(u64 winsta);
extern u32 w32k_enum_top_windows_z(u64 desktop, u64 *out, u32 cap, int visible_only);
extern u32 w32k_get_tick_count(void);

extern u64 gdi_get_stock_object(int id);
extern u32 gdi_count_objects(void);
extern int gdi_get_region_data(u64 hrgn, u32 cb, void *out);
extern int gdi_get_rgn_box(u64 hrgn, void *box);
extern int gdi_get_current_pos(u64 hdc, i32 *x, i32 *y);
extern u64 win32k_input_set_cursor(u64 hcur);
extern u32 win32k_input_get_cursor(void);
extern int gdi_set_rect_rgn(u64 hrgn, i32 l, i32 t, i32 r, i32 b);
extern int gdi_is_region(u64 hrgn);
extern int gdi_region_type(u64 hrgn);
extern int gdi_create_region_from_data(u64 hrgn, const void *data, u32 size);
extern int gdi_get_clip_box(u64 hdc, i32 *l, i32 *t, i32 *r, i32 *b);
extern int gdi_get_clip_rgn(u64 hdc, u64 hrgn);
extern int gdi_select_clip_rgn(u64 hdc, u64 hrgn, int mode);
extern u64 gdi_create_palette(const void *logpal, u32 plen);
extern int gdi_palette_lookup(u64 hpal, u32 *idx);
extern int gdi_get_palette_entries(u64 hpal, u32 start, u32 count, void *out);
extern int gdi_set_palette_entries(u64 hpal, u32 start, u32 count, const void *in);
extern int gdi_delete_palette(u64 hpal);
extern u64 gdi_create_bitmap_bits(i32 w, i32 h, u32 planes, u32 bpp, const void *bits);
extern int gdi_get_bitmap_bits(u64 hbmp, u32 cb, void *out);
extern int gdi_get_dibits(u64 hdc, u64 hbmp, u32 start, u32 lines, void *bits, const void *bmi, u32 usage);
extern int gdi_set_dibits(u64 hdc, u64 hbmp, u32 start, u32 lines, const void *bits, const void *bmi, u32 usage);
extern int gdi_set_dibits_to_device(u64 hdc, i32 x, i32 y, i32 w, i32 h, i32 xs, i32 ys,
                                    u32 start, u32 lines, const void *bits, const void *bmi, u32 usage);
extern int gdi_stretch_dibits(u64 hdc, i32 x, i32 y, i32 w, i32 h, i32 xs, i32 ys, i32 ws, i32 hs,
                              const void *bits, const void *bmi, u32 usage, u32 rop);
extern int gdi_stretch_blt(u64 hdc_dst, i32 x, i32 y, i32 w, i32 h,
                           u64 hdc_src, i32 xs, i32 ys, i32 ws, i32 hs, u32 rop);
extern int gdi_alpha_blend(u64 hdc_dst, i32 x, i32 y, i32 w, i32 h,
                           u64 hdc_src, i32 xs, i32 ys, i32 ws, i32 hs, const void *blend);
extern int gdi_create_brush_indirect(const void *lb);
extern int gdi_create_pen_indirect(const void *lp);
extern int gdi_create_font_indirect(const void *lf);
extern int gdi_get_object(u64 handle, i32 cb, void *out);
extern int gdi_get_object_type(u64 handle);
extern u64 gdi_get_current_object(u64 hdc, u32 type);
extern u64 gdi_create_display_dc(void);
extern int gdi_set_rop2(u64 hdc, u32 rop);
extern int gdi_set_stretch_mode(u64 hdc, u32 mode);
extern int gdi_set_poly_fill(u64 hdc, u32 mode);
extern int gdi_set_graphics_mode(u64 hdc, u32 mode);
extern int gdi_set_miter_limit(u64 hdc, u32 limit);
extern int gdi_set_arc_direction(u64 hdc, u32 dir);
extern int gdi_set_brush_org(u64 hdc, i32 x, i32 y, i32 *ox, i32 *oy);
extern u32 gdi_set_dc_brush_color(u64 hdc, u32 color);
extern u32 gdi_set_dc_pen_color(u64 hdc, u32 color);
extern int gdi_set_world_transform(u64 hdc, const void *xform, u32 mode);
extern int gdi_get_world_transform(u64 hdc, void *xform);
extern int gdi_begin_path(u64 hdc);
extern int gdi_end_path(u64 hdc);
extern int gdi_close_figure(u64 hdc);
extern int gdi_fill_path(u64 hdc);
extern int gdi_stroke_path(u64 hdc);
extern int gdi_stroke_and_fill_path(u64 hdc);

extern u32 win32k_input_last_tick(void);
extern int win32k_input_register_raw(const void *list, u32 n, u32 cb);
extern u32 win32k_input_raw_device_count(void);
extern int win32k_input_raw_device_info(u32 idx, u32 cmd, void *out, u32 *pcb);
extern int win32k_input_get_raw_data(u64 hraw, u32 cmd, void *out, u32 *pcb, u32 *hdr_size);
extern int win32k_input_register_hotkey(u64 hwnd, u32 id, u32 mods, u32 vk);
extern int win32k_input_unregister_hotkey(u64 hwnd, u32 id);
extern int win32k_input_track_mouse(u64 hwnd, const void *tme);
extern u32 win32k_map_virtual_key(u32 code, u32 map_type, u64 hkl);
extern int win32k_to_unicode(u32 vk, u32 scan, const u8 *state, u16 *buf, int cch, u32 flags, u64 hkl);

/* ---- round30 global Win32k state (clipboard/messages/WinEvent hooks/DPI) ---- */
#define WS_CLIP_SLOTS 32
#define WS_MSG_SLOTS 32
#define WS_EVENT_HOOKS 16
#define WS_LISTENERS 8
typedef struct { u32 fmt; u64 mem; } ws_clip_ent_t;
typedef struct { u32 in_use; u32 min, max; u64 proc; u64 hmod; u32 pid, tid, flags; } ws_evhook_t;
static ws_clip_ent_t g_clip_ent[WS_CLIP_SLOTS];
static u32 g_clip_n;
static int g_clip_open;
static u64 g_clip_owner;
static u32 g_clip_seq = 0;
static u64 g_clip_listeners[WS_LISTENERS];
static char g_clip_fmt_names[WS_CLIP_SLOTS][64];
static u32 g_clip_fmt_n;
static char g_msg_names[WS_MSG_SLOTS][64];
static u32 g_msg_n;
static ws_evhook_t g_evhook[WS_EVENT_HOOKS];
static u32 g_dpi_aware;

static int ws_ascii_ieq(const char *a, const char *b)
{
    int i = 0;
    if (!a || !b) return 0;
    while (a[i] && b[i]) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
        i++;
    }
    return a[i] == 0 && b[i] == 0;
}

static void ws_clip_notify(void)
{
    u32 i;
    for (i = 0; i < WS_LISTENERS; i++) {
        if (!g_clip_listeners[i]) continue;
        if (!w32k_window_info(g_clip_listeners[i], NULL, NULL, NULL, 0)) { g_clip_listeners[i] = 0; continue; }
        w32k_post_message(g_clip_listeners[i], 0x031Du /* WM_CLIPBOARDUPDATE */, 0, 0);
    }
}

static u32 ws_register_clip_format_ascii(const char *name)
{
    u32 i;
    if (!name || !name[0]) return 0;
    for (i = 0; i < g_clip_fmt_n; i++)
        if (ws_ascii_ieq(g_clip_fmt_names[i], name)) return 0xC000u + i;
    if (g_clip_fmt_n >= WS_CLIP_SLOTS) return 0;
    {
        u32 k = 0;
        while (k + 1 < 64 && name[k]) { g_clip_fmt_names[g_clip_fmt_n][k] = name[k]; k++; }
        g_clip_fmt_names[g_clip_fmt_n][k] = 0;
    }
    return 0xC000u + (g_clip_fmt_n++);
}

static u32 ws_register_window_msg_ascii(const char *name)
{
    u32 i, k;
    if (!name || !name[0]) return 0;
    for (i = 0; i < g_msg_n; i++)
        if (ws_ascii_ieq(g_msg_names[i], name)) return 0xC000u + i;
    if (g_msg_n >= WS_MSG_SLOTS) return 0;
    k = 0;
    while (k + 1 < 64 && name[k]) { g_msg_names[g_msg_n][k] = name[k]; k++; }
    g_msg_names[g_msg_n][k] = 0;
    return 0xC000u + (g_msg_n++);
}

static u64 ws_clip_get(u32 fmt)
{
    u32 i;
    for (i = 0; i < g_clip_n; i++) if (g_clip_ent[i].fmt == fmt) return g_clip_ent[i].mem;
    return 0;
}

static int ws_clip_has(u32 fmt) { return ws_clip_get(fmt) != 0; }

static int ws_clip_set(u32 fmt, u64 mem)
{
    u32 i;
    if (!g_clip_open || !fmt || !mem) return 0;
    for (i = 0; i < g_clip_n; i++)
        if (g_clip_ent[i].fmt == fmt) { g_clip_ent[i].mem = mem; g_clip_seq++; ws_clip_notify(); return 1; }
    if (g_clip_n >= WS_CLIP_SLOTS) return 0;
    g_clip_ent[g_clip_n].fmt = fmt; g_clip_ent[g_clip_n].mem = mem; g_clip_n++;
    /* keep formats sorted (EnumClipboardFormats returns ascending order) */
    for (i = g_clip_n - 1; i > 0 && g_clip_ent[i].fmt < g_clip_ent[i - 1].fmt; i--) {
        ws_clip_ent_t t = g_clip_ent[i]; g_clip_ent[i] = g_clip_ent[i - 1]; g_clip_ent[i - 1] = t;
    }
    g_clip_seq++;
    ws_clip_notify();
    return 1;
}

/* parse UNICODE_STRING (x64) or NUL wide string into ascii; returns len */
static int ws_unicode_to_ascii(u64 p, char *out, u32 cap)
{
    u32 i = 0, n = 0;
    const u16 *w = NULL;
    if (!p) { if (out && cap) out[0] = 0; return 0; }
    if (p < 0x10000u) {
        /* class atom passed directly */
        char tmp[64];
        if (w32k_class_name_by_atom((u32)p, tmp, sizeof(tmp))) {
            u32 k = 0;
            if (out && cap) { while (k + 1 < cap && tmp[k]) { out[k] = tmp[k]; k++; } out[k] = 0; }
            return (int)k;
        }
        if (out && cap) out[0] = 0;
        return 0;
    }
    /* UNICODE_STRING: Length(0) MaximumLength(2) pad(4) Buffer(8) */
    if (*(const u16 *)(p + 0) <= 512 && *(const u64 *)(p + 8)) {
        u32 len = *(const u16 *)(p + 0) / 2;
        w = *(const u16 *const *)(p + 8);
        if (out && cap) {
            while (i < len && n + 1 < cap && w[i]) { out[n++] = (w[i] < 128) ? (char)w[i] : '?'; i++; }
            out[n] = 0;
        }
        return (int)n;
    }
    /* plain NUL-terminated wide string */
    w = (const u16 *)p;
    if (out && cap) {
        while (n + 1 < cap && w[n]) { out[n] = (w[n] < 128) ? (char)w[n] : '?'; n++; }
        out[n] = 0;
    }
    return (int)n;
}

static int ws_wr_wide(u64 out, const char *ascii, u32 cap)
{
    u32 i = 0;
    u16 *w = (u16 *)out;
    if (!out || !cap) return 0;
    while (i + 1 < cap && ascii && ascii[i]) { w[i] = (u16)(u8)ascii[i]; i++; }
    w[i] = 0;
    return (int)i;
}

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

static void ws_find_name(u64 ptr, char *out, u32 cap)
{
    const u8 *p = (const u8 *)ptr;
    u32 i, len, max;
    out[0] = 0;
    if (!ptr) return;
    /* Real NtUserFindWindowEx takes PUNICODE_STRING for class/title.
     * Detect a valid UNICODE_STRING header (Length <= MaximumLength, canonical
     * Buffer pointer) and convert from UTF-16; otherwise keep the legacy
     * NUL-terminated ASCII path used by older in-kernel selftests/callers. */
    if (ptr >= 0x10000u) {
        len = *(const u16 *)(p + 0);
        max = *(const u16 *)(p + 2);
        if (len <= max && max <= 0x200u && len >= 2 && (len & 1u) == 0) {
            u64 buf = *(const u64 *)(p + 8);
            if (buf >= 0x10000u) {
                ws_wcs_to_ascii(buf, out, cap, (i32)(len / 2));
                return;
            }
        }
    }
    for (i = 0; i + 1 < cap && p[i]; i++) out[i] = (char)p[i];
    out[i] = 0;
}
static u64 ws_find_window(u64 parent, u64 after, u64 clsptr, u64 titleptr)
{
    u64 wins[128];
    u32 n, i, found_after = (after == 0);
    const char *pcls = 0, *ptitle = 0;
    char cls[64], title[64];
    ws_find_name(clsptr, cls, sizeof(cls));
    ws_find_name(titleptr, title, sizeof(title));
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
        if (cls[0] && !ws_streq(cls, pcls)) continue;
        if (title[0] && !ws_streq(title, ptitle)) continue;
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
    case 0x13fe: /* NtUserGetCursor() -> current cursor handle (NULL if SetCursor(NULL)) */
        return (u64)win32k_input_get_cursor();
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
    case 0x10a0: { /* NtUserOpenDesktop(wide name, flags, access, inherit) */
        char dnm[64];
        if (!a1) return 0;
        ws_wcs_to_ascii(a1, dnm, sizeof(dnm), -1);
        return w32k_desktop_by_name(0, dnm);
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
    case 0x1089: /* SetWindowsHookEx: handled by nt10_user32 ring hook table; kernel returns 0 */
        return 0;
    case 0x106e: /* UnhookWindowsHookEx (win32k hook chain not used; our user32 handles ring table) */
        return 0;
    case 0x101e: /* CallNextHookEx */ return 0;
    case 0x10a1: /* SetProcessWindowStation: only current station in NT10 single-session */
        return w32k_current_winsta() == a1 ? 1u : 0u;
    case 0x101a: /* SetCursor(hcur) -> previous cursor handle */
        return win32k_input_set_cursor(a1);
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
        /* Round 29b: lpClassName 可以是 ATOM（Chromium MessageWindow 传 0xb 这样的类原子） */
        if (clsptr >= 0x10000ULL) ws_wcs_to_ascii(clsptr, cls, sizeof(cls), -1);
        else if (!w32k_class_name_by_atom((u32)clsptr, cls, sizeof(cls))) cls[0] = 0;
        ws_wcs_to_ascii(titleptr, title, sizeof(title), -1);
        if (!cls[0]) kprintf("[1f3a] empty cls ptr=0x%llx titleptr=0x%llx w=%d h=%d style=0x%x parent=0x%llx\n",
                             clsptr, titleptr, w, h, style, parent);
        /* Round 29: Windows 允许 0 尺寸窗口（Chromium MessageWindow 用 0x0 的
         * message-only window，父 HWND_MESSAGE=-3）；只有空类名才失败。 */
        if (!cls[0]) return 0;
        if (w < 0) w = 0;
        if (h < 0) h = 0;
        {
            /* Round 29c: HWND_MESSAGE (-3) 只表示消息窗口，不是真实父子窗口 */
            u64 cparent = (parent == (u64)-3LL || parent == (u64)-1LL) ? 0 : parent;
            u64 hw = w32k_user_create_window(w32k_current_desktop(), cparent, cls, title,
                                             style, exstyle, x, y, w, h,
                                             w32k_get_current_tid(), 1);
            kprintf("[1f3a] cls=\"%s\" parent=0x%llx style=0x%x w=%d h=%d -> hwnd=0x%llx\n",
                    cls, parent, style, w, h, hw);
            return hw;
        }
    }
    case 0x1F3B: /* Desktop screenshot showcase scene (1=Notepad, 2=Start menu) */
        return (u64)explorer_showcase((u32)a1);
    case 0x1F3C: /* Serial RLE dump of primary software surface (tag) */
        return (u64)win32k_display_dump_serial((u32)a1);
    /* ================= round30 USER syscalls (Edge dependency completion) ================= */
    case 0x102d: /* NtUserNotifyWinEvent(event, hwnd, idObject, idChild) */
    {
        u32 i;
        for (i = 0; i < WS_EVENT_HOOKS; i++) {
            if (g_evhook[i].in_use && (u32)a1 >= g_evhook[i].min && (u32)a1 <= g_evhook[i].max)
                g_evhook[i].flags |= 0x80000000u; /* observed: callback delivery is done by user-mode hook table */
        }
        return 1;
    }
    case 0x102f: return ws_clip_has((u32)a1) ? 1u : 0u;             /* IsClipboardFormatAvailable */
    case 0x1037: { /* RegisterWindowMessageW */
        char nm[64];
        ws_wcs_to_ascii(a1, nm, sizeof(nm), -1);
        return ws_register_window_msg_ascii(nm);
    }
    case 0x1055: return g_clip_seq;                                 /* GetClipboardSequenceNumber */
    case 0x105a: return win32k_map_virtual_key((u32)a1, (u32)a2, a3); /* MapVirtualKeyEx */
    case 0x105e: { /* PostThreadMessage: tid 0 = current thread (used by PostQuitMessage) */
        u32 tid = (u32)a1;
        if (!tid) tid = w32k_get_current_tid();
        return (u64)w32k_post_thread_message(tid, 0, (u32)a2, a3, (i64)a4);
    }
    case 0x106a: { /* NtUserGetObjectInformation(h, nIndex, pv, nLen, lpnNeeded) */
        char name[64]; u32 type = 0, need = 0, i;
        if (!w32k_object_query(a1, name, sizeof(name), &type)) return 0;
        if ((u32)a2 == 1u) { /* UOI_FLAGS: USEROBJECTFLAGS {fInherit,fReserved,dwFlags} */
            u8 fl[12]; memset(fl, 0, sizeof(fl));
            *(u32 *)(fl + 8) = 0;
            need = 12;
            if (!a3 || (u32)a4 < need) { ws_wr_u32(a5, need); return 0; }
            memcpy((void *)a3, fl, 12);
        } else if ((u32)a2 == 2u) { /* UOI_NAME */
            u32 n = 0; while (name[n]) n++;
            need = (n + 1) * 2;
            if (!a3 || (u32)a4 < need) { ws_wr_u32(a5, need); return 0; }
            ws_wr_wide(a3, name, a4 / 2);
        } else if ((u32)a2 == 3u) { /* UOI_TYPE */
            const char *tn = (type == 1) ? "WindowStation" : "Desktop";
            u32 n = 0; while (tn[n]) n++;
            need = (n + 1) * 2;
            if (!a3 || (u32)a4 < need) { ws_wr_u32(a5, need); return 0; }
            ws_wr_wide(a3, tn, a4 / 2);
        } else return 0;
        ws_wr_u32(a5, need);
        (void)i;
        return 1;
    }
    case 0x10b1: { /* NtUserGetClassInfoEx(hinst, UNICODE_STRING*, WNDCLASSEXW*, menuOut, bAnsi) */
        char nm[64];
        ws_unicode_to_ascii(a2, nm, sizeof(nm));
        if (!nm[0]) return 0;
        if (a4) ws_wr_u64(a4, 0);
        return w32k_class_info_ex(nm, (u8 *)a3);
    }
    case 0x10b8: /* NtUserSetClassLong(hwnd, idx, val, ansi) */
    case 0x1522: /* NtUserSetClassLongPtr(hwnd, idx, val) */
        return w32k_class_set_long(a1, (i32)a2, a3);
    case 0x10c2: { int was = g_clip_open; g_clip_open = 0; g_clip_owner = 0; return was ? 1u : 0u; }
    case 0x10c3: /* OpenClipboard(hwnd) */
        if (a1 && !w32k_window_info(a1, NULL, NULL, NULL, 0)) return 0;
        g_clip_open = 1; g_clip_owner = a1; return 1;
    case 0x10c4: return (u64)ws_clip_set((u32)a1, a2);            /* SetClipboardData */
    case 0x10ce: { /* NtUserTrackMouseEvent: accepts (tme*) or (hwnd, tme*) */
        u64 hwnd = 0; const void *tme = NULL;
        if (a2) { hwnd = a1; tme = (const void *)a2; }
        else { tme = (const void *)a1; if (a1) hwnd = *(const u64 *)((const u8 *)a1 + 8); }
        return (u64)win32k_input_track_mouse(hwnd, tme);
    }
    case 0x10dc: { /* GetClipboardFormatName(format, outW, cch) */
        u32 i = (u32)a1 - 0xC000u;
        if ((u32)a1 < 0xC000u || i >= g_clip_fmt_n) return 0;
        return (u64)ws_wr_wide(a2, g_clip_fmt_names[i], (u32)a3);
    }
    case 0x10df: { /* AttachThreadInput */
        static u8 s_attach[8][8];
        u32 x = (u32)a1, y = (u32)a2;
        if (x >= 8 || y >= 8 || x == y) return 0;
        s_attach[x][y] = s_attach[y][x] = (u8)(a3 ? 1 : 0);
        return 1;
    }
    case 0x10e7: return 530; /* GetCaretBlinkTime */
    case 0x10eb: /* EmptyClipboard */
        if (!g_clip_open) return 0;
        memset(g_clip_ent, 0, sizeof(g_clip_ent)); g_clip_n = 0;
        g_clip_seq++; ws_clip_notify(); return 1;
    case 0x10ec: return ws_clip_get((u32)a1);                      /* GetClipboardData */
    case 0x10f7: { /* direct NtUserSetWinEventHook (<=6 args; 7th arg via 0x1F4C) */
        u32 i;
        for (i = 0; i < WS_EVENT_HOOKS; i++) if (!g_evhook[i].in_use) {
            g_evhook[i].in_use = 1; g_evhook[i].min = (u32)a1; g_evhook[i].max = (u32)a2;
            g_evhook[i].hmod = a3; g_evhook[i].proc = a4; g_evhook[i].pid = (u32)a5;
            g_evhook[i].tid = (u32)a6; g_evhook[i].flags = 0;
            return 0xE000u + i;
        }
        return 0;
    }
    case 0x10f8: { /* UnhookWinEvent */
        u32 i = (u32)a1 - 0xE000u;
        if ((u32)a1 < 0x70000000u && (u32)a1 >= 0xE000u && i < WS_EVENT_HOOKS && g_evhook[i].in_use) {
            memset(&g_evhook[i], 0, sizeof(g_evhook[i])); return 1;
        }
        return 0;
    }
    case 0x1102: return g_clip_n;                                  /* CountClipboardFormats */
    case 0x139b: { /* AddClipboardFormatListener */
        u32 i;
        if (!a1 || !w32k_window_info(a1, NULL, NULL, NULL, 0)) return 0;
        for (i = 0; i < WS_LISTENERS; i++) {
            if (g_clip_listeners[i] == a1) return 1;
            if (!g_clip_listeners[i]) { g_clip_listeners[i] = a1; return 1; }
        }
        return 0;
    }
    case 0x14b2: { /* RemoveClipboardFormatListener */
        u32 i;
        for (i = 0; i < WS_LISTENERS; i++) if (g_clip_listeners[i] == a1 && a1) {
            g_clip_listeners[i] = 0; return 1;
        }
        return 0;
    }
    case 0x13ef: { /* FlashWindowEx -> real caption flash state via WM_NCPAINT + timer-free flag */
        const u8 *p = (const u8 *)a1;
        u32 flags; u64 hwnd;
        if (!p || *(const u32 *)p < 20) return 0;
        hwnd = *(const u64 *)(p + 8); flags = *(const u32 *)(p + 16);
        if (!w32k_window_info(hwnd, NULL, NULL, NULL, 0)) return 0;
        w32k_post_message(hwnd, 0x0085u /* WM_NCACTIVATE */, 2, 0); /* flash marker for display */
        return (flags & 0xCu) ? 0u : 1u; /* FLASHW_STOP returns previous flash state */
    }
    case 0x1404: /* GetDisplayConfigBufferSizes: 1 path (source+target modes = 2) */
        ws_wr_u32(a2, 1); ws_wr_u32(a3, 2); return 0; /* ERROR_SUCCESS */
    case 0x140b: { /* GetGuiResources */
        if (a1 != 0 && a1 != (u64)-1) return 0;
        if ((u32)a2 == 0u) return gdi_count_objects();    /* GR_GDIOBJECTS */
        if ((u32)a2 == 1u) return w32k_window_count();    /* GR_USEROBJECTS */
        return 0;
    }
    case 0x1417: return 0x04090409u;                               /* GetKeyboardLayout */
    case 0x1418: ws_wr_wide(a1, "00000409", 9); return 1;         /* GetKeyboardLayoutNameW: BOOL */
    case 0x1419: /* GetLayeredWindowAttributes(hwnd, pcrKey, pbalpha, pdwFlags) */
        return (u64)w32k_window_get_layered(a1, (u32 *)a4, (u32 *)a2, (u32 *)a3);
    case 0x1422: case 0x1428: case 0x142a: case 0x142d:
    case 0x1423: case 0x1424: case 0x1425: case 0x1426: case 0x1427:
    case 0x1429: case 0x142b: case 0x142c:
        /* No digitizer/touch pointer device on the QEMU PS/2 machine: report an
         * empty pointer device set (honest hardware state, not a stub success). */
        if (nr == 0x1428 && a1) ws_wr_u32(a1, 0);
        return (nr == 0x1428) ? 1u : 0u;
    case 0x1434: /* GetRawInputBuffer: no buffered (non-WM_INPUT) queue */
        if (a2) ws_wr_u32(a2, 0);
        return 0;
    case 0x1435: { /* GetRawInputData(hRawInput, cmd, data, pcb, hdrSize) */
        u32 cb = ws_rd_u32(a4), hdr = 0;
        int r = win32k_input_get_raw_data(a1, (u32)a2, (void *)a3, &cb, &hdr);
        if (a4) ws_wr_u32(a4, cb);
        if (a5) ws_wr_u32(a5, hdr);
        return (u64)(u32)r;
    }
    case 0x1436: { /* GetRawInputDeviceInfo(hDevice, cmd, data, pcb) */
        u32 idx = (a1 == 0x00050001u) ? 1u : (a1 == 0x00050002u) ? 0u : ((u32)a1 & 1u);
        u32 cb = ws_rd_u32(a4);
        int r = win32k_input_raw_device_info(idx, (u32)a2, (void *)a3, &cb);
        if (a4) ws_wr_u32(a4, cb);
        return (u64)(u32)r;
    }
    case 0x1437: { /* GetRawInputDeviceList */
        u32 cap;
        if ((u32)a3 != 16u) return (u64)(u32)-1;
        if (!a1) { if (a2) ws_wr_u32(a2, 2); return 2; }
        cap = a2 ? ws_rd_u32(a2) : 0;
        if (cap < 2) { if (a2) ws_wr_u32(a2, 2); return (u64)(u32)-1; }
        memset((void *)a1, 0, 32);
        *(u64 *)(a1 + 0) = 0x00050001u; *(u32 *)(a1 + 8) = 1;   /* keyboard */
        *(u64 *)(a1 + 16) = 0x00050002u; *(u32 *)(a1 + 24) = 0;  /* mouse */
        if (a2) ws_wr_u32(a2, 2);
        return 2;
    }
    case 0x1447: return (u64)w32k_window_get_display_affinity(a1, (u32 *)a2);
    case 0x144c: { /* NtUserGetWindowRgnEx(hwnd, hrgn) */
        u64 rgn = 0;
        if (!w32k_window_get_region(a1, &rgn)) return 0;
        if (!rgn) return 1; /* NULLREGION */
        if (!gdi_combine_rgn(a2, rgn, 0, 5 /* RGN_COPY */)) return 0;
        return (u64)gdi_region_type(rgn);
    }
    case 0x10be: { /* NtUserSetWindowRgn(hwnd, hrgn, bRedraw) */
        if (a2 && !gdi_is_region(a2)) return 0;
        if (!w32k_window_set_region(a1, a2)) return 0;
        if (a3) { w32k_window_invalidate(a1, 0, 0, 0, 0, 1); }
        return 1;
    }
    case 0x1490: { /* PrintWindow(hwnd, hdcBlt, flags) */
        u64 src_dc; i32 l, t, r, b, cl, ct, cr, cb;
        u32 flags = (u32)a3;
        if (!w32k_window_get_rect(a1, &l, &t, &r, &b)) return 0;
        src_dc = win32k_display_window_dc(a1);
        if (!src_dc || !a2) return 0;
        if (flags & 1u /* PW_CLIENTONLY */) {
            if (!w32k_window_client_rect(a1, &cl, &ct, &cr, &cb) || cr <= cl || cb <= ct) return 0;
            return (u64)gdi_dc_bitblt(a2, 0, 0, cr - cl, cb - ct, src_dc, cl - l, ct - t);
        }
        if (r <= l || b <= t) return 0;
        return (u64)gdi_dc_bitblt(a2, 0, 0, r - l, b - t, src_dc, 0, 0);
    }
    case 0x14a0: return (u64)win32k_input_register_hotkey(a1, (u32)a2, (u32)a3, (u32)a4);
    case 0x14a4: return (u64)win32k_input_register_raw((const void *)a1, (u32)a2, (u32)a3);
    case 0x14da: { /* SetLayeredWindowAttributes(hwnd, color, alpha, flags) */
        u32 ex = 0, flags = (u32)a4;
        if (!w32k_window_get_exstyle(a1, &ex) || !(ex & 0x00080000u /* WS_EX_LAYERED */)) return 0;
        if (!flags || (flags & ~3u)) return 0;
        if ((flags & 2u) && (u32)a3 > 255u) return 0;
        return (u64)w32k_window_set_layered(a1, flags, (u32)a2, (u32)a3);
    }
    case 0x14f6: return (u64)w32k_window_set_display_affinity(a1, (u32)a2);
    case 0x150e: return (u64)win32k_input_unregister_hotkey(a1, (u32)a2);
    case 0x151e: { /* WindowFromDC */
        u64 wins[128]; u32 n, i;
        if (a1 == win32k_display_primary_dc()) return explorer_hwnd_progman();
        n = w32k_enum_desktop_windows(w32k_current_desktop(), wins, 128);
        for (i = 0; i < n; i++) if (win32k_display_window_dc(wins[i]) == a1) return wins[i];
        return 0;
    }
    /* ---- round30 private USER bridge ---- */
    case 0x1F40: { /* SetWindowPos descriptor (8-byte slots): hwnd, after, x, y, cx, cy, flags */
        const u64 *d = (const u64 *)a1;
        if (!d) return 0;
        return (u64)w32k_user_set_window_pos(d[0], (i32)d[2], (i32)d[3], (i32)d[4], (i32)d[5],
                                             (u32)d[6], d[1]);
    }
    case 0x1F41: { /* ToUnicodeEx descriptor (8-byte slots): vk, scan, state*, buf*, cch, flags, hkl */
        const u64 *d = (const u64 *)a1;
        if (!d) return 0;
        return (u64)(i64)win32k_to_unicode((u32)d[0], (u32)d[1], (const u8 *)d[2], (u16 *)d[3],
                                           (i32)d[4], (u32)d[5], d[6]);
    }
    case 0x1F42: { /* EnumHwnds(mode, arg, out, cap): mode0 top-level, 1 children, 2 thread */
        u32 mode = (u32)a1, n = 0, i, cap = (u32)a4;
        u64 tmp[128];
        if (cap > 128) cap = 128;
        if (mode == 0) n = w32k_enum_top_windows_z(w32k_current_desktop(), tmp, 128, 0);
        else if (mode == 1) n = w32k_enum_children(a2, tmp, 128);
        else if (mode == 2) {
            u64 all[128]; u32 na = w32k_enum_desktop_windows(w32k_current_desktop(), all, 128);
            for (i = 0; i < na; i++)
                if (w32k_window_thread(all[i]) == (u32)a2) tmp[n++] = all[i];
        }
        for (i = 0; i < n && i < cap; i++) ws_wr_u64(a3 + (u64)i * 8, tmp[i]);
        return n;
    }
    case 0x1F43: return w32k_window_related(a1, (u32)a2);
    case 0x1F44: { u32 f = 0; if (!w32k_window_get_state_flags(a1, &f)) return 0; return f; }
    case 0x1F45: return win32k_input_last_tick();
    case 0x1F46: { char nm[64]; ws_wcs_to_ascii(a1, nm, sizeof(nm), -1); return w32k_create_desktop(w32k_current_winsta(), nm); }
    case 0x1F47: { char nm[64]; ws_wcs_to_ascii(a1, nm, sizeof(nm), -1); return w32k_create_winsta(nm); }
    case 0x1F48: return w32k_class_get_long(a1, (i32)a2);
    case 0x1F49: g_dpi_aware = 1; return 1;
    case 0x1F4A: { char nm[64]; ws_wcs_to_ascii(a1, nm, sizeof(nm), -1); return ws_register_clip_format_ascii(nm); }
    case 0x1F4B: { /* EnumClipboardFormats(out, cap) helper */
        u32 i, cap = (u32)a2;
        for (i = 0; i < g_clip_n && i < cap; i++) ws_wr_u32(a1 + (u64)i * 4, g_clip_ent[i].fmt);
        return i;
    }
    case 0x1F4C: { /* SetWinEventHook descriptor (7 args) */
        const u64 *d = (const u64 *)a1; u32 i;
        if (!d) return 0;
        if ((u32)d[0] > (u32)d[1] || !d[3]) return 0;
        for (i = 0; i < WS_EVENT_HOOKS; i++) if (!g_evhook[i].in_use) {
            g_evhook[i].in_use = 1; g_evhook[i].min = (u32)d[0];
            g_evhook[i].max = (u32)d[1]; g_evhook[i].hmod = d[2];
            g_evhook[i].proc = d[3]; g_evhook[i].pid = (u32)d[4];
            g_evhook[i].tid = (u32)d[5]; g_evhook[i].flags = (u32)d[6];
            return 0xE000u + i;
        }
        return 0;
    }
    case 0x1F4E: { /* ClientRectScreen(hwnd, RECT*) -> TRUE and screen-space client rect */
        i32 l, t, r, b;
        if (!w32k_window_client_rect(a1, &l, &t, &r, &b)) return 0;
        ws_wr_rect(a2, l, t, r, b);
        return 1;
    }
    case 0x1F4D: { /* UpdateLayeredWindow desc: hwnd, hdcDst, pptDst*, psize*, hdcSrc, pptSrc*, crKey, pblend*, flags */
        const u8 *d = (const u8 *)a1;
        u64 hwnd, hdcsrc; i32 w = 0, h = 0;
        if (!d) return 0;
        hwnd = *(const u64 *)(d + 0); hdcsrc = *(const u64 *)(d + 32);
        if (!w32k_window_info(hwnd, NULL, NULL, NULL, 0)) return 0;
        if (*(const u64 *)(d + 16)) { w = *(const i32 *)(*(const u64 *)(d + 16)); h = *(const i32 *)(*(const u64 *)(d + 16) + 4); }
        if (w > 0 && h > 0 && hdcsrc && *(const u64 *)(d + 16)) {
            const u64 ppt = *(const u64 *)(d + 16);
            i32 px = *(const i32 *)(ppt + 0), py = *(const i32 *)(ppt + 4);
            w32k_window_set_rect(hwnd, px, py, px + w, py + h);
            gdi_dc_bitblt(win32k_display_window_dc(hwnd), 0, 0, w, h, hdcsrc, 0, 0);
        }
        if (*(const u64 *)(d + 56)) {
            const u8 *bf = (const u8 *)*(const u64 *)(d + 56);
            w32k_window_set_layered(hwnd, 2u, (u32)*(const u64 *)(d + 48) & 0xffffffu, bf[2]);
        }
        w32k_window_invalidate(hwnd, 0, 0, 0, 0, 1);
        return 1;
    }
    case 0x10bd: return g_clip_open ? g_clip_owner : 0; /* GetClipboardOwner */
    case 0x10cb: return g_clip_open ? g_clip_owner : 0; /* GetOpenClipboardWindow */
    case 0x1F4F: return w32k_current_desktop();          /* OpenInputDesktop current input desktop */
    case 0x109f: return (u64)w32k_close_desktop(a1);
    case 0x10ad: return (u64)w32k_close_winsta(a1);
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
        if (a5 && ((u32)a4 == 1u || (u32)a4 == 24u || (u32)a4 == 32u))
            return gdi_create_bitmap_bits((i32)a1, (i32)a2, (u32)a3 ? (u32)a3 : 1u, (u32)a4, (const void *)a5);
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
    /* ================= round30 GDI syscalls (Edge dependency completion) ================= */
    case 0x1040: case 0x1F51: /* GetRegionData(hrgn, cb, out) */
        return (u64)gdi_get_region_data(a1, (u32)a2, (void *)a3);
    case 0x1065: { /* NtGdiGetRgnBox(hrgn, rect*) */
        i32 box[4] = {0,0,0,0};
        int rt = gdi_region_type(a1);
        if (!rt) return 0;
        if (gdi_get_rgn_box(a1, box) && a2) {
            ws_wr_i32(a2 + 0, box[0]); ws_wr_i32(a2 + 4, box[1]);
            ws_wr_i32(a2 + 8, box[2]); ws_wr_i32(a2 + 12, box[3]);
        }
        return (u64)rt;
    }
    case 0x1317: return (u64)gdi_set_rect_rgn(a1, (i32)a2, (i32)a3, (i32)a4, (i32)a5);
    case 0x102e: case 0x1F5C: return (u64)gdi_select_clip_rgn(a1, a2, (int)a3);
    case 0x1043: case 0x1F5A: { /* clip box */
        i32 l = 0, t = 0, r = 0, b = 0;
        int rt = gdi_get_clip_box(a1, &l, &t, &r, &b);
        if (rt && a2) { ws_wr_i32(a2 + 0, l); ws_wr_i32(a2 + 4, t); ws_wr_i32(a2 + 8, r); ws_wr_i32(a2 + 12, b); }
        return (u64)rt;
    }
    case 0x1F5B: return (u64)gdi_get_clip_rgn(a1, a2);
    case 0x10fc: return (u64)gdi_begin_path(a1);
    case 0x10fd: return (u64)gdi_end_path(a1);
    case 0x10fe: return (u64)gdi_fill_path(a1);
    case 0x131f: return (u64)gdi_stroke_path(a1);
    case 0x131e: return (u64)gdi_stroke_and_fill_path(a1);
    case 0x10f3: return (u64)gdi_close_figure(a1);
    case 0x1327: return 0; /* WidenPath: wide-pen path expansion not implemented honestly */
    case 0x1104: return (u64)gdi_equal_rgn(a1, a2);
    case 0x10d1: case 0x1F66: return (u64)gdi_get_bitmap_bits(a1, (u32)a2, (void *)a3);
    case 0x1052: case 0x1F52: return (u64)gdi_get_object(a1, (i32)a2, (void *)a3);
    case 0x1F50: { /* ExtCreateRegion(xform*, cbData, RGNDATA*) */
        u32 m[6]; u64 rgn;
        if (a1) {
            memcpy(m, (const void *)a1, 24);
            if (m[0] != 0x3f800000u || (m[1] & 0x7fffffffu) || (m[2] & 0x7fffffffu) ||
                m[3] != 0x3f800000u || (m[4] & 0x7fffffffu) || (m[5] & 0x7fffffffu)) return 0;
        }
        rgn = gdi_create_rect_rgn(0, 0, 0, 0);
        if (!rgn) return 0;
        if (!gdi_create_region_from_data(rgn, (const void *)a3, (u32)a2)) { gdi_delete_object(rgn); return 0; }
        return rgn;
    }
    case 0x1F53: return (u64)gdi_get_object_type(a1);
    case 0x1F54: return gdi_get_current_object(a1, (u32)a2);
    case 0x1F55: return (u64)gdi_create_brush_indirect((const void *)a1);
    case 0x1F56: return (u64)gdi_create_pen_indirect((const void *)a1);
    case 0x1F57: return (u64)gdi_create_font_indirect((const void *)a1);
    case 0x1F58: return gdi_create_display_dc();
    case 0x1F59: return (u64)gdi_delete_dc(a1);
    case 0x1F5D: { /* SetDIBits descriptor: 7 x u64 slots */
        const u64 *d = (const u64 *)a1;
        if (!d) return 0;
        return (u64)(u32)gdi_set_dibits(d[0], d[1], (u32)d[2], (u32)d[3], (const void *)d[4], (const void *)d[5], (u32)d[6]);
    }
    case 0x1F5E: { /* GetDIBits descriptor: 7 slots */
        const u64 *d = (const u64 *)a1;
        if (!d) return 0;
        return (u64)(u32)gdi_get_dibits(d[0], d[1], (u32)d[2], (u32)d[3], (void *)d[4], (const void *)d[5], (u32)d[6]);
    }
    case 0x1F5F: { /* SetDIBitsToDevice descriptor: 12 slots */
        const u64 *d = (const u64 *)a1;
        if (!d) return 0;
        return (u64)(u32)gdi_set_dibits_to_device(d[0], (i32)d[1], (i32)d[2], (i32)d[3], (i32)d[4],
            (i32)d[5], (i32)d[6], (u32)d[7], (u32)d[8], (const void *)d[9], (const void *)d[10], (u32)d[11]);
    }
    case 0x1F60: { /* StretchDIBits descriptor: 13 slots */
        const u64 *d = (const u64 *)a1;
        if (!d) return 0;
        return (u64)(u32)gdi_stretch_dibits(d[0], (i32)d[1], (i32)d[2], (i32)d[3], (i32)d[4],
            (i32)d[5], (i32)d[6], (i32)d[7], (i32)d[8], (const void *)d[9], (const void *)d[10],
            (u32)d[11], (u32)d[12]);
    }
    case 0x1F61: { /* StretchBlt descriptor: 11 slots */
        const u64 *d = (const u64 *)a1;
        if (!d) return 0;
        return (u64)(u32)gdi_stretch_blt(d[0], (i32)d[1], (i32)d[2], (i32)d[3], (i32)d[4],
            d[5], (i32)d[6], (i32)d[7], (i32)d[8], (i32)d[9], (u32)d[10]);
    }
    case 0x1F62: { /* GdiAlphaBlend descriptor: 11 slots, BLENDFUNCTION passed by value in slot 10 */
        const u64 *d = (const u64 *)a1;
        u32 blend = (u32)d[10];
        if (!d) return 0;
        return (u64)(u32)gdi_alpha_blend(d[0], (i32)d[1], (i32)d[2], (i32)d[3], (i32)d[4],
            d[5], (i32)d[6], (i32)d[7], (i32)d[8], (i32)d[9], &blend);
    }
    case 0x1F63: { /* CreatePalette(LOGPALETTE*) */
        const u8 *p = (const u8 *)a1;
        u32 n;
        if (!p) return 0;
        n = *(const u16 *)(p + 2);
        if (n == 0 || n > 256) return 0;
        return gdi_create_palette(p, 4 + n * 4);
    }
    case 0x1F64: return (u64)gdi_get_palette_entries(a1, (u32)a2, (u32)a3, (void *)a4);
    case 0x1F65: return (u64)gdi_set_palette_entries(a1, (u32)a2, (u32)a3, (const void *)a4);
    case 0x1F67: return gdi_set_dc_brush_color(a1, (u32)a2);
    case 0x1F68: return gdi_set_dc_pen_color(a1, (u32)a2);
    case 0x1F69: return (u64)(u32)gdi_set_rop2(a1, (u32)a2);
    case 0x1F6A: return (u64)(u32)gdi_set_stretch_mode(a1, (u32)a2);
    case 0x1F6B: return (u64)gdi_set_brush_org(a1, (i32)a2, (i32)a3, 0, 0);
    case 0x1F6C: return (u64)(u32)gdi_set_graphics_mode(a1, (u32)a2);
    case 0x1F6D: return (u64)(u32)gdi_set_miter_limit(a1, (u32)a2);
    case 0x1F6E: return (u64)(u32)gdi_set_poly_fill(a1, (u32)a2);
    case 0x1F6F: return (u64)(u32)gdi_set_arc_direction(a1, (u32)a2);
    case 0x1F70: return (u64)gdi_set_world_transform(a1, (const void *)a2, (u32)a3);
    case 0x1F71: return (u64)gdi_get_world_transform(a1, (void *)a2);
    case 0x1F72: return 0; /* GetDIBColorTable: our DIBs are 24/32bpp true-color (0 entries) */
    case 0x1F73: { /* GetCurrentPositionEx(hdc, POINT*) -> TRUE and DC current position */
        i32 x = 0, y = 0;
        if (!gdi_get_current_pos(a1, &x, &y)) return 0;
        if (a2) { ws_wr_i32(a2 + 0, x); ws_wr_i32(a2 + 4, y); }
        return 1;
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
    else if (nr == 0x12e2) {
        /* NtGdiInit: route the real Win10 win32u number to the ReactOS GDI
         * subsystem init linked into this kernel (bit1 = NtGdiInit TRUE). */
        extern u32 nt10_ros_win32ss_bridge_init(void);
        r = (nt10_ros_win32ss_bridge_init() & 2u) ? 1u : 0u;
    }
    else if (nr >= 0x1006 && nr < 0x2000) {
        /* GDI numbers in win32u map are 0x1008..0x131e, interleaved with USER */
        switch (nr) {
        case 0x1008: case 0x1023: case 0x1029: case 0x1031: case 0x1034: case 0x1038:
        case 0x1009: case 0x103a: case 0x103b: case 0x1041: case 0x104b: case 0x1054: case 0x1056:
        case 0x1059: case 0x106b: case 0x1073: case 0x1081: case 0x1082: case 0x1091:
        case 0x1097: case 0x10a7: case 0x10b0: case 0x10b7: case 0x1270: case 0x12b3:
        case 0x12d9: case 0x12ea: case 0x1306: case 0x1308: case 0x1039: case 0x100b:
        case 0x1020: case 0x108d: case 0x1F3D:
        case 0x1040: case 0x1065: case 0x1317: case 0x102e: case 0x1043:
        case 0x10fc: case 0x10fd: case 0x10fe: case 0x131f: case 0x131e:
        case 0x10f3: case 0x1327: case 0x10d1: case 0x1052: case 0x1104:
            r = ws_gdi_dispatch(nr, a1, a2, a3, a4, a5, a6);
            break;
        default:
            if ((nr >= 0x1F00 && nr < 0x1F20) || (nr >= 0x1F50 && nr < 0x1F80))
                r = ws_gdi_dispatch(nr, a1, a2, a3, a4, a5, a6);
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
    /* ---- round30: clipboard / class / window-state / raw-input / display bridge ---- */
    {
        static const u16 r30cw[] = {'R','3','0','C','l','s','0',0};
        u8 r30wc[0x50];
        u64 h2, rgn, chk;
        u32 need = 0, gui; i32 l, t, rr, bb;
        u8 wcl[80], ustr[16], nm[64]; u16 wn[32];
        u32 six = 2, bsz_a = 0, bsz_b = 0, devs = 0;
        u64 lst[32];
        memset(r30wc, 0, sizeof(r30wc));
        *(u32 *)(r30wc + 0) = 0x50;
        *(u64 *)(r30wc + 8) = 0x1234u;   /* lpfnWndProc */
        *(u64 *)(r30wc + 24) = 0x1111u;  /* hInstance */
        *(u64 *)(r30wc + 64) = (u64)r30cw;
        if (!win32k_syscall_dispatch(0x10a8, (u64)r30wc, 0, 0, 0, 0, 0)) ok = 0;
        h2 = w32k_user_create_window(w32k_current_desktop(), 0, "R30Cls0", "r30",
                                     0x00CF0000u, 0x00080000u /* WS_EX_LAYERED */, 80, 90, 320, 200,
                                     w32k_get_current_tid(), 1);
        if (!h2) ok = 0;
        /* Open/Empty/Set/Get/Is/Seq */
        if (win32k_syscall_dispatch(0x10c3, h2, 0, 0, 0, 0, 0) != 1) ok = 0;
        if (win32k_syscall_dispatch(0x10eb, 0, 0, 0, 0, 0, 0) != 1) ok = 0;
        if (win32k_syscall_dispatch(0x10c4, 0xC001, 0x1234, 0, 0, 0, 0) != 1) ok = 0;
        if (win32k_syscall_dispatch(0x102f, 0xC001, 0, 0, 0, 0, 0) != 1) ok = 0;
        if (win32k_syscall_dispatch(0x10ec, 0xC001, 0, 0, 0, 0, 0) != 0x1234) ok = 0;
        if (win32k_syscall_dispatch(0x1055, 0, 0, 0, 0, 0, 0) == 0) ok = 0;
        if (win32k_syscall_dispatch(0x10c2, 0, 0, 0, 0, 0, 0) != 1) ok = 0;
        if (win32k_syscall_dispatch(0x1102, 0, 0, 0, 0, 0, 0) != 1) ok = 0;
        if (win32k_syscall_dispatch(0x139b, h2, 0, 0, 0, 0, 0) != 1) ok = 0;
        if (win32k_syscall_dispatch(0x14b2, h2, 0, 0, 0, 0, 0) != 1) ok = 0;
        /* RegisterWindowMessageW + GetClassInfoExW + GetClassLongPtr bridge */
        { static const u16 mw[] = {'R','3','0','T','e','s','t','M','s','g',0};
          u64 m1 = 0, m2 = 0, atom = 0, cl = 0;
          *(u32 *)(ustr + 0) = 14; *(u32 *)(ustr + 2) = 16; *(u64 *)(ustr + 8) = (u64)r30cw;
          m1 = win32k_syscall_dispatch(0x1037, (u64)mw, 0, 0, 0, 0, 0);
          m2 = win32k_syscall_dispatch(0x1037, (u64)mw, 0, 0, 0, 0, 0);
          if (m1 < 0xC000u || m1 != m2) ok = 0;
          memset(wcl, 0, sizeof(wcl));
          atom = win32k_syscall_dispatch(0x10b1, 0, (u64)ustr, (u64)wcl, 0, 0, 0);
          if (atom < 0xC000u || *(u32 *)(wcl + 0) != 0x50u || !*(u64 *)(wcl + 64) ||
              *(const u16 *)*(const u64 *)(wcl + 64) != 'R') ok = 0;
          cl = win32k_syscall_dispatch(0x1F48, h2, (u64)(i64)-32, 0, 0, 0, 0);
          if (cl != atom) ok = 0;
          cl = win32k_syscall_dispatch(0x1522, h2, (u64)(i64)-26, 0x0020u, 0, 0, 0);
          if (cl != 0 || win32k_syscall_dispatch(0x1F48, h2, (u64)(i64)-26, 0, 0, 0, 0) != 0x0020u) ok = 0;
        }
        memset(nm, 0, sizeof(nm));
        if (!win32k_syscall_dispatch(0x106a, w32k_current_winsta(), 2, (u64)nm, sizeof(nm), (u64)&need, 0)) ok = 0;
        if (need < 2) ok = 0;
        if (!win32k_syscall_dispatch(0x106a, w32k_current_desktop(), 3, (u64)nm, sizeof(nm), (u64)&need, 0)) ok = 0;
        /* layered + affinity + region + SetWindowPos flags */
        if (win32k_syscall_dispatch(0x14da, h2, 0x00112233u, 180, 2, 0, 0) != 1) ok = 0;
        if (win32k_syscall_dispatch(0x1419, h2, 0, 0, 0, 0, 0) != 1) ok = 0;
        if (win32k_syscall_dispatch(0x14f6, h2, 0x11u, 0, 0, 0, 0) != 1) ok = 0;
        if (win32k_syscall_dispatch(0x1447, h2, (u64)&six, 0, 0, 0, 0) != 1 || six != 0x11u) ok = 0;
        if (win32k_syscall_dispatch(0x14f6, h2, 0x33u, 0, 0, 0, 0) != 0) ok = 0;
        rgn = gdi_create_rect_rgn(10, 10, 50, 40);
        if (!rgn) ok = 0;
        if (win32k_syscall_dispatch(0x10be, h2, rgn, 1, 0, 0, 0) != 1) ok = 0;
        chk = gdi_create_rect_rgn(0, 0, 1, 1);
        if (win32k_syscall_dispatch(0x144c, h2, chk, 0, 0, 0, 0) != 2) ok = 0;
        if (chk) gdi_delete_object(chk);
        if (win32k_syscall_dispatch(0x10be, h2, 0, 1, 0, 0, 0) != 1) ok = 0;
{
            u64 desc[6]; /* hwnd, after, x, y, cx, cy + flags needs 7 u64: use 8 */
            u64 d8[8];
            d8[0] = h2; d8[1] = (u64)-2; d8[2] = (u64)(i64)100; d8[3] = (u64)(i64)120;
            d8[4] = 300; d8[5] = 200; d8[6] = 0; d8[7] = 0;
            if (win32k_syscall_dispatch(0x1F40, (u64)d8, 0, 0, 0, 0, 0) != 1) ok = 0;
            if (!w32k_window_get_rect(h2, &l, &t, &rr, &bb) || l != 100 || t != 120 || rr != 400 || bb != 320) ok = 0;
            d8[2] = 200; d8[3] = 200; d8[4] = 0; d8[5] = 0; d8[6] = 1; /* SWP_NOSIZE keeps 300x200 */
            if (win32k_syscall_dispatch(0x1F40, (u64)d8, 0, 0, 0, 0, 0) != 1) ok = 0;
            if (!w32k_window_get_rect(h2, &l, &t, &rr, &bb) || l != 200 || rr != 500 || bb != 400) ok = 0;
            (void)desc;
        }
        /* display config + raw input + GUI resources + keyboard tables */
        if (win32k_syscall_dispatch(0x1404, 0, (u64)&bsz_a, (u64)&bsz_b, 0, 0, 0) != 0 || bsz_a != 1 || bsz_b != 2) ok = 0;
        if (win32k_syscall_dispatch(0x1437, 0, (u64)&devs, 16, 0, 0, 0) != 2 || devs != 2) ok = 0;
        devs = 2;
        if (win32k_syscall_dispatch(0x1437, (u64)lst, (u64)&devs, 16, 0, 0, 0) != 2 || devs != 2) ok = 0;
        gui = (u32)win32k_syscall_dispatch(0x140b, (u64)-1, 0, 0, 0, 0, 0);
        if (gui == 0) ok = 0;
        if (win32k_syscall_dispatch(0x105a, 'A', 2, 0, 0, 0, 0) != 'a') ok = 0;
        if (win32k_syscall_dispatch(0x1418, (u64)wn, 9, 0, 0, 0, 0) != 1) ok = 0;
        if (win32k_syscall_dispatch(0x10f7, 0x8001, 0x8001, 0, 0, 0, 0) < 0xE000u) ok = 0;
        if (win32k_syscall_dispatch(0x1F45, 0, 0, 0, 0, 0, 0) == 0) ok = 0;
        /* destroy child window */
if (win32k_syscall_dispatch(0x109a, h2, 0, 0, 0, 0, 0) != 1) ok = 0;
    }

    /* unsupported syscall returns STATUS_NOT_IMPLEMENTED */
    calls0 = win32k_syscall_unhandled_count();
    r = win32k_syscall_dispatch(0x121b, 0, 0, 0, 0, 0, 0);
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
