/* compat_crt.c — CRT exports present in Windows 10 ntoskrnl (string/wide/printf/qsort/itoa/path/misc). */
#include "compat_abi.h"
#define EXPORT __declspec(dllexport)
#pragma code_seg("PAGE")
int _fltused = 1;
extern int kvsnprintf(char *buf, u64 cap, const char *fmt, __builtin_va_list ap);
extern u64 strlen(const char *s);
extern int strcmp(const char *a, const char *b);
extern int memcmp(const void *a, const void *b, u64 n);
extern void *memcpy(void *d, const void *s, u64 n);
extern void *memset(void *d, int c, u64 n);
extern void *memmove(void *d, const void *s, u64 n);
extern void console_puts(const char *s);

/* ---------- narrow string helpers ---------- */
EXPORT void *memchr(const void *s, int c, u64 n)
{ const u8 *p = (const u8 *)s; while (n--) { if (*p == (u8)c) return (void *)p; p++; } return 0; }
EXPORT int memcpy_s(void *d, u64 dn, const void *s, u64 n)
{ if (!d) return 87; if (n > dn) { if (d && dn) memset(d, 0, dn); return 34; } if (s && n) memcpy(d, s, n); return 0; }
EXPORT int memmove_s(void *d, u64 dn, const void *s, u64 n)
{ if (!d) return 87; if (n > dn) { if (d && dn) memset(d, 0, dn); return 34; } if (s && n) memmove(d, s, n); return 0; }
EXPORT char *strchr(const char *s, int c) { while (s && *s) { if (*s == (char)c) return (char *)s; s++; } return c == 0 ? (char *)s : 0; }
EXPORT char *strrchr(const char *s, int c) { const char *last = 0; while (s && *s) { if (*s == (char)c) last = s; s++; } return (char *)(c == 0 ? s : last); }
EXPORT char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++) != 0) {} return r; }
EXPORT int strcpy_s(char *d, u64 dn, const char *s) { u64 n; if (!d || !s) return 87; n = strlen(s) + 1; if (n > dn) { if (dn) d[0] = 0; return 34; } memcpy(d, s, n); return 0; }
EXPORT char *strncpy(char *d, const char *s, u64 n) { u64 i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
EXPORT int strncpy_s(char *d, u64 dn, const char *s, u64 n) { u64 i = 0; if (!d || !s) return 87; if (dn == 0) return 87; for (; i < n && i + 1 < dn && s[i]; i++) d[i] = s[i]; d[i] = 0; return 0; }
EXPORT char *strcat(char *d, const char *s) { char *r = d; while (*d) d++; while ((*d++ = *s++) != 0) {} return r; }
EXPORT int strcat_s(char *d, u64 dn, const char *s) { u64 dl, sl; if (!d || !s) return 87; dl = strlen(d); sl = strlen(s); if (dl + sl + 1 > dn) { if (dn) d[0] = 0; return 34; } memcpy(d + dl, s, sl + 1); return 0; }
EXPORT char *strncat(char *d, const char *s, u64 n) { char *r = d; while (*d) d++; while (n-- && *s) *d++ = *s++; *d = 0; return r; }
EXPORT int strncat_s(char *d, u64 dn, const char *s, u64 n) { u64 dl = 0, sl = 0; if (!d || !s) return 87; while (d[dl]) dl++; while (sl < n && s[sl]) sl++; if (dl + sl + 1 > dn) { if (dn) d[0] = 0; return 34; } memcpy(d + dl, s, sl); d[dl + sl] = 0; return 0; }
EXPORT int strncmp(const char *a, const char *b, u64 n) { while (n--) { if (*a != *b) return (int)(u8)*a - (int)(u8)*b; if (!*a) return 0; a++; b++; } return 0; }
EXPORT u64 strnlen(const char *s, u64 n) { u64 i = 0; while (i < n && s[i]) i++; return i; }
EXPORT u64 strspn(const char *s, const char *set)
{ u64 n = 0; while (s[n]) { const char *p = set; while (*p && *p != s[n]) p++; if (!*p) break; n++; } return n; }
EXPORT char *strstr(const char *h, const char *n)
{ u64 nl; if (!n || !*n) return (char *)h; nl = strlen(n); while (h && *h) { if (strncmp(h, n, nl) == 0) return (char *)h; h++; } return 0; }
EXPORT char *strtok_s(char *str, const char *delim, char **ctx)
{ char *s = str ? str : (ctx ? *ctx : 0); if (!s) return 0; while (*s) { const char *p = delim; while (*p && *p != *s) p++; if (!*p) break; s++; } if (!*s) { if (ctx) *ctx = 0; return 0; } char *start = s; while (*s) { const char *p = delim; while (*p && *p != *s) p++; if (*p) break; s++; } if (*s) { *s = 0; if (ctx) *ctx = s + 1; } else if (ctx) *ctx = 0; return start; }

/* ---------- wide string ---------- */
EXPORT u64 wcslen(const WCHAR *s) { u64 n = 0; while (s && s[n]) n++; return n; }
EXPORT WCHAR *wcschr(const WCHAR *s, WCHAR c) { while (s && *s) { if (*s == c) return (WCHAR *)s; s++; } return c == 0 ? (WCHAR *)s : 0; }
EXPORT WCHAR *wcsrchr(const WCHAR *s, WCHAR c) { const WCHAR *last = 0; while (s && *s) { if (*s == c) last = s; s++; } return (WCHAR *)(c == 0 ? s : last); }
EXPORT int wcscmp(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) { a++; b++; } return (int)*a - (int)*b; }
EXPORT int wcsncmp(const WCHAR *a, const WCHAR *b, u64 n) { while (n--) { if (*a != *b) return (int)*a - (int)*b; if (!*a) return 0; a++; b++; } return 0; }
EXPORT WCHAR *wcscpy(WCHAR *d, const WCHAR *s) { WCHAR *r = d; while ((*d++ = *s++) != 0) {} return r; }
EXPORT int wcscpy_s(WCHAR *d, u64 dn, const WCHAR *s) { u64 n; if (!d || !s) return 87; n = wcslen(s) + 1; if (n > dn) { if (dn) d[0] = 0; return 34; } memcpy(d, s, n * 2); return 0; }
EXPORT WCHAR *wcsncpy(WCHAR *d, const WCHAR *s, u64 n) { u64 i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
EXPORT int wcsncpy_s(WCHAR *d, u64 dn, const WCHAR *s, u64 n) { u64 i = 0; if (!d || !s || dn == 0) return 87; for (; i < n && i + 1 < dn && s[i]; i++) d[i] = s[i]; d[i] = 0; return 0; }
EXPORT WCHAR *wcscat(WCHAR *d, const WCHAR *s) { WCHAR *r = d; while (*d) d++; while ((*d++ = *s++) != 0) {} return r; }
EXPORT int wcscat_s(WCHAR *d, u64 dn, const WCHAR *s) { u64 dl = wcslen(d), sl = wcslen(s); if (!d || !s) return 87; if (dl + sl + 1 > dn) { if (dn) d[0] = 0; return 34; } memcpy(d + dl, s, (sl + 1) * 2); return 0; }
EXPORT WCHAR *wcsncat(WCHAR *d, const WCHAR *s, u64 n) { WCHAR *r = d; while (*d) d++; while (n-- && *s) *d++ = *s++; *d = 0; return r; }
EXPORT int wcsncat_s(WCHAR *d, u64 dn, const WCHAR *s, u64 n) { u64 dl = wcslen(d), sl = 0; if (!d || !s) return 87; while (sl < n && s[sl]) sl++; if (dl + sl + 1 > dn) { if (dn) d[0] = 0; return 34; } memcpy(d + dl, s, sl * 2); d[dl + sl] = 0; return 0; }
EXPORT u64 wcsnlen(const WCHAR *s, u64 n) { u64 i = 0; while (i < n && s[i]) i++; return i; }
EXPORT u64 wcsspn(const WCHAR *s, const WCHAR *set)
{ u64 n = 0; while (s[n]) { const WCHAR *p = set; while (*p && *p != s[n]) p++; if (!*p) break; n++; } return n; }
EXPORT u64 wcscspn(const WCHAR *s, const WCHAR *set)
{ u64 n = 0; while (s[n]) { const WCHAR *p = set; while (*p && *p != s[n]) p++; if (*p) break; n++; } return n; }
EXPORT WCHAR *wcsstr(const WCHAR *h, const WCHAR *n)
{ u64 nl; if (!n || !*n) return (WCHAR *)h; nl = wcslen(n); while (h && *h) { if (wcsncmp(h, n, nl) == 0) return (WCHAR *)h; h++; } return 0; }

/* ---------- case / ctype ---------- */
static int lc(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int uc(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
EXPORT int tolower(int c) { return lc(c); }
EXPORT int toupper(int c) { return uc(c); }
EXPORT int towlower(WCHAR c) { return (int)c | 32; }
EXPORT int towupper(WCHAR c) { return (int)(c & ~32); }
EXPORT int isdigit(int c) { return c >= '0' && c <= '9'; }
EXPORT int islower(int c) { return c >= 'a' && c <= 'z'; }
EXPORT int isupper(int c) { return c >= 'A' && c <= 'Z'; }
EXPORT int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
EXPORT int isprint(int c) { return c >= 0x20 && c < 0x7f; }
EXPORT int isxdigit(int c) { return isdigit(c) || (lc(c) >= 'a' && lc(c) <= 'f'); }
EXPORT int iswalnum(WCHAR c) { return isdigit((int)c) || islower((int)c) || isupper((int)c); }
EXPORT int iswdigit(WCHAR c) { return isdigit((int)c); }
EXPORT int iswspace(WCHAR c) { return isspace((int)c); }
EXPORT int _stricmp(const char *a, const char *b) { while (*a && lc((u8)*a) == lc((u8)*b)) { a++; b++; } return lc((u8)*a) - lc((u8)*b); }
EXPORT int _strnicmp(const char *a, const char *b, u64 n) { while (n--) { int x = lc((u8)*a), y = lc((u8)*b); if (x != y) return x - y; if (!*a) return 0; a++; b++; } return 0; }
EXPORT char *_strlwr(char *s) { char *r = s; while (s && *s) { *s = (char)lc((u8)*s); s++; } return r; }
EXPORT char *_strupr(char *s) { char *r = s; while (s && *s) { *s = (char)uc((u8)*s); s++; } return r; }
EXPORT char *_strrev(char *s) { u64 n; char *e; if (!s) return 0; n = strlen(s); e = s + n; while (e > s) { char t = *(e - 1); *(e - 1) = *s; *s = t; e--; s++; } return s - n / 2; }
EXPORT char *_strnset(char *s, int c, u64 n) { u64 i; for (i = 0; s && i < n && s[i]; i++) s[i] = (char)c; return s; }
EXPORT int _strnset_s(char *s, u64 dn, int c, u64 n) { u64 i; if (!s) return 87; for (i = 0; i < n && i + 1 < dn && s[i]; i++) s[i] = (char)c; return 0; }
EXPORT char *_strset(char *s, int c) { u64 i; for (i = 0; s && s[i]; i++) s[i] = (char)c; return s; }
EXPORT int _strset_s(char *s, u64 dn, int c) { u64 i; if (!s) return 87; for (i = 0; i + 1 < dn && s[i]; i++) s[i] = (char)c; return 0; }
EXPORT int _wcsicmp(const WCHAR *a, const WCHAR *b) { while (*a && towlower(*a) == towlower(*b)) { a++; b++; } return towlower(*a) - towlower(*b); }
EXPORT int _wcsnicmp(const WCHAR *a, const WCHAR *b, u64 n) { while (n--) { int x = towlower(*a), y = towlower(*b); if (x != y) return x - y; if (!*a) return 0; a++; b++; } return 0; }
EXPORT WCHAR *_wcslwr(WCHAR *s) { WCHAR *r = s; while (s && *s) { *s = (WCHAR)towlower(*s); s++; } return r; }
EXPORT int _wcslwr_s(WCHAR *s, u64 n) { (void)n; _wcslwr(s); return 0; }
EXPORT WCHAR *_wcsupr(WCHAR *s) { WCHAR *r = s; while (s && *s) { *s = (WCHAR)towupper(*s); s++; } return r; }
EXPORT WCHAR *_wcsrev(WCHAR *s) { u64 n; WCHAR *e; if (!s) return 0; n = wcslen(s); e = s + n; while (e > s) { WCHAR t = *(e - 1); *(e - 1) = *s; *s = t; e--; s++; } return s - n / 2; }
EXPORT WCHAR *_wcsnset(WCHAR *s, WCHAR c, u64 n) { u64 i; for (i = 0; s && i < n && s[i]; i++) s[i] = c; return s; }
EXPORT int _wcsnset_s(WCHAR *s, u64 dn, WCHAR c, u64 n) { u64 i; if (!s) return 87; for (i = 0; i < n && i + 1 < dn && s[i]; i++) s[i] = c; return 0; }
EXPORT int _wcsset_s(WCHAR *s, u64 dn, WCHAR c) { u64 i; if (!s) return 87; for (i = 0; i + 1 < dn && s[i]; i++) s[i] = c; return 0; }

/* ---------- numeric conversion ---------- */
static const char dig[] = "0123456789abcdefghijklmnopqrstuvwxyz";
EXPORT char *_itoa(int v, char *buf, int radix)
{ char tmp[40]; u32 neg = 0, n = 0, i = 0; u64 uv; if (!buf || radix < 2 || radix > 36) return buf; if (v < 0 && radix == 10) { neg = 1; uv = (u64)(-(i64)v); } else uv = (u32)v; do { tmp[n++] = dig[uv % (u32)radix]; uv /= (u32)radix; } while (uv); if (neg) buf[i++] = '-'; while (n) buf[i++] = tmp[--n]; buf[i] = 0; return buf; }
EXPORT int _itoa_s(int v, char *buf, u64 n, int radix)
{ char tmp[40]; u64 l; if (!buf || n == 0) return 87; _itoa(v, tmp, radix); l = strlen(tmp); if (l + 1 > n) { buf[0] = 0; return 34; } memcpy(buf, tmp, l + 1); return 0; }
EXPORT char *_ltoa_s(long v, char *buf, u64 n, int radix) { return _itoa_s((int)v, buf, n, radix); }
EXPORT char *_ultoa_s(unsigned long v, char *buf, u64 n, int radix)
{ char tmp[40]; u64 uv = v, l; int i = 0, j = 0; if (!buf || n == 0 || radix < 2 || radix > 36) return buf; do { tmp[j++] = dig[uv % (u32)radix]; uv /= (u32)radix; } while (uv); if ((u64)j + 1 > n) { buf[0] = 0; return buf; } while (j) buf[i++] = tmp[--j]; buf[i] = 0; l = (u64)i; (void)l; return buf; }
EXPORT char *_i64toa_s(i64 v, char *buf, u64 n, int radix)
{ char tmp[70]; u32 neg = 0, j = 0, i = 0; u64 uv; if (!buf || n == 0 || radix < 2 || radix > 36) return buf; if (v < 0 && radix == 10) { neg = 1; uv = (u64)(-v); } else uv = (u64)v; do { tmp[j++] = dig[uv % (u64)radix]; uv /= (u64)radix; } while (uv); if ((u64)j + neg + 1 > n) { buf[0] = 0; return buf; } if (neg) buf[i++] = '-'; while (j) buf[i++] = tmp[--j]; buf[i] = 0; return buf; }
EXPORT char *_ui64toa_s(u64 v, char *buf, u64 n, int radix)
{ char tmp[70]; u32 j = 0, i = 0; if (!buf || n == 0 || radix < 2 || radix > 36) return buf; do { tmp[j++] = dig[v % (u64)radix]; v /= (u64)radix; } while (v); if ((u64)j + 1 > n) { buf[0] = 0; return buf; } while (j) buf[i++] = tmp[--j]; buf[i] = 0; return buf; }
EXPORT WCHAR *_itow(int v, WCHAR *buf, int radix)
{ char t[40]; int i = 0; _itoa(v, t, radix); if (!buf) return buf; do { buf[i] = (WCHAR)t[i]; } while (t[i++]); return buf; }
EXPORT int _itow_s(int v, WCHAR *buf, u64 n, int radix)
{ WCHAR t[40]; u64 l; if (!buf || n == 0) return 87; _itow(v, t, radix); l = wcslen(t); if (l + 1 > n) { buf[0] = 0; return 34; } memcpy(buf, t, (l + 1) * 2); return 0; }
EXPORT WCHAR *_ltow_s(long v, WCHAR *buf, u64 n, int radix) { _itow_s((int)v, buf, n, radix); return buf; }
EXPORT WCHAR *_ultow_s(unsigned long v, WCHAR *buf, u64 n, int radix)
{ char t[40]; WCHAR w[40]; u64 i, l; _ultoa_s(v, t, 40, radix); l = strlen(t); if (l + 1 > n) { buf[0] = 0; return buf; } for (i = 0; i <= l; i++) w[i] = (WCHAR)t[i]; memcpy(buf, w, (l + 1) * 2); return buf; }
EXPORT WCHAR *_i64tow_s(i64 v, WCHAR *buf, u64 n, int radix)
{ char t[70]; u64 i, l; if (!buf || n == 0) return buf; _i64toa_s(v, t, 70, radix); l = strlen(t); if (l + 1 > n) { buf[0] = 0; return buf; } for (i = 0; i <= l; i++) buf[i] = (WCHAR)t[i]; return buf; }
EXPORT WCHAR *_ui64tow_s(u64 v, WCHAR *buf, u64 n, int radix)
{ char t[70]; u64 i, l; if (!buf || n == 0) return buf; _ui64toa_s(v, t, 70, radix); l = strlen(t); if (l + 1 > n) { buf[0] = 0; return buf; } for (i = 0; i <= l; i++) buf[i] = (WCHAR)t[i]; return buf; }
EXPORT int atoi(const char *s) { int v = 0, neg = 0; if (!s) return 0; while (isspace((u8)*s)) s++; if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++; while (isdigit((u8)*s)) { v = v * 10 + (*s - '0'); s++; } return neg ? -v : v; }
EXPORT long atol(const char *s) { return (long)atoi(s); }
EXPORT int _wtoi(const WCHAR *s) { int v = 0, neg = 0; if (!s) return 0; while (iswspace(*s)) s++; if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++; while (iswdigit(*s)) { v = v * 10 + (*s - '0'); s++; } return neg ? -v : v; }
EXPORT long _wtol(const WCHAR *s) { return (long)_wtoi(s); }
EXPORT u64 _strtoui64(const char *s, char **end, int radix)
{ u64 v = 0; const char *p = s; if (!p) return 0; while (isspace((u8)*p)) p++; if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { radix = 16; p += 2; } else if (radix == 0) radix = 10; while (*p) { int d; if (isdigit((u8)*p)) d = *p - '0'; else if (lc(*p) >= 'a' && lc(*p) <= 'z') d = lc(*p) - 'a' + 10; else break; if (d >= radix) break; v = v * (u32)radix + (u32)d; p++; } if (end) *end = (char *)p; return v; }
EXPORT unsigned long wcstoul(const WCHAR *s, WCHAR **end, int radix)
{ char b[64]; u32 i = 0; char *e = 0; if (!s) return 0; while (i < 63 && s[i]) { b[i] = (char)s[i]; i++; } b[i] = 0; unsigned long v = (unsigned long)_strtoui64(b, &e, radix); if (end) *end = (WCHAR *)(s + (e - b)); return v; }
EXPORT u64 wcstombs(char *d, const WCHAR *s, u64 n)
{ u64 i = 0; if (!s || !d) return 0; while (i < n && s[i]) { d[i] = (char)s[i]; i++; } if (i < n) d[i] = 0; return i; }
EXPORT u64 mbstowcs(WCHAR *d, const char *s, u64 n)
{ u64 i = 0; if (!s || !d) return 0; while (i < n && s[i]) { d[i] = (WCHAR)(u8)s[i]; i++; } if (i < n) d[i] = 0; return i; }
EXPORT int mbtowc(WCHAR *d, const char *s, u64 n)
{ if (!s || !*s) return 0; if (d) *d = (WCHAR)(u8)s[0]; (void)n; return 1; }
EXPORT int wctomb(char *d, WCHAR c) { if (!d) return 0; d[0] = (char)c; return 1; }

/* ---------- search / sort / random ---------- */
typedef int (*cmp_fn)(const void *, const void *);
EXPORT void qsort(void *base, u64 n, u64 sz, cmp_fn cmp)
{ u8 *b = (u8 *)base, *tmp; u64 i, j; if (!b || !cmp || sz == 0) return; u8 tbuf[256]; tmp = sz <= 256 ? tbuf : (u8 *)kmalloc(sz); if (!tmp) return; for (i = 1; i < n; i++) { j = i; memcpy(tmp, b + i * sz, sz); while (j > 0 && cmp(b + (j - 1) * sz, tmp) > 0) { memcpy(b + j * sz, b + (j - 1) * sz, sz); j--; } memcpy(b + j * sz, tmp, sz); } if (tmp != tbuf) kfree(tmp); }
EXPORT void qsort_s(void *base, u64 n, u64 sz, cmp_fn cmp, void *ctx) { (void)ctx; qsort(base, n, sz, cmp); }
EXPORT void *bsearch(const void *key, const void *base, u64 n, u64 sz, cmp_fn cmp)
{ u64 lo = 0, hi = n; while (lo < hi) { u64 mid = (lo + hi) / 2; int r = cmp(key, (const u8 *)base + mid * sz); if (r == 0) return (void *)((const u8 *)base + mid * sz); if (r < 0) hi = mid; else lo = mid + 1; } return 0; }
EXPORT void *bsearch_s(const void *key, const void *base, u64 n, u64 sz, cmp_fn cmp, void *ctx) { (void)ctx; return bsearch(key, base, n, sz, cmp); }
static u32 g_rand_state = 0x12345678;
EXPORT void srand(u32 seed) { g_rand_state = seed; }
EXPORT int rand(void) { g_rand_state = g_rand_state * 1103515245u + 12345u; return (int)((g_rand_state >> 16) & 0x7fff); }

/* ---------- printf family (narrow via kvsnprintf, wide via conversion) ---------- */
EXPORT int vsprintf(char *buf, const char *fmt, __builtin_va_list ap) { return kvsnprintf(buf, 0x7fffffff, fmt, ap); }
EXPORT int vsprintf_s(char *buf, u64 n, const char *fmt, __builtin_va_list ap) { return kvsnprintf(buf, n, fmt, ap); }
EXPORT int _vsnprintf(char *buf, u64 n, const char *fmt, __builtin_va_list ap) { return kvsnprintf(buf, n, fmt, ap); }
EXPORT int _vsnprintf_s(char *buf, u64 n, u64 maxc, const char *fmt, __builtin_va_list ap) { (void)maxc; return kvsnprintf(buf, n, fmt, ap); }
EXPORT int sprintf(char *buf, const char *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); int r = kvsnprintf(buf, 0x7fffffff, fmt, ap); __builtin_va_end(ap); return r; }
EXPORT int sprintf_s(char *buf, u64 n, const char *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); int r = kvsnprintf(buf, n, fmt, ap); __builtin_va_end(ap); return r; }
EXPORT int _snprintf(char *buf, u64 n, const char *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); int r = kvsnprintf(buf, n, fmt, ap); __builtin_va_end(ap); return r; }
EXPORT int _snprintf_s(char *buf, u64 n, u64 maxc, const char *fmt, ...) { __builtin_va_list ap; (void)maxc; __builtin_va_start(ap, fmt); int r = kvsnprintf(buf, n, fmt, ap); __builtin_va_end(ap); return r; }
EXPORT int sscanf_s(const char *s, const char *fmt, ...) { (void)s; (void)fmt; return 0; }
EXPORT int _snscanf_s(const char *s, u64 n, const char *fmt, ...) { (void)s; (void)n; (void)fmt; return 0; }

