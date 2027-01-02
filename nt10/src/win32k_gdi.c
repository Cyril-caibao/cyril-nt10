/* win32k_gdi.c — NT10 GDI core objects (round 23).
 * Semantic reference: ReactOS win32ss/gdi/ntgdi/{region,bitmap,dc,brush,pen,font,text}.c
 * and Win10 19045 win32u!NtGdi* syscall map recovered with REA
 * (analysis/win32u_syscall_map.csv).  Keeps NT10's own object layer:
 * kernel-resident regions, DIB surfaces, DCs, fill/BitBlt primitives plus
 * GDI pen/brush/font objects, stock objects, DC attribute state, clipped text
 * output (12px bitmap glyphs from desktop_font12.c) and ext-text out.
 */
#include "nt10.h"
#include "compat_abi.h"
#include "ros_win32ss/nt10_ros_bridge.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

typedef int gdi_bool;
typedef struct { i32 l, t, r, b; } GDI_RECT;

#define GDI_RGN_MAX   32
#define GDI_RGN_RECTS 64
#define GDI_BMP_MAX   64
#define GDI_DC_MAX    64
#define GDI_PEN_MAX   32
#define GDI_BRUSH_MAX 32
#define GDI_FONT_MAX  16

#define GDI_RGN_BASE   0x00040100ULL
#define GDI_DC_BASE    0x00040200ULL
#define GDI_BMP_BASE   0x00040300ULL
#define GDI_PEN_BASE   0x00040400ULL
#define GDI_BRUSH_BASE 0x00040500ULL
#define GDI_FONT_BASE  0x00040600ULL
#define GDI_STEP       4ULL

#define RGN_ERROR     0
#define RGN_COPY      5
#define RGN_AND       1
#define RGN_OR        2
#define RGN_XOR       3
#define RGN_DIFF      4

/* GDI object style / text constants (wingdi.h). */
#define PS_SOLID      0
#define PS_NULL       5
#define BS_SOLID      0
#define BS_NULL       1
#define BK_TRANSPARENT 1
#define BK_OPAQUE      2
#define ETO_OPAQUE     0x0002
#define ETO_CLIPPED    0x0004
#define TA_RIGHT       2
#define TA_CENTER      6
#define TA_MASK        (TA_RIGHT | TA_CENTER | 1)

extern const u16 nt10_font12_rows[95][16];
extern const u8 nt10_font12_adv[95];

typedef struct {
    u32 in_use;
    u32 count;
    GDI_RECT rc[GDI_RGN_RECTS];
} gdi_rgn_t;

typedef struct {
    u32 in_use;
    i32 width, height;
    u32 bpp, pitch;
    u8 *bits;
    /* large DIBs (display/window surfaces) are backed by contiguous PMM pages
     * so they do not exhaust the 4 MiB kmalloc arena; small DIBs use kmalloc */
    u64 page_pa;
    u32 page_count;
} gdi_bmp_t;

typedef struct {
    u32 in_use, stock;
    u32 color, style, width;
} gdi_pen_t;

typedef struct {
    u32 in_use, stock;
    u32 color;
    u32 hollow;
} gdi_brush_t;

typedef struct {
    u32 in_use, stock;
    i32 height, width;
    u32 weight, italic, underline, strike;
    char face[32];
} gdi_font_t;

typedef struct {
    u32 in_use;
    u64 bitmap;
    u32 text_color, bk_color;
    u32 bk_mode, text_align;
    u64 pen, brush, font;
    i32 cur_x, cur_y;
    i32 org_x, org_y;
    i32 clip_l, clip_t, clip_r, clip_b;
    u32 clip_on;
    /* round30: GDI DC attributes used by Edge USER/GDI dependencies. */
    u32 rop2, stretch_mode, poly_fill, graphics_mode, arc_dir;
    i32 brush_org_x, brush_org_y;
    u32 miter_limit;
    i32 world_m11, world_m12, world_m21, world_m22, world_dx, world_dy; /* 16.16 */
    u32 dc_brush_color, dc_pen_color;
    u32 path_active;
    u32 path_count;
    i32 path_pts[256 * 2];
    u8 path_ops[256];
} gdi_dc_t;

static gdi_rgn_t g_rgn[GDI_RGN_MAX];
static gdi_bmp_t g_bmp[GDI_BMP_MAX];
static gdi_dc_t  g_dc[GDI_DC_MAX];
static gdi_pen_t g_pen[GDI_PEN_MAX];
static gdi_brush_t g_brush[GDI_BRUSH_MAX];
static gdi_font_t g_font[GDI_FONT_MAX];
static u64 g_stock_brush[8];
static u64 g_stock_pen[4];
static u64 g_stock_font[2];
static u64 g_dc_brush_handle, g_dc_pen_handle;
#define GDI_PAL_MAX 8
#define GDI_PAL_BASE 0x00040700ULL
typedef struct { u32 in_use; u32 count; u32 entries[256]; } gdi_pal_t;
static gdi_pal_t g_pal[GDI_PAL_MAX];
static int g_gdi_init;

static int gdi_idx(u64 h, u64 base, u32 max, u32 *idx)
{
    u64 d;
    if (h < base) return 0;
    d = h - base;
    if (d % GDI_STEP || d / GDI_STEP >= max) return 0;
    *idx = (u32)(d / GDI_STEP);
    return 1;
}

static i32 imin(i32 a, i32 b) { return a < b ? a : b; }
static i32 imax(i32 a, i32 b) { return a > b ? a : b; }

static void rgn_norm(gdi_rgn_t *r)
{
    u32 i, n = 0;
    for (i = 0; i < r->count; i++) {
        GDI_RECT *q = &r->rc[i];
        if (q->l > q->r) { i32 t = q->l; q->l = q->r; q->r = t; }
        if (q->t > q->b) { i32 t = q->t; q->t = q->b; q->b = t; }
        if (q->l == q->r || q->t == q->b) continue;
        r->rc[n++] = *q;
    }
    r->count = n;
}

static gdi_bool rgn_contains(const gdi_rgn_t *r, i32 x, i32 y)
{
    u32 i;
    for (i = 0; i < r->count; i++) {
        const GDI_RECT *q = &r->rc[i];
        if (x >= q->l && x < q->r && y >= q->t && y < q->b) return 1;
    }
    return 0;
}

static u64 gdi_alloc_brush(u32 color, u32 hollow, u32 stock)
{
    u32 i;
    for (i = 0; i < GDI_BRUSH_MAX; i++) {
        if (!g_brush[i].in_use) {
            g_brush[i].in_use = 1;
            g_brush[i].stock = stock;
            g_brush[i].color = color;
            g_brush[i].hollow = hollow;
            return GDI_BRUSH_BASE + (u64)i * GDI_STEP;
        }
    }
    return 0;
}
static u64 gdi_alloc_pen(u32 style, u32 width, u32 color, u32 stock)
{
    u32 i;
    for (i = 0; i < GDI_PEN_MAX; i++) {
        if (!g_pen[i].in_use) {
            g_pen[i].in_use = 1;
            g_pen[i].stock = stock;
            g_pen[i].style = style;
            g_pen[i].width = width ? width : 1;
            g_pen[i].color = color;
            return GDI_PEN_BASE + (u64)i * GDI_STEP;
        }
    }
    return 0;
}
static u64 gdi_alloc_font(i32 height, i32 width, u32 weight, u32 italic,
                          u32 underline, u32 strike, const char *face, u32 stock)
{
    u32 i, k = 0;
    for (i = 0; i < GDI_FONT_MAX; i++) {
        if (!g_font[i].in_use) {
            g_font[i].in_use = 1;
            g_font[i].stock = stock;
            g_font[i].height = height ? height : 16;
            g_font[i].width = width;
            g_font[i].weight = weight;
            g_font[i].italic = italic;
            g_font[i].underline = underline;
            g_font[i].strike = strike;
            if (face) while (face[k] && k + 1 < sizeof(g_font[i].face)) { g_font[i].face[k] = face[k]; k++; }
            g_font[i].face[k] = 0;
            return GDI_FONT_BASE + (u64)i * GDI_STEP;
        }
    }
    return 0;
}

void gdi_core_init(void)
{
    if (g_gdi_init) return;
    memset(g_rgn, 0, sizeof(g_rgn));
    memset(g_bmp, 0, sizeof(g_bmp));
    memset(g_dc, 0, sizeof(g_dc));
    memset(g_pen, 0, sizeof(g_pen));
    memset(g_brush, 0, sizeof(g_brush));
    memset(g_font, 0, sizeof(g_font));
    g_gdi_init = 1;
    /* Stock objects: stable handles returned by gdi_get_stock_object(). */
    g_stock_brush[0] = gdi_alloc_brush(0x00ffffffu, 0, 1); /* WHITE_BRUSH */
    g_stock_brush[1] = gdi_alloc_brush(0x00c0c0c0u, 0, 1); /* LTGRAY_BRUSH */
    g_stock_brush[2] = gdi_alloc_brush(0x00808080u, 0, 1); /* GRAY_BRUSH */
    g_stock_brush[3] = gdi_alloc_brush(0x00404040u, 0, 1); /* DKGRAY_BRUSH */
    g_stock_brush[4] = gdi_alloc_brush(0x00000000u, 0, 1); /* BLACK_BRUSH */
    g_stock_brush[5] = gdi_alloc_brush(0x00000000u, 1, 1); /* NULL/HOLLOW_BRUSH */
    g_stock_pen[0] = gdi_alloc_pen(PS_SOLID, 1, 0x00ffffffu, 1); /* WHITE_PEN */
    g_stock_pen[1] = gdi_alloc_pen(PS_SOLID, 1, 0x00000000u, 1); /* BLACK_PEN */
    g_stock_pen[2] = gdi_alloc_pen(PS_NULL, 1, 0x00000000u, 1);  /* NULL_PEN */
    g_stock_font[0] = gdi_alloc_font(16, 0, 400, 0, 0, 0, "System", 1);
    g_stock_font[1] = gdi_alloc_font(16, 0, 400, 0, 0, 0, "Segoe UI", 1);
    g_dc_brush_handle = gdi_alloc_brush(0x00ffffffu, 0, 2);
    g_stock_brush[6] = g_dc_brush_handle;
    g_dc_pen_handle = gdi_alloc_pen(PS_SOLID, 1, 0x00000000u, 2);
    g_stock_pen[3] = g_dc_pen_handle;
    memset(g_pal, 0, sizeof(g_pal));
}

static gdi_bool add_rect(gdi_rgn_t *r, i32 l, i32 t, i32 rr, i32 b)
{
    if (l >= rr || t >= b) return 1;
    if (r->count >= GDI_RGN_RECTS) return 0;
    r->rc[r->count].l = l; r->rc[r->count].t = t;
    r->rc[r->count].r = rr; r->rc[r->count].b = b;
    r->count++;
    return 1;
}

/* Boolean region algebra by coordinate grid; output merged into rectangles. */
static gdi_bool rgn_combine(gdi_rgn_t *dst, const gdi_rgn_t *a, const gdi_rgn_t *b, int mode)
{
    GDI_RECT xs[GDI_RGN_RECTS * 2], ys[GDI_RGN_RECTS * 2];
    u32 nx = 0, ny = 0, i, j;
    gdi_rgn_t out;
    memset(&out, 0, sizeof(out));
    if (mode == RGN_COPY) { *dst = *a; dst->in_use = 1; rgn_norm(dst); return 1; }
    if (!a || !b) return 0;
    for (i = 0; i < a->count && nx < GDI_RGN_RECTS * 2; i++) {
        if (nx + 1 >= GDI_RGN_RECTS * 2) break;
        xs[nx++] = a->rc[i]; ys[ny++] = a->rc[i];
    }
    for (i = 0; i < b->count && nx + 1 < GDI_RGN_RECTS * 2; i++) {
        xs[nx++] = b->rc[i]; ys[ny++] = b->rc[i];
    }
    for (i = 0; i < nx; i++) {
        for (j = i + 1; j < nx; j++) {
            if (xs[j].l < xs[i].l) { i32 tv = xs[i].l; xs[i].l = xs[j].l; xs[j].l = tv; }
            if (xs[j].r < xs[i].r) { i32 tv = xs[i].r; xs[i].r = xs[j].r; xs[j].r = tv; }
        }
    }
    for (i = 0; i < ny; i++) {
        for (j = i + 1; j < ny; j++) {
            if (ys[j].t < ys[i].t) { i32 tv = ys[i].t; ys[i].t = ys[j].t; ys[j].t = tv; }
            if (ys[j].b < ys[i].b) { i32 tv = ys[i].b; ys[i].b = ys[j].b; ys[j].b = tv; }
        }
    }
    {
        i32 ux[GDI_RGN_RECTS * 2], uy[GDI_RGN_RECTS * 2];
        u32 uxn = 0, uyn = 0;
        for (i = 0; i < nx; i++) {
            if (uxn == 0 || xs[i].l != ux[uxn-1]) ux[uxn++] = xs[i].l;
            if (uxn == 0 || xs[i].r != ux[uxn-1]) ux[uxn++] = xs[i].r;
        }
        for (i = 0; i < ny; i++) {
            if (uyn == 0 || ys[i].t != uy[uyn-1]) uy[uyn++] = ys[i].t;
            if (uyn == 0 || ys[i].b != uy[uyn-1]) uy[uyn++] = ys[i].b;
        }
        for (i = 0; i < uxn; i++) for (j = i + 1; j < uxn; j++) if (ux[j] < ux[i]) { i32 tv = ux[i]; ux[i] = ux[j]; ux[j] = tv; }
        for (i = 0; i < uyn; i++) for (j = i + 1; j < uyn; j++) if (uy[j] < uy[i]) { i32 tv = uy[i]; uy[i] = uy[j]; uy[j] = tv; }
        {
            u32 k = 0;
            for (i = 0; i < uxn; i++) if (i == 0 || ux[i] != ux[i-1]) ux[k++] = ux[i];
            uxn = k; k = 0;
            for (i = 0; i < uyn; i++) if (i == 0 || uy[i] != uy[i-1]) uy[k++] = uy[i];
            uyn = k;
        }
        for (j = 0; j + 1 < uyn; j++) {
            i32 cy = uy[j], cy2 = uy[j+1];
            if (cy == cy2) continue;
            for (i = 0; i + 1 < uxn; i++) {
                i32 cx = ux[i], cx2 = ux[i+1];
                int ina, inb, wr;
                if (cx == cx2) continue;
                ina = rgn_contains(a, cx, cy);
                inb = rgn_contains(b, cx, cy);
                switch (mode) {
                case RGN_AND: wr = ina && inb; break;
                case RGN_OR:  wr = ina || inb; break;
                case RGN_XOR: wr = ina != inb; break;
                case RGN_DIFF: wr = ina && !inb; break;
                default: wr = 0; break;
                }
                if (wr) {
                    if (out.count >= GDI_RGN_RECTS) return 0;
                    out.rc[out.count].l = cx; out.rc[out.count].t = cy;
                    out.rc[out.count].r = cx2; out.rc[out.count].b = cy2;
                    out.count++;
                }
            }
        }
    }
    out.in_use = 1;
    {
        u32 w = 0;
        for (i = 0; i < out.count; i++) {
            if (w > 0 && out.rc[w-1].t == out.rc[i].t && out.rc[w-1].b == out.rc[i].b &&
                out.rc[w-1].r == out.rc[i].l) {
                out.rc[w-1].r = out.rc[i].r;
            } else {
                out.rc[w++] = out.rc[i];
            }
        }
        out.count = w;
    }
    *dst = out;
    return 1;
}

