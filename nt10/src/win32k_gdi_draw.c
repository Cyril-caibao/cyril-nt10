/* win32k_gdi_draw.c — NT10 GDI drawing primitives on top of win32k_gdi.c (round 22).
 * Semantic reference: ReactOS win32ss/gdi/ntgdi/{line.c,region.c} and
 * win32ss/gdi/eng/{engline.c,engpaint.c}.  Uses NT10's own kernel DC/DIB
 * object table; implements Bresenham lines, rectangles, integer ellipse
 * scan conversion, midpoint ellipse outlines, polygon scan fill and polyline.
 */
#include "nt10.h"
#include "compat_abi.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

extern int gdi_dc_fill_rect(u64 hdc, i32 x, i32 y, i32 w, i32 h, u32 color);
extern int gdi_set_pixel(u64 hbmp, i32 x, i32 y, u32 color);
extern u32 gdi_get_pixel(u64 hbmp, i32 x, i32 y);
extern u64 gdi_create_dib(u32 width, u32 height, u32 bpp, void **bits_out);
extern u64 gdi_create_dc(u64 bitmap);
extern u64 gdi_select_bitmap(u64 hdc, u64 bitmap);
extern int gdi_delete_dc(u64 hdc);
extern int gdi_delete_bitmap(u64 hbmp);
extern int gdi_bitmap_info(u64 hbmp, i32 *w, i32 *h, u32 *bpp, u8 **bits);

static i32 gd_abs(i32 v) { return v < 0 ? -v : v; }

static u64 gd_isqrt(u64 v)
{
    u64 x = 0, bit = 1ULL << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= x + bit) { v -= x + bit; x = (x >> 1) + bit; }
        else x >>= 1;
        bit >>= 2;
    }
    return x;
}

int gdi_dc_put_pixel(u64 hdc, i32 x, i32 y, u32 color)
{
    return gdi_dc_fill_rect(hdc, x, y, 1, 1, color);
}

int gdi_dc_draw_line(u64 hdc, i32 x1, i32 y1, i32 x2, i32 y2, u32 color)
{
    i32 dx = gd_abs(x2 - x1);
    i32 sx = x1 < x2 ? 1 : -1;
    i32 dy = -gd_abs(y2 - y1);
    i32 sy = y1 < y2 ? 1 : -1;
    i32 err = dx + dy;
    if (y1 == y2) {
        i32 l = x1 < x2 ? x1 : x2;
        return gdi_dc_fill_rect(hdc, l, y1, gd_abs(x2 - x1) + 1, 1, color);
    }
    if (x1 == x2) {
        i32 t = y1 < y2 ? y1 : y2;
        return gdi_dc_fill_rect(hdc, x1, t, 1, gd_abs(y2 - y1) + 1, color);
    }
    for (;;) {
        i32 e2;
        if (!gdi_dc_fill_rect(hdc, x1, y1, 1, 1, color)) return 0;
        if (x1 == x2 && y1 == y2) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x1 += sx; }
        if (e2 <= dx) { err += dx; y1 += sy; }
    }
    return 1;
}

int gdi_dc_draw_polyline(u64 hdc, const i32 *pts, u32 n, int close, u32 color)
{
    u32 i;
    if (!pts || n < 2) return 0;
    for (i = 0; i + 1 < n; i++)
        if (!gdi_dc_draw_line(hdc, pts[2 * i], pts[2 * i + 1],
                              pts[2 * (i + 1)], pts[2 * (i + 1) + 1], color)) return 0;
    if (close && !gdi_dc_draw_line(hdc, pts[2 * (n - 1)], pts[2 * (n - 1) + 1],
                                   pts[0], pts[1], color)) return 0;
    return 1;
}

/* Fill or frame an axis-aligned rectangle; coordinates are exclusive right/bottom. */
int gdi_dc_draw_rect(u64 hdc, i32 l, i32 t, i32 r, i32 b, u32 color, int fill)
{
    if (r <= l || b <= t) return 0;
    if (fill) return gdi_dc_fill_rect(hdc, l, t, r - l, b - t, color);
    if (!gdi_dc_fill_rect(hdc, l, t, r - l, 1, color)) return 0;
    if (!gdi_dc_fill_rect(hdc, l, b - 1, r - l, 1, color)) return 0;
    if (!gdi_dc_fill_rect(hdc, l, t, 1, b - t, color)) return 0;
    if (!gdi_dc_fill_rect(hdc, r - 1, t, 1, b - t, color)) return 0;
    return 1;
}

