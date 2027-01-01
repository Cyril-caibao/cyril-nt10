/* compat_more_rtl.c — additional NT10 Rtl* exports (bitmap/hash/string/network/math helpers). */
#include "compat_abi.h"
#define EXPORT __declspec(dllexport)

extern u8 RtlTestBit(TN10_BITMAP *, u32);
extern u8 RtlSetBit(TN10_BITMAP *, u32);
extern u8 RtlClearBit(TN10_BITMAP *, u32);
extern void RtlSetBits(TN10_BITMAP *, u32, u32);
extern void RtlClearBits(TN10_BITMAP *, u32, u32);
extern u32 RtlFindSetBits(TN10_BITMAP *, u32, u32);
extern u32 RtlFindClearBits(TN10_BITMAP *, u32, u32);

/* ---------- RTL_BITMAP_EX (64-bit size, 64-bit buffer) ---------- */
typedef struct { u64 size; u64 *buf; } BX;
static inline u8 bx_test(BX *b, u64 i) { return (b && b->buf && i < b->size) ? (u8)((b->buf[i >> 6] >> (i & 63)) & 1) : 0; }
static inline void bx_set(BX *b, u64 i) { if (b && b->buf && i < b->size) b->buf[i >> 6] |= 1ULL << (i & 63); }
static inline void bx_clr(BX *b, u64 i) { if (b && b->buf && i < b->size) b->buf[i >> 6] &= ~(1ULL << (i & 63)); }
static inline void bx_setval(BX *b, u64 i, int v) { if (v) bx_set(b, i); else bx_clr(b, i); }

