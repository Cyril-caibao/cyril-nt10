/* win32k_display.c — NT10 Win32k software display surface + desktop composition
 * (round 23).  Semantic reference: ReactOS win32ss/drivers/displays + win32k
 * eng compositing model and Win10 19045 win32kfull!NtUser*BeginPaint/
 * GetDC/GetWindowDC paths recovered with REA.
 * Owns the 1280x720 32bpp primary surface and one 32bpp DIB+DC surface per
 * window.  Round 28 aligns the shell visuals with Windows 10 22H2:
 * - desktop backdrop is the real Windows 10 hero logo wallpaper embedded as
 *   losslessly LZSS-compressed 24-bit RGB (src/desktop_wallpaper_win10.c),
 *   decoded once into 24-bit pixels and copied into a 32bpp DIB without
 *   RGB565 quantization;
 * - non-client frames use Win10 light titlebar metrics: 1px visible border,
 *   31px caption, 46px caption buttons, app icon and thin glyphs;
 * - active border is accent blue #0078d7, inactive border gray, caption white
 *   with black/gray title text.  Composite blits top-level windows in Z-order
 *   (topmost last) then child windows with screen-space coordinates.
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
#define DISP_CAPTION_ACTIVE 0x00ffffffu
#define DISP_CAPTION_INACTIVE 0x00ffffffu
#define DISP_FRAME_ACTIVE 0x000078d7u
#define DISP_FRAME_INACTIVE 0x00a6a6a6u
#define DISP_FRAME_INACTIVE_UNUSED 0x00707070u
#define DISP_CAPTION_H 31
#define DISP_CAPTION_BTN_W 46
#define DISP_CLOSE_HOT 0x00e81123u
#define DISP_BTN_HOT 0x00e5e5e5u

extern const u8 nt10_win10_wallpaper_lz[];
extern const u32 nt10_win10_wallpaper_lz_len;
extern const u32 nt10_win10_wallpaper_raw_len;
int win32k_display_init(void);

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
static u32 *g_primary_bits;
static u64 g_wallpaper_bmp;
static u64 g_wallpaper_dc;
static u32 *g_wallpaper_bits;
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

/* Decode the embedded lossless LZSS 24-bit wallpaper once into RGB bytes.
 * Token format is documented in src/desktop_wallpaper_win10.c and produced by
 * env/gen_wallpaper_round29.py: control byte LSB-first 8 tokens; 0=literal
 * byte, 1=16-bit little-endian ((len-3)<<12)|(offset-1), offset 1..4096,
 * length 3..18 copied from already-decoded output. */
static u8 g_wp_rgb[DISP_W * DISP_H * 3];
static int g_wp_decoded;

static int disp_wp_decode(void)
{
    u32 si = 0, out = 0, total = nt10_win10_wallpaper_raw_len;
    if (g_wp_decoded) return 1;
    if (total > (u32)sizeof(g_wp_rgb)) total = (u32)sizeof(g_wp_rgb);
    while (out < total) {
        u8 ctrl;
        int b;
        if (si >= nt10_win10_wallpaper_lz_len) return 0;
        ctrl = nt10_win10_wallpaper_lz[si++];
        for (b = 0; b < 8 && out < total; b++) {
            if (ctrl & (1u << b)) {
                u32 v, off, len;
                if (si + 1 >= nt10_win10_wallpaper_lz_len) return 0;
                v = (u32)nt10_win10_wallpaper_lz[si] |
                    ((u32)nt10_win10_wallpaper_lz[si + 1] << 8);
                si += 2;
                off = (v & 0xfffu) + 1u;
                len = (v >> 12) + 3u;
                if (off > out) return 0;
                while (len-- && out < total) {
                    g_wp_rgb[out] = g_wp_rgb[out - off];
                    out++;
                }
            } else {
                if (si >= nt10_win10_wallpaper_lz_len) return 0;
                g_wp_rgb[out++] = nt10_win10_wallpaper_lz[si++];
            }
        }
    }
    g_wp_decoded = 1;
    return 1;
}

/* Wallpaper is true 24-bit 0x00RRGGBB; no RGB565 quantization loss. */
u32 win32k_display_wallpaper_pixel(i32 x, i32 y)
{
    u32 k;
    if (x < 0 || x >= DISP_W || y < 0 || y >= DISP_H) return 0;
    if (!disp_wp_decode()) return 0;
    k = (u32)(y * DISP_W + x) * 3u;
    return ((u32)g_wp_rgb[k] << 16) | ((u32)g_wp_rgb[k + 1] << 8) |
           (u32)g_wp_rgb[k + 2];
}