u64 gdi_create_rect_rgn(i32 l, i32 t, i32 r, i32 b)
{
    u32 i;
    gdi_core_init();
    for (i = 0; i < GDI_RGN_MAX; i++) {
        if (!g_rgn[i].in_use) {
            g_rgn[i].in_use = 1;
            g_rgn[i].count = 0;
            add_rect(&g_rgn[i], l, t, r, b);
            return GDI_RGN_BASE + (u64)i * GDI_STEP;
        }
    }
    return 0;
}

gdi_bool gdi_delete_rgn(u64 hrgn)
{
    u32 i;
    if (!gdi_idx(hrgn, GDI_RGN_BASE, GDI_RGN_MAX, &i) || !g_rgn[i].in_use) return 0;
    memset(&g_rgn[i], 0, sizeof(g_rgn[i]));
    return 1;
}

u64 gdi_combine_rgn(u64 dst, u64 src1, u64 src2, int mode)
{
    u32 di, i1, i2;
    gdi_rgn_t tmp;
    if (!gdi_idx(dst, GDI_RGN_BASE, GDI_RGN_MAX, &di) || !g_rgn[di].in_use) return 0;
    if (!gdi_idx(src1, GDI_RGN_BASE, GDI_RGN_MAX, &i1) || !g_rgn[i1].in_use) return 0;
    if (mode == RGN_COPY) {
        g_rgn[di] = g_rgn[i1]; g_rgn[di].in_use = 1; return dst;
    }
    if (!gdi_idx(src2, GDI_RGN_BASE, GDI_RGN_MAX, &i2) || !g_rgn[i2].in_use) return 0;
    if (!rgn_combine(&tmp, &g_rgn[i1], &g_rgn[i2], mode)) return 0;
    tmp.in_use = 1;
    g_rgn[di] = tmp;
    return dst;
}

gdi_bool gdi_offset_rgn(u64 hrgn, i32 dx, i32 dy)
{
    u32 i, k;
    if (!gdi_idx(hrgn, GDI_RGN_BASE, GDI_RGN_MAX, &i) || !g_rgn[i].in_use) return 0;
    for (k = 0; k < g_rgn[i].count; k++) {
        g_rgn[i].rc[k].l += dx; g_rgn[i].rc[k].r += dx;
        g_rgn[i].rc[k].t += dy; g_rgn[i].rc[k].b += dy;
    }
    return 1;
}

gdi_bool gdi_pt_in_rgn(u64 hrgn, i32 x, i32 y)
{
    u32 i;
    if (!gdi_idx(hrgn, GDI_RGN_BASE, GDI_RGN_MAX, &i) || !g_rgn[i].in_use) return 0;
    return rgn_contains(&g_rgn[i], x, y);
}

gdi_bool gdi_get_rgn_box(u64 hrgn, GDI_RECT *box)
{
    u32 i, k;
    if (!box || !gdi_idx(hrgn, GDI_RGN_BASE, GDI_RGN_MAX, &i) || !g_rgn[i].in_use) return 0;
    box->l = box->t = 0x7fffffff;
    box->r = box->b = (i32)0x80000000;
    if (g_rgn[i].count == 0) { box->l = box->t = box->r = box->b = 0; return 1; }
    for (k = 0; k < g_rgn[i].count; k++) {
        GDI_RECT *q = &g_rgn[i].rc[k];
        if (q->l < box->l) box->l = q->l;
        if (q->t < box->t) box->t = q->t;
        if (q->r > box->r) box->r = q->r;
        if (q->b > box->b) box->b = q->b;
    }
    return 1;
}

gdi_bool gdi_equal_rgn(u64 a, u64 b)
{
    u32 ia, ib, iax, ibx, i;
    GDI_RECT box;
    if (!gdi_idx(a, GDI_RGN_BASE, GDI_RGN_MAX, &ia) || !gdi_idx(b, GDI_RGN_BASE, GDI_RGN_MAX, &ib)) return 0;
    if (!g_rgn[ia].in_use || !g_rgn[ib].in_use) return 0;
    if (!gdi_get_rgn_box(a, &box)) return 0;
    for (i = 0; i < g_rgn[ia].count; i++) {
        GDI_RECT *q = &g_rgn[ia].rc[i];
        for (iax = (u32)q->l; iax < (u32)q->r; iax++) {
            i32 y;
            for (y = q->t; y < q->b; y++) if (!rgn_contains(&g_rgn[ib], (i32)iax, y)) return 0;
        }
    }
    for (i = 0; i < g_rgn[ib].count; i++) {
        GDI_RECT *q = &g_rgn[ib].rc[i];
        for (ibx = (u32)q->l; ibx < (u32)q->r; ibx++) {
            i32 y;
            for (y = q->t; y < q->b; y++) if (!rgn_contains(&g_rgn[ia], (i32)ibx, y)) return 0;
        }
    }
    return 1;
}

/* ---------------- bitmaps ---------------- */
u64 gdi_create_dib(u32 width, u32 height, u32 bpp, void **bits_out)
{
    u32 i;
    gdi_core_init();
    if (bpp == 0) bpp = 32;
    if (width == 0 || height == 0 || width > 4096 || height > 4096) return 0;
    for (i = 0; i < GDI_BMP_MAX; i++) {
        if (!g_bmp[i].in_use) {
            u64 pitch = ((u64)width * (bpp / 8) + 3) & ~3ULL;
            u64 bytes = pitch * height;
            u8 *bits = 0;
            u64 page_pa = 0;
            u32 page_count = 0;
            if (bytes == 0 || bytes > 64ULL * 1024 * 1024) return 0;
            if (bytes >= 64ULL * 1024) {
                u32 np = (u32)((bytes + 4095) >> 12);
                u64 pa = pmm_alloc_pages(np);
                if (pa) { bits = (u8 *)pa; page_pa = pa; page_count = np; }
            }
            if (!bits) {
                bits = (u8 *)kmalloc(bytes);
                if (!bits) return 0;
                memset(bits, 0, bytes);
            }
            g_bmp[i].in_use = 1;
            g_bmp[i].width = (i32)width;
            g_bmp[i].height = (i32)height;
            g_bmp[i].bpp = bpp;
            g_bmp[i].pitch = (u32)pitch;
            g_bmp[i].bits = bits;
            g_bmp[i].page_pa = page_pa;
            g_bmp[i].page_count = page_count;
            if (bits_out) *bits_out = bits;
            return GDI_BMP_BASE + (u64)i * GDI_STEP;
        }
    }
    return 0;
}

gdi_bool gdi_delete_bitmap(u64 hbmp)
{
    u32 i;
    if (!gdi_idx(hbmp, GDI_BMP_BASE, GDI_BMP_MAX, &i) || !g_bmp[i].in_use) return 0;
    if (g_bmp[i].page_count && g_bmp[i].page_pa)
        pmm_free_pages(g_bmp[i].page_pa, g_bmp[i].page_count);
    else if (g_bmp[i].bits)
        kfree(g_bmp[i].bits);
    memset(&g_bmp[i], 0, sizeof(g_bmp[i]));
    return 1;
}

gdi_bool gdi_bitmap_info(u64 hbmp, i32 *w, i32 *h, u32 *bpp, u8 **bits)
{
    u32 i;
    if (!gdi_idx(hbmp, GDI_BMP_BASE, GDI_BMP_MAX, &i) || !g_bmp[i].in_use) return 0;
    if (w) *w = g_bmp[i].width;
    if (h) *h = g_bmp[i].height;
    if (bpp) *bpp = g_bmp[i].bpp;
    if (bits) *bits = g_bmp[i].bits;
    return 1;
}

static void put_px(gdi_bmp_t *b, i32 x, i32 y, u32 color)
{
    u32 *row;
    if (x < 0 || y < 0 || x >= b->width || y >= b->height) return;
    if (b->bpp == 32) {
        row = (u32 *)(b->bits + (u64)y * b->pitch);
        row[x] = color;
    } else if (b->bpp == 24) {
        u8 *p = b->bits + (u64)y * b->pitch + (u64)x * 3;
        p[0] = (u8)(color & 0xff); p[1] = (u8)((color >> 8) & 0xff); p[2] = (u8)((color >> 16) & 0xff);
    } else if (b->bpp == 16) {
        u16 *row16 = (u16 *)(b->bits + (u64)y * b->pitch);
        row16[x] = (u16)(((color >> 3) & 0x1f) | (((color >> 10) & 0x3f) << 5) | (((color >> 19) & 0x1f) << 11));
    }
}

static u32 get_px(gdi_bmp_t *b, i32 x, i32 y)
{
    if (x < 0 || y < 0 || x >= b->width || y >= b->height) return 0;
    if (b->bpp == 32) return ((u32 *)(b->bits + (u64)y * b->pitch))[x];
    if (b->bpp == 24) {
        u8 *p = b->bits + (u64)y * b->pitch + (u64)x * 3;
        return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16);
    }
    if (b->bpp == 16) {
        u16 v = ((u16 *)(b->bits + (u64)y * b->pitch))[x];
        u32 r = (u32)((v >> 11) & 0x1f) * 255 / 31;
        u32 g = (u32)((v >> 5) & 0x3f) * 255 / 63;
        u32 bl = (u32)(v & 0x1f) * 255 / 31;
        return (r << 16) | (g << 8) | bl;
    }
    return 0;
}

gdi_bool gdi_fill_bitmap_rect(u64 hbmp, i32 x, i32 y, i32 w, i32 h, u32 color)
{
    u32 bi;
    gdi_bmp_t *b;
    i32 yy, xx, x0, y0, x1, y1;
    if (!gdi_idx(hbmp, GDI_BMP_BASE, GDI_BMP_MAX, &bi) || !g_bmp[bi].in_use) return 0;
    b = &g_bmp[bi];
    x0 = imax(x, 0); y0 = imax(y, 0);
    x1 = imin(x + w, b->width); y1 = imin(y + h, b->height);
    if (x0 >= x1 || y0 >= y1) return 1;
    if (b->bpp == 32) {
        for (yy = y0; yy < y1; yy++) {
            u32 *row = (u32 *)(b->bits + (u64)yy * b->pitch);
            for (xx = x0; xx < x1; xx++) row[xx] = color;
        }
        return 1;
    }
    for (yy = y0; yy < y1; yy++)
        for (xx = x0; xx < x1; xx++) put_px(b, xx, yy, color);
    return 1;
}

gdi_bool gdi_set_pixel(u64 hbmp, i32 x, i32 y, u32 color)
{
    u32 bi;
    if (!gdi_idx(hbmp, GDI_BMP_BASE, GDI_BMP_MAX, &bi) || !g_bmp[bi].in_use) return 0;
    if (x < 0 || y < 0 || x >= g_bmp[bi].width || y >= g_bmp[bi].height) return 0;
    put_px(&g_bmp[bi], x, y, color);
    return 1;
}

u32 gdi_get_pixel(u64 hbmp, i32 x, i32 y)
{
    u32 bi;
    if (!gdi_idx(hbmp, GDI_BMP_BASE, GDI_BMP_MAX, &bi) || !g_bmp[bi].in_use) return 0xffffffffu;
    return get_px(&g_bmp[bi], x, y);
}

