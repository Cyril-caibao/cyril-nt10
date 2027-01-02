/* win32k_display.c — NT10 Win32k software display surface + desktop composition
 * (round 23).  Semantic reference: ReactOS win32ss/drivers/displays + win32k
 * eng compositing model and Win10 19045 win32kfull!NtUser*BeginPaint/
 * GetDC/GetWindowDC paths recovered with REA.
 * Owns the 1280x720 32bpp primary surface and one 32bpp DIB+DC surface per
 * window.  Non-client frame painting (caption/border/min/max/close glyphs and
 * title text) follows Win10 metrics: 4px thick border, 28px caption, 32px
 * caption buttons.  Composite blits top-level windows in Z-order (topmost
 * last) then child windows with screen-space coordinates.
 */
#include "nt10.h"
#include "compat_abi.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

#define DISP_W 1280
#define DISP_H 720
#define DISP_WIN_MAX 128
#define DISP_BG_DEFAULT 0x00f0f0f0u
#define DISP_DESK_BG 0x000078d7u
#define DISP_CAPTION_ACTIVE 0x002b5799u
#define DISP_CAPTION_INACTIVE 0x00787878u
#define DISP_FRAME_ACTIVE 0x002b5799u
#define DISP_FRAME_INACTIVE 0x00707070u

extern u64 gdi_create_dib(u32 width, u32 height, u32 bpp, void **bits_out);
extern int gdi_delete_bitmap(u64 hbmp);
extern u64 gdi_create_dc(u64 bitmap);
extern int gdi_delete_dc(u64 hdc);
extern int gdi_bitmap_info(u64 hbmp, i32 *w, i32 *h, u32 *bpp, u8 **bits);
extern int gdi_dc_fill_rect(u64 hdc, i32 x, i32 y, i32 w, i32 h, u32 color);
extern int gdi_dc_bitblt(u64 hdc, i32 dx, i32 dy, i32 w, i32 h, u64 src_dc, i32 sx, i32 sy);
extern int gdi_dc_fill_rect_brush(u64 hdc, i32 x, i32 y, i32 w, i32 h);
extern int gdi_dc_rectangle(u64 hdc, i32 l, i32 t, i32 r, i32 b);
extern u32 gdi_set_text_color(u64 hdc, u32 color);
extern u32 gdi_set_bk_color(u64 hdc, u32 color);
extern int gdi_set_bk_mode(u64 hdc, int mode);
extern int gdi_set_clip_rect(u64 hdc, i32 l, i32 t, i32 r, i32 b);
extern int gdi_reset_clip(u64 hdc);
extern int gdi_set_dc_origin(u64 hdc, i32 ox, i32 oy);
extern int gdi_dc_text_out(u64 hdc, i32 x, i32 y, const char *text, u32 count);
extern i32 gdi_dc_text_extent(u64 hdc, const char *text, u32 count, i32 *h_out, i32 *cy_out);
extern u32 gdi_get_pixel(u64 hbmp, i32 x, i32 y);
extern int gdi_set_pixel(u64 hbmp, i32 x, i32 y, u32 color);
extern u64 gdi_get_stock_object(int id);

extern int w32k_win_idx(u64 h, u32 *idx);
extern int w32k_window_get_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b);
extern int w32k_window_client_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b);
extern int w32k_window_get_style(u64 hwnd, u32 *style);
extern int w32k_window_get_visible(u64 hwnd, u32 *visible, u32 *minimized, u32 *maximized);
extern int w32k_window_dirty_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b, u32 *erase);
extern int w32k_window_has_caption(u64 hwnd);
extern int w32k_window_is_child(u64 hwnd);
extern u32 w32k_enum_top_windows_z(u64 desktop, u64 *out, u32 cap, int visible_only);
extern u32 w32k_enum_children(u64 parent, u64 *out, u32 cap);
extern u64 w32k_current_desktop(void);
extern int w32k_window_info(u64 hwnd, const char **cls, const char **title, u64 *parent, u32 *style);
extern u64 w32k_create_winsta(const char *name);
extern u64 w32k_create_desktop(u64 winsta, const char *name);
extern u64 w32k_switch_desktop(u64 desktop);
extern u64 w32k_create_window(u64 desktop, u64 parent, const char *cls, const char *title,
                              u32 style, i32 x, i32 y, i32 w, i32 h);