static int disp_init_wallpaper(void)
{
    u32 i;
    if (g_wallpaper_bmp && g_wallpaper_dc) return 1;
    g_wallpaper_bmp = gdi_create_dib(DISP_W, DISP_H, 32, (void **)&g_wallpaper_bits);
    if (!g_wallpaper_bmp || !g_wallpaper_bits) return 0;
    g_wallpaper_dc = gdi_create_dc(g_wallpaper_bmp);
    if (!g_wallpaper_dc) return 0;
    if (!disp_wp_decode()) return 0;
    for (i = 0; i < (u32)(DISP_W * DISP_H); i++) {
        u32 k = i * 3u;
        g_wallpaper_bits[i] = ((u32)g_wp_rgb[k] << 16) |
                              ((u32)g_wp_rgb[k + 1] << 8) |
                              (u32)g_wp_rgb[k + 2];
    }
    return 1;
}

/* Copy the desktop wallpaper into the primary surface background. */
static void disp_fill_wallpaper_primary(void)
{
    if (!g_primary_dc) return;
    if (disp_init_wallpaper())
        gdi_dc_bitblt(g_primary_dc, 0, 0, DISP_W, DISP_H, g_wallpaper_dc, 0, 0);
    else
        gdi_dc_fill_rect(g_primary_dc, 0, 0, DISP_W, DISP_H, DISP_DESK_BG);
}

/* Public helper used by the Explorer Progman desktop window to paint the real
 * Windows 10 wallpaper into its own window DC (round 28). */
int win32k_display_paint_wallpaper_dc(u64 dc)
{
    win32k_display_init();
    if (!dc || !disp_init_wallpaper()) return 0;
    return gdi_dc_bitblt(dc, 0, 0, DISP_W, DISP_H, g_wallpaper_dc, 0, 0);
}

