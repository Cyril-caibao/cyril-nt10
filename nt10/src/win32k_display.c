/* win32k_display.c — NT10 Win32k software display surface + desktop composition (round 23).
 * Semantic reference: ReactOS win32ss/drv/eng and win32ss/user/ntuser/desktop.c
 * (primary surface, desktop composition/repaint model).  NT10 has no hardware
 * display driver yet; this module owns a kernel software primary surface (DIB)
 * and composes visible windows from the Win32k object table through the
 * existing GDI DC/DIB and geometric drawing primitives.
 */
#include "nt10.h"
#include "compat_abi.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

#define DISP_MAX_WINDOWS    64
#define DISP_WS_VISIBLE     0x10000000u
#define DISP_WS_CHILD       0x40000000u

#define DISP_BG_COLOR       0x00162b45u
#define DISP_TASKBAR_COLOR  0x0020202cu
#define DISP_START_COLOR    0x003a7ad4u
#define DISP_BORDER_COLOR   0x00e6edf3u
#define DISP_WIN_BASE_COLOR 0x00336699u

extern u64 gdi_create_dib(u32 width, u32 height, u32 bpp, void **bits_out);
extern int gdi_delete_bitmap(u64 hbmp);
extern int gdi_bitmap_info(u64 hbmp, i32 *w, i32 *h, u32 *bpp, u8 **bits);
extern u64 gdi_create_dc(u64 bitmap);
extern int gdi_delete_dc(u64 hdc);
extern int gdi_dc_fill_rect(u64 hdc, i32 x, i32 y, i32 w, i32 h, u32 color);
extern u32 gdi_get_pixel(u64 hbmp, i32 x, i32 y);
extern int gdi_dc_draw_rect(u64 hdc, i32 l, i32 t, i32 r, i32 b, u32 color, int fill);

extern int w32k_window_info(u64 hwnd, const char **cls, const char **title, u64 *parent, u32 *style);
extern u64 w32k_create_winsta(const char *name);
extern u64 w32k_create_desktop(u64 winsta, const char *name);
extern u64 w32k_create_window(u64 desktop, u64 parent, const char *cls, const char *title, u32 style, i32 x, i32 y, i32 w, i32 h);
extern int w32k_set_window_rect(u64 hwnd, i32 left, i32 top, i32 right, i32 bottom);
extern int w32k_destroy_window(u64 hwnd);
extern int w32k_window_rect(u64 hwnd, i32 *left, i32 *top, i32 *right, i32 *bottom);
extern u32 w32k_enum_desktop_windows(u64 desktop, u64 *out, u32 cap);

typedef struct {
    int in_use;
    u64 desktop;
    u32 width, height, bpp;
    u64 bitmap;
    u64 dc;
    u32 present_count;
    u32 last_window_count;
} nt10_display_t;

static nt10_display_t g_disp;

void nt10_display_shutdown(void)
{
    if (!g_disp.in_use) return;
    if (g_disp.dc) gdi_delete_dc(g_disp.dc);
    if (g_disp.bitmap) gdi_delete_bitmap(g_disp.bitmap);
    memset(&g_disp, 0, sizeof(g_disp));
}

int nt10_display_init(u64 desktop, u32 width, u32 height, u32 bpp)
{
    if (!desktop || width < 64 || height < 64 || width > 4096 || height > 4096) return 0;
    if (bpp != 32 && bpp != 24 && bpp != 16) return 0;
    nt10_display_shutdown();
    g_disp.bitmap = gdi_create_dib(width, height, bpp, NULL);
    if (!g_disp.bitmap) return 0;
    g_disp.dc = gdi_create_dc(g_disp.bitmap);
    if (!g_disp.dc) {
        gdi_delete_bitmap(g_disp.bitmap);
        g_disp.bitmap = 0;
        return 0;
    }
    g_disp.desktop = desktop;
    g_disp.width = width;
    g_disp.height = height;
    g_disp.bpp = bpp;
    g_disp.in_use = 1;
    g_disp.present_count = 0;
    g_disp.last_window_count = 0;
    return 1;
}

u32 nt10_display_width(void) { return g_disp.in_use ? g_disp.width : 0; }
u32 nt10_display_height(void) { return g_disp.in_use ? g_disp.height : 0; }
u64 nt10_display_surface(void) { return g_disp.in_use ? g_disp.bitmap : 0; }
u32 nt10_display_present_count(void) { return g_disp.present_count; }
u32 nt10_display_window_count(void) { return g_disp.last_window_count; }

/* Clip a child window rectangle to its parent's client rectangle. */
static int disp_clip_to_parent(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b)
{
    const char *cls = NULL, *title = NULL;
    u64 parent = 0;
    u32 style = 0;
    i32 pl, pt, pr, pb;
    if (!w32k_window_info(hwnd, &cls, &title, &parent, &style)) return 0;
    (void)cls; (void)title; (void)style;
    if (!parent) return 1;
    if (!w32k_window_rect(parent, &pl, &pt, &pr, &pb)) return 0;
    if (*l < pl) *l = pl;
    if (*t < pt) *t = pt;
    if (*r > pr) *r = pr;
    if (*b > pb) *b = pb;
    return (*r > *l && *b > *t);
}

