/* reactos_strsafe.c — small ReactOS ntstrsafe/byteswap/overflow helpers.
 * Implements the subset used by the ReactOS RTL network.c port plus the
 * three byte-swap exports from sdk/lib/rtl/byteswap.c and the checked
 * ULONG add/multiply helpers used by its address parser.
 */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)
#ifndef UCHAR
typedef unsigned char UCHAR;
#endif
#ifndef PCHAR
typedef char *PCHAR;
#endif
#ifndef PWCHAR
typedef WCHAR *PWCHAR;
#endif
#ifndef SIZE_T
typedef unsigned long long SIZE_T;
#endif
typedef __builtin_va_list va_list;
#define va_start(ap, last) __builtin_va_start(ap, last)
#define va_arg(ap, type) __builtin_va_arg(ap, type)
#define va_end(ap) __builtin_va_end(ap)

#ifndef STATUS_BUFFER_OVERFLOW
#define STATUS_BUFFER_OVERFLOW 0x80000005u
#endif
#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER 0xC000000Du
#endif

EXPORT USHORT RtlUshortByteSwap(USHORT Source)
{
    return (USHORT)((Source >> 8) | (Source << 8));
}

EXPORT ULONG RtlUlongByteSwap(ULONG Source)
{
    return ((ULONG)RtlUshortByteSwap((USHORT)Source) << 16) |
           RtlUshortByteSwap((USHORT)(Source >> 16));
}

EXPORT ULONGLONG RtlUlonglongByteSwap(ULONGLONG Source)
{
    return ((ULONGLONG)RtlUlongByteSwap((ULONG)Source) << 32) |
           RtlUlongByteSwap((ULONG)(Source >> 32));
}

EXPORT u32 RtlULongAdd(ULONG Augend, ULONG Addend, ULONG *Result)
{
    ULONG r = Augend + Addend;
    if (r < Augend) return STATUS_INVALID_PARAMETER;
    if (Result) *Result = r;
    return 0;
}

EXPORT u32 RtlULongMult(ULONG Multiplicand, ULONG Multiplier, ULONG *Result)
{
    ULONGLONG r = (ULONGLONG)Multiplicand * Multiplier;
    if (r > 0xFFFFFFFFULL) return STATUS_INVALID_PARAMETER;
    if (Result) *Result = (ULONG)r;
    return 0;
}

typedef struct {
    void *buf;
    SIZE_T cap;
    SIZE_T pos;
    int wide;
    int overflow;
} fmt_out_t;

static void fo_char(fmt_out_t *o, u32 c)
{
    if (o->pos + 1 >= o->cap) { o->overflow = 1; return; }
    if (o->wide) ((WCHAR *)o->buf)[o->pos] = (WCHAR)c;
    else ((char *)o->buf)[o->pos] = (char)c;
    o->pos++;
}

static void fo_str(fmt_out_t *o, const void *s, int src_wide)
{
    SIZE_T i = 0;
    if (!s) s = o->wide ? (const void *)L"" : (const void *)"";
    for (;;) {
        u32 c;
        if (src_wide) c = ((const WCHAR *)s)[i];
        else c = ((const char *)s)[i];
        if (!c) break;
        fo_char(o, c);
        i++;
    }
}

static void fo_uint(fmt_out_t *o, unsigned int v, int base)
{
    char tmp[32];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) {
        unsigned int d = v % (unsigned int)base;
        tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= (unsigned int)base;
    }
    while (n > 0) fo_char(o, (u32)(unsigned char)tmp[--n]);
}

static u32 fmt_run(fmt_out_t *o, const void *fmt, int fmt_wide, va_list *ap)
{
    SIZE_T i = 0;
    for (;;) {
        u32 c = fmt_wide ? ((const WCHAR *)fmt)[i] : (unsigned char)((const char *)fmt)[i];
        if (!c) break;
        if (c != '%') { fo_char(o, c); i++; continue; }
        i++;
        c = fmt_wide ? ((const WCHAR *)fmt)[i] : (unsigned char)((const char *)fmt)[i];
        if (c == '%') { fo_char(o, '%'); i++; continue; }
        if (c == 'l' && (fmt_wide ? ((const WCHAR *)fmt)[i + 1] : ((const char *)fmt)[i + 1]) == 's') {
            i++;
            c = 's';
            fo_str(o, va_arg(*ap, const WCHAR *), 1);
            i++;
            continue;
        }
        if (c == 's') {
            fo_str(o, va_arg(*ap, const char *), 0);
            i++;
            continue;
        }
        if (c == 'u' || c == 'd') {
            fo_uint(o, va_arg(*ap, unsigned int), 10);
            i++;
            continue;
        }
        if (c == 'x' || c == 'X') {
            fo_uint(o, va_arg(*ap, unsigned int), 16);
            i++;
            continue;
        }
        if (c == 'c') {
            fo_char(o, (u32)va_arg(*ap, int));
            i++;
            continue;
        }
        /* unknown format: emit as-is */
        fo_char(o, c);
        i++;
    }
    return 0;
}