int win32k_display_init(void)
{
    if (g_disp_inited) return 1;
    memset(g_wsurf, 0, sizeof(g_wsurf));
    g_wallpaper_bmp = g_wallpaper_dc = 0;
    g_wallpaper_bits = 0;
    g_primary_bmp = gdi_create_dib(DISP_W, DISP_H, 32, (void **)&g_primary_bits);
    if (!g_primary_bmp) return 0;
    g_primary_dc = gdi_create_dc(g_primary_bmp);
    if (!g_primary_dc) return 0;
    if (!disp_init_wallpaper()) {
        gdi_dc_fill_rect(g_primary_dc, 0, 0, DISP_W, DISP_H, DISP_DESK_BG);
    } else {
        gdi_dc_bitblt(g_primary_dc, 0, 0, DISP_W, DISP_H, g_wallpaper_dc, 0, 0);
    }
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

/* Windows 10 app icon (16x16) selected from the window class name. */
static void disp_draw_icon(u64 dc, const char *cls, i32 x, i32 y)
{
    const char *c = cls ? cls : "";
    if (c[0] == 'N' && c[1] == 'o' && c[2] == 't') { /* Notepad */
        gdi_dc_fill_rect(dc, x + 1, y, 13, 16, 0x002b6cb0u);
        gdi_dc_fill_rect(dc, x + 1, y, 13, 2, 0x001e4f8au);
        gdi_dc_fill_rect(dc, x + 3, y + 3, 9, 10, 0x00ffffffu);
        gdi_dc_fill_rect(dc, x + 4, y + 5, 7, 1, 0x005b9bd5u);
        gdi_dc_fill_rect(dc, x + 4, y + 8, 7, 1, 0x005b9bd5u);
        gdi_dc_fill_rect(dc, x + 4, y + 11, 5, 1, 0x005b9bd5u);
        gdi_dc_fill_rect(dc, x + 1, y + 1, 1, 14, 0x003a7bd5u);
    } else if (c[0] == 'C' && c[1] == 'a' && c[2] == 'b') { /* File Explorer folder */
        gdi_dc_fill_rect(dc, x + 1, y + 2, 7, 3, 0x00e0a020u);
        gdi_dc_fill_rect(dc, x + 1, y + 4, 14, 10, 0x00ffcf4au);
        gdi_dc_fill_rect(dc, x + 1, y + 4, 14, 1, 0x00ffe08au);
        gdi_dc_fill_rect(dc, x + 1, y + 13, 14, 1, 0x00d49a1eu);
        gdi_dc_fill_rect(dc, x + 3, y + 7, 10, 3, 0x00fff3c8u);
    } else if (c[0] == 'C' && c[1] == 'o' && c[2] == 'n') { /* Terminal */
        gdi_dc_fill_rect(dc, x + 1, y + 1, 14, 14, 0x001c1c1cu);
        gdi_dc_fill_rect(dc, x + 1, y + 1, 14, 1, 0x00404040u);
        gdi_dc_fill_rect(dc, x + 3, y + 4, 2, 2, 0x00e0e0e0u);
        gdi_dc_fill_rect(dc, x + 5, y + 6, 2, 2, 0x00e0e0e0u);
        gdi_dc_fill_rect(dc, x + 7, y + 8, 2, 2, 0x00e0e0e0u);
        gdi_dc_fill_rect(dc, x + 9, y + 4, 4, 2, 0x00e0e0e0u);
        gdi_dc_fill_rect(dc, x + 10, y + 10, 4, 1, 0x00e0e0e0u);
    } else if (c[0] == 'A' && c[1] == 'p' && c[2] == 'p') { /* Settings gear */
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
    } else {
        gdi_dc_fill_rect(dc, x + 2, y + 2, 12, 12, 0x000078d7u);
        gdi_dc_fill_rect(dc, x + 4, y + 4, 8, 8, 0x00ffffffu);
        gdi_dc_fill_rect(dc, x + 6, y + 6, 4, 4, 0x000078d7u);
    }
}

static int disp_point_in_screen_rect(u64 hwnd, i32 rx, i32 ry, i32 rw, i32 rh)
{
    i32 l, t, r, b, cx, cy;
    if (!w32k_window_get_rect(hwnd, &l, &t, &r, &b)) return 0;
    (void)r; (void)b;
    cx = win32k_input_cursor_x(); cy = win32k_input_cursor_y();
    return cx >= l + rx && cx < l + rx + rw && cy >= t + ry && cy < t + ry + rh;
}

/* Paint the Windows 10 non-client frame into a window surface.
 * Button order/visibility follows ReactOS win32ss/user/ntuser/nonclient.c
 * UserDrawCaptionBar/UserDrawCaptionButton (close rightmost, then maximize,
 * then minimize; skipped for tool windows) with Win10 22H2 light caption
 * metrics (1px visible border, 31px caption, 46px caption buttons). */
static void disp_paint_frame(u64 dc, u64 hwnd, i32 w, i32 h, int active)
{
    u32 style = 0;
    int caption = 0, thick = 0, border = 0;
    i32 cap = 0, y0 = 0, bh = 30, bx, cx, cy, i;
    u32 frame_col, cap_col, text_col, glyph_col;
    const char *title = NULL, *cls = NULL;
    u32 vis = 0, mini = 0, maxi = 0;

    if (!w32k_window_get_style(hwnd, &style)) style = 0;
    caption = w32k_window_has_caption(hwnd);
    thick = (style & 0x00040000u) != 0;
    /* Win10: 1px visible resize frame; caption height 31px includes top border */
    border = thick ? 1 : ((style & 0x00800000u) ? 1 : 0);
    cap = caption ? DISP_CAPTION_H : 0;
    frame_col = active ? DISP_FRAME_ACTIVE : DISP_FRAME_INACTIVE;
    cap_col = active ? DISP_CAPTION_ACTIVE : DISP_CAPTION_INACTIVE;
    text_col = active ? 0x00000000u : 0x006d6d6du;
    glyph_col = active ? 0x00191919u : 0x007a7a7au;

    disp_reset_dc_attrs(dc);
    gdi_dc_fill_rect(dc, 0, 0, w, h, frame_col);
    if (!caption) return;
    w32k_window_get_visible(hwnd, &vis, &mini, &maxi);
    (void)vis; (void)mini;
    /* Top row is the active accent border; caption interior is row 1..30. */
    gdi_dc_fill_rect(dc, border, border, w - 2 * border, cap - border, cap_col);
    y0 = border; bh = cap - border;
    cy = y0 + bh / 2;
    bx = w - border - DISP_CAPTION_BTN_W; /* close button left */

    /* Close button: 46x30, thin X; red hover background like Win10. */
    if (style & 0x00080000u /* WS_SYSMENU */) {
        int hot = disp_point_in_screen_rect(hwnd, bx, y0, DISP_CAPTION_BTN_W, bh);
        u32 g = hot ? 0x00ffffffu : glyph_col;
        cx = bx + DISP_CAPTION_BTN_W / 2;
        if (hot) gdi_dc_fill_rect(dc, bx, y0, DISP_CAPTION_BTN_W, bh, DISP_CLOSE_HOT);
        for (i = -5; i <= 5; i++) {
            gdi_dc_fill_rect(dc, cx + (i32)i, cy + (i32)i, 1, 1, g);
            gdi_dc_fill_rect(dc, cx + (i32)i, cy - (i32)i, 1, 1, g);
        }
    }
    /* Maximize / restore button. */
    if (style & 0x00010000u /* WS_MAXIMIZEBOX */) {
        i32 mx = bx - DISP_CAPTION_BTN_W;
        int hot = disp_point_in_screen_rect(hwnd, mx, y0, DISP_CAPTION_BTN_W, bh);
        u32 g = hot ? 0x00000000u : glyph_col;
        cx = mx + DISP_CAPTION_BTN_W / 2;
        if (hot) gdi_dc_fill_rect(dc, mx, y0, DISP_CAPTION_BTN_W, bh, DISP_BTN_HOT);
        if (maxi) {
            gdi_dc_fill_rect(dc, cx - 3, cy - 5, 8, 1, g);
            gdi_dc_fill_rect(dc, cx - 3, cy - 5, 1, 7, g);
            gdi_dc_fill_rect(dc, cx + 4, cy - 5, 1, 7, g);
            gdi_dc_fill_rect(dc, cx - 3, cy + 1, 8, 1, g);
            gdi_dc_fill_rect(dc, cx - 6, cy - 3, 8, 1, g);
            gdi_dc_fill_rect(dc, cx - 6, cy - 3, 1, 7, g);
            gdi_dc_fill_rect(dc, cx - 6, cy + 3, 8, 1, g);
        } else {
            gdi_dc_fill_rect(dc, cx - 5, cy - 5, 11, 1, g);
            gdi_dc_fill_rect(dc, cx - 5, cy + 5, 11, 1, g);
            gdi_dc_fill_rect(dc, cx - 5, cy - 5, 1, 11, g);
            gdi_dc_fill_rect(dc, cx + 5, cy - 5, 1, 11, g);
        }
    }
    /* Minimize button. */
    if (style & 0x00020000u /* WS_MINIMIZEBOX */) {
        i32 nx = bx - 2 * DISP_CAPTION_BTN_W;
        int hot = disp_point_in_screen_rect(hwnd, nx, y0, DISP_CAPTION_BTN_W, bh);
        u32 g = hot ? 0x00000000u : glyph_col;
        cx = nx + DISP_CAPTION_BTN_W / 2;
        if (hot) gdi_dc_fill_rect(dc, nx, y0, DISP_CAPTION_BTN_W, bh, DISP_BTN_HOT);
        gdi_dc_fill_rect(dc, cx - 5, cy + 4, 11, 1, g);
    }

    /* App icon + title text clipped before the caption button strip. */
    if (w32k_window_info(hwnd, &cls, &title, NULL, NULL) && title && title[0]) {
        i32 clip_r = w - border - (style & 0x00080000u ? DISP_CAPTION_BTN_W : 0)
                            - (style & 0x00010000u ? DISP_CAPTION_BTN_W : 0)
                            - (style & 0x00020000u ? DISP_CAPTION_BTN_W : 0) - 6;
        if (clip_r < 48) clip_r = 48;
        disp_draw_icon(dc, cls, 10, (cap - 16) / 2);
        gdi_set_clip_rect(dc, 32, border, clip_r, cap);
        gdi_set_text_color(dc, text_col);
        gdi_set_bk_mode(dc, 1 /* TRANSPARENT */);
        gdi_dc_text_out(dc, 32, y0 + (bh - 16) / 2, title, 0xffffffffu);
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

/* Software primary-surface screenshot exporter (round 27).
 * Emits the exact 1280x720 32bpp composited surface as hex RLE tokens over the
 * serial console, preserving NT10's real kernel-rendered desktop without a
 * QEMU display backend.  Format:
 *   [snap] NT10SNAP <tag> <w> <h> 32bpp
 *   [snap] R <count_hex>:<RRGGBB_hex> ...
 *   [snap] NT10SNAP_END <tag> <pixels>
 */
static char *snap_put_hex32(char *p, u32 v, int digits)
{
    static const char hx[] = "0123456789abcdef";
    int i;
    for (i = digits - 1; i >= 0; i--) *p++ = hx[(v >> (i * 4)) & 0xfu];
    return p;
}
static char *snap_put_hex_var(char *p, u32 v)
{
    static const char hx[] = "0123456789abcdef";
    char tmp[8];
    int n = 0;
    do { tmp[n++] = hx[v & 0xfu]; v >>= 4; } while (v && n < 8);
    while (n--) *p++ = tmp[n];
    return p;
}
int win32k_display_dump_serial(u32 tag)
{
    i32 w = 0, h = 0;
    u32 bpp = 0;
    u8 *bits = 0;
    i32 x, y;
    u32 last = 0, run = 0;
    u64 total = 0;
    char line[160];
    int pos = 0;
    if (!win32k_display_init() || !g_primary_bmp) return 0;
    if (!gdi_bitmap_info(g_primary_bmp, &w, &h, &bpp, &bits) || bpp != 32 || !bits) return 0;
    kprintf("[snap] NT10SNAP %u %d %d 32bpp\n", tag, w, h);
    memcpy(line, "[snap] R ", 9);
    pos = 9;
    for (y = 0; y < h; y++) {
        const u32 *row = (const u32 *)(bits + (u64)y * (u64)w * 4u);
        for (x = 0; x < w; x++) {
            u32 c = row[x] & 0x00ffffffu;
            if (run && c == last) { run++; continue; }
            if (run) {
                char *q = line + pos;
                q = snap_put_hex_var(q, run);
                *q++ = ':';
                q = snap_put_hex32(q, last, 6);
                *q++ = ' ';
                pos = (int)(q - line);
                total += run;
                if (pos >= 112) {
                    line[pos] = 0;
                    kprintf("%s\n", line);
                    memcpy(line, "[snap] R ", 9);
                    pos = 9;
                }
            }
            last = c; run = 1;
        }
    }
    if (run) {
        char *q = line + pos;
        q = snap_put_hex_var(q, run);
        *q++ = ':';
        q = snap_put_hex32(q, last, 6);
        *q++ = ' ';
        pos = (int)(q - line);
        total += run;
    }
    if (pos > 9) { line[pos] = 0; kprintf("%s\n", line); }
    kprintf("[snap] NT10SNAP_END %u %u\n", tag, (u32)total);
    return total == (u64)w * (u64)h;
}

int win32k_display_composite(void)
{
    u64 tops[64], kids[64];
    u32 nt, i, k, blitted = 0;
    win32k_display_init();
    /* desktop backdrop: real Windows 10 hero wallpaper */
    disp_fill_wallpaper_primary();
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
    /* outside window is the real Windows 10 wallpaper backdrop */
    if (win32k_display_pixel(8, 8) != win32k_display_wallpaper_pixel(8, 8)) ok = 0;
    /* window surface itself holds the same pixels */
    if (win32k_display_window_pixel(hwnd, 150, 100) != 0x00ffffffu) ok = 0;
    /* move the window: old location returns to wallpaper, new location painted */
    w32k_window_set_rect(hwnd, 500, 300, 800, 500);
    w32k_window_invalidate(hwnd, 0, 0, 0, 0, 1);
    win32k_display_paint_window(hwnd, 0);
    win32k_display_composite();
    if (win32k_display_pixel(40 + 150, 40 + 100) != win32k_display_wallpaper_pixel(190, 140)) ok = 0;
    if (win32k_display_pixel(500 + 150, 300 + 100) != 0x00ffffffu) ok = 0;
    /* inactive caption stays white, inactive frame border turns gray */
    if (win32k_display_pixel(500 + 170, 300 + 4) != DISP_CAPTION_INACTIVE) ok = 0;
    if (win32k_display_pixel(500 + 0, 300 + 100) != DISP_FRAME_INACTIVE) ok = 0;
    /* inactive title text is gray in the caption near the left icon.
     * Round 33 renders title text through ReactOS FreeType with 8-bit
     * antialias coverage, so accept any blended gray between the 0x6d text
     * color and the white caption background instead of only the pure color. */
    {
        int found = 0, xx, yy;
        for (yy = 300 + 7; yy < 300 + 25 && !found; yy++)
            for (xx = 500 + 32; xx < 500 + 200; xx++) {
                u32 c = win32k_display_pixel(xx, yy);
                u32 r = (c >> 16) & 0xffu, g = (c >> 8) & 0xffu, b = c & 0xffu;
                if (r == g && g == b && r >= 0x50u && r < 0xe0u) { found = 1; break; }
            }
        if (!found) ok = 0;
    }
    win32k_display_detach_window(hwnd);
    w32k_destroy_window(hwnd);
    if (oldd) w32k_switch_desktop(oldd);
    win32k_display_composite();

    kprintf("[win32k-display] 1280x720 Win10 wallpaper + Win10 caption(31px/46px btn)/frame/title/icon + Z composite : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