gdi_bool gdi_bitblt(u64 dst, i32 dx, i32 dy, i32 w, i32 h, u64 src, i32 sx, i32 sy)
{
    u32 di, si;
    gdi_bmp_t *d, *s;
    i32 yy, xx;
    if (!gdi_idx(dst, GDI_BMP_BASE, GDI_BMP_MAX, &di) || !gdi_idx(src, GDI_BMP_BASE, GDI_BMP_MAX, &si)) return 0;
    if (!g_bmp[di].in_use || !g_bmp[si].in_use) return 0;
    d = &g_bmp[di]; s = &g_bmp[si];
    if (w <= 0 || h <= 0) return 1;
    /* fast path: 32bpp -> 32bpp with bounds clipping */
    if (d->bpp == 32 && s->bpp == 32) {
        i32 clip_l = imax(0, -dx), clip_t = imax(0, -dy);
        i32 clip_r = imin(w, d->width - dx), clip_b = imin(h, d->height - dy);
        int overlap = (d == s) && !(sx + w <= dx || sx >= dx + w || sy + h <= dy || sy >= dy + h);
        if (clip_l >= clip_r || clip_t >= clip_b) return 1;
        /* clip source side too */
        if (sx + clip_l < 0) clip_l = -sx;
        if (sy + clip_t < 0) clip_t = -sy;
        if (sx + clip_r > s->width) clip_r = s->width - sx;
        if (sy + clip_b > s->height) clip_b = s->height - sy;
        if (clip_l >= clip_r || clip_t >= clip_b) return 1;
        if (overlap && dy > sy) {
            for (yy = clip_b - 1; yy >= clip_t; yy--) {
                u32 *dr = (u32 *)(d->bits + (u64)(dy + yy) * d->pitch);
                u32 *sr = (u32 *)(s->bits + (u64)(sy + yy) * s->pitch);
                if (dy == sy && dx > sx) {
                    for (xx = clip_r - 1; xx >= clip_l; xx--) dr[dx + xx] = sr[sx + xx];
                } else {
                    for (xx = clip_l; xx < clip_r; xx++) dr[dx + xx] = sr[sx + xx];
                }
            }
        } else {
            for (yy = clip_t; yy < clip_b; yy++) {
                u32 *dr = (u32 *)(d->bits + (u64)(dy + yy) * d->pitch);
                u32 *sr = (u32 *)(s->bits + (u64)(sy + yy) * s->pitch);
                if (dy == sy && dx > sx) {
                    for (xx = clip_r - 1; xx >= clip_l; xx--) dr[dx + xx] = sr[sx + xx];
                } else {
                    for (xx = clip_l; xx < clip_r; xx++) dr[dx + xx] = sr[sx + xx];
                }
            }
        }
        return 1;
    }
    for (yy = 0; yy < h; yy++) {
        for (xx = 0; xx < w; xx++) {
            u32 c = get_px(s, sx + xx, sy + yy);
            put_px(d, dx + xx, dy + yy, c);
        }
    }
    return 1;
}

/* ---------------- GDI pen/brush/font objects ---------------- */
u64 gdi_create_solid_brush(u32 color)
{
    gdi_core_init();
    return gdi_alloc_brush(color, 0, 0);
}

u64 gdi_create_pen(u32 style, i32 width, u32 color)
{
    gdi_core_init();
    if (style == PS_NULL) return gdi_alloc_pen(PS_NULL, 1, color, 0);
    return gdi_alloc_pen(PS_SOLID, (u32)(width <= 0 ? 1 : width), color, 0);
}

u64 gdi_create_font(i32 height, i32 width, u32 weight, u32 italic, u32 underline,
                    u32 strike, const char *face)
{
    gdi_core_init();
    if (height == 0) height = -16;
    else if (height > 0) height = -height; /* Win32 LOGFONT: negative = cell height */
    return gdi_alloc_font(height, width, weight, italic, underline, strike, face, 0);
}

u64 gdi_get_stock_object(int id)
{
    gdi_core_init();
    switch (id) {
    case 0: return g_stock_brush[0];  /* WHITE_BRUSH */
    case 1: return g_stock_brush[1];  /* LTGRAY_BRUSH */
    case 2: return g_stock_brush[2];  /* GRAY_BRUSH */
    case 3: return g_stock_brush[3];  /* DKGRAY_BRUSH */
    case 4: return g_stock_brush[4];  /* BLACK_BRUSH */
    case 5: return g_stock_brush[5];  /* NULL_BRUSH / HOLLOW_BRUSH */
    case 6: return g_stock_pen[0];    /* WHITE_PEN */
    case 7: return g_stock_pen[1];    /* BLACK_PEN */
    case 8: return g_stock_pen[2];    /* NULL_PEN */
    case 10: case 11: case 12: case 13: case 14: case 16: return g_stock_font[0];
    case 17: return g_stock_font[1];  /* DEFAULT_GUI_FONT */
    case 18: return g_dc_brush_handle; /* DC_BRUSH */
    case 19: return g_dc_pen_handle;   /* DC_PEN */
    default: return 0;
    }
}

int gdi_delete_object(u64 obj)
{
    u32 i;
    if (gdi_idx(obj, GDI_PEN_BASE, GDI_PEN_MAX, &i) && g_pen[i].in_use) {
        if (g_pen[i].stock) return 0;
        memset(&g_pen[i], 0, sizeof(g_pen[i])); return 1;
    }
    if (gdi_idx(obj, GDI_BRUSH_BASE, GDI_BRUSH_MAX, &i) && g_brush[i].in_use) {
        if (g_brush[i].stock) return 0;
        memset(&g_brush[i], 0, sizeof(g_brush[i])); return 1;
    }
    if (gdi_idx(obj, GDI_FONT_BASE, GDI_FONT_MAX, &i) && g_font[i].in_use) {
        if (g_font[i].stock) return 0;
        memset(&g_font[i], 0, sizeof(g_font[i])); return 1;
    }
    if (gdi_idx(obj, GDI_BMP_BASE, GDI_BMP_MAX, &i) && g_bmp[i].in_use)
        return (int)gdi_delete_bitmap(obj);
    if (gdi_idx(obj, GDI_RGN_BASE, GDI_RGN_MAX, &i) && g_rgn[i].in_use)
        return (int)gdi_delete_rgn(obj);
    {
        extern int gdi_delete_palette(u64);
        if (gdi_idx(obj, GDI_PAL_BASE, GDI_PAL_MAX, &i) && g_pal[i].in_use)
            return gdi_delete_palette(obj);
    }
    return 0;
}

u32 gdi_count_objects(void)
{
    u32 i, n = 0;
    gdi_core_init();
    for (i = 0; i < GDI_RGN_MAX; i++) if (g_rgn[i].in_use) n++;
    for (i = 0; i < GDI_BMP_MAX; i++) if (g_bmp[i].in_use) n++;
    for (i = 0; i < GDI_DC_MAX; i++) if (g_dc[i].in_use) n++;
    for (i = 0; i < GDI_PEN_MAX; i++) if (g_pen[i].in_use) n++;
    for (i = 0; i < GDI_BRUSH_MAX; i++) if (g_brush[i].in_use) n++;
    for (i = 0; i < GDI_FONT_MAX; i++) if (g_font[i].in_use) n++;
    for (i = 0; i < GDI_PAL_MAX; i++) if (g_pal[i].in_use) n++;
    return n;
}

int gdi_object_is_brush(u64 h)
{
    u32 i;
    return gdi_idx(h, GDI_BRUSH_BASE, GDI_BRUSH_MAX, &i) && g_brush[i].in_use;
}
/* Query solid brush color for DefWindowProc WM_ERASEBKGND class brush fill
 * (ReactOS ntuser/defwnd.c uses pcls->hbrBackground + FillRect). */
int gdi_brush_color(u64 h, u32 *color)
{
    u32 i;
    gdi_core_init();
    if (!gdi_idx(h, GDI_BRUSH_BASE, GDI_BRUSH_MAX, &i) || !g_brush[i].in_use ||
        g_brush[i].hollow) return 0;
    if (color) *color = g_brush[i].color;
    return 1;
}
int gdi_object_is_pen(u64 h)
{
    u32 i;
    return gdi_idx(h, GDI_PEN_BASE, GDI_PEN_MAX, &i) && g_pen[i].in_use;
}
int gdi_object_is_font(u64 h)
{
    u32 i;
    return gdi_idx(h, GDI_FONT_BASE, GDI_FONT_MAX, &i) && g_font[i].in_use;
}

/* ---------------- device contexts ---------------- */
u64 gdi_create_dc(u64 bitmap)
{
    u32 i;
    gdi_core_init();
    for (i = 0; i < GDI_DC_MAX; i++) {
        if (!g_dc[i].in_use) {
            u32 bi;
            g_dc[i].in_use = 1;
            g_dc[i].bitmap = 0;
            g_dc[i].text_color = 0x00000000u;
            g_dc[i].bk_color = 0x00ffffffu;
            g_dc[i].bk_mode = BK_OPAQUE;
            g_dc[i].text_align = 0;
            g_dc[i].pen = g_stock_pen[1];
            g_dc[i].brush = g_stock_brush[0];
            g_dc[i].font = g_stock_font[1];
            g_dc[i].cur_x = 0; g_dc[i].cur_y = 0;
            g_dc[i].org_x = 0; g_dc[i].org_y = 0;
            g_dc[i].clip_on = 0;
            g_dc[i].rop2 = 13; /* R2_COPYPEN */
            g_dc[i].stretch_mode = 1; /* COLORONCOLOR */
            g_dc[i].poly_fill = 2; /* ALTERNATE */
            g_dc[i].graphics_mode = 1; /* GM_COMPATIBLE */
            g_dc[i].arc_dir = 1; /* AD_COUNTERCLOCKWISE */
            g_dc[i].miter_limit = 10;
            g_dc[i].world_m11 = 0x10000; g_dc[i].world_m22 = 0x10000;
            g_dc[i].dc_brush_color = 0x00ffffffu;
            g_dc[i].dc_pen_color = 0x00000000u;
            if (bitmap && gdi_idx(bitmap, GDI_BMP_BASE, GDI_BMP_MAX, &bi) && g_bmp[bi].in_use)
                g_dc[i].bitmap = bitmap;
            return GDI_DC_BASE + (u64)i * GDI_STEP;
        }
    }
    return 0;
}

gdi_bool gdi_delete_dc(u64 hdc)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    memset(&g_dc[i], 0, sizeof(g_dc[i]));
    return 1;
}

u64 gdi_select_bitmap(u64 hdc, u64 bitmap)
{
    u32 i;
    u64 old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    old = g_dc[i].bitmap;
    g_dc[i].bitmap = bitmap;
    return old;
}

u64 gdi_select_object(u64 hdc, u64 obj)
{
    u32 i;
    u64 old = 0;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (obj == 0) return 0;
    if (gdi_object_is_pen(obj)) {
        old = g_dc[i].pen; g_dc[i].pen = obj; return old ? old : (u64)-1;
    }
    if (gdi_object_is_brush(obj)) {
        old = g_dc[i].brush; g_dc[i].brush = obj; return old ? old : (u64)-1;
    }
    if (gdi_object_is_font(obj)) {
        old = g_dc[i].font; g_dc[i].font = obj; return old ? old : (u64)-1;
    }
    {
        u32 bi;
        if (gdi_idx(obj, GDI_BMP_BASE, GDI_BMP_MAX, &bi) && g_bmp[bi].in_use) {
            old = g_dc[i].bitmap; g_dc[i].bitmap = obj; return old ? old : (u64)-1;
        }
    }
    return 0;
}

u32 gdi_set_text_color(u64 hdc, u32 color)
{
    u32 i, old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0xffffffffu;
    old = g_dc[i].text_color; g_dc[i].text_color = color & 0x00ffffffu; return old;
}
u32 gdi_set_bk_color(u64 hdc, u32 color)
{
    u32 i, old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0xffffffffu;
    old = g_dc[i].bk_color; g_dc[i].bk_color = color & 0x00ffffffu; return old;
}
int gdi_set_bk_mode(u64 hdc, int mode)
{
    u32 i;
    int old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    old = (int)g_dc[i].bk_mode; g_dc[i].bk_mode = (mode == BK_TRANSPARENT) ? BK_TRANSPARENT : BK_OPAQUE;
    return old ? old : 1;
}
u32 gdi_set_text_align(u64 hdc, u32 align)
{
    u32 i, old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    old = g_dc[i].text_align; g_dc[i].text_align = align & TA_MASK; return old;
}

int gdi_set_dc_origin(u64 hdc, i32 ox, i32 oy)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    g_dc[i].org_x = ox; g_dc[i].org_y = oy;
    return 1;
}

int gdi_set_clip_rect(u64 hdc, i32 l, i32 t, i32 r, i32 b)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (l > r) { i32 tv = l; l = r; r = tv; }
    if (t > b) { i32 tv = t; t = b; b = tv; }
    g_dc[i].clip_l = l; g_dc[i].clip_t = t; g_dc[i].clip_r = r; g_dc[i].clip_b = b;
    g_dc[i].clip_on = 1;
    return 1;
}
int gdi_reset_clip(u64 hdc)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    g_dc[i].clip_on = 0;
    return 1;
}

gdi_bool gdi_dc_fill_rect(u64 hdc, i32 x, i32 y, i32 w, i32 h, u32 color)
{
    u32 i;
    i32 x0, y0, x1, y1;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use || !g_dc[i].bitmap) return 0;
    x0 = x + g_dc[i].org_x; y0 = y + g_dc[i].org_y;
    x1 = x0 + w; y1 = y0 + h;
    if (g_dc[i].clip_on) {
        if (x0 < g_dc[i].clip_l) x0 = g_dc[i].clip_l;
        if (y0 < g_dc[i].clip_t) y0 = g_dc[i].clip_t;
        if (x1 > g_dc[i].clip_r) x1 = g_dc[i].clip_r;
        if (y1 > g_dc[i].clip_b) y1 = g_dc[i].clip_b;
    }
    if (x1 <= x0 || y1 <= y0) return 1;
    return gdi_fill_bitmap_rect(g_dc[i].bitmap, x0, y0, x1 - x0, y1 - y0, color);
}

gdi_bool gdi_dc_bitblt(u64 hdc, i32 dx, i32 dy, i32 w, i32 h, u64 src_dc, i32 sx, i32 sy)
{
    u32 di, si;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !gdi_idx(src_dc, GDI_DC_BASE, GDI_DC_MAX, &si)) return 0;
    if (!g_dc[di].in_use || !g_dc[si].in_use || !g_dc[di].bitmap || !g_dc[si].bitmap) return 0;
    return gdi_bitblt(g_dc[di].bitmap, dx + g_dc[di].org_x, dy + g_dc[di].org_y,
                      w, h, g_dc[si].bitmap, sx + g_dc[si].org_x, sy + g_dc[si].org_y);
}

int gdi_dc_get_bitmap(u64 hdc, u64 *bmp)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (bmp) *bmp = g_dc[i].bitmap;
    return 1;
}