extern int w32k_window_show(u64 hwnd, int cmd);
extern int w32k_window_invalidate(u64 hwnd, i32 l, i32 t, i32 r, i32 b, int erase);
extern int w32k_window_set_rect(u64 hwnd, i32 l, i32 t, i32 r, i32 b);
extern int w32k_destroy_window(u64 hwnd);

extern i64 w32k_user_send_message_sync(u64 hwnd, u32 msg, u64 wparam, i64 lparam);

extern i32 win32k_input_cursor_x(void);
extern i32 win32k_input_cursor_y(void);
extern int win32k_input_cursor_visible(void);

typedef struct {
    u32 in_use;
    u64 bmp, dc;
    i32 w, h;
    u32 bg;
} disp_surf_t;

static disp_surf_t g_wsurf[DISP_WIN_MAX];
static u64 g_primary_bmp;
static u64 g_primary_dc;
static int g_disp_inited;
static u32 g_disp_composite_count;
static u32 g_disp_painted_count;

static void disp_reset_dc_attrs(u64 dc)
{
    gdi_reset_clip(dc);
    gdi_set_dc_origin(dc, 0, 0);
    gdi_set_text_color(dc, 0x00000000u);
    gdi_set_bk_color(dc, 0x00ffffffu);
    gdi_set_bk_mode(dc, 2 /* OPAQUE */);
}

int win32k_display_init(void)
{
    if (g_disp_inited) return 1;
    memset(g_wsurf, 0, sizeof(g_wsurf));
    g_primary_bmp = gdi_create_dib(DISP_W, DISP_H, 32, NULL);
    if (!g_primary_bmp) return 0;
    g_primary_dc = gdi_create_dc(g_primary_bmp);
    if (!g_primary_dc) return 0;
    gdi_dc_fill_rect(g_primary_dc, 0, 0, DISP_W, DISP_H, DISP_DESK_BG);
    g_disp_composite_count = 0;
    g_disp_painted_count = 0;
    g_disp_inited = 1;
    return 1;
}

int win32k_display_is_ready(void)
{
    return win32k_display_init() && g_primary_bmp && g_primary_dc;
}
int win32k_display_width(void) { return DISP_W; }
int win32k_display_height(void) { return DISP_H; }
u64 win32k_display_primary_bmp(void) { win32k_display_init(); return g_primary_bmp; }
u64 win32k_display_primary_dc(void) { win32k_display_init(); return g_primary_dc; }
u32 win32k_display_composite_count(void) { return g_disp_composite_count; }
u32 win32k_display_painted_count(void) { return g_disp_painted_count; }

static int disp_ensure_surface(u32 idx, u64 hwnd, i32 w, i32 h)
{
    disp_surf_t *s = &g_wsurf[idx];
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (s->in_use && s->bmp && s->dc && s->w == w && s->h == h) return 1;
    if (s->in_use) {
        if (s->dc) gdi_delete_dc(s->dc);
        if (s->bmp) gdi_delete_bitmap(s->bmp);
    }
    memset(s, 0, sizeof(*s));
    s->bg = DISP_BG_DEFAULT;
    s->bmp = gdi_create_dib((u32)w, (u32)h, 32, NULL);
    if (!s->bmp) return 0;
    s->dc = gdi_create_dc(s->bmp);
    if (!s->dc) { gdi_delete_bitmap(s->bmp); s->bmp = 0; return 0; }
    s->w = w; s->h = h;
    s->in_use = 1;
    (void)hwnd;
    return 1;
}