EXPORT u8 RtlAreBitsSetEx(BX *b, u64 start, u64 len) { u64 i; for (i = 0; i < len; i++) if (!bx_test(b, start + i)) return 0; return 1; }
EXPORT u8 RtlAreBitsClearEx(BX *b, u64 start, u64 len) { u64 i; for (i = 0; i < len; i++) if (bx_test(b, start + i)) return 0; return 1; }
EXPORT void RtlClearAllBitsEx(BX *b) { if (b && b->buf) memset(b->buf, 0, (u64)((b->size + 63) >> 6) * 8); }
EXPORT void RtlSetAllBitsEx(BX *b) { if (b && b->buf) memset(b->buf, 0xff, (u64)((b->size + 63) >> 6) * 8); }
EXPORT u8 RtlSetBitEx(BX *b, u64 i) { u8 o = bx_test(b, i); bx_set(b, i); return o; }
EXPORT u8 RtlClearBitEx(BX *b, u64 i) { u8 o = bx_test(b, i); bx_clr(b, i); return o; }
EXPORT u8 RtlTestBitEx(BX *b, u64 i) { return bx_test(b, i); }
EXPORT void RtlSetBitsEx(BX *b, u64 start, u64 count) { u64 i; for (i = 0; i < count; i++) bx_set(b, start + i); }
EXPORT void RtlClearBitsEx(BX *b, u64 start, u64 count) { u64 i; for (i = 0; i < count; i++) bx_clr(b, start + i); }
EXPORT u64 RtlNumberOfSetBitsEx(BX *b)
{
    u64 i, n = 0, w;
    if (!b || !b->buf) return 0;
    for (i = 0; i < ((b->size + 63) >> 6); i++) { w = b->buf[i]; while (w) { w &= w - 1; n++; } }
    return n > b->size ? b->size : n;
}
EXPORT u64 RtlNumberOfClearBitsEx(BX *b) { return b ? b->size - RtlNumberOfSetBitsEx(b) : 0; }
EXPORT u64 RtlNumberOfSetBitsInRangeEx(BX *b, u64 start, u64 len) { u64 i, n = 0; for (i = 0; i < len && start + i < b->size; i++) n += bx_test(b, start + i); return n; }
EXPORT u64 RtlNumberOfClearBitsInRange(BX *b, u64 start, u64 len) { u64 i, n = 0; for (i = 0; i < len && start + i < b->size; i++) if (!bx_test(b, start + i)) n++; return n; }
EXPORT u64 RtlNumberOfSetBitsUlongPtr(u64 v) { u64 n = 0; while (v) { v &= v - 1; n++; } return n; }
EXPORT void RtlCopyBitMapEx(BX *src, BX *dst, u64 start)
{
    u64 i, n = src->size < dst->size ? src->size : dst->size;
    for (i = 0; i < n; i++) bx_setval(dst, start + i, bx_test(src, i));
}
EXPORT u8 RtlExtractBitMapEx(BX *src, BX *dst)
{
    u64 i;
    if (!src || !dst) return 0;
    for (i = 0; i < dst->size && i < src->size; i++) bx_setval(dst, i, bx_test(src, i));
    return 1;
}
EXPORT void RtlIntersectBitMapsEx(BX *a, BX *b, BX *out)
{
    u64 i;
    for (i = 0; i < out->size; i++) bx_setval(out, i, bx_test(a, i) && bx_test(b, i));
}
EXPORT u64 RtlFindSetBitsEx(BX *b, u64 number, u64 hint)
{
    u64 i, run = 0, start = 0;
    if (!b || number == 0) return ~0ULL;
    for (i = 0; i < b->size; i++) {
        if (bx_test(b, i)) { if (run == 0) start = i; if (++run == number) return start < hint ? start : start; }
        else run = 0;
    }
    return ~0ULL;
}
EXPORT u64 RtlFindClearBitsEx(BX *b, u64 number, u64 hint)
{
    u64 i, run = 0, start = 0;
    if (!b || number == 0) return ~0ULL;
    for (i = 0; i < b->size; i++) {
        if (!bx_test(b, i)) { if (run == 0) start = i; if (++run == number) return start; }
        else run = 0;
    }
    return ~0ULL;
}
EXPORT u64 RtlFindSetBitsAndClearEx(BX *b, u64 number, u64 hint)
{
    u64 r = RtlFindSetBitsEx(b, number, hint);
    if (r != ~0ULL) RtlClearBitsEx(b, r, number);
    return r;
}
EXPORT u64 RtlFindClearBitsAndSetEx(BX *b, u64 number, u64 hint)
{
    u64 r = RtlFindClearBitsEx(b, number, hint);
    if (r != ~0ULL) RtlSetBitsEx(b, r, number);
    return r;
}
EXPORT u32 RtlFindSetBitsAndClear(TN10_BITMAP *b, u32 number, u32 hint)
{
    u32 r = RtlFindSetBits(b, number, hint);
    if (r != 0xffffffffu) RtlClearBits(b, r, number);
    return r;
}
EXPORT u32 RtlFindClearBitsAndSet(TN10_BITMAP *b, u32 number, u32 hint)
{
    u32 r = RtlFindClearBits(b, number, hint);
    if (r != 0xffffffffu) RtlSetBits(b, r, number);
    return r;
}
EXPORT u8 RtlFindFirstRunClear(TN10_BITMAP *b, u32 *start)
{
    u32 i;
    if (!b || !start) return 0;
    for (i = 0; i < b->SizeOfBitMap; i++) if (!RtlTestBit(b, i)) { *start = i; return 1; }
    return 0;
}
EXPORT u32 RtlFindLongestRunClear(TN10_BITMAP *b, u32 *start)
{
    u32 i, best = 0, bs = 0, run = 0, rs = 0;
    if (!b) return 0;
    for (i = 0; i <= b->SizeOfBitMap; i++) {
        if (i < b->SizeOfBitMap && !RtlTestBit(b, i)) { if (!run) rs = i; run++; }
        else { if (run > best) { best = run; bs = rs; } run = 0; }
    }
    if (start) *start = bs;
    return best;
}
EXPORT u32 RtlFindNextForwardRunClear(TN10_BITMAP *b, u32 from, u32 *start)
{
    u32 i;
    if (!b || !start) return 0;
    for (i = from; i < b->SizeOfBitMap; i++) if (!RtlTestBit(b, i)) { u32 r = i; while (i < b->SizeOfBitMap && !RtlTestBit(b, i)) i++; *start = r; return i - r; }
    return 0;
}
EXPORT u32 RtlFindNextForwardRunClearEx(BX *b, u64 from, u64 *start)
{
    u64 i;
    if (!b || !start) return 0;
    for (i = from; i < b->size; i++) if (!bx_test(b, i)) { u64 r = i; while (i < b->size && !bx_test(b, i)) i++; *start = r; return (u32)(i - r); }
    return 0;
}
EXPORT u32 RtlFindNextForwardRunClearCapped(TN10_BITMAP *b, u32 from, u32 cap, u32 *start)
{
    u32 r = RtlFindNextForwardRunClear(b, from, start);
    return r > cap ? cap : r;
}
EXPORT u32 RtlFindLastBackwardRunClear(TN10_BITMAP *b, u32 from, u32 *start)
{
    int i;
    if (!b || !start) return 0;
    if (from >= b->SizeOfBitMap) from = b->SizeOfBitMap ? b->SizeOfBitMap - 1 : 0;
    for (i = (int)from; i >= 0; i--) if (!RtlTestBit(b, (u32)i)) { u32 e = (u32)i; while (i >= 0 && !RtlTestBit(b, (u32)i)) i--; *start = (u32)(i + 1); return e - (u32)i; }
    return 0;
}
EXPORT u32 RtlFindClearRuns(TN10_BITMAP *b, void *runs, u32 nruns, u32 hint)
{
    u32 i, n = 0; u32 *out = (u32 *)runs; (void)hint;
    if (!b || !out) return 0;
    for (i = 0; i < b->SizeOfBitMap && n < nruns; ) {
        if (!RtlTestBit(b, i)) { u32 s = i; while (i < b->SizeOfBitMap && !RtlTestBit(b, i)) i++; out[n * 2] = s; out[n * 2 + 1] = i - s; n++; }
        else i++;
    }
    return n;
}
EXPORT u32 RtlInterlockedSetBitRun(TN10_BITMAP *b, u32 start, u32 count) { RtlSetBits(b, start, count); return count; }
EXPORT u32 RtlInterlockedClearBitRun(TN10_BITMAP *b, u32 start, u32 count) { RtlClearBits(b, start, count); return count; }
EXPORT u32 RtlInterlockedSetBitRunEx(BX *b, u64 start, u64 count) { RtlSetBitsEx(b, start, count); return (u32)count; }
EXPORT u32 RtlInterlockedClearBitRunEx(BX *b, u64 start, u64 count) { RtlClearBitsEx(b, start, count); return (u32)count; }
EXPORT u32 RtlInterlockedSetClearRun(TN10_BITMAP *b, u32 start, u32 count)
{
    u32 i, old = 0;
    for (i = 0; i < count; i++) { old += RtlTestBit(b, start + i) ? 1 : 0; RtlSetBit(b, start + i); }
    return old;
}