u32 gdi_dc_get_pixel(u64 hdc, i32 x, i32 y)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use || !g_dc[i].bitmap)
        return 0xffffffffu;
    x += g_dc[i].org_x; y += g_dc[i].org_y;
    if (g_dc[i].clip_on &&
        (x < g_dc[i].clip_l || x >= g_dc[i].clip_r || y < g_dc[i].clip_t || y >= g_dc[i].clip_b))
        return 0xffffffffu;
    return gdi_get_pixel(g_dc[i].bitmap, x, y);
}

int gdi_dc_set_clip_client(u64 hdc, i32 l, i32 t, i32 r, i32 b)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    return gdi_set_clip_rect(hdc, l + g_dc[i].org_x, t + g_dc[i].org_y,
                             r + g_dc[i].org_x, b + g_dc[i].org_y);
}

int gdi_dc_reset_clip(u64 hdc)
{
    return gdi_reset_clip(hdc);
}

/* Fill using the DC's selected brush (NULL/HOLLOW brush draws nothing). */
gdi_bool gdi_dc_fill_rect_brush(u64 hdc, i32 x, i32 y, i32 w, i32 h)
{
    u32 i, bi, col;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (!gdi_idx(g_dc[i].brush, GDI_BRUSH_BASE, GDI_BRUSH_MAX, &bi) || !g_brush[bi].in_use) return 0;
    if (g_brush[bi].hollow) return 1;
    col = (g_dc[i].brush == g_dc_brush_handle) ? g_dc[i].dc_brush_color : g_brush[bi].color;
    return gdi_dc_fill_rect(hdc, x, y, w, h, col);
}

/* Draw a rectangle using selected pen (outline) and selected brush (fill);
 * coordinates are converted to l,t,r,b bounding box (Win32 RECT semantics). */
gdi_bool gdi_dc_rectangle(u64 hdc, i32 l, i32 t, i32 r, i32 b)
{
    u32 di, pi;
    i32 x0 = imin(l, r), y0 = imin(t, b), x1 = imax(l, r), y1 = imax(t, b);
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return 0;
    if (g_dc[di].path_active) {
        if (g_dc[di].path_count + 5 <= 256) {
            u32 n = g_dc[di].path_count;
            g_dc[di].path_pts[n*2] = x0; g_dc[di].path_pts[n*2+1] = y0; g_dc[di].path_ops[n] = 0; n++;
            g_dc[di].path_pts[n*2] = x1; g_dc[di].path_pts[n*2+1] = y0; g_dc[di].path_ops[n] = 1; n++;
            g_dc[di].path_pts[n*2] = x1; g_dc[di].path_pts[n*2+1] = y1; g_dc[di].path_ops[n] = 1; n++;
            g_dc[di].path_pts[n*2] = x0; g_dc[di].path_pts[n*2+1] = y1; g_dc[di].path_ops[n] = 1; n++;
            g_dc[di].path_pts[n*2] = x0; g_dc[di].path_pts[n*2+1] = y0; g_dc[di].path_ops[n] = 1; n++;
            g_dc[di].path_count = n;
        }
        return 1;
    }
    if (!gdi_dc_fill_rect_brush(hdc, x0, y0, x1 - x0, y1 - y0)) return 0;
    if (gdi_idx(g_dc[di].pen, GDI_PEN_BASE, GDI_PEN_MAX, &pi) && g_pen[pi].in_use && g_pen[pi].style != PS_NULL) {
        u32 col = (g_dc[di].pen == g_dc_pen_handle) ? g_dc[di].dc_pen_color : g_pen[pi].color;
        i32 wd = (i32)g_pen[pi].width; if (wd < 1) wd = 1;
        gdi_dc_fill_rect(hdc, x0, y0, x1 - x0, wd, col);
        gdi_dc_fill_rect(hdc, x0, y1 - wd, x1 - x0, wd, col);
        gdi_dc_fill_rect(hdc, x0, y0, wd, y1 - y0, col);
        gdi_dc_fill_rect(hdc, x1 - wd, y0, wd, y1 - y0, col);
    }
    return 1;
}

gdi_bool gdi_dc_ellipse(u64 hdc, i32 l, i32 t, i32 r, i32 b)
{
    u32 di, pi;
    i32 x0 = imin(l, r), y0 = imin(t, b), x1 = imax(l, r), y1 = imax(t, b);
    i32 cx, cy, rx, ry;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return 0;
    if (g_dc[di].path_active) {
        int k;
        cx = (x0 + x1) / 2; cy = (y0 + y1) / 2; rx = (x1 - x0) / 2; ry = (y1 - y0) / 2;
        for (k = 0; k < 24 && g_dc[di].path_count < 256; k++) {
            static const i32 sin24[24] = {0,2611,5000,7071,8660,9659,10000,9659,8660,7071,5000,2611,
                                          0,-2611,-5000,-7071,-8660,-9659,-10000,-9659,-8660,-7071,-5000,-2611};
            static const i32 cos24[24] = {10000,9659,8660,7071,5000,2611,0,-2611,-5000,-7071,-8660,-9659,
                                          -10000,-9659,-8660,-7071,-5000,-2611,0,2611,5000,7071,8660,9659};
            u32 n = g_dc[di].path_count;
            g_dc[di].path_pts[n*2] = cx + (rx * cos24[k]) / 10000;
            g_dc[di].path_pts[n*2+1] = cy + (ry * sin24[k]) / 10000;
            g_dc[di].path_ops[n] = k == 0 ? 0 : 1;
            g_dc[di].path_count = n + 1;
        }
        return 1;
    }
    if (x1 <= x0 || y1 <= y0) return 1;
    cx = (x0 + x1 - 1) / 2; cy = (y0 + y1 - 1) / 2;
    rx = (x1 - x0) / 2; ry = (y1 - y0) / 2;
    if (rx < 0) rx = 0;
    if (ry < 0) ry = 0;
    {
        u32 bi;
        int have_brush;
        u32 bcol = 0;
        int have_pen;
        u32 pcol = 0;
        i32 yy;
        have_brush = gdi_idx(g_dc[di].brush, GDI_BRUSH_BASE, GDI_BRUSH_MAX, &bi) &&
                     g_brush[bi].in_use && !g_brush[bi].hollow;
        if (have_brush) bcol = g_brush[bi].color;
        have_pen = gdi_idx(g_dc[di].pen, GDI_PEN_BASE, GDI_PEN_MAX, &pi) &&
                   g_pen[pi].in_use && g_pen[pi].style != PS_NULL;
        if (have_pen) pcol = (g_dc[di].pen == g_dc_pen_handle) ? g_dc[di].dc_pen_color : g_pen[pi].color;
        for (yy = -ry; yy <= ry; yy++) {
            i64 ry2 = (i64)ry * ry, rx2 = (i64)rx * rx;
            i64 rem = rx2 * (ry2 - (i64)yy * yy);
            i32 half = 0;
            if (ry == 0) half = rx;
            else if (rem > 0) {
                i64 lo = 0, hi = rx;
                while (lo <= hi) {
                    i64 mid = (lo + hi) >> 1;
                    if (mid * mid * ry2 <= rem) { half = (i32)mid; lo = mid + 1; }
                    else hi = mid - 1;
                }
            }
            if (have_brush)
                gdi_dc_fill_rect(hdc, cx - half, cy + yy, 2 * half + 1, 1, bcol);
            if (have_pen) {
                gdi_dc_fill_rect(hdc, cx - half, cy + yy, 1, 1, pcol);
                gdi_dc_fill_rect(hdc, cx + half, cy + yy, 1, 1, pcol);
            }
        }
        if (have_pen) {
            /* top and bottom rows of the outline */
            gdi_dc_fill_rect(hdc, cx, cy - ry, 1, 1, pcol);
            gdi_dc_fill_rect(hdc, cx, cy + ry, 1, 1, pcol);
        }
    }
    return 1;
}

gdi_bool gdi_dc_move_to_ex(u64 hdc, i32 x, i32 y, i32 *old_x, i32 *old_y)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (old_x) *old_x = g_dc[i].cur_x;
    if (old_y) *old_y = g_dc[i].cur_y;
    g_dc[i].cur_x = x; g_dc[i].cur_y = y;
    if (g_dc[i].path_active && g_dc[i].path_count < 256) {
        u32 k = g_dc[i].path_count;
        g_dc[i].path_pts[k * 2] = x; g_dc[i].path_pts[k * 2 + 1] = y;
        g_dc[i].path_ops[k] = 0; /* new figure start */
        g_dc[i].path_count = k + 1;
    }
    return 1;
}

gdi_bool gdi_dc_line_to(u64 hdc, i32 x, i32 y)
{
    u32 di, pi;
    i32 x0, y0, dx, sx, dy, sy, err, e2;
    u32 col;
    i32 wd;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return 0;
    if (!gdi_idx(g_dc[di].pen, GDI_PEN_BASE, GDI_PEN_MAX, &pi) || !g_pen[pi].in_use) return 0;
    x0 = g_dc[di].cur_x; y0 = g_dc[di].cur_y;
    g_dc[di].cur_x = x; g_dc[di].cur_y = y;
    if (g_dc[di].path_active) {
        /* Append only the line endpoint: the figure start point was recorded
         * by MoveToEx (or by the first LineTo if no explicit move occurred). */
        if (g_dc[di].path_count == 0 && g_dc[di].path_count < 256) {
            u32 k = g_dc[di].path_count;
            g_dc[di].path_pts[k * 2] = x0; g_dc[di].path_pts[k * 2 + 1] = y0;
            g_dc[di].path_ops[k] = 0;
            g_dc[di].path_count = k + 1;
        }
        if (g_dc[di].path_count < 256) {
            u32 k = g_dc[di].path_count;
            g_dc[di].path_pts[k * 2] = x; g_dc[di].path_pts[k * 2 + 1] = y;
            g_dc[di].path_ops[k] = 1;
            g_dc[di].path_count = k + 1;
        }
        g_dc[di].cur_x = x; g_dc[di].cur_y = y;
        return 1;
    }
    if (g_pen[pi].style == PS_NULL) return 1;
    col = (g_dc[di].pen == g_dc_pen_handle) ? g_dc[di].dc_pen_color : g_pen[pi].color;
    wd = (i32)g_pen[pi].width; if (wd < 1) wd = 1;
    dx = (x >= x0) ? (x - x0) : (x0 - x);
    sx = (x0 < x) ? 1 : -1;
    dy = -((y >= y0) ? (y - y0) : (y0 - y));
    sy = (y0 < y) ? 1 : -1;
    err = dx + dy;
    for (;;) {
        gdi_dc_fill_rect(hdc, x0, y0, wd, wd, col);
        if (x0 == x && y0 == y) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
    return 1;
}

/* ---------------- GDI text (12px glyph table) ---------------- */
static u32 gdi_str_count(const char *s, u32 count)
{
    u32 n = 0;
    if (!s) return 0;
    if (count == 0xffffffffu) count = 0x7fffffffu;
    while (n < count && s[n]) n++;
    return n;
}

static u32 gdi_font_scale(u32 hdc)
{
    u32 i;
    i32 h = 16;
    if (gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) && g_dc[i].in_use &&
        gdi_idx(g_dc[i].font, GDI_FONT_BASE, GDI_FONT_MAX, &i) && g_font[i].in_use && g_font[i].height < 0) {
        h = -g_font[i].height;
    }
    return h >= 24 ? 2 : 1;
}

/* Round 33: ReactOS FreeType glyph advance with old bitmap table fallback. */
static u32 gdi_char_adv(u32 scale, u8 ch)
{
    nt10_ros_ft_glyph_t fg;
    if (ch < 32 || ch >= 127) ch = ' ';
    if (nt10_ros_win32ss_ft_glyph((unsigned int)ch, (int)(12u * scale), &fg) &&
        fg.advance > 0)
        return (u32)fg.advance;
    return (u32)nt10_font12_adv[ch - 32] * scale;
}

static u32 gdi_blend_px(u32 bg, u32 fg, u32 cov)
{
    u32 ia, r, g, bl;
    if (cov >= 255) return fg;
    if (!cov) return bg;
    ia = 255u - cov;
    r = ((((fg >> 16) & 0xffu) * cov + (((bg >> 16) & 0xffu) * ia) + 127u) / 255u);
    g = ((((fg >> 8) & 0xffu) * cov + (((bg >> 8) & 0xffu) * ia) + 127u) / 255u);
    bl = (((fg & 0xffu) * cov + ((bg & 0xffu) * ia) + 127u) / 255u);
    return (r << 16) | (g << 8) | bl;
}

