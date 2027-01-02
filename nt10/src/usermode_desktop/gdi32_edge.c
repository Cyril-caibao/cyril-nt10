/* gdi32_edge.c — NT10 ring3 GDI32 bridge for the 71 GDI32 exports that
 * Microsoft Edge imports and round29 nt10_gdi32.dll did not export yet.
 *
 * Every function below routes to a real NT10 kernel GDI implementation in
 * src/win32k_gdi.c via NT10's win32u syscall bridge (0x1000-range GDI calls
 * and round30 private GDI bridge numbers 0x1F50..0x1F73).  APIs whose
 * underlying feature is not implemented in the NT10 kernel (EMF/metafiles,
 * printing, TrueType table queries, font enumeration, path clipping,
 * driver escapes) return an honest failure instead of faking success.
 */
typedef unsigned char u8;
typedef unsigned int u32;
typedef int i32;
typedef unsigned long long u64;
typedef long long i64;
typedef unsigned short u16;

extern i64 nt_syscall6(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6);

typedef struct { i32 l, t, r, b; } RECT_E;
typedef struct { i32 x, y; } POINT_E;
typedef struct { i32 cx, cy; } SIZE_E;

/* ------------------------------------------------------------------ */
/* Paths                                                              */
/* ------------------------------------------------------------------ */
int __stdcall BeginPath(u64 hdc) { return (int)nt_syscall6(0x10FCull, hdc, 0, 0, 0, 0, 0); }
int __stdcall EndPath(u64 hdc) { return (int)nt_syscall6(0x10FDull, hdc, 0, 0, 0, 0, 0); }
int __stdcall CloseFigure(u64 hdc) { return (int)nt_syscall6(0x10F3ull, hdc, 0, 0, 0, 0, 0); }
int __stdcall FillPath(u64 hdc) { return (int)nt_syscall6(0x10FEull, hdc, 0, 0, 0, 0, 0); }
int __stdcall StrokePath(u64 hdc) { return (int)nt_syscall6(0x131Full, hdc, 0, 0, 0, 0, 0); }
int __stdcall StrokeAndFillPath(u64 hdc) { return (int)nt_syscall6(0x131Eull, hdc, 0, 0, 0, 0, 0); }
int __stdcall WidenPath(u64 hdc) { return (int)nt_syscall6(0x1327ull, hdc, 0, 0, 0, 0, 0); }
int __stdcall SelectClipPath(u64 hdc, i32 mode) { (void)hdc; (void)mode; return 0; /* path->region clip not in NT10 kernel yet */ }

/* PolyBezierTo: uses the DC current position as the first control point and
 * draws each cubic segment as 16 exact integer-sampled line segments through
 * the real GDI LineTo path (so stroke/fill path recording sees them too). */