/* ---------- Rtl heap wrappers over kmalloc ---------- */
typedef struct { u64 magic; u64 size; u64 requested; } rtl_heap_hdr_t;
#define RTL_HEAP_MAGIC 0x4e54313048454150ULL
static u64 g_nt10_kernel_heap_handle = 0x4e54313048454150ull;
EXPORT void *RtlCreateHeap(u32 flags, void *base, u64 reserve, u64 commit, void *lock, void *params)
{ (void)flags; (void)base; (void)reserve; (void)commit; (void)lock; (void)params; return &g_nt10_kernel_heap_handle; }
EXPORT u64 RtlDestroyHeap(void *heap) { (void)heap; return 0; }
EXPORT void *RtlAllocateHeap(void *heap, u32 flags, u64 size)
{
    u8 *p; rtl_heap_hdr_t *h;
    (void)heap; (void)flags;
    if (!size) size = 1;
    p = (u8 *)kmalloc(sizeof(rtl_heap_hdr_t) + size);
    if (!p) return 0;
    h = (rtl_heap_hdr_t *)p; h->magic = RTL_HEAP_MAGIC; h->size = size; h->requested = size;
    return p + sizeof(rtl_heap_hdr_t);
}
EXPORT u8 RtlFreeHeap(void *heap, u32 flags, void *ptr)
{
    rtl_heap_hdr_t *h;
    (void)heap; (void)flags;
    if (!ptr) return 0;
    h = (rtl_heap_hdr_t *)((u8 *)ptr - sizeof(rtl_heap_hdr_t));
    if (h->magic != RTL_HEAP_MAGIC) return 0;
    h->magic = 0;
    kfree(h);
    return 1;
}
void *RtlReAllocateHeap(void *heap, u32 flags, void *ptr, u64 size)
{
    u8 *np; rtl_heap_hdr_t *h; u64 old;
    if (!ptr) return RtlAllocateHeap(heap, flags, size);
    h = (rtl_heap_hdr_t *)((u8 *)ptr - sizeof(rtl_heap_hdr_t));
    if (h->magic != RTL_HEAP_MAGIC) return 0;
    old = h->size;
    np = (u8 *)RtlAllocateHeap(heap, flags, size);
    if (!np) return 0;
    memcpy(np, ptr, old < size ? old : size);
    RtlFreeHeap(heap, flags, ptr);
    return np;
}
EXPORT u64 RtlSizeHeap(void *heap, u32 flags, void *ptr)
{
    rtl_heap_hdr_t *h; (void)heap; (void)flags;
    if (!ptr) return 0;
    h = (rtl_heap_hdr_t *)((u8 *)ptr - sizeof(rtl_heap_hdr_t));
    return h->magic == RTL_HEAP_MAGIC ? h->size : 0;
}
EXPORT u32 RtlZeroHeap(void *heap, u32 flags) { (void)heap; (void)flags; return 0; }