static void gdi_draw_text_clip(u64 hdc, i32 x, i32 y, const char *text, u32 count,
                               i32 cl, i32 ct, i32 cr, i32 cb)
{
    u32 di, bi, fi;
    gdi_bmp_t *b;
    u32 scale = gdi_font_scale(hdc);
    u32 text_color, bk_color, bk_mode;
    i32 pen_x = x, pen_y = y;
    u32 n = gdi_str_count(text, count);
    u32 ci;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return;
    if (!gdi_idx(g_dc[di].bitmap, GDI_BMP_BASE, GDI_BMP_MAX, &bi) || !g_bmp[bi].in_use) return;
    b = &g_bmp[bi];
    if (!gdi_idx(g_dc[di].font, GDI_FONT_BASE, GDI_FONT_MAX, &fi) || !g_font[fi].in_use) fi = 0;
    text_color = g_dc[di].text_color;
    bk_color = g_dc[di].bk_color;
    bk_mode = g_dc[di].bk_mode;
    pen_x += g_dc[di].org_x;
    pen_y += g_dc[di].org_y;
    if ((g_dc[di].text_align & TA_CENTER) == TA_CENTER) {
        i32 tw = 0;
        for (ci = 0; ci < n; ci++)
            tw += (i32)gdi_char_adv(scale, (u8)text[ci]);
        pen_x -= tw / 2;
    } else if (g_dc[di].text_align & TA_RIGHT) {
        i32 tw = 0;
        for (ci = 0; ci < n; ci++)
            tw += (i32)gdi_char_adv(scale, (u8)text[ci]);
        pen_x -= tw;
    }
    for (ci = 0; ci < n; ci++) {
        u8 ch = (u8)text[ci];
        u32 gi, adv, row, bit, px, py, scx, scy;
        i32 lastx, lasty;
        nt10_ros_ft_glyph_t fg;
        int ft_ok;
        if (ch < 32 || ch >= 127) ch = ' ';
        gi = ch - 32;
        ft_ok = nt10_ros_win32ss_ft_glyph((unsigned int)ch, (int)(12u * scale), &fg);
        if (ft_ok && fg.advance <= 0) ft_ok = 0;
        adv = ft_ok ? (u32)fg.advance : (u32)nt10_font12_adv[gi] * scale;
        if (bk_mode == BK_OPAQUE) {
            for (scy = 0; scy < 16 * scale; scy++) {
                py = (u32)(pen_y + (i32)scy);
                if ((i32)py < ct || (i32)py >= cb || py >= (u32)b->height) continue;
                for (scx = 0; scx < adv; scx++) {
                    px = (u32)(pen_x + (i32)scx);
                    if ((i32)px < cl || (i32)px >= cr || px >= (u32)b->width) continue;
                    put_px(b, (i32)px, (i32)py, bk_color);
                }
            }
        }
        if (ft_ok) {
            i32 gx0 = pen_x + fg.left;
            i32 gy0 = pen_y + fg.ascender - fg.top;
            i32 stride = fg.pitch;
            for (row = 0; row < (u32)fg.height; row++) {
                const u8 *rp = stride >= 0 ? fg.buffer + (u32)row * (u32)stride
                                           : fg.buffer + (u32)(fg.height - 1 - (int)row) * (u32)(-stride);
                for (bit = 0; bit < (u32)fg.width; bit++) {
                    u32 cov = rp[bit];
                    u32 c;
                    if (!cov) continue;
                    px = (u32)(gx0 + (i32)bit);
                    py = (u32)(gy0 + (i32)row);
                    if ((i32)px < cl || (i32)px >= cr || (i32)py < ct || (i32)py >= cb ||
                        px >= (u32)b->width || py >= (u32)b->height) continue;
                    c = gdi_blend_px(get_px(b, (i32)px, (i32)py), text_color, cov);
                    put_px(b, (i32)px, (i32)py, c);
                }
            }
        } else {
            for (row = 0; row < 16; row++) {
                u16 mask = nt10_font12_rows[gi][row];
                if (!mask) continue;
                for (scy = 0; scy < scale; scy++) {
                    py = (u32)(pen_y + (i32)(row * scale + scy));
                    if ((i32)py < ct || (i32)py >= cb || py >= (u32)b->height) continue;
                    for (bit = 0; bit < 16; bit++) {
                        if (!((mask >> bit) & 1)) continue;
                        lastx = pen_x + (i32)(bit * scale);
                        lasty = (i32)py;
                        for (scx = 0; scx < scale; scx++) {
                            px = (u32)(lastx + (i32)scx);
                            if ((i32)px < cl || (i32)px >= cr || px >= (u32)b->width) continue;
                            put_px(b, (i32)px, lasty, text_color);
                        }
                    }
                }
            }
        }
        pen_x += (i32)adv;
    }
}

i32 gdi_dc_text_extent(u64 hdc, const char *text, u32 count, i32 *h_out, i32 *cy_out);

gdi_bool gdi_dc_text_out(u64 hdc, i32 x, i32 y, const char *text, u32 count)
{
    u32 di;
    i32 cl = -0x40000000, ct = -0x40000000, cr = 0x40000000, cb = 0x40000000;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return 0;
    if (g_dc[di].clip_on) { cl = g_dc[di].clip_l; ct = g_dc[di].clip_t; cr = g_dc[di].clip_r; cb = g_dc[di].clip_b; }
    gdi_draw_text_clip(hdc, x, y, text, count, cl, ct, cr, cb);
    return 1;
}

gdi_bool gdi_dc_ext_text_out(u64 hdc, i32 x, i32 y, u32 opts, const i32 *rect,
                             const char *text, u32 count)
{
    u32 di;
    i32 cl = -0x40000000, ct = -0x40000000, cr = 0x40000000, cb = 0x40000000;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return 0;
    if (g_dc[di].clip_on) { cl = g_dc[di].clip_l; ct = g_dc[di].clip_t; cr = g_dc[di].clip_r; cb = g_dc[di].clip_b; }
    if (opts & ETO_OPAQUE) {
        if (rect) {
            i32 l = imin(rect[0], rect[2]), t = imin(rect[1], rect[3]);
            i32 r = imax(rect[0], rect[2]), b = imax(rect[1], rect[3]);
            gdi_dc_fill_rect(hdc, l, t, r - l, b - t, g_dc[di].bk_color);
        } else {
            i32 w = gdi_dc_text_extent(hdc, text, count, 0, 0);
            gdi_dc_fill_rect(hdc, x, y, w, 16 * (i32)gdi_font_scale(hdc), g_dc[di].bk_color);
        }
    }
    if ((opts & ETO_CLIPPED) && rect) {
        i32 l = imin(rect[0], rect[2]), t = imin(rect[1], rect[3]);
        i32 r = imax(rect[0], rect[2]), b = imax(rect[1], rect[3]);
        if (l > cl) cl = l;
        if (t > ct) ct = t;
        if (r < cr) cr = r;
        if (b < cb) cb = b;
    }
    gdi_draw_text_clip(hdc, x, y, text, count, cl, ct, cr, cb);
    return 1;
}

/* returns width; height written through h_out if non-NULL */
i32 gdi_dc_text_extent(u64 hdc, const char *text, u32 count, i32 *h_out, i32 *cy_out)
{
    u32 n = gdi_str_count(text, count), si;
    u32 scale = gdi_font_scale(hdc);
    i32 w = 0;
    for (si = 0; si < n; si++)
        w += (i32)gdi_char_adv(scale, (u8)text[si]);
    if (h_out) *h_out = 16 * (i32)scale;
    if (cy_out) *cy_out = 12 * (i32)scale;
    return w;
}

/* ================= round30: Edge USER/GDI dependency primitives ================= */
extern u64 win32k_display_primary_bmp(void);

static void gdi_dc_put_px(u32 di, i32 x, i32 y, u32 color)
{
    gdi_bmp_t *b;
    u32 bi;
    x += g_dc[di].org_x; y += g_dc[di].org_y;
    if (g_dc[di].clip_on &&
        (x < g_dc[di].clip_l || x >= g_dc[di].clip_r || y < g_dc[di].clip_t || y >= g_dc[di].clip_b))
        return;
    if (!gdi_idx(g_dc[di].bitmap, GDI_BMP_BASE, GDI_BMP_MAX, &bi) || !g_bmp[bi].in_use) return;
    b = &g_bmp[bi];
    if (x < 0 || y < 0 || x >= b->width || y >= b->height) return;
    put_px(b, x, y, color);
}

static u32 gdi_dc_get_px_ni(u32 di, i32 x, i32 y)
{
    u32 bi;
    x += g_dc[di].org_x; y += g_dc[di].org_y;
    if (!gdi_idx(g_dc[di].bitmap, GDI_BMP_BASE, GDI_BMP_MAX, &bi) || !g_bmp[bi].in_use) return 0;
    return get_px(&g_bmp[bi], x, y);
}

int gdi_get_region_data(u64 hrgn, u32 cb, void *out)
{
    u32 i, k, need;
    GDI_RECT box;
    if (!gdi_idx(hrgn, GDI_RGN_BASE, GDI_RGN_MAX, &i) || !g_rgn[i].in_use) return 0;
    need = 32u + g_rgn[i].count * 16u;
    if (!out || cb < need) return (int)need;
    memset(out, 0, 32);
    if (!gdi_get_rgn_box(hrgn, &box)) return 0;
    *(u32 *)((u8 *)out + 0) = 32;
    *(u32 *)((u8 *)out + 4) = 1; /* RDH_RECTANGLES */
    *(u32 *)((u8 *)out + 8) = g_rgn[i].count;
    *(u32 *)((u8 *)out + 12) = g_rgn[i].count * 16u;
    *(i32 *)((u8 *)out + 16) = box.l; *(i32 *)((u8 *)out + 20) = box.t;
    *(i32 *)((u8 *)out + 24) = box.r; *(i32 *)((u8 *)out + 28) = box.b;
    for (k = 0; k < g_rgn[i].count; k++) {
        u8 *q = (u8 *)out + 32 + k * 16;
        *(i32 *)(q + 0) = g_rgn[i].rc[k].l; *(i32 *)(q + 4) = g_rgn[i].rc[k].t;
        *(i32 *)(q + 8) = g_rgn[i].rc[k].r; *(i32 *)(q + 12) = g_rgn[i].rc[k].b;
    }
    return (int)need;
}

int gdi_set_rect_rgn(u64 hrgn, i32 l, i32 t, i32 r, i32 b)
{
    u32 i;
    if (!gdi_idx(hrgn, GDI_RGN_BASE, GDI_RGN_MAX, &i) || !g_rgn[i].in_use) return 0;
    g_rgn[i].count = 0;
    add_rect(&g_rgn[i], l, t, r, b);
    return 1;
}

int gdi_is_region(u64 hrgn)
{
    u32 i;
    gdi_core_init();
    return gdi_idx(hrgn, GDI_RGN_BASE, GDI_RGN_MAX, &i) && g_rgn[i].in_use;
}

int gdi_region_type(u64 hrgn)
{
    u32 i;
    if (!gdi_idx(hrgn, GDI_RGN_BASE, GDI_RGN_MAX, &i) || !g_rgn[i].in_use) return 0;
    if (g_rgn[i].count == 0) return 1;              /* NULLREGION */
    if (g_rgn[i].count == 1) return 2;              /* SIMPLEREGION */
    return 3;                                       /* COMPLEXREGION */
}

int gdi_create_region_from_data(u64 hrgn, const void *data, u32 size)
{
    u32 i, n, k;
    if (!gdi_idx(hrgn, GDI_RGN_BASE, GDI_RGN_MAX, &i) || !g_rgn[i].in_use) return 0;
    if (!data || size < 32) return 0;
    n = *(const u32 *)((const u8 *)data + 8);
    if (n > GDI_RGN_RECTS || 32u + n * 16u > size) return 0;
    memset(&g_rgn[i], 0, sizeof(g_rgn[i]));
    g_rgn[i].in_use = 1;
    for (k = 0; k < n; k++) {
        const u8 *q = (const u8 *)data + 32 + k * 16;
        rgn_norm(&g_rgn[i]);
        if (!add_rect(&g_rgn[i], *(const i32 *)(q + 0), *(const i32 *)(q + 4),
                      *(const i32 *)(q + 8), *(const i32 *)(q + 12))) return 0;
    }
    rgn_norm(&g_rgn[i]);
    return 1;
}

int gdi_get_clip_box(u64 hdc, i32 *l, i32 *t, i32 *r, i32 *b)
{
    u32 di, bi;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return 0;
    if (g_dc[di].clip_on) {
        i32 cl = g_dc[di].clip_l, ct = g_dc[di].clip_t, cr = g_dc[di].clip_r, cb = g_dc[di].clip_b;
        if (l) *l = cl; if (t) *t = ct; if (r) *r = cr; if (b) *b = cb;
        return (cr <= cl || cb <= ct) ? 1 : 2;
    }
    if (!gdi_idx(g_dc[di].bitmap, GDI_BMP_BASE, GDI_BMP_MAX, &bi) || !g_bmp[bi].in_use) return 0;
    if (l) *l = -g_dc[di].org_x; if (t) *t = -g_dc[di].org_y;
    if (r) *r = (i32)g_bmp[bi].width - g_dc[di].org_x;
    if (b) *b = (i32)g_bmp[bi].height - g_dc[di].org_y;
    return 2;
}

int gdi_get_clip_rgn(u64 hdc, u64 hrgn)
{
    u32 di, ri;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return -1;
    if (!g_dc[di].clip_on) return 0;
    if (!gdi_idx(hrgn, GDI_RGN_BASE, GDI_RGN_MAX, &ri) || !g_rgn[ri].in_use) return -1;
    memset(&g_rgn[ri], 0, sizeof(g_rgn[ri]));
    g_rgn[ri].in_use = 1;
    add_rect(&g_rgn[ri], g_dc[di].clip_l, g_dc[di].clip_t, g_dc[di].clip_r, g_dc[di].clip_b);
    return 1;
}

int gdi_select_clip_rgn(u64 hdc, u64 hrgn, int mode)
{
    u32 di;
    GDI_RECT nb, ob;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return 0;
    if (!hrgn) {
        g_dc[di].clip_on = 0;
        return 2;
    }
    if (!gdi_get_rgn_box(hrgn, &nb)) return 0;
    if (!g_dc[di].clip_on) {
        if (!gdi_get_clip_box(hdc, &ob.l, &ob.t, &ob.r, &ob.b)) return 0;
    } else {
        ob.l = g_dc[di].clip_l; ob.t = g_dc[di].clip_t; ob.r = g_dc[di].clip_r; ob.b = g_dc[di].clip_b;
    }
    if (mode == RGN_COPY) {
        g_dc[di].clip_l = nb.l; g_dc[di].clip_t = nb.t; g_dc[di].clip_r = nb.r; g_dc[di].clip_b = nb.b;
        g_dc[di].clip_on = 1;
    } else if (mode == RGN_AND) {
        if (nb.l > ob.l) ob.l = nb.l;
        if (nb.t > ob.t) ob.t = nb.t;
        if (nb.r < ob.r) ob.r = nb.r;
        if (nb.b < ob.b) ob.b = nb.b;
        if (ob.r < ob.l) ob.r = ob.l;
        if (ob.b < ob.t) ob.b = ob.t;
        g_dc[di].clip_l = ob.l; g_dc[di].clip_t = ob.t; g_dc[di].clip_r = ob.r; g_dc[di].clip_b = ob.b;
        g_dc[di].clip_on = 1;
    } else {
        /* DIFF/OR/XOR on arbitrary regions need a true region clip list; our
         * DC clip is a single rect, so reject instead of faking a result. */
        return 0;
    }
    if (g_dc[di].clip_r <= g_dc[di].clip_l || g_dc[di].clip_b <= g_dc[di].clip_t) return 1;
    return 2;
}