static int wfmt_to_narrow(char *out, u64 cap, const WCHAR *fmt)
{ u64 i = 0; if (!fmt || !out || cap == 0) return 0; while (fmt[i] && i + 1 < cap) { out[i] = (char)fmt[i]; i++; } out[i] = 0; return (int)i; }
static void narrow_to_wide(WCHAR *out, u64 cap, const char *s, int len)
{ u64 i = 0; if (!out || cap == 0) return; if (len < 0) len = 0; while (i < (u64)len && i + 1 < cap) { out[i] = (WCHAR)(u8)s[i]; i++; } out[i] = 0; }
static int wvsnprintf_impl(WCHAR *buf, u64 n, const WCHAR *fmt, __builtin_va_list ap)
{ char f[512], out[1024]; int len; wfmt_to_narrow(f, sizeof(f), fmt); len = kvsnprintf(out, sizeof(out), f, ap); if (buf && n) narrow_to_wide(buf, n, out, len); return len; }
EXPORT int vswprintf_s(WCHAR *buf, u64 n, const WCHAR *fmt, __builtin_va_list ap) { return wvsnprintf_impl(buf, n, fmt, ap); }
EXPORT int _vswprintf(WCHAR *buf, u64 n, const WCHAR *fmt, __builtin_va_list ap) { return wvsnprintf_impl(buf, n, fmt, ap); }
EXPORT int _vsnwprintf(WCHAR *buf, u64 n, const WCHAR *fmt, __builtin_va_list ap) { return wvsnprintf_impl(buf, n, fmt, ap); }
EXPORT int _vsnwprintf_s(WCHAR *buf, u64 n, u64 maxc, const WCHAR *fmt, __builtin_va_list ap) { (void)maxc; return wvsnprintf_impl(buf, n, fmt, ap); }
EXPORT int swprintf(WCHAR *buf, const WCHAR *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); int r = wvsnprintf_impl(buf, 1024, fmt, ap); __builtin_va_end(ap); return r; }
EXPORT int swprintf_s(WCHAR *buf, u64 n, const WCHAR *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); int r = wvsnprintf_impl(buf, n, fmt, ap); __builtin_va_end(ap); return r; }
EXPORT int _swprintf(WCHAR *buf, const WCHAR *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); int r = wvsnprintf_impl(buf, 1024, fmt, ap); __builtin_va_end(ap); return r; }
EXPORT int _snwprintf(WCHAR *buf, u64 n, const WCHAR *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); int r = wvsnprintf_impl(buf, n, fmt, ap); __builtin_va_end(ap); return r; }
EXPORT int _snwprintf_s(WCHAR *buf, u64 n, u64 maxc, const WCHAR *fmt, ...) { __builtin_va_list ap; (void)maxc; __builtin_va_start(ap, fmt); int r = wvsnprintf_impl(buf, n, fmt, ap); __builtin_va_end(ap); return r; }
EXPORT int swscanf_s(const WCHAR *s, const WCHAR *fmt, ...) { (void)s; (void)fmt; return 0; }
EXPORT int _snwscanf_s(const WCHAR *s, u64 n, const WCHAR *fmt, ...) { (void)s; (void)n; (void)fmt; return 0; }