/* ---------- network address string conversion ---------- */
static const char g_hex[] = "0123456789abcdef";
static char *t_append_str(char *o, char *end, const char *s) { while (*s && o < end) *o++ = *s++; return o; }
EXPORT char *RtlIpv4AddressToStringA(const u8 *addr, char *s)
{
    u32 i; char *o = s;
    for (i = 0; i < 4; i++) {
        u32 v = addr[i];
        if (v >= 100) *o++ = (char)('0' + v / 100);
        if (v >= 10) *o++ = (char)('0' + (v / 10) % 10);
        *o++ = (char)('0' + v % 10);
        *o++ = i < 3 ? '.' : 0;
    }
    return o;
}
EXPORT u16 *RtlIpv4AddressToStringW(const u8 *addr, u16 *s)
{
    u32 i; u16 *o = s;
    for (i = 0; i < 4; i++) {
        u32 v = addr[i];
        if (v >= 100) *o++ = (u16)('0' + v / 100);
        if (v >= 10) *o++ = (u16)('0' + (v / 10) % 10);
        *o++ = (u16)('0' + v % 10);
        *o++ = i < 3 ? (u16)'.' : 0;
    }
    return o;
}
EXPORT long RtlIpv4AddressToStringExA(const u8 *addr, u16 port, char *s, u32 *size)
{
    char *o = RtlIpv4AddressToStringA(addr, s);
    if (port) { *o++ = ':'; o += ksnprintf(o, 16, "%u", (unsigned)port) - 1; }
    if (size) *size = (u32)(o - s);
    return 0;
}
EXPORT long RtlIpv4AddressToStringExW(const u8 *addr, u16 port, u16 *s, u32 *size)
{
    u16 *o = RtlIpv4AddressToStringW(addr, s);
    if (port) { u32 p = port; char tmp[8]; int n = ksnprintf(tmp, sizeof(tmp), "%u", (unsigned)p), i; *o++ = (u16)':'; for (i = 0; i < n - 1; i++) *o++ = (u16)tmp[i]; }
    if (size) *size = (u32)((o - s) * 2);
    return 0;
}
static int t_parse_ipv4(const char *s, u8 *out)
{
    u32 i, v = 0, n = 0; const char *p = s;
    for (i = 0; i < 4; i++) {
        v = 0;
        while (*p >= '0' && *p <= '9') { v = v * 10 + (u32)(*p - '0'); if (v > 255) return 0; p++; n++; }
        if (n == 0) return 0;
        out[i] = (u8)v; n = 0;
        if (i < 3) { if (*p != '.') return 0; p++; }
    }
    return 1;
}
EXPORT long RtlIpv4StringToAddressA(const char *s, u8 strict, const char **end, u8 *addr)
{
    const char *p = s; u8 tmp[4]; (void)strict;
    if (!t_parse_ipv4(s, tmp)) return STATUS_INVALID_PARAMETER;
    memcpy(addr, tmp, 4);
    if (end) { p = s; while (*p && *p != ':' && *p != ' ') p++; *end = p; }
    return 0;
}
EXPORT long RtlIpv4StringToAddressW(const u16 *s, u8 strict, const u16 **end, u8 *addr)
{
    char a[64]; u32 i; const u16 *p = s;
    for (i = 0; i < 63 && p[i]; i++) a[i] = (char)(p[i] & 0xff);
    a[i] = 0;
    if (!t_parse_ipv4(a, addr)) return STATUS_INVALID_PARAMETER;
    if (end) { const u16 *q = s; while (*q && *q != ':' && *q != ' ') q++; *end = q; }
    (void)strict; return 0;
}
EXPORT long RtlIpv4StringToAddressExA(const char *s, u8 strict, u8 *addr, u16 *port)
{
    const char *p = s; u8 tmp[4]; u32 pv = 0; (void)strict;
    if (!t_parse_ipv4(s, tmp)) return STATUS_INVALID_PARAMETER;
    memcpy(addr, tmp, 4); p = s; while (*p && *p != ':' && *p != ' ') p++;
    if (*p == ':') { p++; while (*p >= '0' && *p <= '9') { pv = pv * 10 + (u32)(*p - '0'); p++; } }
    if (port) *port = (u16)pv;
    return 0;
}
EXPORT long RtlIpv4StringToAddressExW(const u16 *s, u8 strict, u8 *addr, u16 *port)
{
    char a[64]; u32 i; const u16 *p = s;
    for (i = 0; i < 63 && p[i]; i++) a[i] = (char)(p[i] & 0xff);
    a[i] = 0;
    return RtlIpv4StringToAddressExA(a, strict, addr, port);
}
/* compact IPv6 formatting: 8 groups; zero compression for the longest zero run */
EXPORT char *RtlIpv6AddressToStringA(const u8 *addr, char *s)
{
    u16 g[8]; u32 i, best = 0, bestlen = 0, cur = 0, curstart = 0; char *o = s;
    for (i = 0; i < 8; i++) g[i] = (u16)((addr[i * 2] << 8) | addr[i * 2 + 1]);
    for (i = 0; i < 8; i++) { if (g[i] == 0) { if (cur == 0) curstart = i; cur++; if (cur > bestlen) { bestlen = cur; best = curstart; } } else cur = 0; }
    if (bestlen < 2) { bestlen = 0; best = 8; }
    for (i = 0; i < 8; i++) {
        if (bestlen && i == best) { *o++ = ':'; *o++ = ':'; i += bestlen - 1; continue; }
        o += ksnprintf(o, 8, "%x", (unsigned)g[i]) - 1;
        if (i < 7) *o++ = ':';
    }
    *o = 0; return o;
}
EXPORT u16 *RtlIpv6AddressToStringW(const u8 *addr, u16 *s)
{
    char tmp[64]; u32 i; RtlIpv6AddressToStringA(addr, tmp);
    for (i = 0; tmp[i]; i++) s[i] = (u16)(u8)tmp[i];
    s[i] = 0; return s + i;
}
EXPORT long RtlIpv6AddressToStringExA(const u8 *addr, u32 scope, u16 port, char *s, u32 *size)
{
    char *o = RtlIpv6AddressToStringA(addr, s);
    if (scope) { *o++ = '%'; o += ksnprintf(o, 16, "%u", (unsigned)scope) - 1; }
    if (port) { *o++ = ':'; o += ksnprintf(o, 16, "%u", (unsigned)port) - 1; }
    if (size) *size = (u32)(o - s);
    return 0;
}
EXPORT long RtlIpv6AddressToStringExW(const u8 *addr, u32 scope, u16 port, u16 *s, u32 *size)
{
    char tmp[80]; u32 n = (u32)sizeof(tmp), i; RtlIpv6AddressToStringExA(addr, scope, port, tmp, &n);
    for (i = 0; tmp[i]; i++) s[i] = (u16)(u8)tmp[i];
    s[i] = 0; if (size) *size = (i + 1) * 2; return 0;
}
static int t_hexval(u32 c) { if (c >= '0' && c <= '9') return (int)(c - '0'); if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10); if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10); return -1; }
static int t_parse_ipv6(const char *s, u8 *out)
{
    u16 g[8]; u32 ng = 0, i; int dbl = -1; const char *p = s;
    memset(g, 0, sizeof(g));
    if (p[0] == ':' && p[1] == ':') { dbl = 0; p += 2; }
    while (*p) {
        const char *q = p; u32 v = 0, n = 0;
        while (t_hexval((u8)*q) >= 0) { v = (v << 4) | (u32)t_hexval((u8)*q); q++; n++; if (n > 4) return 0; }
        if (!n) break;
        if (ng >= 8) return 0;
        g[ng++] = (u16)v;
        if (*q == ':') { p = q + 1; if (*p == ':' && dbl < 0) { dbl = (int)ng; p++; } }
        else { p = q; break; }
    }
    if (dbl >= 0) {
        u32 tail = ng - (u32)dbl;
        for (i = 0; i < tail; i++) g[7 - i] = g[ng - 1 - i];
        for (i = (u32)dbl; i < 8 - tail; i++) g[i] = 0;
    } else if (ng != 8) return 0;
    for (i = 0; i < 8; i++) { out[i * 2] = (u8)(g[i] >> 8); out[i * 2 + 1] = (u8)g[i]; }
    return 1;
}
EXPORT long RtlIpv6StringToAddressA(const char *s, const char **end, u8 *addr)
{
    char tmp[64]; u32 i;
    for (i = 0; i < 63 && s[i] && s[i] != '%' && s[i] != ' '; i++) tmp[i] = s[i];
    tmp[i] = 0;
    if (!t_parse_ipv6(tmp, addr)) return STATUS_INVALID_PARAMETER;
    if (end) *end = s + i;
    return 0;
}
EXPORT long RtlIpv6StringToAddressW(const u16 *s, const u16 **end, u8 *addr)
{
    char tmp[64]; u32 i;
    for (i = 0; i < 63 && s[i] && s[i] != '%' && s[i] != ' '; i++) tmp[i] = (char)(s[i] & 0xff);
    tmp[i] = 0;
    if (!t_parse_ipv6(tmp, addr)) return STATUS_INVALID_PARAMETER;
    if (end) *end = s + i;
    return 0;
}
EXPORT long RtlIpv6StringToAddressExA(const char *s, u8 *addr, u32 *scope, u16 *port)
{
    const char *end = s; long st = RtlIpv6StringToAddressA(s, &end, addr);
    if (st) return st;
    if (scope) *scope = 0;
    if (port) *port = 0;
    if (*end == '%') { const char *p = end + 1; u32 v = 0; while (*p >= '0' && *p <= '9') { v = v * 10 + (u32)(*p - '0'); p++; } if (scope) *scope = v; end = p; }
    if (*end == ':') { const char *p = end + 1; u32 v = 0; while (*p >= '0' && *p <= '9') { v = v * 10 + (u32)(*p - '0'); p++; } if (port) *port = (u16)v; }
    return 0;
}
EXPORT long RtlIpv6StringToAddressExW(const u16 *s, u8 *addr, u32 *scope, u16 *port)
{
    char tmp[80]; u32 i;
    for (i = 0; i < 79 && s[i]; i++) tmp[i] = (char)(s[i] & 0xff);
    tmp[i] = 0;
    return RtlIpv6StringToAddressExA(tmp, addr, scope, port);
}
EXPORT char *RtlEthernetAddressToStringA(const u8 *addr, char *s)
{
    u32 i; char *o = s;
    for (i = 0; i < 6; i++) { *o++ = g_hex[addr[i] >> 4]; *o++ = g_hex[addr[i] & 15]; *o++ = i < 5 ? '-' : 0; }
    return o;
}
EXPORT u16 *RtlEthernetAddressToStringW(const u8 *addr, u16 *s)
{
    u32 i; u16 *o = s;
    for (i = 0; i < 6; i++) { *o++ = (u16)g_hex[addr[i] >> 4]; *o++ = (u16)g_hex[addr[i] & 15]; *o++ = i < 5 ? (u16)'-' : 0; }
    return o;
}
EXPORT long RtlEthernetStringToAddressA(const char *s, const char **end, u8 *addr)
{
    u32 i; const char *p = s;
    for (i = 0; i < 6; i++) {
        int h = t_hexval((u8)p[0]), l = t_hexval((u8)p[1]);
        if (h < 0 || l < 0) return STATUS_INVALID_PARAMETER;
        addr[i] = (u8)((h << 4) | l); p += 2;
        if (i < 5) { if (*p != '-' && *p != ':') return STATUS_INVALID_PARAMETER; p++; }
    }
    if (end) *end = p;
    return 0;
}
EXPORT long RtlEthernetStringToAddressW(const u16 *s, const u16 **end, u8 *addr)
{
    char tmp[32]; u32 i; const char *ep;
    for (i = 0; i < 31 && s[i]; i++) tmp[i] = (char)(s[i] & 0xff);
    tmp[i] = 0;
    long st = RtlEthernetStringToAddressA(tmp, &ep, addr);
    if (end) *end = s + (ep - tmp);
    return st;
}