EXPORT u32 RtlStringCchPrintfExA(char *pszDest, SIZE_T cchDest, char **ppszDestEnd,
                                  SIZE_T *pcchRemaining, u32 dwFlags, const char *pszFormat, ...)
{
    fmt_out_t o;
    va_list ap;
    (void)dwFlags;
    if (!pszDest || !cchDest || !pszFormat) return STATUS_INVALID_PARAMETER;
    o.buf = pszDest; o.cap = cchDest; o.pos = 0; o.wide = 0; o.overflow = 0;
    va_start(ap, pszFormat);
    fmt_run(&o, pszFormat, 0, &ap);
    va_end(ap);
    if (o.cap) {
        if (o.pos >= o.cap) o.pos = o.cap - 1;
        pszDest[o.pos] = 0;
        if (ppszDestEnd) *ppszDestEnd = pszDest + o.pos;
        if (pcchRemaining) *pcchRemaining = o.cap - o.pos;
    }
    return o.overflow ? STATUS_BUFFER_OVERFLOW : 0;
}

EXPORT u32 RtlStringCchPrintfExW(WCHAR *pszDest, SIZE_T cchDest, WCHAR **ppszDestEnd,
                                  SIZE_T *pcchRemaining, u32 dwFlags, const WCHAR *pszFormat, ...)
{
    fmt_out_t o;
    va_list ap;
    (void)dwFlags;
    if (!pszDest || !cchDest || !pszFormat) return STATUS_INVALID_PARAMETER;
    o.buf = pszDest; o.cap = cchDest; o.pos = 0; o.wide = 1; o.overflow = 0;
    va_start(ap, pszFormat);
    fmt_run(&o, pszFormat, 1, &ap);
    va_end(ap);
    if (o.cap) {
        if (o.pos >= o.cap) o.pos = o.cap - 1;
        pszDest[o.pos] = 0;
        if (ppszDestEnd) *ppszDestEnd = pszDest + o.pos;
        if (pcchRemaining) *pcchRemaining = o.cap - o.pos;
    }
    return o.overflow ? STATUS_BUFFER_OVERFLOW : 0;
}

EXPORT u32 RtlStringCchCopyA(char *pszDest, SIZE_T cchDest, const char *pszSrc)
{
    SIZE_T i = 0;
    if (!pszDest || !cchDest || !pszSrc) return STATUS_INVALID_PARAMETER;
    while (i + 1 < cchDest && pszSrc[i]) { pszDest[i] = pszSrc[i]; i++; }
    pszDest[i] = 0;
    return pszSrc[i] ? STATUS_BUFFER_OVERFLOW : 0;
}

EXPORT u32 RtlStringCchCopyW(WCHAR *pszDest, SIZE_T cchDest, const WCHAR *pszSrc)
{
    SIZE_T i = 0;
    if (!pszDest || !cchDest || !pszSrc) return STATUS_INVALID_PARAMETER;
    while (i + 1 < cchDest && pszSrc[i]) { pszDest[i] = pszSrc[i]; i++; }
    pszDest[i] = 0;
    return pszSrc[i] ? STATUS_BUFFER_OVERFLOW : 0;
}

int reactos_strsafe_selftest(void)
{
    int ok = 1;
    char a[64]; WCHAR w[64]; char *ae = 0; WCHAR *we = 0;
    if (RtlUshortByteSwap(0x1234) != 0x3412) ok = 0;
    if (RtlUlongByteSwap(0x12345678u) != 0x78563412u) ok = 0;
    if (RtlUlonglongByteSwap(0x0102030405060708ULL) != 0x0807060504030201ULL) ok = 0;
    {
        ULONG r = 0;
        if (RtlULongAdd(0xFFFFFFF0u, 0x20u, &r) == 0) ok = 0;
        if (RtlULongMult(0x10000u, 0x10000u, &r) == 0) ok = 0;
        if (RtlULongAdd(40u, 2u, &r) != 0 || r != 42) ok = 0;
    }
    if (RtlStringCchPrintfExA(a, sizeof(a), &ae, 0, 0, "%u.%u.%u.%u", 192, 168, 1, 10) != 0) ok = 0;
    if (strlen(a) != 12 || memcmp(a, "192.168.1.10", 13) != 0) ok = 0;
    if (RtlStringCchPrintfExW(w, 64, &we, 0, 0, L"::%ls%u.%u", L"ffff:", 192, 2) != 0) ok = 0;
    if (we != w + 12) ok = 0;
    if (memcmp(w, L"::ffff:192.2", 13 * 2) != 0) ok = 0;
    if (RtlStringCchCopyA(a, 5, "abcdef") == 0) ok = 0;
    if (a[4] != 0 || memcmp(a, "abcd", 5) != 0) ok = 0;
    kprintf("[reactos-port] RTL safe string/byte-swap/ULONG overflow helpers : %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