u64 win32k_display_window_dc(u64 hwnd)
{
    u32 idx;
    i32 l, t, r, b;
    win32k_display_init();
    if (!w32k_win_idx(hwnd, &idx)) return 0;
    if (!w32k_window_get_rect(hwnd, &l, &t, &r, &b)) return 0;
    if (!disp_ensure_surface(idx, hwnd, r - l, b - t)) return 0;
    return g_wsurf[idx].dc;
}

int win32k_display_window_surface_size(u64 hwnd, i32 *w, i32 *h)
{
    u32 idx;
    if (!w32k_win_idx(hwnd, &idx) || !g_wsurf[idx].in_use) return 0;
    if (w) *w = g_wsurf[idx].w;
    if (h) *h = g_wsurf[idx].h;
    return 1;
}

int win32k_display_detach_window(u64 hwnd)
{
    u32 idx;
    if (!w32k_win_idx(hwnd, &idx)) return 0;
    if (g_wsurf[idx].in_use) {
        if (g_wsurf[idx].dc) gdi_delete_dc(g_wsurf[idx].dc);
        if (g_wsurf[idx].bmp) gdi_delete_bitmap(g_wsurf[idx].bmp);
        memset(&g_wsurf[idx], 0, sizeof(g_wsurf[idx]));
    }
    return 1;
}

void win32k_display_set_origin(u64 hdc, i32 ox, i32 oy) { gdi_set_dc_origin(hdc, ox, oy); }
void win32k_display_reset_dc(u64 hdc) { disp_reset_dc_attrs(hdc); }

u32 win32k_display_window_bg(u64 hwnd)
{
    u32 idx;
    if (!w32k_win_idx(hwnd, &idx) || !g_wsurf[idx].in_use) return DISP_BG_DEFAULT;
    return g_wsurf[idx].bg;
}

int win32k_display_set_window_bg(u64 hwnd, u32 color)
{
    u32 idx;
    i32 l, t, r, b;
    win32k_display_init();
    if (!w32k_win_idx(hwnd, &idx)) return 0;
    if (!g_wsurf[idx].in_use) {
        if (!w32k_window_get_rect(hwnd, &l, &t, &r, &b)) return 0;
        if (!disp_ensure_surface(idx, hwnd, r - l, b - t)) return 0;
    }
    g_wsurf[idx].bg = color & 0x00ffffffu;
    return 1;
}

u32 win32k_display_window_pixel(u64 hwnd, i32 x, i32 y)
{
    u32 idx;
    if (!w32k_win_idx(hwnd, &idx) || !g_wsurf[idx].in_use || !g_wsurf[idx].bmp) return 0xffffffffu;
    return gdi_get_pixel(g_wsurf[idx].bmp, x, y);
}

u32 win32k_display_pixel(i32 x, i32 y)
{
    win32k_display_init();
    return gdi_get_pixel(g_primary_bmp, x, y);
}