/* Integer scan-converted filled ellipse (inclusive center/radius). */
int gdi_dc_fill_ellipse(u64 hdc, i32 cx, i32 cy, i32 rx, i32 ry, u32 color)
{
    i32 y;
    i64 rx2, ry2, rx2ry2;
    if (rx < 0 || ry < 0) return 0;
    if (rx == 0 && ry == 0) return gdi_dc_fill_rect(hdc, cx, cy, 1, 1, color);
    rx2 = (i64)rx * rx;
    ry2 = (i64)ry * ry;
    rx2ry2 = rx2 * ry2;
    for (y = -ry; y <= ry; y++) {
        i64 rem = rx2ry2 - (i64)y * y * rx2;
        i64 x;
        if (rem < 0) continue;
        x = (i64)gd_isqrt((u64)rem);
        /* guard against integer sqrt rounding edge: shrink until inside */
        while (x > 0 && (x * x * ry2 + (i64)y * y * rx2) > rx2ry2) x--;
        while ((x + 1) * (x + 1) * ry2 + (i64)y * y * rx2 <= rx2ry2) x++;
        if (!gdi_dc_fill_rect(hdc, cx - (i32)x, cy + y, (i32)(2 * x + 1), 1, color)) return 0;
    }
    return 1;
}

static int gd_plot4(u64 hdc, i32 cx, i32 cy, i32 x, i32 y, u32 color)
{
    if (!gdi_dc_fill_rect(hdc, cx + x, cy + y, 1, 1, color)) return 0;
    if (!gdi_dc_fill_rect(hdc, cx - x, cy + y, 1, 1, color)) return 0;
    if (!gdi_dc_fill_rect(hdc, cx + x, cy - y, 1, 1, color)) return 0;
    if (!gdi_dc_fill_rect(hdc, cx - x, cy - y, 1, 1, color)) return 0;
    return 1;
}

/* Midpoint ellipse outline (one-pixel pen), integer 4x-scaled discriminants. */
int gdi_dc_frame_ellipse(u64 hdc, i32 cx, i32 cy, i32 rx, i32 ry, u32 color)
{
    i64 rx2, ry2, x = 0, y = ry;
    i64 dx, dy, d1, d2;
    if (rx < 0 || ry < 0) return 0;
    if (rx == 0 || ry == 0) {
        if (rx == 0 && ry == 0) return gdi_dc_fill_rect(hdc, cx, cy, 1, 1, color);
        if (rx == 0) return gdi_dc_fill_rect(hdc, cx, cy - ry, 1, 2 * ry + 1, color);
        return gdi_dc_fill_rect(hdc, cx - rx, cy, 2 * rx + 1, 1, color);
    }
    rx2 = (i64)rx * rx;
    ry2 = (i64)ry * ry;
    dx = 0;
    dy = 2 * rx2 * y;
    d1 = 4 * ry2 - 4 * rx2 * ry + rx2;
    while (dx < dy) {
        if (!gd_plot4(hdc, cx, cy, (i32)x, (i32)y, color)) return 0;
        if (d1 < 0) {
            x++;
            dx += 2 * ry2;
            d1 += 4 * dx;
        } else {
            x++;
            y--;
            dx += 2 * ry2;
            dy -= 2 * rx2;
            d1 += 4 * (dx - dy);
        }
    }
    d2 = ry2 * (2 * x + 1) * (2 * x + 1) + 4 * rx2 * (y - 1) * (y - 1) - 4 * rx2 * ry2;
    while (y >= 0) {
        if (!gd_plot4(hdc, cx, cy, (i32)x, (i32)y, color)) return 0;
        if (d2 > 0) {
            y--;
            dy -= 2 * rx2;
            d2 += 4 * (rx2 - dy);
        } else {
            y--;
            x++;
            dx += 2 * ry2;
            dy -= 2 * rx2;
            d2 += 4 * (dx - dy + rx2);
        }
    }
    return 1;
}