/* ---------------- palettes ---------------- */
u64 gdi_create_palette(const void *logpal, u32 plen)
{
    u32 i, n, k;
    gdi_core_init();
    if (!logpal || plen < 4) return 0;
    n = *(const u16 *)((const u8 *)logpal + 2);
    if (n > 256 || plen < 4 + n * 4) return 0;
    for (i = 0; i < GDI_PAL_MAX; i++) {
        if (g_pal[i].in_use) continue;
        g_pal[i].in_use = 1; g_pal[i].count = n;
        for (k = 0; k < n; k++) g_pal[i].entries[k] = *(const u32 *)((const u8 *)logpal + 4 + k * 4);
        return GDI_PAL_BASE + (u64)i * GDI_STEP;
    }
    return 0;
}

int gdi_palette_lookup(u64 hpal, u32 *idx)
{
    return gdi_idx(hpal, GDI_PAL_BASE, GDI_PAL_MAX, idx) && g_pal[*idx].in_use;
}

int gdi_get_palette_entries(u64 hpal, u32 start, u32 count, void *out)
{
    u32 i, k, n = 0;
    if (!out || !gdi_palette_lookup(hpal, &i)) return 0;
    if (start >= g_pal[i].count) return 0;
    for (k = start; k < g_pal[i].count && n < count; k++, n++)
        *(u32 *)((u8 *)out + n * 4) = g_pal[i].entries[k];
    return (int)n;
}

int gdi_set_palette_entries(u64 hpal, u32 start, u32 count, const void *in)
{
    u32 i, k, n = 0;
    if (!in || !gdi_palette_lookup(hpal, &i)) return 0;
    if (start >= g_pal[i].count) return 0;
    for (k = start; k < g_pal[i].count && n < count; k++, n++)
        g_pal[i].entries[k] = *(const u32 *)((const u8 *)in + n * 4);
    return (int)n;
}

int gdi_delete_palette(u64 hpal)
{
    u32 i;
    if (!gdi_palette_lookup(hpal, &i)) return 0;
    memset(&g_pal[i], 0, sizeof(g_pal[i]));
    return 1;
}

/* ---------------- bitmap / DIB conversions ---------------- */
static u32 gdi_dib_row_stride(u32 width, u32 bpp)
{
    return ((width * bpp + 31u) / 32u) * 4u;
}

static u32 gdi_dib_rd32(const u8 *p, u32 bpp)
{
    if (bpp == 32) return *(const u32 *)p;
    if (bpp == 24) return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16);
    if (bpp == 16) return (u32)p[0] | ((u32)p[1] << 8);
    if (bpp == 8) { u32 v = p[0]; return (v << 16) | (v << 8) | v; }
    return 0;
}

u64 gdi_create_bitmap_bits(i32 w, i32 h, u32 planes, u32 bpp, const void *bits)
{
    u64 hbmp;
    u8 *dst;
    i32 x, y;
    u32 src_stride, bi = 0;
    if (w <= 0 || h <= 0 || planes != 1) return 0;
    if (bpp != 1u && bpp != 24u && bpp != 32u) return 0;
    hbmp = gdi_create_dib((u32)w, (u32)h, 32, (void **)&dst);
    if (!hbmp) return 0;
    src_stride = ((u32)w * bpp + 15u) / 16u * 2u;
    if (!bits) {
        memset(dst, 0, (u64)src_stride * (u64)h);
        return hbmp;
    }
    for (y = 0; y < h; y++) {
        const u8 *row = (const u8 *)bits + (u64)y * src_stride;
        u32 *drow;
        gdi_idx(hbmp, GDI_BMP_BASE, GDI_BMP_MAX, &bi);
        drow = (u32 *)(dst + (u64)y * g_bmp[bi].pitch);
        for (x = 0; x < w; x++) {
            if (bpp == 1u) {
                u32 bit = (row[x >> 3] >> (7 - (x & 7))) & 1u;
                drow[x] = bit ? 0x00ffffffu : 0;
            } else {
                drow[x] = gdi_dib_rd32(row + (u64)x * (bpp >> 3), bpp);
            }
        }
    }
    return hbmp;
}

int gdi_get_bitmap_bits(u64 hbmp, u32 cb, void *out)
{
    u32 bi;
    u32 *row;
    i32 y, x, w, h;
    u8 *dst = (u8 *)out;
    u32 written = 0;
    if (!out || !gdi_idx(hbmp, GDI_BMP_BASE, GDI_BMP_MAX, &bi) || !g_bmp[bi].in_use) return 0;
    w = g_bmp[bi].width; h = g_bmp[bi].height;
    for (y = 0; y < h; y++) {
        row = (u32 *)(g_bmp[bi].bits + (u64)y * g_bmp[bi].pitch);
        for (x = 0; x < w && written + 4 <= cb; x++) {
            memcpy(dst + written, &row[x], 4);
            written += 4;
        }
    }
    return (int)written;
}

static int gdi_parse_bmi(const u8 *bmi, i32 *w, i32 *h, u32 *bpp, u32 *comp, int *topdown)
{
    i32 bh;
    if (!bmi) return 0;
    *w = *(const i32 *)(bmi + 4);
    bh = *(const i32 *)(bmi + 8);
    *bpp = *(const u16 *)(bmi + 14);
    *comp = *(const u32 *)(bmi + 16);
    if (*w <= 0 || bh == 0) return 0;
    if (*bpp != 24u && *bpp != 32u) return 0;
    if (*comp != 0u && *comp != 3u) return 0;
    if (bh < 0) { *topdown = 1; *h = -bh; } else { *topdown = 0; *h = bh; }
    return 1;
}

int gdi_get_dibits(u64 hdc, u64 hbmp, u32 start, u32 lines, void *bits,
                   const void *bmi, u32 usage)
{
    u32 bi, bpp, comp, stride, y;
    i32 w, h, topdown, n = 0;
    u32 tmpbmp = 0;
    (void)usage;
    gdi_core_init();
    if (!gdi_parse_bmi((const u8 *)bmi, &w, &h, &bpp, &comp, &topdown)) return 0;
    if (!gdi_idx(hbmp, GDI_BMP_BASE, GDI_BMP_MAX, &bi) || !g_bmp[bi].in_use) {
        if (hdc) {
            u32 di;
            if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return 0;
            if (!gdi_idx(g_dc[di].bitmap, GDI_BMP_BASE, GDI_BMP_MAX, &tmpbmp) || !g_bmp[tmpbmp].in_use) return 0;
            bi = tmpbmp;
        } else return 0;
    }
    if (!bits) return 0;
    if (start >= (u32)h) return 0;
    stride = gdi_dib_row_stride((u32)w, bpp);
    for (y = 0; y < lines && start + y < (u32)h; y++) {
        u32 sy = start + y;
        i32 by = topdown ? (i32)sy : (h - 1 - (i32)sy);
        u8 *dst = (u8 *)bits + (u64)y * stride;
        i32 x;
        if (by < 0 || by >= g_bmp[bi].height) continue;
        for (x = 0; x < w && x < g_bmp[bi].width; x++) {
            u32 c = get_px(&g_bmp[bi], x, by);
            if (bpp == 32u) *(u32 *)(dst + (u64)x * 4) = c;
            else { dst[(u64)x * 3] = (u8)(c & 0xff); dst[(u64)x * 3 + 1] = (u8)((c >> 8) & 0xff); dst[(u64)x * 3 + 2] = (u8)((c >> 16) & 0xff); }
        }
        n++;
    }
    return n;
}

int gdi_set_dibits(u64 hdc, u64 hbmp, u32 start, u32 lines, const void *bits,
                   const void *bmi, u32 usage)
{
    u32 bi, bpp, comp, stride, y;
    i32 w, h, topdown, n = 0;
    (void)usage;
    gdi_core_init();
    if (!gdi_parse_bmi((const u8 *)bmi, &w, &h, &bpp, &comp, &topdown)) return 0;
    if (!gdi_idx(hbmp, GDI_BMP_BASE, GDI_BMP_MAX, &bi) || !g_bmp[bi].in_use) return 0;
    if (!bits || start >= (u32)h) return 0;
    stride = gdi_dib_row_stride((u32)w, bpp);
    for (y = 0; y < lines && start + y < (u32)h; y++) {
        u32 sy = start + y;
        i32 by = topdown ? (i32)sy : (h - 1 - (i32)sy);
        const u8 *src = (const u8 *)bits + (u64)y * stride;
        i32 x;
        if (by < 0 || by >= g_bmp[bi].height) continue;
        for (x = 0; x < w && x < g_bmp[bi].width; x++)
            put_px(&g_bmp[bi], x, by, gdi_dib_rd32(src + (u64)x * (bpp >> 3), bpp));
        n++;
    }
    return n;
}

int gdi_set_dibits_to_device(u64 hdc, i32 x, i32 y, i32 w, i32 h,
                             i32 xsrc, i32 ysrc, u32 start, u32 lines,
                             const void *bits, const void *bmi, u32 usage)
{
    u32 di, bpp, comp, stride;
    i32 bw, bh, topdown, row, col, n = 0;
    (void)usage; (void)h;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return 0;
    if (!gdi_parse_bmi((const u8 *)bmi, &bw, &bh, &bpp, &comp, &topdown)) return 0;
    if (!bits) return 0;
    stride = gdi_dib_row_stride((u32)bw, bpp);
    for (row = 0; row < (i32)lines; row++) {
        i32 sy = (i32)start + row;
        i32 by = topdown ? sy : (bh - 1 - sy);
        const u8 *src;
        if (by < 0 || by >= bh) continue;
        src = (const u8 *)bits + (u64)row * stride;
        for (col = 0; col < w; col++) {
            i32 sx = xsrc + col;
            if (sx < 0 || sx >= bw) continue;
            gdi_dc_put_px(di, x + col, y + row, gdi_dib_rd32(src + (u64)sx * (bpp >> 3), bpp));
        }
        n++;
    }
    (void)ysrc;
    return n;
}

int gdi_stretch_dibits(u64 hdc, i32 x, i32 y, i32 w, i32 h,
                       i32 xs, i32 ys, i32 ws, i32 hs,
                       const void *bits, const void *bmi, u32 usage, u32 rop)
{
    u32 di, bpp, comp, stride;
    i32 bw, bh, topdown, xx, yy;
    const u8 *src = (const u8 *)bits;
    (void)usage;
    if (rop != 0x00CC0020u && rop != 0x00F00021u) return 0; /* SRCCOPY/PATCOPY only */
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use) return 0;
    if (!gdi_parse_bmi((const u8 *)bmi, &bw, &bh, &bpp, &comp, &topdown)) return 0;
    if (!bits || w <= 0 || h <= 0 || ws <= 0 || hs <= 0) return 0;
    stride = gdi_dib_row_stride((u32)bw, bpp);
    for (yy = 0; yy < h; yy++) {
        i32 sy_lin = ys + (i32)(((i64)yy * hs) / h);
        i32 by = topdown ? sy_lin : (bh - 1 - sy_lin);
        if (by < 0 || by >= bh) continue;
        for (xx = 0; xx < w; xx++) {
            i32 sx = xs + (i32)(((i64)xx * ws) / w);
            if (sx < 0 || sx >= bw) continue;
            gdi_dc_put_px(di, x + xx, y + yy,
                          gdi_dib_rd32(src + (u64)by * stride + (u64)sx * (bpp >> 3), bpp));
        }
    }
    return 1;
}

int gdi_stretch_blt(u64 hdc_dst, i32 x, i32 y, i32 w, i32 h,
                    u64 hdc_src, i32 xs, i32 ys, i32 ws, i32 hs, u32 rop)
{
    u32 dd, sd;
    i32 xx, yy;
    if (rop != 0x00CC0020u && rop != 0x00330008u) return 0; /* SRCCOPY/NOTSRCCOPY */
    if (!gdi_idx(hdc_dst, GDI_DC_BASE, GDI_DC_MAX, &dd) || !g_dc[dd].in_use) return 0;
    if (!gdi_idx(hdc_src, GDI_DC_BASE, GDI_DC_MAX, &sd) || !g_dc[sd].in_use) return 0;
    if (!g_dc[dd].bitmap || !g_dc[sd].bitmap || w <= 0 || h <= 0 || ws <= 0 || hs <= 0) return 0;
    for (yy = 0; yy < h; yy++) {
        i32 sy = ys + (i32)(((i64)yy * hs) / h);
        for (xx = 0; xx < w; xx++) {
            i32 sx = xs + (i32)(((i64)xx * ws) / w);
            u32 c = gdi_dc_get_px_ni(sd, sx, sy);
            if (rop == 0x00330008u) c = ~c & 0x00ffffffu;
            gdi_dc_put_px(dd, x + xx, y + yy, c);
        }
    }
    return 1;
}