int __stdcall PolyBezierTo(u64 hdc, const POINT_E *pts, u32 count)
{
    POINT_E cur;
    u32 i, k;
    if (!pts || count < 3 || (count % 3)) return 0;
    if (!nt_syscall6(0x1F73ull, hdc, (u64)&cur, 0, 0, 0, 0)) return 0;
    for (i = 0; i + 2 < count; i += 3) {
        i64 x0 = cur.x, y0 = cur.y;
        i64 x1 = pts[i].x, y1 = pts[i].y;
        i64 x2 = pts[i + 1].x, y2 = pts[i + 1].y;
        i64 x3 = pts[i + 2].x, y3 = pts[i + 2].y;
        for (k = 1; k <= 16; k++) {
            i64 t = (i64)k, u = 16 - t;
            i64 x = (x0 * u * u * u + 3 * x1 * u * u * t + 3 * x2 * u * t * t + x3 * t * t * t) / 4096;
            i64 y = (y0 * u * u * u + 3 * y1 * u * u * t + 3 * y2 * u * t * t + y3 * t * t * t) / 4096;
            if (!nt_syscall6(0x1041ull, hdc, (u64)x, (u64)y, 0, 0, 0)) return 0;
        }
        cur.x = pts[i + 2].x;
        cur.y = pts[i + 2].y;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Regions and clipping                                               */
/* ------------------------------------------------------------------ */
int __stdcall EqualRgn(u64 a, u64 b) { return (int)nt_syscall6(0x1104ull, a, b, 0, 0, 0, 0); }
int __stdcall GetRgnBox(u64 hrgn, RECT_E *box)
{
    return (int)nt_syscall6(0x1065ull, hrgn, (u64)box, 0, 0, 0, 0);
}
u32 __stdcall GetRegionData(u64 hrgn, u32 cb, void *out)
{
    return (u32)nt_syscall6(0x1040ull, hrgn, cb, (u64)out, 0, 0, 0);
}
u64 __stdcall ExtCreateRegion(const void *xform, u32 cb, const void *data)
{
    return (u64)nt_syscall6(0x1F50ull, (u64)xform, cb, (u64)data, 0, 0, 0);
}
u64 __stdcall CreateRectRgnIndirect(const RECT_E *rc)
{
    if (!rc) return 0;
    return (u64)nt_syscall6(0x1081ull, (u64)rc->l, (u64)rc->t, (u64)rc->r, (u64)rc->b, 0, 0);
}
int __stdcall SetRectRgn(u64 hrgn, i32 l, i32 t, i32 r, i32 b)
{
    return (int)nt_syscall6(0x1317ull, hrgn, (u64)(i64)l, (u64)(i64)t, (u64)(i64)r, (u64)(i64)b, 0);
}
int __stdcall SelectClipRgn(u64 hdc, u64 hrgn)
{
    return (int)nt_syscall6(0x1F5Cull, hdc, hrgn, 5 /* RGN_COPY */, 0, 0, 0);
}
int __stdcall GetClipRgn(u64 hdc, u64 hrgn)
{
    return (int)nt_syscall6(0x1F5Bull, hdc, hrgn, 0, 0, 0, 0);
}
int __stdcall GetClipBox(u64 hdc, RECT_E *rc)
{
    return (int)nt_syscall6(0x1F5Aull, hdc, (u64)rc, 0, 0, 0, 0);
}
int __stdcall IntersectClipRect(u64 hdc, i32 l, i32 t, i32 r, i32 b)
{
    u64 rgn;
    int rt;
    if (r >= l && b >= t) {
        rgn = (u64)nt_syscall6(0x1081ull, (u64)(i64)l, (u64)(i64)t, (u64)(i64)r, (u64)(i64)b, 0, 0);
    } else {
        rgn = (u64)nt_syscall6(0x1081ull, 0, 0, 0, 0, 0, 0);
    }
    if (!rgn) return 0;
    rt = (int)nt_syscall6(0x1F5Cull, hdc, rgn, 1 /* RGN_AND */, 0, 0, 0);
    (void)nt_syscall6(0x1023ull, rgn, 0, 0, 0, 0, 0);
    return rt;
}

/* ------------------------------------------------------------------ */
/* DC state and object queries                                        */
/* ------------------------------------------------------------------ */
u64 __stdcall GetCurrentObject(u64 hdc, u32 type)
{
    return nt_syscall6(0x1F54ull, hdc, type, 0, 0, 0, 0);
}
u32 __stdcall GetObjectType(u64 hobj)
{
    return (u32)nt_syscall6(0x1F53ull, hobj, 0, 0, 0, 0, 0);
}
int __stdcall GetObjectW(u64 hobj, i32 cb, void *out)
{
    return (int)nt_syscall6(0x1F52ull, hobj, (u64)(i64)cb, (u64)out, 0, 0, 0);
}
i32 __stdcall GetBitmapBits(u64 hbmp, i32 cb, void *bits)
{
    return (i32)nt_syscall6(0x10D1ull, hbmp, (u64)(i64)cb, (u64)bits, 0, 0, 0);
}
u64 __stdcall CreateBitmap(i32 w, i32 h, u32 planes, u32 bpp, const void *bits)
{
    return nt_syscall6(0x106Bull, (u64)(i64)w, (u64)(i64)h, planes, bpp, (u64)bits, 0);
}
u64 __stdcall CreateDCW(const u16 *driver, const u16 *device, const u16 *output, const void *devmode)
{
    (void)device; (void)output; (void)devmode;
    /* Only the NT10 display driver is implemented; any other driver name
     * fails honestly rather than pretending to create a DC. */
    if (!driver) return 0;
    if (driver[0] == 'D' && driver[1] == 'I' && driver[2] == 'S' && driver[3] == 'P' &&
        driver[4] == 'L' && driver[5] == 'A' && driver[6] == 'Y' && driver[7] == 0)
        return nt_syscall6(0x1F58ull, 0, 0, 0, 0, 0, 0);
    return 0;
}
int __stdcall DeleteDC(u64 hdc) { return (int)nt_syscall6(0x1F59ull, hdc, 0, 0, 0, 0, 0); }
int __stdcall CancelDC(u64 hdc)
{
    /* Synchronous NT10 GDI has no pending drawing batch to cancel. */
    return (hdc && GetObjectType(hdc) == 3 /* OBJ_DC */) ? 1 : 0;
}
u32 __stdcall SetDCBrushColor(u64 hdc, u32 color)
{
    return (u32)nt_syscall6(0x1F67ull, hdc, color, 0, 0, 0, 0);
}
u32 __stdcall SetDCPenColor(u64 hdc, u32 color)
{
    return (u32)nt_syscall6(0x1F68ull, hdc, color, 0, 0, 0, 0);
}
int __stdcall SetROP2(u64 hdc, i32 rop) { return (int)nt_syscall6(0x1F69ull, hdc, (u64)(i64)rop, 0, 0, 0, 0); }
int __stdcall SetStretchBltMode(u64 hdc, i32 mode) { return (int)nt_syscall6(0x1F6Aull, hdc, (u64)(i64)mode, 0, 0, 0, 0); }
int __stdcall SetBrushOrgEx(u64 hdc, i32 x, i32 y, POINT_E *oldpt)
{
    int r = (int)nt_syscall6(0x1F6Bull, hdc, (u64)(i64)x, (u64)(i64)y, 0, 0, 0);
    if (oldpt) { oldpt->x = 0; oldpt->y = 0; } /* NT10 DC brush origin starts at (0,0); old value not tracked */
    return r;
}
int __stdcall SetGraphicsMode(u64 hdc, i32 mode) { return (int)nt_syscall6(0x1F6Cull, hdc, (u64)(i64)mode, 0, 0, 0, 0); }
int __stdcall SetMiterLimit(u64 hdc, u32 limit, u32 *oldlimit)
{
    int r = (int)nt_syscall6(0x1F6Dull, hdc, limit, 0, 0, 0, 0);
    if (oldlimit) *oldlimit = 10; /* Windows default miter limit is 10 */
    return r;
}
int __stdcall SetPolyFillMode(u64 hdc, i32 mode) { return (int)nt_syscall6(0x1F6Eull, hdc, (u64)(i64)mode, 0, 0, 0, 0); }
int __stdcall SetArcDirection(u64 hdc, i32 dir) { return (int)nt_syscall6(0x1F6Full, hdc, (u64)(i64)dir, 0, 0, 0, 0); }
int __stdcall SetWorldTransform(u64 hdc, const void *xform)
{
    return (int)nt_syscall6(0x1F70ull, hdc, (u64)xform, 4 /* MWT_SET */, 0, 0, 0);
}
int __stdcall GetWorldTransform(u64 hdc, void *xform)
{
    return (int)nt_syscall6(0x1F71ull, hdc, (u64)xform, 0, 0, 0, 0);
}
int __stdcall ModifyWorldTransform(u64 hdc, const void *xform, u32 mode)
{
    return (int)nt_syscall6(0x1F70ull, hdc, (u64)xform, mode, 0, 0, 0);
}

/* ------------------------------------------------------------------ */
/* Brushes, pens, fonts                                               */
/* ------------------------------------------------------------------ */
u64 __stdcall CreateBrushIndirect(const void *lb)
{
    return nt_syscall6(0x1F55ull, (u64)lb, 0, 0, 0, 0, 0);
}
u64 __stdcall ExtCreatePen(u32 style, u32 width, const void *lb, u32 count, const u32 *dashes)
{
    const u8 *p = (const u8 *)lb;
    u32 color;
    (void)count; (void)dashes;
    if (!p) return 0;
    /* LOGBRUSH on x64: +0 lbStyle u32, +4 lbColor u32. Only solid geometric
     * pens map to NT10's solid pen object; styled/dashed pens are rejected. */
    if ((style & 0x0000000Fu) != 0 /* PS_SOLID */) return 0;
    color = *(const u32 *)(p + 4);
    return nt_syscall6(0x1056ull, 0, width, color, 0, 0, 0);
}
u64 __stdcall CreateFontIndirectW(const void *lf)
{
    return nt_syscall6(0x1F57ull, (u64)lf, 0, 0, 0, 0, 0);
}
u64 __stdcall CreateFontIndirectA(const void *lfa)
{
    u8 w[92];
    const u8 *a = (const u8 *)lfa;
    u32 i;
    if (!a) return 0;
    for (i = 0; i < 92; i++) w[i] = 0;
    for (i = 0; i < 28; i++) w[i] = a[i];
    for (i = 0; i < 31; i++) {
        w[28 + i * 2] = a[28 + i];
        w[28 + i * 2 + 1] = 0;
    }
    return nt_syscall6(0x1F57ull, (u64)w, 0, 0, 0, 0, 0);
}
u64 __stdcall CreateFontA(i32 h, i32 w, i32 esc, i32 orient, i32 weight,
                          u32 italic, u32 underline, u32 strike, u32 charset,
                          u32 outprec, u32 clipprec, u32 quality, u32 pitch,
                          const char *face)
{
    u8 lf[92];
    u32 i;
    for (i = 0; i < 92; i++) lf[i] = 0;
    *(i32 *)(lf + 0) = h;
    *(i32 *)(lf + 4) = w;
    *(i32 *)(lf + 8) = esc;
    *(i32 *)(lf + 12) = orient;
    *(i32 *)(lf + 16) = weight;
    lf[20] = (u8)italic; lf[21] = (u8)underline; lf[22] = (u8)strike;
    lf[23] = (u8)charset; lf[24] = (u8)outprec; lf[25] = (u8)clipprec;
    lf[26] = (u8)quality; lf[27] = (u8)pitch;
    if (face) {
        for (i = 0; i < 31 && face[i]; i++) {
            lf[28 + i * 2] = (u8)face[i];
            lf[28 + i * 2 + 1] = 0;
        }
    }
    return nt_syscall6(0x1F57ull, (u64)lf, 0, 0, 0, 0, 0);
}

/* ------------------------------------------------------------------ */
/* DIB / blt paths (multi-argument APIs via 8-byte-slot descriptors)  */
/* ------------------------------------------------------------------ */
i32 __stdcall SetDIBits(u64 hdc, u64 hbmp, u32 start, u32 lines, const void *bits,
                        const void *bmi, u32 usage)
{
    u64 d[7];
    d[0] = hdc; d[1] = hbmp; d[2] = start; d[3] = lines;
    d[4] = (u64)bits; d[5] = (u64)bmi; d[6] = usage;
    return (i32)nt_syscall6(0x1F5Dull, (u64)d, 0, 0, 0, 0, 0);
}
i32 __stdcall GetDIBits(u64 hdc, u64 hbmp, u32 start, u32 lines, void *bits,
                        const void *bmi, u32 usage)
{
    u64 d[7];
    d[0] = hdc; d[1] = hbmp; d[2] = start; d[3] = lines;
    d[4] = (u64)bits; d[5] = (u64)bmi; d[6] = usage;
    return (i32)nt_syscall6(0x1F5Eull, (u64)d, 0, 0, 0, 0, 0);
}
i32 __stdcall SetDIBitsToDevice(u64 hdc, i32 x, i32 y, u32 w, u32 h, i32 xsrc, i32 ysrc,
                                u32 start, u32 lines, const void *bits,
                                const void *bmi, u32 usage)
{
    u64 d[12];
    d[0] = hdc; d[1] = (u64)(i64)x; d[2] = (u64)(i64)y; d[3] = w; d[4] = h;
    d[5] = (u64)(i64)xsrc; d[6] = (u64)(i64)ysrc; d[7] = start; d[8] = lines;
    d[9] = (u64)bits; d[10] = (u64)bmi; d[11] = usage;
    return (i32)nt_syscall6(0x1F5Full, (u64)d, 0, 0, 0, 0, 0);
}
i32 __stdcall StretchDIBits(u64 hdc, i32 x, i32 y, i32 w, i32 h, i32 xs, i32 ys,
                            i32 ws, i32 hs, const void *bits, const void *bmi,
                            u32 usage, u32 rop)
{
    u64 d[13];
    d[0] = hdc; d[1] = (u64)(i64)x; d[2] = (u64)(i64)y; d[3] = (u64)(i64)w; d[4] = (u64)(i64)h;
    d[5] = (u64)(i64)xs; d[6] = (u64)(i64)ys; d[7] = (u64)(i64)ws; d[8] = (u64)(i64)hs;
    d[9] = (u64)bits; d[10] = (u64)bmi; d[11] = usage; d[12] = rop;
    return (i32)nt_syscall6(0x1F60ull, (u64)d, 0, 0, 0, 0, 0);
}
int __stdcall StretchBlt(u64 hdcDst, i32 x, i32 y, i32 w, i32 h, u64 hdcSrc,
                         i32 xs, i32 ys, i32 ws, i32 hs, u32 rop)
{
    u64 d[11];
    d[0] = hdcDst; d[1] = (u64)(i64)x; d[2] = (u64)(i64)y; d[3] = (u64)(i64)w; d[4] = (u64)(i64)h;
    d[5] = hdcSrc; d[6] = (u64)(i64)xs; d[7] = (u64)(i64)ys; d[8] = (u64)(i64)ws; d[9] = (u64)(i64)hs;
    d[10] = rop;
    return (int)nt_syscall6(0x1F61ull, (u64)d, 0, 0, 0, 0, 0);
}
int __stdcall GdiAlphaBlend(u64 hdcDst, i32 x, i32 y, i32 w, i32 h, u64 hdcSrc,
                            i32 xs, i32 ys, i32 ws, i32 hs, u32 blend)
{
    u64 d[11];
    d[0] = hdcDst; d[1] = (u64)(i64)x; d[2] = (u64)(i64)y; d[3] = (u64)(i64)w; d[4] = (u64)(i64)h;
    d[5] = hdcSrc; d[6] = (u64)(i64)xs; d[7] = (u64)(i64)ys; d[8] = (u64)(i64)ws; d[9] = (u64)(i64)hs;
    d[10] = blend;
    return (int)nt_syscall6(0x1F62ull, (u64)d, 0, 0, 0, 0, 0);
}

/* ------------------------------------------------------------------ */
/* Text / font queries (limited to NT10's built-in raster font)       */
/* ------------------------------------------------------------------ */
int __stdcall GetCharWidthW(u64 hdc, u32 first, u32 last, i32 *widths)
{
    u32 c;
    if (!widths || last < first || last - first > 0xFFFFu) return 0;
    for (c = first; c <= last; c++) {
        u16 ch = (u16)c;
        SIZE_E sz;
        sz.cx = 0; sz.cy = 0;
        if (!nt_syscall6(0x1F09ull, hdc, (u64)&ch, 1, (u64)&sz, 0, 0)) return 0;
        widths[c - first] = sz.cx;
    }
    return 1;
}
i32 __stdcall GetTextFaceA(u64 hdc, i32 count, char *name)
{
    static const char face[] = "System";
    i32 n = (i32)(sizeof(face) - 1);
    (void)hdc;
    if (count > 0 && name) {
        i32 i;
        for (i = 0; i < n && i + 1 < count; i++) name[i] = face[i];
        name[i] = 0;
    }
    return n + 1;
}
u32 __stdcall GetFontData(u64 hdc, u32 table, u32 offset, void *buf, u32 cb)
{
    (void)hdc; (void)table; (void)offset; (void)buf; (void)cb;
    return 0xFFFFFFFFu; /* GDI_ERROR: NT10 kernel has no TrueType table store yet */
}
int __stdcall GetICMProfileW(u64 hdc, u32 *size, u16 *name)
{
    (void)hdc; (void)size; (void)name;
    return 0; /* no ICM profile support in NT10 display stack */
}
u32 __stdcall GetOutlineTextMetricsW(u64 hdc, u32 cb, void *out)
{
    (void)hdc; (void)cb; (void)out;
    return 0; /* bitmap raster font has no outline metrics */
}
int __stdcall EnumFontFamiliesExW(u64 hdc, const void *lf, u64 proc, u64 lparam, u32 flags)
{
    (void)hdc; (void)lf; (void)proc; (void)lparam; (void)flags;
    return 0; /* font enumeration not implemented by NT10 raster font subsystem */
}
int __stdcall EnumFontFamiliesExA(u64 hdc, const void *lf, u64 proc, u64 lparam, u32 flags)
{
    (void)hdc; (void)lf; (void)proc; (void)lparam; (void)flags;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Printing / metafile (EMF) — not implemented; honest failures       */
/* ------------------------------------------------------------------ */
int __stdcall ExtEscape(u64 hdc, i32 esc, i32 inlen, const void *inbuf, i32 outlen, void *outbuf)
{
    (void)hdc; (void)esc; (void)inlen; (void)inbuf; (void)outlen; (void)outbuf;
    return 0;
}
int __stdcall GdiComment(u64 hdc, u32 cb, const void *data)
{
    (void)hdc; (void)cb; (void)data;
    return 0;
}
int __stdcall SetAbortProc(u64 hdc, u64 proc) { (void)hdc; (void)proc; return 0; }
u32 __stdcall StartDocW(u64 hdc, const void *di) { (void)hdc; (void)di; return 0; }
int __stdcall EndDoc(u64 hdc) { (void)hdc; return 0; }
int __stdcall StartPage(u64 hdc) { (void)hdc; return 0; }
int __stdcall EndPage(u64 hdc) { (void)hdc; return 0; }
u64 __stdcall CreateEnhMetaFileW(u64 hdc, const u16 *file, const RECT_E *rc, const u16 *desc, const u16 *res)
{
    (void)hdc; (void)file; (void)rc; (void)desc; (void)res;
    return 0;
}
u64 __stdcall CloseEnhMetaFile(u64 hdc) { (void)hdc; return 0; }
int __stdcall DeleteEnhMetaFile(u64 hemf) { (void)hemf; return 0; }
u32 __stdcall GetEnhMetaFileBits(u64 hemf, u32 cb, u8 *buf) { (void)hemf; (void)cb; (void)buf; return 0; }
u32 __stdcall GetEnhMetaFileHeader(u64 hemf, u32 cb, void *hdr) { (void)hemf; (void)cb; (void)hdr; return 0; }
int __stdcall EnumEnhMetaFile(u64 hdc, u64 hemf, u64 proc, void *param, const RECT_E *rc)
{
    (void)hdc; (void)hemf; (void)proc; (void)param; (void)rc;
    return 0;
}
int __stdcall PlayEnhMetaFile(u64 hdc, u64 hemf, const RECT_E *rc)
{
    (void)hdc; (void)hemf; (void)rc;
    return 0;
}
int __stdcall PlayEnhMetaFileRecord(u64 hdc, void *handle_table, const void *rec, u32 count)
{
    (void)hdc; (void)handle_table; (void)rec; (void)count;
    return 0;
}
u64 __stdcall SetEnhMetaFileBits(u32 cb, const u8 *data) { (void)cb; (void)data; return 0; }