/* paint non-client frame into a surface (window-relative coords) */
static void disp_paint_frame(u64 dc, u64 hwnd, i32 w, i32 h, int active)
{
    u32 style = 0;
    int caption = 0, thick = 0, border = 0;
    i32 cap = 0;
    u32 frame_col, cap_col;
    const char *title = NULL;
    i32 bx, by;

    if (!w32k_window_get_style(hwnd, &style)) style = 0;
    caption = w32k_window_has_caption(hwnd);
    thick = (style & 0x00040000u) != 0;
    border = thick ? 4 : ((style & 0x00800000u) ? 1 : 0);
    cap = caption ? 28 : 0;
    frame_col = active ? DISP_FRAME_ACTIVE : DISP_FRAME_INACTIVE;
    cap_col = active ? DISP_CAPTION_ACTIVE : DISP_CAPTION_INACTIVE;

    disp_reset_dc_attrs(dc);
    gdi_dc_fill_rect(dc, 0, 0, w, h, frame_col);
    if (!caption) return;
    /* caption bar interior */
    gdi_dc_fill_rect(dc, border, 0, w - 2 * border, cap, cap_col);

    /* caption buttons: 32px wide, 18px tall centered vertically (Win10 look) */
    bx = w - border - 32; by = (cap - 18) / 2;
    if (style & 0x00080000u /* WS_SYSMENU */) {
        /* close X */
        i32 x0 = bx + 10, x1 = bx + 22, y0 = by + 4, y1 = by + 13;
        i32 i;
        for (i = 0; i <= (x1 - x0); i++) {
            i32 yy = y0 + (y1 - y0) * i / (x1 - x0);
            gdi_dc_fill_rect(dc, x0 + i, yy, 2, 2, active ? 0x00ffffffu : 0x00e0e0e0u);
            gdi_dc_fill_rect(dc, x1 - i, yy, 2, 2, active ? 0x00ffffffu : 0x00e0e0e0u);
        }
    }
    if (style & 0x00010000u /* WS_MAXIMIZEBOX */) {
        i32 mx = bx - 32;
        gdi_dc_fill_rect(dc, mx + 9, by + 3, 12, 2, 0x00ffffffu);
        gdi_dc_fill_rect(dc, mx + 9, by + 13, 12, 2, 0x00ffffffu);
        gdi_dc_fill_rect(dc, mx + 9, by + 3, 2, 12, 0x00ffffffu);
        gdi_dc_fill_rect(dc, mx + 19, by + 3, 2, 12, 0x00ffffffu);
    }
    if (style & 0x00020000u /* WS_MINIMIZEBOX */) {
        i32 nx = bx - 64;
        gdi_dc_fill_rect(dc, nx + 9, by + 10, 12, 2, 0x00ffffffu);
    }

    /* title text clipped to caption minus button strip */
    if (w32k_window_info(hwnd, NULL, &title, NULL, NULL) && title && title[0]) {
        i32 clip_r = w - border - (style & 0x00080000u ? 32 : 0)
                            - (style & 0x00010000u ? 32 : 0)
                            - (style & 0x00020000u ? 32 : 0) - 4;
        if (clip_r < 24) clip_r = 24;
        gdi_set_clip_rect(dc, 8, 0, clip_r, cap);
        gdi_set_text_color(dc, 0x00ffffffu);
        gdi_set_bk_mode(dc, 1 /* TRANSPARENT */);
        gdi_dc_text_out(dc, 8, (cap - 16) / 2, title, 0xffffffffu);
        gdi_reset_clip(dc);
        gdi_set_text_color(dc, 0x00000000u);
        gdi_set_bk_mode(dc, 2 /* OPAQUE */);
    }
}

int win32k_display_paint_window(u64 hwnd, int active)
{
    u32 idx;
    i32 wl, wt, wr, wb, cl, ct, cr, cb;
    i32 w, h, org_x, org_y, ccx0 = 0, ccy0 = 0, ccx1 = 0, ccy1 = 0;
    u64 dc;
    u32 erase = 0, dirty = 0;
    int is_child;

    win32k_display_init();
    if (!w32k_win_idx(hwnd, &idx)) return 0;
    if (!w32k_window_get_rect(hwnd, &wl, &wt, &wr, &wb)) return 0;
    w = wr - wl; h = wb - wt;
    if (w <= 0 || h <= 0) return 0;
    if (!disp_ensure_surface(idx, hwnd, w, h)) return 0;
    dc = g_wsurf[idx].dc;
    dirty = (u32)w32k_window_dirty_rect(hwnd, NULL, NULL, NULL, NULL, &erase);
    is_child = w32k_window_is_child(hwnd);

    disp_reset_dc_attrs(dc);
    if (!is_child) {
        disp_paint_frame(dc, hwnd, w, h, active);
        if (!w32k_window_client_rect(hwnd, &cl, &ct, &cr, &cb)) { cl = wl; ct = wt; cr = wr; cb = wb; }
        ccx0 = cl - wl; ccy0 = ct - wt;
        ccx1 = cr - wl; ccy1 = cb - wt;
    } else {
        ccx0 = 0; ccy0 = 0; ccx1 = w; ccy1 = h;
    }
    if (ccx1 <= ccx0 || ccy1 <= ccy0) return 1;

    if (erase || !dirty) {
        u32 bg = win32k_display_window_bg(hwnd);
        gdi_dc_fill_rect(dc, ccx0, ccy0, ccx1 - ccx0, ccy1 - ccy0, bg);
    }
    org_x = ccx0; org_y = ccy0;
    gdi_set_dc_origin(dc, org_x, org_y);
    gdi_set_clip_rect(dc, ccx0, ccy0, ccx1, ccy1);
    gdi_set_text_color(dc, 0x00000000u);
    gdi_set_bk_color(dc, win32k_display_window_bg(hwnd));
    gdi_set_bk_mode(dc, 2);
    /* WM_ERASEBKGND 0x14, WM_PAINT 0x0F -- wParam carries the window DC */
    w32k_user_send_message_sync(hwnd, 0x0014u, dc, 0);
    w32k_user_send_message_sync(hwnd, 0x000Fu, dc, 0);
    disp_reset_dc_attrs(dc);
    g_disp_painted_count++;
    return 1;
}