/* ---------- misc Rtl helpers ---------- */
EXPORT u32 RtlCaptureStackBackTrace(u32 frames_to_skip, u32 frames_to_capture, void **back_trace, u32 *hash)
{
    u64 fp = (u64)__builtin_frame_address(0); u32 n = 0; (void)frames_to_skip;
    if (!back_trace) return 0;
    while (n < frames_to_capture && fp >= 0x10000 && fp < 0xffff800000000000ull && n < 32) {
        u64 next = *(u64 *)fp, ret = *(u64 *)(fp + 8);
        if (!ret) break;
        back_trace[n++] = (void *)ret;
        if (next <= fp) break;
        fp = next;
    }
    if (hash) { u32 h = 0; u32 i; for (i = 0; i < n; i++) h = h * 33 + (u32)(u64)back_trace[i]; *hash = h; }
    return n;
}
EXPORT void RtlGetCallersAddress(void **caller, void **return_address)
{
    if (caller) *caller = __builtin_return_address(0);
    if (return_address) *return_address = __builtin_return_address(0);
}
EXPORT u64 RtlFindExportedRoutineByName(u8 *base, const char *name)
{
    u32 lfanew, exp_rva, exp_size, n, i, j;
    if (!base || !name || base[0] != 'M' || base[1] != 'Z') return 0;
    lfanew = *(u32 *)(base + 0x3c);
    if (*(u32 *)(base + lfanew) != 0x00004550u) return 0;
    exp_rva = *(u32 *)(base + lfanew + 0x88); exp_size = *(u32 *)(base + lfanew + 0x8c);
    if (!exp_rva || !exp_size) return 0;
    n = *(u32 *)(base + exp_rva + 24);
    for (i = 0; i < n; i++) {
        const char *pn = (const char *)(base + *(u32 *)(base + exp_rva + 32 + i * 4));
        for (j = 0; name[j] && pn[j] && name[j] == pn[j]; j++) {}
        if (!name[j] && !pn[j]) {
            u16 ord = *(u16 *)(base + exp_rva + 36 + i * 2);
            u32 fr = *(u32 *)(base + exp_rva + 28 + ord * 4);
            if (fr >= exp_rva && fr < exp_rva + exp_size) return 0;
            return (u64)(base + fr);
        }
    }
    return 0;
}
EXPORT u8 RtlValidateUnicodeString(u32 flags, const UNICODE_STRING *s)
{
    (void)flags;
    if (!s) return 0;
    if (s->Length & 1) return 0;
    if (s->MaximumLength && s->Length > s->MaximumLength) return 0;
    if (s->Length && !s->Buffer) return 0;
    return 1;
}
EXPORT u8 RtlIsNameLegalDOS8Dot3(const UNICODE_STRING *name, void *oem, u8 *has_ext)
{
    u32 i, base = 0, ext = 0, seen_dot = 0;
    if (!name || !name->Buffer) return 0;
    for (i = 0; i < name->Length / 2; i++) {
        u32 c = name->Buffer[i];
        if (c == '.') { if (seen_dot) return 0; seen_dot = 1; continue; }
        if (c == ' ' || c < 0x20 || c >= 0x7f) return 0;
        if (c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || c == '\\' || c == '/' || c == ':' || c == '+' || c == ',' || c == ';' || c == '=' || c == '[' || c == ']') return 0;
        if (seen_dot) ext++; else base++;
        if (base > 8 || ext > 3) return 0;
    }
    if (!base) return 0;
    if (has_ext) *has_ext = (u8)(ext != 0);
    if (oem) { u8 *o = (u8 *)oem; for (i = 0; i < 11; i++) o[i] = ' '; for (i = 0; i < base; i++) o[i] = (u8)name->Buffer[i]; if (ext) for (i = 0; i < ext; i++) o[8 + i] = (u8)name->Buffer[base + 1 + i]; }
    return 1;
}
EXPORT long RtlConvertSidToUnicodeString(UNICODE_STRING *out, const SID *sid, u8 alloc)
{
    char tmp[128]; u32 n = 0, i, subs; (void)alloc;
    if (!out || !sid) return STATUS_INVALID_PARAMETER;
    n += (u32)ksnprintf(tmp + n, sizeof(tmp) - n, "S-%u-", (unsigned)sid->Revision);
    if (sid->IdentifierAuthority[0] || sid->IdentifierAuthority[1]) n += (u32)ksnprintf(tmp + n, sizeof(tmp) - n, "0x%02x%02x%02x%02x%02x%02x",
        sid->IdentifierAuthority[0], sid->IdentifierAuthority[1], sid->IdentifierAuthority[2], sid->IdentifierAuthority[3], sid->IdentifierAuthority[4], sid->IdentifierAuthority[5]);
    else n += (u32)ksnprintf(tmp + n, sizeof(tmp) - n, "%u", (unsigned)sid->IdentifierAuthority[5]);
    subs = sid->SubAuthorityCount; if (subs > 15) subs = 15;
    for (i = 0; i < subs && n < 120; i++) n += (u32)ksnprintf(tmp + n, sizeof(tmp) - n, "-%u", (unsigned)sid->SubAuthority[i]);
    tmp[n] = 0;
    if (alloc) {
        WCHAR *buf = (WCHAR *)kmalloc((n + 1) * 2); u32 j;
        if (!buf) return STATUS_INSUFFICIENT_RESOURCES;
        for (j = 0; j <= n; j++) buf[j] = (WCHAR)(u8)tmp[j];
        out->Buffer = buf; out->Length = (USHORT)(n * 2); out->MaximumLength = (USHORT)((n + 1) * 2);
    } else {
        if (!out->Buffer || out->MaximumLength < (n + 1) * 2) return STATUS_BUFFER_TOO_SMALL;
        for (i = 0; i <= n; i++) out->Buffer[i] = (WCHAR)(u8)tmp[i];
        out->Length = (USHORT)(n * 2);
    }
    return 0;
}
EXPORT u8 RtlValidRelativeSecurityDescriptor(const void *sd, u32 len, u32 flags)
{
    const u8 *p = (const u8 *)sd; u32 ctl; (void)flags;
    if (!p || len < 20) return 0;
    ctl = p[2] | ((u32)p[3] << 8);
    if (!(ctl & 0x8000)) return 0; /* must be self-relative */
    return 1;
}
EXPORT u32 RtlMapSecurityErrorToNtStatus(long err) { return err == 0 ? 0u : (u32)0xC0000022u; }
EXPORT u64 RtlUdiv128(u64 dividend, u64 divisor, u64 *remainder)
{
    u64 q, r;
    if (!divisor) { if (remainder) *remainder = 0; return ~0ULL; }
    q = dividend / divisor; r = dividend % divisor;
    if (remainder) *remainder = r;
    return q;
}
EXPORT u64 RtlUnsignedMultiplyHigh(u64 a, u64 b)
{
    unsigned __int128 p = (unsigned __int128)a * (unsigned __int128)b;
    return (u64)(p >> 64);
}
EXPORT u8 RtlIsElevatedRid(const void *sid) { const SID *s = (const SID *)sid; return (s && s->SubAuthorityCount) ? (u8)(s->SubAuthority[s->SubAuthorityCount - 1] >= 0x200) : 0; }
EXPORT u8 RtlIsSandboxedToken(void *token) { (void)token; return 0; }
EXPORT u8 RtlIsUntrustedObject(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u8 RtlCapabilityCheck(void *token, const UNICODE_STRING *cap) { (void)token; (void)cap; return 0; }
EXPORT u8 RtlCapabilityCheckForSingleSessionSku(void *token, const UNICODE_STRING *cap) { return RtlCapabilityCheck(token, cap); }
EXPORT u8 RtlCheckTokenCapability(void *token, const void *sid, u8 a3) { (void)token; (void)sid; (void)a3; return 0; }
EXPORT u8 RtlCheckTokenMembership(void *token, const void *sid, u8 *is_member) { (void)token; (void)sid; if (is_member) *is_member = 0; return 1; }
EXPORT u8 RtlCheckTokenMembershipEx(void *token, const void *sid, u32 flags, u8 *is_member) { (void)token; (void)sid; (void)flags; if (is_member) *is_member = 0; return 1; }
EXPORT long RtlQueryElevationFlags(u32 *flags) { if (flags) *flags = 0; return 0; }
EXPORT long RtlGetEnabledExtendedFeatures(u64 mask) { return (long)(mask & 0); }
EXPORT long RtlGetEnabledExtendedAndSupervisorFeatures(u64 *a, u64 *b) { if (a) *a = 0; if (b) *b = 0; return 0; }
EXPORT long RtlLocateSupervisorFeature(u64 a) { (void)a; return -1; }
EXPORT u8 RtlIsServicePackVersionInstalled(u32 sp) { (void)sp; return 0; }
EXPORT u8 RtlIsStateSeparationEnabled(void) { return 0; }
EXPORT u8 RtlIsMultiSessionSku(void) { return 0; }
EXPORT u8 RtlIsMultiUsersInSessionSku(void) { return 0; }
EXPORT u32 RtlOsDeploymentState(void) { return 0; }
EXPORT u32 RtlGetCurrentServiceSessionId(void) { return 0; }
EXPORT u32 RtlGetActiveConsoleId(void) { return 0xffffffffu; }
EXPORT u32 RtlSetActiveConsoleId(u32 id) { (void)id; return 0; }
EXPORT u32 RtlGetConsoleSessionForegroundProcessId(void) { return 0; }
EXPORT u32 RtlSetConsoleSessionForegroundProcessId(u32 pid) { (void)pid; return 0; }
EXPORT u8 RtlCheckPortableOperatingSystem(void) { return 0; }
EXPORT u32 RtlSetPortableOperatingSystem(u8 v) { (void)v; return 0; }
EXPORT u8 RtlIsNormalizedString(u32 form, const WCHAR *s, i32 len) { (void)form; (void)s; (void)len; return 1; }
EXPORT u32 RtlNormalizeString(u32 form, const WCHAR *src, i32 srclen, WCHAR *dst, i32 *dstlen)
{
    i32 n = srclen < 0 ? (i32)t_wcslen16(src) : srclen, i; (void)form;
    if (!dst || !dstlen || *dstlen < n + 1) { if (dstlen) *dstlen = n + 1; return 0x80000005u; }
    for (i = 0; i < n; i++) dst[i] = src[i]; dst[n] = 0; *dstlen = n + 1; return 0;
}
EXPORT u8 RtlIsCloudFilesPlaceholder(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u8 RtlIsPartialPlaceholder(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u8 RtlIsPartialPlaceholderFileHandle(void *h) { (void)h; return 0; }
EXPORT u8 RtlIsPartialPlaceholderFileInfo(void *i, u32 c) { (void)i; (void)c; return 0; }
EXPORT u8 RtlIsNonEmptyDirectoryReparsePointAllowed(u32 tag) { return tag == 0xA0000003u || tag == 0xA000000Cu || tag == 0x8000001Bu; }
EXPORT long RtlFindMessage(void *base, u32 type, u32 lang, u32 id, void **msg) { (void)base; (void)type; (void)lang; (void)id; if (msg) *msg = 0; return STATUS_NOT_FOUND; }
EXPORT u32 RtlCultureNameToLCID(const UNICODE_STRING *name, u32 *flags)
{
    static const WCHAR en[] = { 'e','n','-','U','S',0 }, zh[] = { 'z','h','-','C','N',0 };
    u32 i; (void)flags;
    if (!name) return 0x0409;
    for (i = 0; i < name->Length / 2 && i < 4; i++) {
        WCHAR a = name->Buffer[i], b = (i < 5 ? en[i] : 0);
        if (a != b) break;
    }
    if (name->Length >= 10 && name->Buffer[0] == 'z') return 0x0804;
    return 0x0409;
}
EXPORT u8 RtlCheckRegistryKey(u32 rel, const UNICODE_STRING *path) { (void)rel; (void)path; return 0; }
EXPORT long RtlCreateRegistryKey(u32 rel, const UNICODE_STRING *path) { (void)rel; (void)path; return STATUS_NOT_IMPLEMENTED; }
EXPORT long RtlWriteRegistryValue(u32 rel, const UNICODE_STRING *path, const UNICODE_STRING *val, u32 type, void *data, u32 len) { (void)rel; (void)path; (void)val; (void)type; (void)data; (void)len; return STATUS_NOT_IMPLEMENTED; }
EXPORT long RtlDeleteRegistryValue(u32 rel, const UNICODE_STRING *path, const UNICODE_STRING *val) { (void)rel; (void)path; (void)val; return STATUS_NOT_IMPLEMENTED; }
EXPORT long RtlQueryRegistryValues(u32 rel, const UNICODE_STRING *path, void *qs, void *ctx, void *env) { (void)rel; (void)path; (void)qs; (void)ctx; (void)env; return STATUS_NOT_IMPLEMENTED; }
EXPORT long RtlQueryRegistryValuesEx(u32 rel, const UNICODE_STRING *path, void *qs, void *ctx, void *env) { return RtlQueryRegistryValues(rel, path, qs, ctx, env); }
EXPORT long RtlOpenCurrentUser(u32 access, void **key) { (void)access; if (key) *key = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT long RtlFormatCurrentUserKeyPath(UNICODE_STRING *out) { if (out) { out->Length = 0; out->Buffer = 0; } return STATUS_NOT_IMPLEMENTED; }