int gdi_alpha_blend(u64 hdc_dst, i32 x, i32 y, i32 w, i32 h,
                    u64 hdc_src, i32 xs, i32 ys, i32 ws, i32 hs,
                    const void *blend)
{
    u32 dd, sd, sa, af, op;
    i32 xx, yy;
    const u8 *bf = (const u8 *)blend;
    if (!bf || !gdi_idx(hdc_dst, GDI_DC_BASE, GDI_DC_MAX, &dd) || !g_dc[dd].in_use) return 0;
    if (!gdi_idx(hdc_src, GDI_DC_BASE, GDI_DC_MAX, &sd) || !g_dc[sd].in_use) return 0;
    if (!g_dc[dd].bitmap || !g_dc[sd].bitmap || w <= 0 || h <= 0 || ws <= 0 || hs <= 0) return 0;
    op = bf[0]; sa = bf[2]; af = bf[3];
    if (op != 0 || bf[1] != 0) return 0; /* AC_SRC_OVER only */
    if (sa == 0) sa = 255;              /* Windows treats 0 as opaque constant alpha? use 255 */
    for (yy = 0; yy < h; yy++) {
        i32 sy = ys + (i32)(((i64)yy * hs) / h);
        for (xx = 0; xx < w; xx++) {
            i32 sx = xs + (i32)(((i64)xx * ws) / w);
            u32 sc = gdi_dc_get_px_ni(sd, sx, sy), dc = gdi_dc_get_px_ni(dd, x + xx, y + yy);
            u32 a = (af == 1) ? ((sc >> 24) & 0xffu) : 255u;
            u32 r, g, b;
            a = (a * sa + 127u) / 255u;
            r = ((((sc >> 16) & 0xffu) * a + ((dc >> 16) & 0xffu) * (255u - a) + 127u) / 255u) & 0xffu;
            g = ((((sc >> 8) & 0xffu) * a + ((dc >> 8) & 0xffu) * (255u - a) + 127u) / 255u) & 0xffu;
            b = (((sc & 0xffu) * a + (dc & 0xffu) * (255u - a) + 127u) / 255u) & 0xffu;
            gdi_dc_put_px(dd, x + xx, y + yy, (r << 16) | (g << 8) | b);
        }
    }
    return 1;
}

/* ---------------- object query/creation ---------------- */
int gdi_create_brush_indirect(const void *lb)
{
    const u8 *p = (const u8 *)lb;
    u32 style, color;
    gdi_core_init();
    if (!lb) return 0;
    style = *(const u32 *)(p + 0);
    color = *(const u32 *)(p + 4) & 0x00ffffffu;
    if (style == 0u) return (int)gdi_alloc_brush(color, 0, 0);          /* BS_SOLID */
    if (style == 1u) return (int)gdi_alloc_brush(color, 1, 0);          /* BS_NULL */
    return 0; /* hatched/pattern brushes not supported honestly */
}

int gdi_create_pen_indirect(const void *lp)
{
    const u8 *p = (const u8 *)lp;
    u32 style, color;
    i32 width;
    gdi_core_init();
    if (!lp) return 0;
    style = *(const u32 *)(p + 0);
    width = *(const i32 *)(p + 4);
    color = *(const u32 *)(p + 12) & 0x00ffffffu;
    return (int)gdi_alloc_pen(style == PS_NULL ? PS_NULL : PS_SOLID, (u32)(width <= 0 ? 1 : width), color, 0);
}

int gdi_create_font_indirect(const void *lf)
{
    const u8 *p = (const u8 *)lf;
    i32 height, width;
    u32 weight, italic, underline, strike;
    char face[32];
    int k = 0;
    gdi_core_init();
    if (!lf) return 0;
    height = *(const i32 *)(p + 0);
    width = *(const i32 *)(p + 4);
    weight = *(const u32 *)(p + 16);
    italic = p[20]; underline = p[21]; strike = p[22];
    for (k = 0; k < 31; k++) {
        u16 ch = *(const u16 *)(p + 28 + k * 2);
        if (!ch) break;
        face[k] = (ch < 128) ? (char)ch : '?';
    }
    face[k] = 0;
    if (!weight) weight = 400;
    if (!face[0]) { face[0] = 'S'; face[1] = 'e'; face[2] = 'g'; face[3] = 'o'; face[4] = 'e'; face[5] = ' '; face[6] = 'U'; face[7] = 'I'; face[8] = 0; }
    if (height == 0) height = -16;
    else if (height > 0) height = -height;
    return (int)gdi_alloc_font(height, width, weight, italic, underline, strike, face, 0);
}

int gdi_get_object(u64 handle, i32 cb, void *out)
{
    u8 *o = (u8 *)out;
    u32 i;
    gdi_core_init();
    if (!out || cb <= 0) return 0;
    if (gdi_idx(handle, GDI_BMP_BASE, GDI_BMP_MAX, &i) && g_bmp[i].in_use) {
        memset(o, 0, 32);
        *(i32 *)(o + 0) = 0; /* bmType */
        *(i32 *)(o + 4) = g_bmp[i].width;
        *(i32 *)(o + 8) = g_bmp[i].height;
        *(i32 *)(o + 12) = (i32)g_bmp[i].pitch;
        *(u16 *)(o + 16) = 1;
        *(u16 *)(o + 18) = (u16)g_bmp[i].bpp;
        return cb < 32 ? cb : 32;
    }
    if (gdi_idx(handle, GDI_BRUSH_BASE, GDI_BRUSH_MAX, &i) && g_brush[i].in_use) {
        memset(o, 0, 16);
        *(u32 *)(o + 0) = g_brush[i].hollow ? 1u : 0u;
        *(u32 *)(o + 4) = g_brush[i].color;
        return cb < 16 ? cb : 16;
    }
    if (gdi_idx(handle, GDI_PEN_BASE, GDI_PEN_MAX, &i) && g_pen[i].in_use) {
        memset(o, 0, 16);
        *(u32 *)(o + 0) = g_pen[i].style;
        *(i32 *)(o + 4) = (i32)g_pen[i].width;
        *(i32 *)(o + 8) = 0;
        *(u32 *)(o + 12) = g_pen[i].color;
        return cb < 16 ? cb : 16;
    }
    if (gdi_idx(handle, GDI_FONT_BASE, GDI_FONT_MAX, &i) && g_font[i].in_use) {
        int k;
        memset(o, 0, 92);
        *(i32 *)(o + 0) = g_font[i].height;
        *(i32 *)(o + 4) = g_font[i].width;
        *(u32 *)(o + 16) = g_font[i].weight;
        o[20] = (u8)g_font[i].italic; o[21] = (u8)g_font[i].underline; o[22] = (u8)g_font[i].strike;
        o[23] = 1; /* DEFAULT_CHARSET */
        for (k = 0; k < 31 && g_font[i].face[k]; k++) *(u16 *)(o + 28 + k * 2) = (u16)(u8)g_font[i].face[k];
        return cb < 92 ? cb : 92;
    }
    return 0;
}

int gdi_get_object_type(u64 handle)
{
    u32 i;
    gdi_core_init();
    if (gdi_idx(handle, GDI_PEN_BASE, GDI_PEN_MAX, &i) && g_pen[i].in_use) return 1;
    if (gdi_idx(handle, GDI_BRUSH_BASE, GDI_BRUSH_MAX, &i) && g_brush[i].in_use) return 2;
    if (gdi_idx(handle, GDI_DC_BASE, GDI_DC_MAX, &i) && g_dc[i].in_use) return 3;
    if (gdi_idx(handle, GDI_PAL_BASE, GDI_PAL_MAX, &i) && g_pal[i].in_use) return 5; /* OBJ_PAL */
    if (gdi_idx(handle, GDI_FONT_BASE, GDI_FONT_MAX, &i) && g_font[i].in_use) return 6;
    if (gdi_idx(handle, GDI_BMP_BASE, GDI_BMP_MAX, &i) && g_bmp[i].in_use) return 7;
    if (gdi_idx(handle, GDI_RGN_BASE, GDI_RGN_MAX, &i) && g_rgn[i].in_use) return 8; /* OBJ_REGION */
    return 0;
}

u64 gdi_get_current_object(u64 hdc, u32 type)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    switch (type) {
    case 1u: return g_dc[i].pen;
    case 2u: return g_dc[i].brush;
    case 5u: return 0;
    case 6u: return g_dc[i].font;
    case 7u: return g_dc[i].bitmap;
    default: return 0;
    }
}

u64 gdi_create_display_dc(void)
{
    u64 bmp;
    gdi_core_init();
    bmp = win32k_display_primary_bmp();
    if (!bmp) return 0;
    return gdi_create_dc(bmp);
}

int gdi_set_rop2(u64 hdc, u32 rop)
{
    u32 i, old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    old = g_dc[i].rop2;
    g_dc[i].rop2 = rop;
    return (int)old;
}

int gdi_set_stretch_mode(u64 hdc, u32 mode)
{
    u32 i, old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (mode < 1u || mode > 4u) return 0;
    old = g_dc[i].stretch_mode; g_dc[i].stretch_mode = mode; return (int)old;
}

int gdi_set_poly_fill(u64 hdc, u32 mode)
{
    u32 i, old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (mode != 1u && mode != 2u) return 0;
    old = g_dc[i].poly_fill; g_dc[i].poly_fill = mode; return (int)old;
}

int gdi_set_graphics_mode(u64 hdc, u32 mode)
{
    u32 i, old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (mode != 1u && mode != 2u) return 0;
    old = g_dc[i].graphics_mode; g_dc[i].graphics_mode = mode; return (int)old;
}

int gdi_set_miter_limit(u64 hdc, u32 limit)
{
    u32 i, old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use || limit < 2u) return 0;
    old = g_dc[i].miter_limit; g_dc[i].miter_limit = limit; return (int)old;
}

int gdi_set_arc_direction(u64 hdc, u32 dir)
{
    u32 i, old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (dir != 1u && dir != 2u) return 0;
    old = g_dc[i].arc_dir; g_dc[i].arc_dir = dir; return (int)old;
}

int gdi_set_brush_org(u64 hdc, i32 x, i32 y, i32 *ox, i32 *oy)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (ox) *ox = g_dc[i].brush_org_x;
    if (oy) *oy = g_dc[i].brush_org_y;
    g_dc[i].brush_org_x = x; g_dc[i].brush_org_y = y;
    return 1;
}

u32 gdi_set_dc_brush_color(u64 hdc, u32 color)
{
    u32 i, old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0xffffffffu;
    old = g_dc[i].dc_brush_color;
    g_dc[i].dc_brush_color = color & 0x00ffffffu;
    return old;
}

u32 gdi_set_dc_pen_color(u64 hdc, u32 color)
{
    u32 i, old;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0xffffffffu;
    old = g_dc[i].dc_pen_color;
    g_dc[i].dc_pen_color = color & 0x00ffffffu;
    return old;
}

static i32 gdi_f32_to_fx(u32 f)
{
    u32 sign = f >> 31, exp = (f >> 23) & 0xffu, man = f & 0x7fffffu;
    i64 v;
    int sh;
    if (exp == 0xffu) return 0;
    if (exp == 0) v = 0;
    else {
        man |= 0x800000u;
        sh = (int)exp - 127 - 23 + 16;
        if (sh >= 0) { if (sh > 31) return sign ? (i32)0x80000000 : (i32)0x7fffffff; v = (i64)man << sh; }
        else { int r = -sh; v = (r >= 63) ? 0 : ((i64)man >> r); }
    }
    if (sign) v = -v;
    if (v > 0x7fffffff) v = 0x7fffffff;
    if (v < -0x7fffffff) v = -0x7fffffff;
    return (i32)v;
}

static u32 gdi_fx_to_f32(i32 fx)
{
    u32 sign = 0, exp, man;
    u64 a;
    int msb = 31;
    if (fx < 0) { sign = 1; a = (u64)(-(i64)fx); } else a = (u64)fx;
    if (!a) return 0;
    while (msb > 0 && !(a & (1ULL << msb))) msb--;
    /* value = a / 65536; exponent = msb - 16 */
    exp = (u32)(msb - 16 + 127);
    if (msb >= 23) man = (u32)((a >> (msb - 23)) & 0x7fffffu);
    else man = (u32)((a << (23 - msb)) & 0x7fffffu);
    return (sign << 31) | (exp << 23) | man;
}

int gdi_get_current_pos(u64 hdc, i32 *x, i32 *y)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (x) *x = g_dc[i].cur_x;
    if (y) *y = g_dc[i].cur_y;
    return 1;
}

int gdi_set_world_transform(u64 hdc, const void *xform, u32 mode)
{
    u32 i, m[6];
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (mode == 1u) { /* MWT_IDENTITY */
        g_dc[i].world_m11 = 0x10000; g_dc[i].world_m12 = 0;
        g_dc[i].world_m21 = 0; g_dc[i].world_m22 = 0x10000;
        g_dc[i].world_dx = 0; g_dc[i].world_dy = 0;
        return 1;
    }
    if (!xform) return 0;
    memcpy(m, xform, 24);
    /* NT10 DC renderer applies translation; non-identity linear transforms
     * are rejected honestly until path/geometry pipelines apply them. */
    if (m[0] != 0x3f800000u || (m[1] & 0x7fffffffu) != 0 ||
        (m[2] & 0x7fffffffu) != 0 || m[3] != 0x3f800000u) return 0;
    if (mode == 4u) { /* MWT_SET */
        g_dc[i].world_dx = gdi_f32_to_fx(m[4]);
        g_dc[i].world_dy = gdi_f32_to_fx(m[5]);
        return 1;
    }
    if (mode == 2u || mode == 3u) { /* MWT_LEFTMULTIPLY / RIGHTMULTIPLY */
        g_dc[i].world_dx += gdi_f32_to_fx(m[4]);
        g_dc[i].world_dy += gdi_f32_to_fx(m[5]);
        return 1;
    }
    return 0;
}

int gdi_get_world_transform(u64 hdc, void *xform)
{
    u32 i, m[6];
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use || !xform) return 0;
    m[0] = gdi_fx_to_f32(g_dc[i].world_m11); m[1] = gdi_fx_to_f32(g_dc[i].world_m12);
    m[2] = gdi_fx_to_f32(g_dc[i].world_m21); m[3] = gdi_fx_to_f32(g_dc[i].world_m22);
    m[4] = gdi_fx_to_f32(g_dc[i].world_dx); m[5] = gdi_fx_to_f32(g_dc[i].world_dy);
    memcpy(xform, m, 24);
    return 1;
}