/* ---------- path ---------- */
EXPORT int _makepath_s(char *path, u64 n, const char *drive, const char *dir, const char *fname, const char *ext)
{ char t[512]; u64 l = 0, i; if (!path || n == 0) return 87; t[0] = 0; if (drive) for (i = 0; drive[i] && l < 510; i++) t[l++] = drive[i]; if (dir) for (i = 0; dir[i] && l < 510; i++) t[l++] = dir[i]; if (fname) for (i = 0; fname[i] && l < 510; i++) t[l++] = fname[i]; if (ext) { if (l < 510) t[l++] = '.'; for (i = 0; ext[i] && l < 510; i++) t[l++] = ext[i]; } t[l] = 0; if (l + 1 > n) { path[0] = 0; return 34; } memcpy(path, t, l + 1); return 0; }
EXPORT int _wmakepath_s(WCHAR *path, u64 n, const WCHAR *drive, const WCHAR *dir, const WCHAR *fname, const WCHAR *ext)
{ WCHAR t[512]; u64 l = 0, i; if (!path || n == 0) return 87; t[0] = 0; if (drive) for (i = 0; drive[i] && l < 510; i++) t[l++] = drive[i]; if (dir) for (i = 0; dir[i] && l < 510; i++) t[l++] = dir[i]; if (fname) for (i = 0; fname[i] && l < 510; i++) t[l++] = fname[i]; if (ext) { if (l < 510) t[l++] = '.'; for (i = 0; ext[i] && l < 510; i++) t[l++] = ext[i]; } t[l] = 0; if (l + 1 > n) { path[0] = 0; return 34; } memcpy(path, t, (l + 1) * 2); return 0; }
EXPORT int _splitpath_s(const char *path, char *drive, u64 dn, char *dir, u64 dirn, char *fname, u64 fn, char *ext, u64 en)
{ u64 i = 0, last_slash = (u64)-1, last_dot = (u64)-1, n; if (drive && dn) drive[0] = 0; if (dir && dirn) dir[0] = 0; if (fname && fn) fname[0] = 0; if (ext && en) ext[0] = 0; if (!path) return 0; n = strlen(path); while (i < n) { if (path[i] == '/' || path[i] == '\\') last_slash = i; if (path[i] == '.') last_dot = i; i++; } if (last_dot == (u64)-1 || (last_slash != (u64)-1 && last_dot < last_slash)) last_dot = n; if (fname && fn) { u64 st = last_slash + 1, l = last_dot - st; if (l + 1 > fn) l = fn - 1; memcpy(fname, path + st, l); fname[l] = 0; } if (ext && en) { u64 l = (last_dot < n) ? n - last_dot : 0; if (l + 1 > en) l = en - 1; memcpy(ext, path + last_dot, l); ext[l] = 0; } if (dir && dirn) { u64 l = last_slash + 1; if (l == 0) l = 0; if (l + 1 > dirn) l = dirn - 1; memcpy(dir, path, l); dir[l] = 0; } (void)drive; return 0; }
EXPORT int _wsplitpath_s(const WCHAR *path, WCHAR *drive, u64 dn, WCHAR *dir, u64 dirn, WCHAR *fname, u64 fn, WCHAR *ext, u64 en)
{ char pb[512], db[256], rb[256], fb[256], eb[256]; u32 i = 0; if (!path) return 0; while (i < 511 && path[i]) { pb[i] = (char)path[i]; i++; } pb[i] = 0; _splitpath_s(pb, db, 256, rb, 256, fb, 256, eb, 256); if (drive && dn) { for (i = 0; db[i] && i + 1 < dn; i++) drive[i] = (WCHAR)db[i]; drive[i] = 0; } if (dir && dirn) { for (i = 0; rb[i] && i + 1 < dirn; i++) dir[i] = (WCHAR)rb[i]; dir[i] = 0; } if (fname && fn) { for (i = 0; fb[i] && i + 1 < fn; i++) fname[i] = (WCHAR)fb[i]; fname[i] = 0; } if (ext && en) { for (i = 0; eb[i] && i + 1 < en; i++) ext[i] = (WCHAR)eb[i]; ext[i] = 0; } return 0; }