/* Scanline filled polygon (even-odd).  pts holds x,y pairs; max 32 edges.
 * Edges are intersected at pixel-center scanlines (y + 0.5) and kept as
 * exact rationals; sample points use doubled x coordinates (2*x). */
typedef struct { i64 num, den; } gd_xfrac;

static i64 gd_floor_div(i64 a, i64 b)
{
    if (a >= 0) return a / b;
    return -((-a + b - 1) / b);
}

static i64 gd_ceil_div(i64 a, i64 b)
{
    if (a >= 0) return (a + b - 1) / b;
    return -((-a) / b);
}

int gdi_dc_fill_polygon(u64 hdc, const i32 *pts, u32 n, u32 color)
{
    u32 i, j, k;
    i32 miny, maxy, y;
    if (!pts || n < 3 || n > 32) return 0;
    miny = maxy = pts[1];
    for (i = 1; i < n; i++) {
        if (pts[2 * i + 1] < miny) miny = pts[2 * i + 1];
        if (pts[2 * i + 1] > maxy) maxy = pts[2 * i + 1];
    }
    for (y = miny; y <= maxy; y++) {
        gd_xfrac xs[32];
        u32 nx = 0;
        i64 ys = 2 * (i64)y + 1;
        for (i = 0; i < n; i++) {
            j = (i + 1) % n;
            i64 x1 = pts[2 * i], y1 = pts[2 * i + 1];
            i64 x2 = pts[2 * j], y2 = pts[2 * j + 1];
            i64 den, num;
            if (!((2 * y1 <= ys && 2 * y2 > ys) || (2 * y2 <= ys && 2 * y1 > ys)))
                continue;
            den = y2 - y1;
            num = 2 * x1 * den + (ys - 2 * y1) * (x2 - x1);
            if (den < 0) { den = -den; num = -num; }
            if (nx < 32) { xs[nx].num = num; xs[nx].den = den; nx++; }
        }
        /* insertion sort intersections by rational value */
        for (i = 1; i < nx; i++) {
            gd_xfrac key = xs[i];
            j = i;
            while (j > 0 && xs[j - 1].num * key.den > key.num * xs[j - 1].den) {
                xs[j] = xs[j - 1];
                j--;
            }
            xs[j] = key;
        }
        for (i = 0; i + 1 < nx; i += 2) {
            i64 start = gd_ceil_div(xs[i].num - xs[i].den, 2 * xs[i].den);
            i64 end = gd_floor_div(xs[i + 1].num - xs[i + 1].den, 2 * xs[i + 1].den);
            if (end >= start) {
                if (!gdi_dc_fill_rect(hdc, (i32)start, y, (i32)(end - start + 1), 1, color))
                    return 0;
            }
        }
        (void)k;
    }
    return 1;
}