/* 12x19 software arrow cursor: 'X' = black outline, '.' = white fill,
 * ' ' = transparent.  Composited after all windows so it is always on top and
 * honours NtUserShowCursor's display counter. */
static const char *const g_cursor_sprite[19] = {
    "X           ",
    "XX          ",
    "X.X         ",
    "X..X        ",
    "X...X       ",
    "X....X      ",
    "X.....X     ",
    "X......X    ",
    "X.......X   ",
    "X........X  ",
    "X.........X ",
    "X.....XXXXXX",
    "X..X..X     ",
    "X.X X..X    ",
    "XX  X..X    ",
    "X    X..X   ",
    "     X..X   ",
    "      X..X  ",
    "       XX   ",
};

static void disp_draw_cursor(void)
{
    i32 cx, cy, x, y;
    u32 row, col;
    if (!win32k_input_cursor_visible()) return;
    cx = win32k_input_cursor_x();
    cy = win32k_input_cursor_y();
    for (row = 0; row < 19; row++) {
        const char *p = g_cursor_sprite[row];
        for (col = 0; p[col]; col++) {
            char ch = p[col];
            if (ch == ' ') continue;
            x = cx + (i32)col; y = cy + (i32)row;
            if (x < 0 || x >= DISP_W || y < 0 || y >= DISP_H) continue;
            gdi_dc_fill_rect(g_primary_dc, x, y, 1, 1,
                             ch == 'X' ? 0x00000000u : 0x00ffffffu);
        }
    }
}

int win32k_display_composite(void)
{
    u64 tops[64], kids[64];
    u32 nt, i, k, blitted = 0;
    win32k_display_init();
    /* desktop backdrop */
    gdi_dc_fill_rect(g_primary_dc, 0, 0, DISP_W, DISP_H, DISP_DESK_BG);
    nt = w32k_enum_top_windows_z(w32k_current_desktop(), tops, 64, 1);
    for (i = 0; i < nt; i++) {
        u32 idx;
        i32 l, t, r, b;
        if (!w32k_win_idx(tops[i], &idx)) continue;
        if (!w32k_window_get_rect(tops[i], &l, &t, &r, &b)) continue;
        if (!g_wsurf[idx].in_use || !g_wsurf[idx].dc) continue;
        if (g_wsurf[idx].w != r - l || g_wsurf[idx].h != b - t) {
            if (!disp_ensure_surface(idx, tops[i], r - l, b - t)) continue;
        }
        gdi_dc_bitblt(g_primary_dc, l, t, g_wsurf[idx].w, g_wsurf[idx].h,
                      g_wsurf[idx].dc, 0, 0);
        blitted++;
        /* child windows (screen-space rects) composited after their parent */
        {
            u32 nk = w32k_enum_children(tops[i], kids, 64);
            for (k = 0; k < nk; k++) {
                u32 cidx, cvis = 0, cmini = 0, cmaxi = 0;
                i32 kl, kt, kr, kb;
                if (!w32k_win_idx(kids[k], &cidx)) continue;
                if (!w32k_window_get_visible(kids[k], &cvis, &cmini, &cmaxi) || !cvis || cmini) continue;
                if (!w32k_window_get_rect(kids[k], &kl, &kt, &kr, &kb)) continue;
                if (!g_wsurf[cidx].in_use || !g_wsurf[cidx].dc) continue;
                if (g_wsurf[cidx].w != kr - kl || g_wsurf[cidx].h != kb - kt) {
                    if (!disp_ensure_surface(cidx, kids[k], kr - kl, kb - kt)) continue;
                }
                gdi_dc_bitblt(g_primary_dc, kl, kt, g_wsurf[cidx].w, g_wsurf[cidx].h,
                              g_wsurf[cidx].dc, 0, 0);
                blitted++;
            }
        }
    }
    disp_draw_cursor();
    g_disp_composite_count++;
    return (int)blitted;
}

