/* gdi32_extra.c — NT10 ring3 gdi32 bridge extensions (round 29).
 *
 * Real Win32 APIs whose win32u syscall forms take more arguments than the
 * NT10 kernel's 6-argument syscall ABI (arch.S forwards a1..a6 only):
 *   TextOutW      -> ExtTextOutW(hdc,x,y,0,NULL,str,c,NULL)
 *   ExtTextOutW   -> packed 56-byte descriptor sent through NT10 private
 *                    GDI bridge 0x1F3D; kernel handler unpacks and calls the
 *                    real GDI gdi_dc_ext_text_out (REA 19045
 *                    win32kfull!NtGdiExtTextOutW signature: hdc,x,y,flags,
 *                    rect*, wide string, count, lpDx).
 *   GetTextExtentPoint32W -> private 0x1F09 and convert result to BOOL
 *                    (the old register-only stub returned the width instead
 *                    of TRUE).
 * No CRT is linked; nt_syscall6 comes from user32_syscall_asm.S linked into
 * nt10_gdi32.dll as well.
 */
typedef unsigned int u32;
typedef int i32;
typedef unsigned long long u64;
typedef long long i64;

extern i64 nt_syscall6(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6);

typedef struct {
    u64 hdc;      /* +0  */
    i32 x;        /* +8  */
    i32 y;        /* +12 */
    u32 opts;     /* +16 */
    u32 _pad0;    /* +20 */
    u64 rect;     /* +24 RECT* or NULL */
    u64 wide;     /* +32 LPCWSTR */
    i32 count;    /* +40 character count (or -1) */
    i32 _pad1;    /* +44 */
    u64 dx;       /* +48 LPINT character spacing or NULL */
} gdi_exttext_desc_t;

static i64 gdi_ext_text_out_call(u64 hdc, i32 x, i32 y, u32 opts,
                                 const void *rect, const unsigned short *str,
                                 i32 count, const i32 *dx)
{
    gdi_exttext_desc_t d;
    d.hdc = hdc;
    d.x = x;
    d.y = y;
    d.opts = opts;
    d._pad0 = 0;
    d.rect = (u64)rect;
    d.wide = (u64)str;
    d.count = count;
    d._pad1 = 0;
    d.dx = (u64)dx;
    return nt_syscall6(0x1F3Du, (u64)&d, 0, 0, 0, 0, 0);
}

i32 __stdcall TextOutW(u64 hdc, i32 x, i32 y, const unsigned short *str, i32 count)
{
    return (i32)gdi_ext_text_out_call(hdc, x, y, 0, 0, str, count, 0);
}

i32 __stdcall ExtTextOutW(u64 hdc, i32 x, i32 y, u32 opts, const void *rect,
                          const unsigned short *str, u32 count, const i32 *dx)
{
    return (i32)gdi_ext_text_out_call(hdc, x, y, opts, rect, str, (i32)count, dx);
}

i32 __stdcall GetTextExtentPoint32W(u64 hdc, const unsigned short *str,
                                    i32 count, void *size)
{
    (void)nt_syscall6(0x1F09u, hdc, (u64)str, (u64)(i64)count, (u64)size, 0, 0);
    return size ? 1 : 0;
}