int win32k_gdi_draw_selftest(void)
{
    int ok = 1; int dbg = 0; int first = 0;
    u64 bmp, dc;
    i32 w = 0, h = 0;
    u32 bpp = 0;
    u8 *bits = NULL;
    const i32 tri[6] = { 4, 40, 20, 40, 12, 52 };
    const i32 line_pts[6] = { 2, 2, 20, 2, 20, 12 };

    bmp = gdi_create_dib(64, 64, 32, NULL);
    dc = gdi_create_dc(bmp);
    if (!bmp || !dc) ok = 0;
    if (!gdi_bitmap_info(bmp, &w, &h, &bpp, &bits) || w != 64 || h != 64 || bpp != 32) ok = 0;

    dbg = 1;
    /* horizontal line fills contiguous span; neighbours untouched */
    if (!gdi_dc_draw_line(dc, 1, 1, 30, 1, 0x00112233u)) ok = 0;
    if (gdi_get_pixel(bmp, 1, 1) != 0x00112233u || gdi_get_pixel(bmp, 30, 1) != 0x00112233u) ok = 0;
    if (gdi_get_pixel(bmp, 15, 1) != 0x00112233u || gdi_get_pixel(bmp, 15, 2) != 0) ok = 0;

    if (!ok && !first) first = dbg;
    dbg = 2;
    /* diagonal line endpoints and midpoint */
    if (!gdi_dc_draw_line(dc, 2, 5, 20, 23, 0x00445566u)) ok = 0;
    if (gdi_get_pixel(bmp, 2, 5) != 0x00445566u || gdi_get_pixel(bmp, 20, 23) != 0x00445566u) ok = 0;
    if (gdi_get_pixel(bmp, 11, 14) != 0x00445566u) ok = 0;

    if (!ok && !first) first = dbg;
    dbg = 3;
    /* rectangle frame + fill */
    if (!gdi_dc_draw_rect(dc, 4, 28, 20, 36, 0x00778899u, 0)) ok = 0;
    if (gdi_get_pixel(bmp, 4, 28) != 0x00778899u || gdi_get_pixel(bmp, 19, 35) != 0x00778899u) ok = 0;
    if (gdi_get_pixel(bmp, 10, 32) != 0) ok = 0;
    if (!gdi_dc_draw_rect(dc, 24, 28, 30, 34, 0x00aabbccu, 1)) ok = 0;
    if (gdi_get_pixel(bmp, 26, 30) != 0x00aabbccu || gdi_get_pixel(bmp, 30, 30) != 0) ok = 0;

    if (!ok && !first) first = dbg;
    dbg = 4;
    /* filled ellipse: center + extreme top inside, outside empty */
    if (!gdi_dc_fill_ellipse(dc, 44, 12, 10, 6, 0x00ddeeffu)) ok = 0;
    if (gdi_get_pixel(bmp, 44, 12) != 0x00ddeeffu) ok = 0;
    if (gdi_get_pixel(bmp, 44, 6) != 0x00ddeeffu || gdi_get_pixel(bmp, 54, 12) != 0x00ddeeffu) ok = 0;
    if (gdi_get_pixel(bmp, 44, 5) != 0 || gdi_get_pixel(bmp, 55, 12) != 0) ok = 0;

    if (!ok && !first) first = dbg;
    dbg = 5;
    /* frame ellipse: top point and left point set, center empty */
    if (!gdi_dc_frame_ellipse(dc, 44, 44, 10, 8, 0x00123456u)) ok = 0;
    if (gdi_get_pixel(bmp, 44, 36) != 0x00123456u || gdi_get_pixel(bmp, 34, 44) != 0x00123456u) ok = 0;
    if (gdi_get_pixel(bmp, 44, 44) != 0) ok = 0;

    if (!ok && !first) first = dbg;
    dbg = 6;
    /* filled polygon triangle + polyline */
    if (!gdi_dc_fill_polygon(dc, tri, 3, 0x00654321u)) ok = 0;
    if (gdi_get_pixel(bmp, 12, 46) != 0x00654321u || gdi_get_pixel(bmp, 5, 42) != 0) ok = 0;
    if (gdi_get_pixel(bmp, 12, 39) != 0) ok = 0;
    if (!gdi_dc_draw_polyline(dc, line_pts, 3, 0, 0x00ffeeddu)) ok = 0;
    if (gdi_get_pixel(bmp, 20, 12) != 0x00ffeeddu) ok = 0;

    if (!ok && !first) first = dbg;
    dbg = 7;
    if (gdi_dc_put_pixel(dc, 63, 63, 0xcafebabeu) != 1) ok = 0;
    if (gdi_get_pixel(bmp, 63, 63) != 0xcafebabeu) ok = 0;

    if (gdi_select_bitmap(dc, 0) != bmp) ok = 0;
    if (gdi_delete_dc(dc) != 1) ok = 0;
    if (gdi_delete_bitmap(bmp) != 1) ok = 0;

    kprintf("[win32k-gdi-draw] Bresenham line + rect + ellipse fill/frame + polygon + polyline : %s (fail=%d first_step=%d)\n",
            ok ? "PASS" : "FAIL", ok ? 0 : 1, first);
    return ok ? 0 : 1;
}