/* ---------------- selftest ---------------- */
int win32k_display_selftest(void)
{
    int ok = 1;
    u64 ws, desk, oldd, hwnd;
    u32 style = 0x00CF0000u | 0x10000000u;
    u64 col;

    win32k_display_init();
    ws = w32k_create_winsta("DispSta");
    desk = w32k_create_desktop(ws, "DispDesk");
    if (!ws || !desk) ok = 0;
    oldd = w32k_switch_desktop(desk);
    hwnd = w32k_create_window(desk, 0, "DispTestCls", "Display Test Window",
                              style, 40, 40, 300, 200);
    if (!hwnd) ok = 0;
    w32k_window_show(hwnd, 5 /* SW_SHOW */);
    win32k_display_set_window_bg(hwnd, 0x00ffffffu);
    w32k_window_invalidate(hwnd, 0, 0, 0, 0, 1);
    if (!win32k_display_paint_window(hwnd, 1)) ok = 0;
    win32k_display_composite();
    /* client area white */
    if (win32k_display_pixel(40 + 150, 40 + 100) != 0x00ffffffu) ok = 0;
    /* caption bar accent blue, away from text and buttons */
    col = win32k_display_pixel(40 + 170, 40 + 4);
    if (col != DISP_CAPTION_ACTIVE) ok = 0;
    /* frame border color at left edge */
    if (win32k_display_pixel(40 + 0, 40 + 100) != DISP_FRAME_ACTIVE) ok = 0;
    /* outside window is the desktop backdrop */
    if (win32k_display_pixel(8, 8) != DISP_DESK_BG) ok = 0;
    /* window surface itself holds the same pixels */
    if (win32k_display_window_pixel(hwnd, 150, 100) != 0x00ffffffu) ok = 0;
    /* move the window: old location returns to desktop bg, new location painted */
    w32k_window_set_rect(hwnd, 500, 300, 800, 500);
    w32k_window_invalidate(hwnd, 0, 0, 0, 0, 1);
    win32k_display_paint_window(hwnd, 0);
    win32k_display_composite();
    if (win32k_display_pixel(40 + 150, 40 + 100) != DISP_DESK_BG) ok = 0;
    if (win32k_display_pixel(500 + 150, 300 + 100) != 0x00ffffffu) ok = 0;
    /* inactive caption color */
    if (win32k_display_pixel(500 + 170, 300 + 4) != DISP_CAPTION_INACTIVE) ok = 0;
    /* title text draws pixels in the caption (non-uniform area near left) */
    {
        int found = 0, xx, yy;
        for (yy = 300 + 6; yy < 300 + 24 && !found; yy++)
            for (xx = 500 + 8; xx < 500 + 120; xx++)
                if (win32k_display_pixel(xx, yy) == 0x00ffffffu) { found = 1; break; }
        if (!found) ok = 0;
    }
    win32k_display_detach_window(hwnd);
    w32k_destroy_window(hwnd);
    if (oldd) w32k_switch_desktop(oldd);
    win32k_display_composite();

    kprintf("[win32k-display] 1280x720 primary + per-window DIB surfaces + caption/frame/title + Z composite : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