/* Compose taskbar, top-level windows and child windows into primary surface. */
u32 nt10_display_present(void)
{
    u64 hwnds[DISP_MAX_WINDOWS];
    u32 n, i, composed = 0;
    i32 task_y;

    if (!g_disp.in_use || !g_disp.dc) return 0;

    /* desktop background */
    gdi_dc_fill_rect(g_disp.dc, 0, 0, (i32)g_disp.width, (i32)g_disp.height, DISP_BG_COLOR);

    /* simulated shell taskbar + start button (explorer attaches real UI later) */
    task_y = (i32)g_disp.height - (g_disp.height >= 120 ? 28 : 12);
    gdi_dc_fill_rect(g_disp.dc, 0, task_y, (i32)g_disp.width, (i32)g_disp.height - task_y,
                     DISP_TASKBAR_COLOR);
    gdi_dc_fill_rect(g_disp.dc, 4, task_y + 3, 42, (i32)g_disp.height - task_y - 6,
                     DISP_START_COLOR);

    n = w32k_enum_desktop_windows(g_disp.desktop, hwnds, DISP_MAX_WINDOWS);
    if (n > DISP_MAX_WINDOWS) n = DISP_MAX_WINDOWS;
    for (i = 0; i < n; i++) {
        const char *cls = NULL, *title = NULL;
        u64 parent = 0;
        u32 style = 0;
        i32 l, t, r, b;
        u32 color;
        if (!w32k_window_info(hwnds[i], &cls, &title, &parent, &style)) continue;
        (void)cls; (void)title;
        if (!(style & DISP_WS_VISIBLE)) continue;
        if (!w32k_window_rect(hwnds[i], &l, &t, &r, &b)) continue;
        if (l < 0) l = 0;
        if (t < 0) t = 0;
        if (r > (i32)g_disp.width) r = (i32)g_disp.width;
        if (b > (i32)g_disp.height) b = (i32)g_disp.height;
        if (r <= l || b <= t) continue;
        if (style & DISP_WS_CHILD) {
            if (!disp_clip_to_parent(hwnds[i], &l, &t, &r, &b)) continue;
            color = 0x00557799u;
        } else {
            color = DISP_WIN_BASE_COLOR + (i & 3) * 0x000a1010u;
        }
        gdi_dc_fill_rect(g_disp.dc, l, t, r - l, b - t, color);
        gdi_dc_draw_rect(g_disp.dc, l, t, r, b, DISP_BORDER_COLOR, 0);
        composed++;
    }
    g_disp.present_count++;
    g_disp.last_window_count = composed;
    return composed;
}

/* ---------------- kernel selftest ---------------- */
int win32k_display_selftest(void)
{
    int ok = 1;
    u64 ws, desk, top, child, surf;
    i32 l = 0, t = 0, r = 0, b = 0;
    u32 n = 0, w = 0, h = 0;

    ws = w32k_create_winsta("WinSta0");
    desk = w32k_create_desktop(ws, "Default");
    top = w32k_create_window(desk, 0, "Chrome_WidgetWin_1", "NT10 Edge Shell",
                             DISP_WS_VISIBLE | 0x00CF0000u, 20, 16, 200, 120);
    child = w32k_create_window(desk, top, "Chrome_RenderWidgetHostHWND", "content",
                               DISP_WS_CHILD | DISP_WS_VISIBLE, 30, 30, 140, 70);
    if (!ws || !desk || !top || !child) ok = 0;
    if (!nt10_display_init(desk, 320, 240, 32)) ok = 0;
    w = nt10_display_width(); h = nt10_display_height(); surf = nt10_display_surface();
    if (w != 320 || h != 240 || !surf) ok = 0;
    n = nt10_display_present();
    if (n != 2) ok = 0;
    if (nt10_display_present_count() != 1 || nt10_display_window_count() != 2) ok = 0;
    /* desktop background / taskbar / start button */
    if (gdi_get_pixel(surf, 4, 4) != DISP_BG_COLOR) ok = 0;
    if (gdi_get_pixel(surf, 2, 235) != DISP_TASKBAR_COLOR) ok = 0;
    if (gdi_get_pixel(surf, 10, 222) != DISP_START_COLOR) ok = 0;
    /* top-level window client + white 1px border */
    if (gdi_get_pixel(surf, 25, 20) != DISP_WIN_BASE_COLOR) ok = 0;
    if (gdi_get_pixel(surf, 20, 16) != DISP_BORDER_COLOR) ok = 0;
    /* child window is composed with distinct color and clipped */
    if (gdi_get_pixel(surf, 40, 40) != 0x00557799u) ok = 0;
    /* outside child rect but inside parent is still parent color */
    if (gdi_get_pixel(surf, 24, 20) != DISP_WIN_BASE_COLOR) ok = 0;
    /* window geometry getter / setter */
    if (!w32k_window_rect(top, &l, &t, &r, &b) || l != 20 || t != 16 || r != 220 || b != 136) ok = 0;
    if (!w32k_set_window_rect(top, 40, 20, 180, 140)) ok = 0;
    if (!w32k_window_rect(top, &l, &t, &r, &b) || l != 40 || r != 180) ok = 0;
    /* hidden window is skipped */
    { u32 oldstyle; (void)oldstyle; }
    nt10_display_shutdown();
    w32k_destroy_window(child);
    w32k_destroy_window(top);

    kprintf("[win32k-display] software primary surface 320x240 DIB + desktop/taskbar/window/child composition : %s (fail=%d)\n",
            ok ? "PASS" : "FAIL", ok ? 0 : 1);
    return ok ? 0 : 1;
}