/* ---------- math / CRT runtime helpers ---------- */
EXPORT u8 _finite(double x) { u64 b; memcpy(&b, &x, 8); return ((b >> 52) & 0x7ff) != 0x7ff; }
EXPORT double sqrt(double x)
{ u64 b, exp; memcpy(&b, &x, 8); if (((b >> 52) & 0x7ff) == 0x7ff) return x; if (b == 0) return x; exp = (b >> 52) & 0x7ff; if (exp == 0) return 0; b = (b & 0x000fffffffffffffull) | (((exp + 1023) / 2) << 52); memcpy(&x, &b, 8); return x; }
EXPORT float sqrtf(float x)
{ u32 b, exp; memcpy(&b, &x, 4); if (((b >> 23) & 0xff) == 0xff) return x; exp = (b >> 23) & 0xff; if (b == 0 || exp == 0) return 0; b = (b & 0x007fffffu) | (((exp + 127) / 2) << 23); memcpy(&x, &b, 4); return x; }
EXPORT void __chkstk(void) { }
EXPORT void __misaligned_access(void) { }
EXPORT void _purecall(void) { }
EXPORT int _setjmp(void *env) { (void)env; return 0; }
EXPORT int _setjmpex(void *env, void *frame) { (void)env; (void)frame; return 0; }
EXPORT void longjmp(void *env, int val) { (void)env; (void)val; }
EXPORT void _local_unwind(void *target, void *frame) { (void)target; (void)frame; }
EXPORT u32 __C_specific_handler(void *rec, void *frame, void *ctx, void *disp) { (void)rec; (void)frame; (void)ctx; (void)disp; return 0; }
EXPORT u32 vDbgPrintEx(u32 id, u32 level, const char *fmt, __builtin_va_list ap)
{ char b[512]; (void)id; (void)level; kvsnprintf(b, sizeof(b), fmt, ap); console_puts(b); return 0; }
EXPORT u32 vDbgPrintExWithPrefix(const char *prefix, u32 id, u32 level, const char *fmt, __builtin_va_list ap)
{ char b[512]; (void)id; (void)level; if (prefix) console_puts(prefix); kvsnprintf(b, sizeof(b), fmt, ap); console_puts(b); return 0; }