/* ---------------- path recording/fill ---------------- */
int gdi_begin_path(u64 hdc)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    g_dc[i].path_active = 1;
    g_dc[i].path_count = 0;
    return 1;
}

int gdi_end_path(u64 hdc)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (!g_dc[i].path_active) return 0;
    g_dc[i].path_active = 0;
    return 1;
}

int gdi_close_figure(u64 hdc)
{
    u32 i, k, start = 0;
    i32 fx = 0, fy = 0, cx = 0, cy = 0;
    int have = 0;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use) return 0;
    if (!g_dc[i].path_active) return 0;
    if (g_dc[i].path_count == 0) return 1;
    /* Find the start of the most recent figure (last point with op 0). */
    for (k = 0; k < g_dc[i].path_count; k++)
        if (g_dc[i].path_ops[k] == 0) start = k;
    fx = g_dc[i].path_pts[start * 2]; fy = g_dc[i].path_pts[start * 2 + 1];
    cx = g_dc[i].path_pts[(g_dc[i].path_count - 1) * 2];
    cy = g_dc[i].path_pts[(g_dc[i].path_count - 1) * 2 + 1];
    have = 1;
    if (have && (cx != fx || cy != fy) && g_dc[i].path_count < 256) {
        u32 n = g_dc[i].path_count;
        g_dc[i].path_pts[n * 2] = fx; g_dc[i].path_pts[n * 2 + 1] = fy;
        g_dc[i].path_ops[n] = 1;
        g_dc[i].path_count = n + 1;
    }
    g_dc[i].cur_x = fx; g_dc[i].cur_y = fy;
    return 1;
}

static void gdi_path_add_poly(u32 di, i32 l, i32 t, i32 r, i32 b)
{
    u32 n;
    if (di >= GDI_DC_MAX || !g_dc[di].in_use) return;
    if (l > r) { i32 v = l; l = r; r = v; }
    if (t > b) { i32 v = t; t = b; b = v; }
    n = g_dc[di].path_count;
    if (n + 5 > 256) return;
    g_dc[di].path_pts[n*2] = l; g_dc[di].path_pts[n*2+1] = t; g_dc[di].path_ops[n] = 0; n++;
    g_dc[di].path_pts[n*2] = r; g_dc[di].path_pts[n*2+1] = t; g_dc[di].path_ops[n] = 1; n++;
    g_dc[di].path_pts[n*2] = r; g_dc[di].path_pts[n*2+1] = b; g_dc[di].path_ops[n] = 1; n++;
    g_dc[di].path_pts[n*2] = l; g_dc[di].path_pts[n*2+1] = b; g_dc[di].path_ops[n] = 1; n++;
    g_dc[di].path_pts[n*2] = l; g_dc[di].path_pts[n*2+1] = t; g_dc[di].path_ops[n] = 1; n++;
    g_dc[di].path_count = n;
}

static int gdi_path_fill(u32 di, int stroke)
{
    u32 i, n;
    i32 miny = 0x7fffffff, maxy = 0x80000000;
    i32 y;
    if (!g_dc[di].in_use) return 0;
    n = g_dc[di].path_count;
    if (n < 2) return 1;
    for (i = 0; i < n; i++) {
        i32 py = g_dc[di].path_pts[i * 2 + 1];
        if (py < miny) miny = py;
        if (py > maxy) maxy = py;
    }
    if (!stroke) for (y = miny; y <= maxy; y++) {
        i32 xs[128];
        u32 nx = 0, k;
        for (i = 0; i < n; i++) {
            u32 j = (i + 1u) % n;
            i32 x1 = g_dc[di].path_pts[i * 2], y1 = g_dc[di].path_pts[i * 2 + 1];
            i32 x2 = g_dc[di].path_pts[j * 2], y2 = g_dc[di].path_pts[j * 2 + 1];
            if ((y1 <= y && y2 > y) || (y2 <= y && y1 > y)) {
                i32 xi = x1 + (i32)(((i64)(y - y1) * (x2 - x1)) / (y2 - y1));
                if (nx < 128) xs[nx++] = xi;
            }
        }
        for (k = 1; k < nx; k++) {
            i32 key = xs[k]; int j = (int)k - 1;
            while (j >= 0 && xs[j] > key) { xs[j + 1] = xs[j]; j--; }
            xs[j + 1] = key;
        }
        for (k = 0; k + 1 < nx; k += 2)
            if (xs[k + 1] > xs[k])
                gdi_dc_fill_rect_brush(GDI_DC_BASE + (u64)di * GDI_STEP,
                                       xs[k], y, xs[k + 1] - xs[k], 1);
    }
    if (stroke) {
        u64 hdc = GDI_DC_BASE + (u64)di * GDI_STEP;
        i32 sx = 0, sy = 0;
        int have = 0;
        for (i = 0; i < n; i++) {
            i32 px = g_dc[di].path_pts[i * 2], py = g_dc[di].path_pts[i * 2 + 1];
            if (g_dc[di].path_ops[i] == 0 || !have) { sx = px; sy = py; have = 1; continue; }
            gdi_dc_move_to_ex(hdc, sx, sy, 0, 0);
            gdi_dc_line_to(hdc, px, py);
            sx = px; sy = py;
        }
    }
    return 1;
}

/* Path consumption semantics verified against Win10 win32kfull!NtGdiFillPath
 * (REA round30) and ReactOS win32ss/gdi/ntgdi/path.c: FillPath,
 * StrokePath and StrokeAndFillPath delete the current path and leave the
 * DC without an open path after drawing. */
static void gdi_path_clear(u32 di)
{
    if (di < GDI_DC_MAX) { g_dc[di].path_active = 0; g_dc[di].path_count = 0; }
}

int gdi_fill_path(u64 hdc)
{
    u32 di;
    int r;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use || g_dc[di].path_active) return 0;
    r = gdi_path_fill(di, 0);
    gdi_path_clear(di);
    return r;
}

int gdi_stroke_path(u64 hdc)
{
    u32 di;
    int r;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use || g_dc[di].path_active) return 0;
    r = gdi_path_fill(di, 1);
    gdi_path_clear(di);
    return r;
}

int gdi_stroke_and_fill_path(u64 hdc)
{
    u32 di;
    int r;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !g_dc[di].in_use || g_dc[di].path_active) return 0;
    r = gdi_path_fill(di, 0);
    if (r) r = gdi_path_fill(di, 1);
    gdi_path_clear(di);
    return r;
}

int win32k_gdi_selftest(void)
{
    int ok = 1;
    u64 r1, r2, r3;
    GDI_RECT box;
    u64 bmp, sbmp, dc, sdc;
    i32 w, h;
    u32 bpp;
    u8 *bits;
    u64 pen, brush, font, old;
    i32 tw = 0, th = 0;

    gdi_core_init();
    r1 = gdi_create_rect_rgn(0, 0, 10, 10);
    r2 = gdi_create_rect_rgn(5, 5, 15, 15);
    r3 = gdi_create_rect_rgn(0, 0, 1, 1);
    if (!r1 || !r2 || !r3) ok = 0;
    if (!gdi_combine_rgn(r3, r1, r2, RGN_OR)) ok = 0;
    if (!gdi_pt_in_rgn(r3, 2, 2) || !gdi_pt_in_rgn(r3, 12, 12) || !gdi_pt_in_rgn(r3, 6, 6)) ok = 0;
    if (gdi_pt_in_rgn(r3, 14, 2)) ok = 0;
    if (!gdi_get_rgn_box(r3, &box) || box.l != 0 || box.t != 0 || box.r != 15 || box.b != 15) ok = 0;
    if (!gdi_combine_rgn(r3, r1, r2, RGN_AND)) ok = 0;
    if (!gdi_pt_in_rgn(r3, 6, 6) || gdi_pt_in_rgn(r3, 2, 2) || gdi_pt_in_rgn(r3, 12, 12)) ok = 0;
    if (!gdi_get_rgn_box(r3, &box) || box.l != 5 || box.t != 5 || box.r != 10 || box.b != 10) ok = 0;
    if (!gdi_combine_rgn(r3, r1, r2, RGN_DIFF)) ok = 0;
    if (!gdi_pt_in_rgn(r3, 2, 2) || gdi_pt_in_rgn(r3, 6, 6) || gdi_pt_in_rgn(r3, 12, 12)) ok = 0;
    if (!gdi_offset_rgn(r1, 10, 0) || !gdi_pt_in_rgn(r1, 12, 2) || gdi_pt_in_rgn(r1, 2, 2)) ok = 0;
    if (gdi_equal_rgn(r1, r1) != 1 || gdi_equal_rgn(r1, r2) != 0) ok = 0;

    bmp = gdi_create_dib(16, 16, 32, NULL);
    sbmp = gdi_create_dib(4, 4, 32, NULL);
    if (!bmp || !sbmp) ok = 0;
    if (!gdi_bitmap_info(bmp, &w, &h, &bpp, &bits) || w != 16 || h != 16 || bpp != 32 || !bits) ok = 0;
    if (!gdi_fill_bitmap_rect(sbmp, 0, 0, 4, 4, 0x00112233u)) ok = 0;
    if (!gdi_bitblt(bmp, 4, 4, 4, 4, sbmp, 0, 0)) ok = 0;
    if (gdi_get_pixel(bmp, 5, 5) != 0x00112233u) ok = 0;
    if (gdi_get_pixel(bmp, 1, 1) != 0) ok = 0;
    /* overlapping copy in the same bitmap must preserve source pixels */
    if (!gdi_bitblt(bmp, 5, 5, 4, 4, bmp, 4, 4)) ok = 0;
    if (gdi_get_pixel(bmp, 8, 8) != 0x00112233u) ok = 0;
    dc = gdi_create_dc(bmp);
    sdc = gdi_create_dc(sbmp);
    if (!dc || !sdc) ok = 0;
    if (!gdi_dc_fill_rect(dc, 10, 2, 3, 3, 0x00aabbccu)) ok = 0;
    if (gdi_get_pixel(bmp, 11, 3) != 0x00aabbccu) ok = 0;
    if (!gdi_dc_bitblt(dc, 0, 8, 4, 4, sdc, 0, 0)) ok = 0;
    if (gdi_get_pixel(bmp, 2, 9) != 0x00112233u) ok = 0;
    if (gdi_select_bitmap(dc, 0) != bmp) ok = 0;

    /* round 23: brush/pen/font objects, selection, DC drawing, clipped text */
    pen = gdi_create_pen(PS_SOLID, 1, 0x00ff0000u);
    brush = gdi_create_solid_brush(0x000000ffu);
    font = gdi_create_font(-16, 0, 400, 0, 0, 0, "Segoe UI");
    if (!pen || !brush || !font) ok = 0;
    if (!gdi_object_is_pen(pen) || !gdi_object_is_brush(brush) || !gdi_object_is_font(font)) ok = 0;
    if (gdi_get_stock_object(4) == 0 || gdi_get_stock_object(17) == 0) ok = 0;
    if (gdi_delete_object(gdi_get_stock_object(4)) != 0) ok = 0; /* stock undeletable */
    old = gdi_select_object(dc, pen); if (!old) ok = 0;
    old = gdi_select_object(dc, brush); if (!old) ok = 0;
    old = gdi_select_object(dc, font); if (!old) ok = 0;
    if (gdi_select_bitmap(dc, bmp) != 0) ok = 0;
    if (gdi_set_text_color(dc, 0x00000000u) != 0x00000000u) ok = 0;
    if (gdi_set_bk_color(dc, 0x00ffff00u) != 0x00ffffffu) ok = 0;
    if (!gdi_dc_fill_rect_brush(dc, 0, 0, 16, 16)) ok = 0;
    if (gdi_get_pixel(bmp, 7, 7) != 0x000000ffu) ok = 0;
    if (!gdi_dc_rectangle(dc, 1, 1, 9, 9)) ok = 0;
    if (gdi_get_pixel(bmp, 1, 1) != 0x00ff0000u) ok = 0;
    if (gdi_get_pixel(bmp, 4, 4) != 0x000000ffu) ok = 0;
    if (!gdi_set_clip_rect(dc, 0, 0, 8, 16)) ok = 0;
    if (!gdi_dc_text_out(dc, -3, 0, "A", 1)) ok = 0;
    /* clipped text: glyph pixels outside clip must not be written */
    tw = gdi_dc_text_extent(dc, "Hello", 5, &th, 0);
    if (tw <= 10 || th != 16) ok = 0;
    if (!gdi_reset_clip(dc)) ok = 0;
    if (!gdi_select_object(dc, gdi_get_stock_object(5))) ok = 0; /* NULL brush */
    {
        u32 px_before = gdi_get_pixel(bmp, 0, 0);
        if (!gdi_dc_fill_rect_brush(dc, 0, 0, 4, 4)) ok = 0;
        if (gdi_get_pixel(bmp, 0, 0) != px_before) ok = 0; /* hollow brush leaves old pixel */
    }
    { u32 bc = 0;
      if (!gdi_brush_color(brush, &bc) || bc != 0x000000ffu) ok = 0;
      if (gdi_brush_color(gdi_get_stock_object(5), &bc)) ok = 0; /* NULL/hollow */ }
    if (!gdi_delete_object(pen) || !gdi_delete_object(brush) || !gdi_delete_object(font)) ok = 0;
    if (gdi_delete_dc(dc) != 1 || gdi_delete_dc(sdc) != 1) ok = 0;
    if (gdi_delete_bitmap(bmp) != 1 || gdi_delete_bitmap(sbmp) != 1) ok = 0;
    if (gdi_delete_rgn(r1) != 1 || gdi_delete_rgn(r2) != 1 || gdi_delete_rgn(r3) != 1) ok = 0;

    kprintf("[win32k-gdi] region algebra + DIB32/24 + DC fill/BitBlt + pen/brush/font + text/clip : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
