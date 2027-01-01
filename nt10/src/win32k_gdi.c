/* win32k_gdi.c — NT10 GDI core objects (round 18).
 * Semantic reference: ReactOS win32ss/gdi/ntgdi/region.c (X11-licensed
 * region algebra), bitmap/dc object model.  Keeps NT10's own object layer:
 * kernel-resident regions, DIB surfaces, DCs, fill and BitBlt primitives.
 */
#include "nt10.h"
#include "compat_abi.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

typedef int gdi_bool;
typedef struct { i32 l, t, r, b; } GDI_RECT;

#define GDI_RGN_MAX   24
#define GDI_RGN_RECTS 64
#define GDI_BMP_MAX   16
#define GDI_DC_MAX    16

#define GDI_RGN_BASE  0x00040100ULL
#define GDI_DC_BASE   0x00040200ULL
#define GDI_BMP_BASE  0x00040300ULL
#define GDI_STEP      4ULL

#define RGN_ERROR     0
#define RGN_COPY      5
#define RGN_AND       1
#define RGN_OR        2
#define RGN_XOR       3
#define RGN_DIFF      4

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
} gdi_bmp_t;

typedef struct {
    u32 in_use;
    u64 bitmap;
    u32 text_color, bk_color;
} gdi_dc_t;

static gdi_rgn_t g_rgn[GDI_RGN_MAX];
static gdi_bmp_t g_bmp[GDI_BMP_MAX];
static gdi_dc_t  g_dc[GDI_DC_MAX];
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

void gdi_core_init(void)
{
    if (g_gdi_init) return;
    memset(g_rgn, 0, sizeof(g_rgn));
    memset(g_bmp, 0, sizeof(g_bmp));
    memset(g_dc, 0, sizeof(g_dc));
    g_gdi_init = 1;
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
    /* sort unique x boundaries and y boundaries (insertion sort, small) */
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
    /* compact boundaries in-place (use separate arrays) */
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
        /* sort/unique ux,uy */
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
    /* merge adjacent horizontal cells on same row */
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
            u8 *bits;
            if (bytes == 0 || bytes > 64ULL * 1024 * 1024) return 0;
            bits = (u8 *)kmalloc(bytes);
            if (!bits) return 0;
            memset(bits, 0, bytes);
            g_bmp[i].in_use = 1;
            g_bmp[i].width = (i32)width;
            g_bmp[i].height = (i32)height;
            g_bmp[i].bpp = bpp;
            g_bmp[i].pitch = (u32)pitch;
            g_bmp[i].bits = bits;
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
    if (g_bmp[i].bits) kfree(g_bmp[i].bits);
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
    i32 yy, xx;
    if (!gdi_idx(hbmp, GDI_BMP_BASE, GDI_BMP_MAX, &bi) || !g_bmp[bi].in_use) return 0;
    b = &g_bmp[bi];
    for (yy = y; yy < y + h; yy++)
        for (xx = x; xx < x + w; xx++) put_px(b, xx, yy, color);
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
    for (yy = 0; yy < h; yy++) {
        for (xx = 0; xx < w; xx++) {
            u32 c = get_px(s, sx + xx, sy + yy);
            put_px(d, dx + xx, dy + yy, c);
        }
    }
    return 1;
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
            g_dc[i].text_color = 0x00ffffff;
            g_dc[i].bk_color = 0x00000000;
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

gdi_bool gdi_dc_fill_rect(u64 hdc, i32 x, i32 y, i32 w, i32 h, u32 color)
{
    u32 i;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &i) || !g_dc[i].in_use || !g_dc[i].bitmap) return 0;
    return gdi_fill_bitmap_rect(g_dc[i].bitmap, x, y, w, h, color);
}

gdi_bool gdi_dc_bitblt(u64 hdc, i32 dx, i32 dy, i32 w, i32 h, u64 src_dc, i32 sx, i32 sy)
{
    u32 di, si;
    if (!gdi_idx(hdc, GDI_DC_BASE, GDI_DC_MAX, &di) || !gdi_idx(src_dc, GDI_DC_BASE, GDI_DC_MAX, &si)) return 0;
    if (!g_dc[di].in_use || !g_dc[si].in_use || !g_dc[di].bitmap || !g_dc[si].bitmap) return 0;
    return gdi_bitblt(g_dc[di].bitmap, dx, dy, w, h, g_dc[si].bitmap, sx, sy);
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
    dc = gdi_create_dc(bmp);
    sdc = gdi_create_dc(sbmp);
    if (!dc || !sdc) ok = 0;
    if (!gdi_dc_fill_rect(dc, 10, 2, 3, 3, 0x00aabbccu)) ok = 0;
    if (gdi_get_pixel(bmp, 11, 3) != 0x00aabbccu) ok = 0;
    if (!gdi_dc_bitblt(dc, 0, 8, 4, 4, sdc, 0, 0)) ok = 0;
    if (gdi_get_pixel(bmp, 2, 9) != 0x00112233u) ok = 0;
    if (gdi_select_bitmap(dc, 0) != bmp) ok = 0;
    if (gdi_delete_dc(dc) != 1 || gdi_delete_dc(sdc) != 1) ok = 0;
    if (gdi_delete_bitmap(bmp) != 1 || gdi_delete_bitmap(sbmp) != 1) ok = 0;
    if (gdi_delete_rgn(r1) != 1 || gdi_delete_rgn(r2) != 1 || gdi_delete_rgn(r3) != 1) ok = 0;

    kprintf("[win32k-gdi] region algebra (or/and/diff/offset) + DIB32/24 + DC fill/BitBlt : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
