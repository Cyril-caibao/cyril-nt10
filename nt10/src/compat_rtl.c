/* compat_rtl.c — NT10 RTL compatibility exports (PAGE), clean-room implementations. */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("PAGE")

/* ---------------- string init / compare / append ---------------- */
EXPORT u64 RtlInitUnicodeString(UNICODE_STRING *dst, const WCHAR *src) { t_unicode_init(dst, src); return 0; }
EXPORT u64 RtlInitAnsiString(ANSI_STRING *dst, const char *src) { t_ansi_init(dst, src); return 0; }
EXPORT u64 RtlInitString(STRING *dst, const char *src) { t_ansi_init(dst, src); return 0; }

EXPORT u64 RtlInitUTF8String(UTF8_STRING *dst, const char *src)
{
    u64 n = src ? strlen(src) : 0;
    if (dst) { dst->Length = (USHORT)n; dst->MaximumLength = (USHORT)(n + 1); dst->_pad = 0; dst->Buffer = (char *)src; }
    return 0;
}

EXPORT u32 RtlInitUnicodeStringEx(UNICODE_STRING *dst, const WCHAR *src)
{
    if (!dst) return STATUS_INVALID_PARAMETER;
    if (!src) { dst->Length = 0; dst->MaximumLength = 0; dst->Buffer = 0; dst->_pad = 0; return 0; }
    if (t_wcslen16(src) > 0x7fff) return STATUS_INVALID_PARAMETER;
    t_unicode_init(dst, src);
    return 0;
}
EXPORT u32 RtlInitAnsiStringEx(ANSI_STRING *dst, const char *src)
{
    if (!dst) return STATUS_INVALID_PARAMETER;
    if (src && strlen(src) > 0xffff) return STATUS_INVALID_PARAMETER;
    t_ansi_init(dst, src);
    return 0;
}
EXPORT u32 RtlInitStringEx(STRING *dst, const char *src) { return RtlInitAnsiStringEx(dst, src); }
EXPORT u32 RtlInitUTF8StringEx(UTF8_STRING *dst, const char *src)
{
    if (!dst) return STATUS_INVALID_PARAMETER;
    if (src && strlen(src) > 0xffff) return STATUS_INVALID_PARAMETER;
    RtlInitUTF8String(dst, src);
    return 0;
}

EXPORT u16 RtlCopyUnicodeString(UNICODE_STRING *dst, const UNICODE_STRING *src)
{
    u16 n;
    if (!dst) return 0;
    if (!src || !src->Buffer) { dst->Length = 0; return 0; }
    n = src->Length;
    if (n > dst->MaximumLength) n = dst->MaximumLength;
    if (dst->Buffer && n) memcpy(dst->Buffer, src->Buffer, n);
    dst->Length = (dst->Buffer) ? n : 0;
    return dst->Length;
}
EXPORT void RtlCopyString(STRING *dst, const STRING *src)
{
    u16 n;
    if (!dst) return;
    if (!src || !src->Buffer) { dst->Length = 0; return; }
    n = src->Length;
    if (n > dst->MaximumLength) n = dst->MaximumLength;
    if (dst->Buffer && n) memcpy(dst->Buffer, src->Buffer, n);
    dst->Length = dst->Buffer ? n : 0;
}
EXPORT u32 RtlCompareUnicodeString(const UNICODE_STRING *a, const UNICODE_STRING *b, u8 case_insensitive)
{
    u32 i, na, nb, ca, cb;
    if (!a || !b) return a ? 1 : (b ? 0xffffffffu : 0);
    na = a->Length / 2; nb = b->Length / 2;
    for (i = 0; i < na && i < nb; i++) {
        ca = a->Buffer[i]; cb = b->Buffer[i];
        if (case_insensitive) { ca = t_unicode_lower(ca); cb = t_unicode_lower(cb); }
        if (ca != cb) return ca < cb ? (u32)-1 : 1;
    }
    if (na == nb) return 0;
    return na < nb ? (u32)-1 : 1;
}
EXPORT u32 RtlCompareUnicodeStrings(const WCHAR *a, u64 na, const WCHAR *b, u64 nb, u8 ci)
{
    u64 i, n = na < nb ? na : nb;
    for (i = 0; i < n; i++) {
        u32 ca = a[i], cb = b[i];
        if (ci) { ca = t_unicode_lower(ca); cb = t_unicode_lower(cb); }
        if (ca != cb) return ca < cb ? (u32)-1 : 1;
    }
    return na == nb ? 0 : (na < nb ? (u32)-1 : 1);
}
EXPORT u32 RtlCompareString(const STRING *a, const STRING *b, u8 ci)
{
    u32 i, na, nb, ca, cb;
    if (!a || !b) return a ? 1 : (b ? 0xffffffffu : 0);
    na = a->Length; nb = b->Length;
    for (i = 0; i < na && i < nb; i++) {
        ca = (u8)a->Buffer[i]; cb = (u8)b->Buffer[i];
        if (ci) { ca = t_ascii_lower(ca); cb = t_ascii_lower(cb); }
        if (ca != cb) return ca < cb ? (u32)-1 : 1;
    }
    return na == nb ? 0 : (na < nb ? (u32)-1 : 1);
}
EXPORT u8 RtlEqualUnicodeString(const UNICODE_STRING *a, const UNICODE_STRING *b, u8 ci)
{
    return RtlCompareUnicodeString(a, b, ci) == 0;
}
EXPORT u8 RtlEqualString(const STRING *a, const STRING *b, u8 ci)
{
    return RtlCompareString(a, b, ci) == 0;
}
EXPORT u8 RtlPrefixUnicodeString(const UNICODE_STRING *prefix, const UNICODE_STRING *str, u8 ci)
{
    UNICODE_STRING head;
    if (!prefix || !str) return 0;
    if (prefix->Length > str->Length) return 0;
    head.Length = prefix->Length; head.MaximumLength = prefix->Length; head._pad = 0; head.Buffer = str->Buffer;
    return RtlCompareUnicodeString(prefix, &head, ci) == 0;
}
EXPORT u8 RtlPrefixString(const STRING *prefix, const STRING *str, u8 ci)
{
    STRING head;
    if (!prefix || !str || prefix->Length > str->Length) return 0;
    head.Length = prefix->Length; head.MaximumLength = prefix->Length; head._pad = 0; head.Buffer = str->Buffer;
    return RtlCompareString(prefix, &head, ci) == 0;
}
EXPORT u8 RtlSuffixUnicodeString(const UNICODE_STRING *suffix, const UNICODE_STRING *str, u8 ci)
{
    UNICODE_STRING tail;
    if (!suffix || !str || suffix->Length > str->Length) return 0;
    tail.Length = suffix->Length; tail.MaximumLength = suffix->Length; tail._pad = 0;
    tail.Buffer = str->Buffer + (str->Length - suffix->Length) / 2;
    return RtlCompareUnicodeString(suffix, &tail, ci) == 0;
}
EXPORT u32 RtlAppendUnicodeStringToString(UNICODE_STRING *dst, const UNICODE_STRING *src)
{
    if (!dst) return STATUS_INVALID_PARAMETER;
    if (!src || src->Length == 0) return 0;
    if ((u32)dst->Length + src->Length > dst->MaximumLength) return 0x80000005u; /* STATUS_BUFFER_TOO_SMALL */
    if (!dst->Buffer) return STATUS_INVALID_PARAMETER;
    memcpy(((u8 *)dst->Buffer) + dst->Length, src->Buffer, src->Length);
    dst->Length = (USHORT)(dst->Length + src->Length);
    return 0;
}
EXPORT u32 RtlAppendUnicodeToString(UNICODE_STRING *dst, const WCHAR *src)
{
    UNICODE_STRING s;
    if (!src) return 0;
    t_unicode_init(&s, src);
    return RtlAppendUnicodeStringToString(dst, &s);
}
EXPORT u32 RtlAppendStringToString(STRING *dst, const STRING *src)
{
    if (!dst) return STATUS_INVALID_PARAMETER;
    if (!src || src->Length == 0) return 0;
    if ((u32)dst->Length + src->Length > dst->MaximumLength) return STATUS_BUFFER_TOO_SMALL;
    if (!dst->Buffer) return STATUS_INVALID_PARAMETER;
    memcpy(dst->Buffer + dst->Length, src->Buffer, src->Length);
    dst->Length = (USHORT)(dst->Length + src->Length);
    return 0;
}
EXPORT u32 RtlAppendAsciizToString(STRING *dst, const char *src)
{
    STRING s;
    if (!src) return 0;
    t_ansi_init(&s, src);
    return RtlAppendStringToString(dst, &s);
}

/* ---------------- case / conversion ---------------- */
EXPORT WCHAR RtlUpcaseUnicodeChar(WCHAR c) { return (WCHAR)t_unicode_upper(c); }
EXPORT WCHAR RtlDowncaseUnicodeChar(WCHAR c) { return (WCHAR)t_unicode_lower(c); }
EXPORT u32 RtlUpcaseUnicodeString(UNICODE_STRING *dst, const UNICODE_STRING *src, u8 alloc)
{
    u32 i, n;
    if (!dst || !src) return STATUS_INVALID_PARAMETER;
    n = src->Length / 2;
    if (alloc && !dst->Buffer) {
        dst->Buffer = (WCHAR *)kmalloc((u64)(n + 1) * 2);
        if (!dst->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
        dst->MaximumLength = (USHORT)((n + 1) * 2);
    } else if (dst->MaximumLength < src->Length) return STATUS_BUFFER_TOO_SMALL;
    for (i = 0; i < n; i++) dst->Buffer[i] = (WCHAR)t_unicode_upper(src->Buffer[i]);
    if (dst->Buffer) dst->Buffer[n] = 0;
    dst->Length = (USHORT)(n * 2);
    return 0;
}
EXPORT u32 RtlDowncaseUnicodeString(UNICODE_STRING *dst, const UNICODE_STRING *src, u8 alloc)
{
    u32 i, n;
    if (!dst || !src) return STATUS_INVALID_PARAMETER;
    n = src->Length / 2;
    if (alloc && !dst->Buffer) {
        dst->Buffer = (WCHAR *)kmalloc((u64)(n + 1) * 2);
        if (!dst->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
        dst->MaximumLength = (USHORT)((n + 1) * 2);
    } else if (dst->MaximumLength < src->Length) return STATUS_BUFFER_TOO_SMALL;
    for (i = 0; i < n; i++) dst->Buffer[i] = (WCHAR)t_unicode_lower(src->Buffer[i]);
    if (dst->Buffer) dst->Buffer[n] = 0;
    dst->Length = (USHORT)(n * 2);
    return 0;
}
EXPORT char RtlUpperChar(char c) { return (char)t_ascii_lower((u8)c); }
EXPORT void RtlUpperString(STRING *dst, const STRING *src)
{
    u32 i, n;
    if (!dst || !src) return;
    n = src->Length; if (n > dst->MaximumLength) n = dst->MaximumLength;
    for (i = 0; i < n; i++) dst->Buffer[i] = (char)t_ascii_lower((u8)src->Buffer[i]);
    dst->Length = (u16)n;
}

EXPORT u32 RtlAnsiStringToUnicodeString(UNICODE_STRING *dst, const ANSI_STRING *src, u8 alloc)
{
    u32 i, n;
    if (!dst || !src) return STATUS_INVALID_PARAMETER;
    n = src->Length;
    if (alloc && !dst->Buffer) {
        dst->Buffer = (WCHAR *)kmalloc((u64)(n + 1) * 2);
        if (!dst->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
        dst->MaximumLength = (USHORT)((n + 1) * 2);
    } else if (dst->MaximumLength < n * 2) return STATUS_BUFFER_TOO_SMALL;
    for (i = 0; i < n; i++) dst->Buffer[i] = (WCHAR)(u8)src->Buffer[i];
    dst->Buffer[n] = 0;
    dst->Length = (USHORT)(n * 2);
    return 0;
}
EXPORT u32 RtlUnicodeStringToAnsiString(ANSI_STRING *dst, const UNICODE_STRING *src, u8 alloc)
{
    u32 i, n;
    if (!dst || !src) return STATUS_INVALID_PARAMETER;
    n = src->Length / 2;
    if (alloc && !dst->Buffer) {
        dst->Buffer = (char *)kmalloc(n + 1);
        if (!dst->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
        dst->MaximumLength = (USHORT)(n + 1);
    } else if (dst->MaximumLength < n + 1) return STATUS_BUFFER_TOO_SMALL;
    for (i = 0; i < n; i++) dst->Buffer[i] = (char)(src->Buffer[i] & 0xff);
    dst->Buffer[n] = 0;
    dst->Length = (USHORT)n;
    return 0;
}
EXPORT void RtlFreeUnicodeString(UNICODE_STRING *s) { if (s && s->Buffer) { kfree(s->Buffer); s->Buffer = 0; s->Length = 0; s->MaximumLength = 0; } }
EXPORT void RtlFreeAnsiString(ANSI_STRING *s) { if (s && s->Buffer) { kfree(s->Buffer); s->Buffer = 0; s->Length = 0; s->MaximumLength = 0; } }
EXPORT void RtlFreeOemString(ANSI_STRING *s) { RtlFreeAnsiString(s); }
EXPORT void RtlFreeUTF8String(UTF8_STRING *s) { if (s && s->Buffer) { kfree(s->Buffer); s->Buffer = 0; s->Length = 0; s->MaximumLength = 0; } }

EXPORT u8 RtlCreateUnicodeString(UNICODE_STRING *dst, const WCHAR *src)
{
    u64 n;
    if (!dst || !src) return 0;
    n = (u64)t_wcslen16(src);
    dst->Buffer = (WCHAR *)kmalloc((n + 1) * 2);
    if (!dst->Buffer) return 0;
    memcpy(dst->Buffer, src, (n + 1) * 2);
    dst->Length = (USHORT)(n * 2);
    dst->MaximumLength = (USHORT)((n + 1) * 2);
    dst->_pad = 0;
    return 1;
}
EXPORT u8 RtlCreateUnicodeStringFromAsciiz(UNICODE_STRING *dst, const char *src)
{
    u64 i, n;
    if (!dst || !src) return 0;
    n = strlen(src);
    dst->Buffer = (WCHAR *)kmalloc((n + 1) * 2);
    if (!dst->Buffer) return 0;
    for (i = 0; i <= n; i++) dst->Buffer[i] = (WCHAR)(u8)src[i];
    dst->Length = (USHORT)(n * 2);
    dst->MaximumLength = (USHORT)((n + 1) * 2);
    dst->_pad = 0;
    return 1;
}
EXPORT u32 RtlDuplicateUnicodeString(u32 flags, const UNICODE_STRING *src, UNICODE_STRING *dst)
{
    u64 n;
    if (!src || !dst) return STATUS_INVALID_PARAMETER;
    n = src->Length;
    dst->Length = 0; dst->MaximumLength = 0; dst->Buffer = 0; dst->_pad = 0;
    dst->Buffer = (WCHAR *)kmalloc(n + 2);
    if (!dst->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    if (n) memcpy(dst->Buffer, src->Buffer, n);
    if (!(flags & 1)) dst->Buffer[n / 2] = 0;
    dst->Length = (USHORT)n;
    dst->MaximumLength = (USHORT)((flags & 1) ? n : n + 2);
    return 0;
}
EXPORT u32 RtlAnsiStringToUnicodeSize(const ANSI_STRING *s) { return ((u32)s->Length + 1) * 2; }
EXPORT u32 RtlUnicodeStringToAnsiSize(const UNICODE_STRING *s) { return s->Length / 2 + 1; }
EXPORT u32 RtlxAnsiStringToUnicodeSize(const ANSI_STRING *s) { return RtlAnsiStringToUnicodeSize(s); }
EXPORT u32 RtlxUnicodeStringToAnsiSize(const UNICODE_STRING *s) { return RtlUnicodeStringToAnsiSize(s); }
EXPORT u32 RtlOemStringToUnicodeSize(const ANSI_STRING *s) { return RtlAnsiStringToUnicodeSize(s); }
EXPORT u32 RtlUnicodeStringToOemSize(const UNICODE_STRING *s) { return RtlUnicodeStringToAnsiSize(s); }
EXPORT u32 RtlxOemStringToUnicodeSize(const ANSI_STRING *s) { return RtlAnsiStringToUnicodeSize(s); }
EXPORT u32 RtlxUnicodeStringToOemSize(const UNICODE_STRING *s) { return RtlUnicodeStringToAnsiSize(s); }

/* ---------------- integer <-> unicode ---------------- */
EXPORT u32 RtlIntegerToUnicodeString(u32 value, u32 base, UNICODE_STRING *str)
{
    char tmp[40]; u32 n = 0, i; const char *digits = "0123456789ABCDEF";
    if (!str) return STATUS_INVALID_PARAMETER;
    if (base == 0) base = 10;
    if (base < 2 || base > 36) return STATUS_INVALID_PARAMETER;
    do { tmp[n++] = digits[value % base]; value /= base; } while (value && n < sizeof(tmp));
    if ((u32)str->MaximumLength < n * 2) return STATUS_BUFFER_TOO_SMALL;
    for (i = 0; i < n; i++) str->Buffer[i] = (WCHAR)(u8)tmp[n - 1 - i];
    str->Length = (USHORT)(n * 2);
    return 0;
}
EXPORT u32 RtlUnicodeStringToInteger(const UNICODE_STRING *str, u32 base, u32 *value)
{
    u32 i, n, v = 0, neg = 0, any = 0;
    if (!str || !value) return STATUS_INVALID_PARAMETER;
    if (base == 0) base = 10;
    if (base == 16 && str->Length >= 4 && str->Buffer[0] == '0' && (str->Buffer[1] == 'x' || str->Buffer[1] == 'X')) i = 2;
    else i = 0;
    n = str->Length / 2;
    if (i < n && str->Buffer[i] == '-') { neg = 1; i++; }
    for (; i < n; i++) {
        u32 c = str->Buffer[i], d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * base + d; any = 1;
    }
    *value = neg ? (u32)(-(int)v) : v;
    return any ? 0 : 0xC0000001u;
}
EXPORT u32 RtlInt64ToUnicodeString(u64 value, u32 base, UNICODE_STRING *str)
{
    char tmp[72]; u32 n = 0, i; const char *digits = "0123456789ABCDEF";
    if (!str) return STATUS_INVALID_PARAMETER;
    if (base == 0) base = 10;
    if (base < 2 || base > 36) return STATUS_INVALID_PARAMETER;
    do { tmp[n++] = digits[value % base]; value /= base; } while (value && n < sizeof(tmp));
    if ((u32)str->MaximumLength < n * 2) return STATUS_BUFFER_TOO_SMALL;
    for (i = 0; i < n; i++) str->Buffer[i] = (WCHAR)(u8)tmp[n - 1 - i];
    str->Length = (USHORT)(n * 2);
    return 0;
}
EXPORT u32 RtlUnicodeStringToInt64(const UNICODE_STRING *str, u32 base, u64 *value)
{
    u64 v = 0; u32 i = 0, n, any = 0, neg = 0;
    if (!str || !value) return STATUS_INVALID_PARAMETER;
    if (base == 0) base = 10;
    n = str->Length / 2;
    if (base == 16 && n >= 2 && str->Buffer[0] == '0' && (str->Buffer[1] == 'x' || str->Buffer[1] == 'X')) i = 2;
    if (i < n && str->Buffer[i] == '-') { neg = 1; i++; }
    for (; i < n; i++) {
        u32 c = str->Buffer[i], d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * base + d; any = 1;
    }
    *value = neg ? (u64)(-(i64)v) : v;
    return any ? 0 : 0xC0000001u;
}
EXPORT u32 RtlCharToInteger(const char *str, u32 base, u32 *value)
{
    UNICODE_STRING u; WCHAR buf[32]; u32 i;
    if (!str || !value) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < 31 && str[i]; i++) buf[i] = (WCHAR)(u8)str[i];
    buf[i] = 0; t_unicode_init(&u, buf);
    return RtlUnicodeStringToInteger(&u, base, value);
}
EXPORT u32 RtlIntegerToChar(u32 value, u32 base, u32 length, char *str)
{
    char tmp[40]; u32 n = 0, i;
    const char *digits = "0123456789ABCDEF";
    if (!str || !length) return STATUS_INVALID_PARAMETER;
    if (base == 0) base = 10;
    if (base < 2 || base > 36) return STATUS_INVALID_PARAMETER;
    do { tmp[n++] = digits[value % base]; value /= base; } while (value && n < sizeof(tmp));
    if (length < n) return STATUS_BUFFER_TOO_SMALL;
    for (i = 0; i < n; i++) str[i] = tmp[n - 1 - i];
    if (length > n) str[n] = 0;
    return 0;
}
EXPORT u32 RtlIntegerToUnicode(u32 value, u32 base, u32 len, WCHAR *str)
{
    char tmp[40]; u32 n = 0, i; const char *digits = "0123456789ABCDEF";
    if (!str || !len) return STATUS_INVALID_PARAMETER;
    if (base == 0) base = 10;
    if (base < 2 || base > 36) return STATUS_INVALID_PARAMETER;
    do { tmp[n++] = digits[value % base]; value /= base; } while (value && n < sizeof(tmp));
    for (i = 0; i < n && i < len; i++) str[i] = (WCHAR)(u8)tmp[n - 1 - i];
    return n;
}
EXPORT u32 RtlLargeIntegerToChar(const u64 *value, u32 base, u32 length, char *str)
{
    UNICODE_STRING u; WCHAR buf[40]; u32 i, n;
    if (!value || !str) return STATUS_INVALID_PARAMETER;
    if (base == 0) base = 10;
    if (base < 2 || base > 36) return STATUS_INVALID_PARAMETER;
    { u64 v = *value; const char *digits = "0123456789ABCDEF"; n = 0;
      do { buf[n++] = (WCHAR)(u8)digits[v % base]; v /= base; } while (v && n < 40); }
    if (length < n) return STATUS_BUFFER_TOO_SMALL;
    for (i = 0; i < n; i++) str[i] = (char)(u8)buf[n - 1 - i];
    if (length > n) str[n] = 0;
    return 0;
}
EXPORT WCHAR RtlAnsiCharToUnicodeChar(char **str)
{
    u8 c = (str && *str) ? (u8)**str : 0;
    if (str && *str) (*str)++;
    return (WCHAR)c;
}

/* ---------------- memory ---------------- */
EXPORT u32 RtlCompareMemory(const void *a, const void *b, u64 len)
{
    const u8 *p = (const u8 *)a, *q = (const u8 *)b; u64 i;
    if (!p || !q) return 0;
    for (i = 0; i < len; i++) if (p[i] != q[i]) break;
    return (u32)i;
}
EXPORT u32 RtlCompareMemoryUlong(void *a, u64 len, u32 value)
{
    u64 i, n = len / 4;
    u32 *p = (u32 *)a;
    if (!p) return 0;
    for (i = 0; i < n; i++) if (p[i] != value) break;
    return (u32)(i * 4);
}
EXPORT void RtlCopyMemory(void *dst, const void *src, u64 len) { if (len) memcpy(dst, src, len); }
EXPORT void RtlMoveMemory(void *dst, const void *src, u64 len) { if (len) memmove(dst, src, len); }
EXPORT void RtlFillMemory(void *dst, u64 len, u8 fill) { if (len) memset(dst, fill, len); }
EXPORT void RtlZeroMemory(void *dst, u64 len) { if (len) memset(dst, 0, len); }
EXPORT void RtlCopyMemoryNonTemporal(void *dst, const void *src, u64 len) { RtlCopyMemory(dst, src, len); }
EXPORT void RtlFillMemoryNonTemporal(void *dst, u64 len, u8 fill) { RtlFillMemory(dst, len, fill); }
EXPORT u8 RtlIsZeroMemory(const void *p, u64 len)
{
    const u8 *q = (const u8 *)p; u64 i;
    for (i = 0; i < len; i++) if (q[i]) return 0;
    return 1;
}

/* ---------------- bitmap ---------------- */
EXPORT void RtlInitializeBitMap(TN10_BITMAP *bm, u32 *buf, u32 size)
{
    if (!bm) return;
    bm->SizeOfBitMap = size; bm->_pad = 0; bm->Buffer = buf;
}
EXPORT void RtlInitializeBitMapEx(TN10_BITMAP *bm, u32 *buf, u32 size) { RtlInitializeBitMap(bm, buf, size); }
EXPORT u8 RtlSetBit(TN10_BITMAP *bm, u32 idx)
{
    u8 old;
    if (!bm || !bm->Buffer || idx >= bm->SizeOfBitMap) return 0;
    old = (u8)((bm->Buffer[idx >> 5] >> (idx & 31)) & 1);
    bm->Buffer[idx >> 5] |= 1u << (idx & 31);
    return old;
}
EXPORT u8 RtlClearBit(TN10_BITMAP *bm, u32 idx)
{
    u8 old;
    if (!bm || !bm->Buffer || idx >= bm->SizeOfBitMap) return 0;
    old = (u8)((bm->Buffer[idx >> 5] >> (idx & 31)) & 1);
    bm->Buffer[idx >> 5] &= ~(1u << (idx & 31));
    return old;
}
EXPORT u8 RtlTestBit(TN10_BITMAP *bm, u32 idx)
{
    if (!bm || !bm->Buffer || idx >= bm->SizeOfBitMap) return 0;
    return (u8)((bm->Buffer[idx >> 5] >> (idx & 31)) & 1);
}
EXPORT void RtlSetBits(TN10_BITMAP *bm, u32 start, u32 count)
{
    u32 i;
    for (i = 0; i < count && start + i < bm->SizeOfBitMap; i++) RtlSetBit(bm, start + i);
}
EXPORT void RtlClearBits(TN10_BITMAP *bm, u32 start, u32 count)
{
    u32 i;
    for (i = 0; i < count && start + i < bm->SizeOfBitMap; i++) RtlClearBit(bm, start + i);
}
EXPORT void RtlClearAllBits(TN10_BITMAP *bm)
{
    if (bm && bm->Buffer) memset(bm->Buffer, 0, ((bm->SizeOfBitMap + 31) / 32) * 4);
}
EXPORT void RtlSetAllBits(TN10_BITMAP *bm)
{
    if (bm && bm->Buffer) memset(bm->Buffer, 0xff, ((bm->SizeOfBitMap + 31) / 32) * 4);
}
EXPORT u32 RtlNumberOfSetBits(TN10_BITMAP *bm)
{
    u32 i, n = 0, c, w;
    if (!bm || !bm->Buffer) return 0;
    for (i = 0; i < (bm->SizeOfBitMap + 31) / 32; i++) {
        w = bm->Buffer[i];
        while (w) { w &= w - 1; n++; }
    }
    if (n > bm->SizeOfBitMap) n = bm->SizeOfBitMap;
    (void)c;
    return n;
}
EXPORT u32 RtlNumberOfClearBits(TN10_BITMAP *bm)
{
    if (!bm) return 0;
    return bm->SizeOfBitMap - RtlNumberOfSetBits(bm);
}
EXPORT u32 RtlNumberOfSetBitsInRange(TN10_BITMAP *bm, u32 start, u32 length)
{
    u32 i, n = 0;
    for (i = 0; i < length && start + i < bm->SizeOfBitMap; i++) n += RtlTestBit(bm, start + i);
    return n;
}
EXPORT u32 RtlFindSetBits(TN10_BITMAP *bm, u32 number, u32 hint)
{
    u32 i, start = 0xffffffffu, run = 0;
    if (!bm || number == 0) return 0xffffffffu;
    for (i = 0; i < bm->SizeOfBitMap; i++) {
        if (RtlTestBit(bm, i)) { if (run == 0) start = i; if (++run == number) return start; }
        else run = 0;
    }
    return 0xffffffffu;
}
EXPORT u32 RtlFindClearBits(TN10_BITMAP *bm, u32 number, u32 hint)
{
    u32 i, start = 0xffffffffu, run = 0;
    (void)hint;
    if (!bm || number == 0) return 0xffffffffu;
    for (i = 0; i < bm->SizeOfBitMap; i++) {
        if (!RtlTestBit(bm, i)) { if (run == 0) start = i; if (++run == number) return start; }
        else run = 0;
    }
    return 0xffffffffu;
}
EXPORT u32 RtlFindLeastSignificantBit(u64 set)
{
    u32 i;
    if (!set) return 0xffffffffu;
    for (i = 0; i < 64; i++) if (set & (1ULL << i)) return i;
    return 0xffffffffu;
}
EXPORT u32 RtlFindMostSignificantBit(u64 set)
{
    int i;
    if (!set) return 0xffffffffu;
    for (i = 63; i >= 0; i--) if (set & (1ULL << i)) return (u32)i;
    return 0xffffffffu;
}
EXPORT u8 RtlAreBitsSet(TN10_BITMAP *bm, u32 start, u32 len)
{
    u32 i;
    for (i = 0; i < len; i++) if (!RtlTestBit(bm, start + i)) return 0;
    return 1;
}
EXPORT u8 RtlAreBitsClear(TN10_BITMAP *bm, u32 start, u32 len)
{
    u32 i;
    for (i = 0; i < len; i++) if (RtlTestBit(bm, start + i)) return 0;
    return 1;
}
EXPORT void RtlCopyBitMap(TN10_BITMAP *src, TN10_BITMAP *dst, u32 start)
{
    u32 i, n = src->SizeOfBitMap < dst->SizeOfBitMap ? src->SizeOfBitMap : dst->SizeOfBitMap;
    for (i = 0; i < n; i++) { if (RtlTestBit(src, i)) RtlSetBit(dst, start + i); else RtlClearBit(dst, start + i); }
}
EXPORT u8 RtlExtractBitMap(TN10_BITMAP *src, TN10_BITMAP *dst)
{
    u32 i;
    if (!src || !dst) return 0;
    for (i = 0; i < dst->SizeOfBitMap && i < src->SizeOfBitMap; i++) { if (RtlTestBit(src, i)) RtlSetBit(dst, i); else RtlClearBit(dst, i); }
    return 1;
}
EXPORT void RtlIntersectBitMaps(TN10_BITMAP *a, TN10_BITMAP *b, TN10_BITMAP *out)
{
    u32 i, n = out->SizeOfBitMap;
    for (i = 0; i < n; i++) { if (RtlTestBit(a, i) && RtlTestBit(b, i)) RtlSetBit(out, i); else RtlClearBit(out, i); }
}
EXPORT void RtlShiftLeftBitMap(TN10_BITMAP *bm, u32 shift)
{
    u32 i;
    if (!bm) return;
    if (shift >= bm->SizeOfBitMap) { RtlClearAllBits(bm); return; }
    for (i = bm->SizeOfBitMap; i-- > shift;) {
        if (RtlTestBit(bm, i - shift)) RtlSetBit(bm, i); else RtlClearBit(bm, i);
    }
    for (i = 0; i < shift; i++) RtlClearBit(bm, i);
}
EXPORT void RtlShiftLeftBitMapEx(TN10_BITMAP *bm, u32 shift) { RtlShiftLeftBitMap(bm, shift); }

/* ---------------- random / crc ---------------- */
static u32 g_rtl_rand_state = 0x4e543130u;
EXPORT u32 RtlRandom(u32 *seed)
{
    u32 s = seed && *seed ? *seed : 0x4e543130u;
    s = s * 1103515245u + 12345u;
    if (seed) *seed = s;
    return (s >> 16) & 0x7fff;
}
EXPORT u32 RtlRandomEx(u32 *seed)
{
    u32 state = seed ? *seed : g_rtl_rand_state;
    if (!state) state = 0x4e543130u;
    state = state * 1103515245u + 12345u;
    if (seed) *seed = state; else g_rtl_rand_state = state;
    return state;
}
EXPORT u32 RtlComputeCrc32(u32 initial, const void *buffer, u64 length)
{
    const u8 *p = (const u8 *)buffer; u32 crc = ~initial; u64 i; int j;
    for (i = 0; i < length; i++) {
        crc ^= p[i];
        for (j = 0; j < 8; j++) crc = (crc >> 1) ^ (0xEDB88320u & (u32)(-(int)(crc & 1)));
    }
    return ~crc;
}
EXPORT u32 RtlCrc32(const void *buffer, u64 length, u32 initial) { return RtlComputeCrc32(initial, buffer, length); }
EXPORT u64 RtlCrc64(const void *buffer, u64 length, u64 initial)
{
    const u8 *p = (const u8 *)buffer; u64 crc = ~initial; u64 i; int j;
    for (i = 0; i < length; i++) {
        crc ^= p[i];
        for (j = 0; j < 8; j++) crc = (crc >> 1) ^ (0xC96C5795D7870F42ULL & (u64)(-(i64)(crc & 1)));
    }
    return ~crc;
}

/* ---------------- time ---------------- */
static void t_civil_from_days(i64 days, short *y, short *m, short *d)
{
    /* days since 1970-01-01; Howard Hinnant civil_from_days */
    i64 z = days + 719468;
    i64 era = (z >= 0 ? z : z - 146096) / 146097;
    u64 doe = (u64)(z - era * 146097);
    u64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    i64 yy = (i64)yoe + era * 400;
    u64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    u64 mp = (5 * doy + 2) / 153;
    u64 dd = doy - (153 * mp + 2) / 5 + 1;
    u64 mm = mp < 10 ? mp + 3 : mp - 9;
    if (mm <= 2) yy++;
    *y = (short)yy; *m = (short)mm; *d = (short)dd;
}
static i64 t_days_from_civil(i64 y, unsigned m, unsigned d)
{
    y -= m <= 2;
    i64 era = (y >= 0 ? y : y - 399) / 400;
    u64 yoe = (u64)(y - era * 400);
    u64 doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    u64 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (i64)doe - 719468;
}
EXPORT void RtlTimeToTimeFields(const LARGE_INTEGER *time, TIME_FIELDS *tf)
{
    i64 t = time ? *time : 0;
    i64 secs = t / 10000000LL - 11644473600LL;
    i64 days = secs / 86400; i64 rem = secs % 86400;
    short y, m, d;
    if (rem < 0) { rem += 86400; days--; }
    t_civil_from_days(days, &y, &m, &d);
    tf->Year = y; tf->Month = m; tf->Day = d;
    tf->Hour = (short)(rem / 3600); rem %= 3600;
    tf->Minute = (short)(rem / 60); rem %= 60;
    tf->Second = (short)rem;
    tf->Milliseconds = (short)((t / 10000LL) % 1000);
    if (tf->Milliseconds < 0) tf->Milliseconds += 1000;
    tf->Weekday = (short)((days + 4 + 70000) % 7); /* 1970-01-01 Thursday */
}
EXPORT u8 RtlTimeFieldsToTime(TIME_FIELDS *tf, LARGE_INTEGER *time)
{
    i64 days, secs;
    if (!tf || !time) return 0;
    days = t_days_from_civil(tf->Year, (unsigned)tf->Month, (unsigned)tf->Day);
    secs = days * 86400LL + (i64)tf->Hour * 3600 + (i64)tf->Minute * 60 + tf->Second + 11644473600LL;
    *time = secs * 10000000LL + (i64)tf->Milliseconds * 10000LL;
    return 1;
}
EXPORT u8 RtlTimeToSecondsSince1970(const LARGE_INTEGER *time, u32 *secs)
{
    i64 s;
    if (!time || !secs) return 0;
    s = *time / 10000000LL - 11644473600LL;
    if (s < 0 || s > 0xffffffffLL) return 0;
    *secs = (u32)s; return 1;
}
EXPORT void RtlSecondsSince1970ToTime(u32 secs, LARGE_INTEGER *time)
{
    if (time) *time = ((i64)secs + 11644473600LL) * 10000000LL;
}
EXPORT u8 RtlTimeToSecondsSince1980(const LARGE_INTEGER *time, u32 *secs)
{
    i64 s;
    if (!time || !secs) return 0;
    s = *time / 10000000LL - 11960006400LL;
    if (s < 0 || s > 0xffffffffLL) return 0;
    *secs = (u32)s; return 1;
}
EXPORT void RtlSecondsSince1980ToTime(u32 secs, LARGE_INTEGER *time)
{
    if (time) *time = ((i64)secs + 11960006400LL) * 10000000LL;
}
EXPORT void RtlTimeToElapsedTimeFields(const LARGE_INTEGER *time, TIME_FIELDS *tf)
{
    i64 secs = (time ? *time : 0) / 10000000LL;
    memset(tf, 0, sizeof(*tf));
    tf->Hour = (short)(secs / 3600); secs %= 3600;
    tf->Minute = (short)(secs / 60); tf->Second = (short)(secs % 60);
}
EXPORT void RtlSystemTimeToLocalTime(const LARGE_INTEGER *sys, LARGE_INTEGER *loc) { if (loc && sys) *loc = *sys; }
EXPORT void RtlLocalTimeToSystemTime(const LARGE_INTEGER *loc, LARGE_INTEGER *sys) { if (sys && loc) *sys = *loc; }

/* ---------------- GUID / LUID ---------------- */
static int t_hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static u32 t_parse_hex(const char *s, int n)
{
    u32 v = 0; int i, h;
    for (i = 0; i < n; i++) { h = t_hexval(s[i]); if (h < 0) return 0; v = (v << 4) | (u32)h; }
    return v;
}
EXPORT u32 RtlGUIDFromString(const UNICODE_STRING *s, GUID *g)
{
    char buf[40]; u32 i, n;
    if (!s || !g) return STATUS_INVALID_PARAMETER;
    n = s->Length / 2; if (n >= sizeof(buf)) n = sizeof(buf) - 1;
    for (i = 0; i < n; i++) buf[i] = (char)(s->Buffer[i] & 0xff);
    buf[n] = 0;
    if (n < 36 || buf[8] != '-' || buf[13] != '-' || buf[18] != '-' || buf[23] != '-') return STATUS_INVALID_PARAMETER;
    g->Data1 = t_parse_hex(buf, 8);
    g->Data2 = (USHORT)t_parse_hex(buf + 9, 4);
    g->Data3 = (USHORT)t_parse_hex(buf + 14, 4);
    for (i = 0; i < 2; i++) g->Data4[i] = (BYTE)t_parse_hex(buf + 19 + i * 2, 2);
    for (i = 0; i < 6; i++) g->Data4[2 + i] = (BYTE)t_parse_hex(buf + 24 + i * 2, 2);
    return 0;
}
EXPORT u32 RtlStringFromGUID(const GUID *g, UNICODE_STRING *s)
{
    static const char hex[] = "0123456789ABCDEF";
    char tmp[40]; u32 p = 0, i;
    if (!g || !s) return STATUS_INVALID_PARAMETER;
    for (i = 1; i <= 8; i++) tmp[p++] = hex[(g->Data1 >> (32 - i * 4)) & 15];
    tmp[p++] = '-';
    for (i = 1; i <= 4; i++) tmp[p++] = hex[(g->Data2 >> (16 - i * 4)) & 15];
    tmp[p++] = '-';
    for (i = 1; i <= 4; i++) tmp[p++] = hex[(g->Data3 >> (16 - i * 4)) & 15];
    tmp[p++] = '-';
    for (i = 0; i < 2; i++) { tmp[p++] = hex[g->Data4[i] >> 4]; tmp[p++] = hex[g->Data4[i] & 15]; }
    tmp[p++] = '-';
    for (i = 2; i < 8; i++) { tmp[p++] = hex[g->Data4[i] >> 4]; tmp[p++] = hex[g->Data4[i] & 15]; }
    tmp[p] = 0;
    s->Buffer = (WCHAR *)kmalloc((p + 1) * 2);
    if (!s->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; i <= p; i++) s->Buffer[i] = (WCHAR)(u8)tmp[i];
    s->Length = (USHORT)(p * 2); s->MaximumLength = (USHORT)((p + 1) * 2); s->_pad = 0;
    return 0;
}
EXPORT u8 RtlEqualLuid(const LUID *a, const LUID *b) { return a && b && a->LowPart == b->LowPart && a->HighPart == b->HighPart; }
EXPORT void RtlCopyLuid(LUID *dst, const LUID *src) { if (dst && src) *dst = *src; }
EXPORT void RtlCopyLuidAndAttributesArray(const LUID_AND_ATTRIBUTES *src, LUID_AND_ATTRIBUTES *dst, u32 count)
{
    if (src && dst) for (u32 i = 0; i < count; i++) dst[i] = src[i];
}

/* ---------------- SID / ACL / security descriptor ---------------- */
EXPORT u16 RtlLengthSid(const SID *sid) { return sid ? (u16)(8 + 4 * sid->SubAuthorityCount) : 0; }
EXPORT u8 RtlValidSid(const SID *sid)
{
    if (!sid || sid->Revision != 1 || sid->SubAuthorityCount > 15) return 0;
    return sid->IdentifierAuthority[5] <= 5;
}
EXPORT u8 RtlCopySid(u32 dst_len, SID *dst, const SID *src)
{
    u16 n;
    if (!dst || !src) return 0;
    n = RtlLengthSid(src);
    if (dst_len < n) return 0;
    memcpy(dst, src, n);
    return 1;
}
EXPORT u8 RtlEqualSid(const SID *a, const SID *b)
{
    u16 n;
    if (!a || !b || a->Revision != b->Revision || a->SubAuthorityCount != b->SubAuthorityCount) return 0;
    n = RtlLengthSid(a);
    return RtlCompareMemory(a, b, n) == n;
}
EXPORT u32 *RtlSubAuthoritySid(SID *sid, u32 idx) { return (sid && idx < sid->SubAuthorityCount) ? &sid->SubAuthority[idx] : 0; }
EXPORT u8 *RtlSubAuthorityCountSid(SID *sid) { return sid ? &sid->SubAuthorityCount : 0; }
EXPORT u8 RtlInitializeSid(SID *sid, u8 *authority, u8 count)
{
    if (!sid || !authority || count > 15) return 0;
    sid->Revision = 1; sid->SubAuthorityCount = count;
    memcpy(sid->IdentifierAuthority, authority, 6);
    return 1;
}
void RtlFreeSid(SID *sid) { (void)sid; /* NT10 compat: SIDs are caller-supplied or pool-owned; no free here */ }
EXPORT u16 RtlLengthRequiredSid(u32 count) { return (u16)(8 + 4 * count); }

EXPORT u32 RtlCreateAcl(ACL *acl, u32 acl_len, u32 revision)
{
    if (!acl || acl_len < sizeof(ACL)) return STATUS_INVALID_PARAMETER;
    memset(acl, 0, acl_len);
    acl->AclRevision = (u8)revision;
    acl->AclSize = (USHORT)acl_len;
    acl->AceCount = 0;
    return 0;
}
EXPORT u32 RtlAddAce(ACL *acl, u32 revision, u32 starting, void *ace, u32 ace_len)
{
    u32 off, i;
    if (!acl || !ace || ace_len == 0 || ace_len > acl->AclSize) return STATUS_INVALID_PARAMETER;
    if (acl->AclRevision != revision) revision = acl->AclRevision;
    off = sizeof(ACL);
    for (i = 0; i < starting && i < acl->AceCount; i++) {
        ACE_HEADER *h = (ACE_HEADER *)((u8 *)acl + off);
        off += h->AceSize;
    }
    if (off + ace_len > acl->AclSize) return STATUS_BUFFER_TOO_SMALL;
    memmove((u8 *)acl + off + ace_len, (u8 *)acl + off, acl->AclSize - off - ace_len);
    memcpy((u8 *)acl + off, ace, ace_len);
    acl->AceCount++;
    return 0;
}
static u32 t_add_ace_with_sid(ACL *acl, u8 type, u8 flags, u32 mask, const SID *sid)
{
    u8 buf[256]; ACE_HEADER *h = (ACE_HEADER *)buf;
    u16 sl = RtlLengthSid(sid);
    u32 total = 8 + sl;
    if (!acl || !sid || total > sizeof(buf)) return STATUS_INVALID_PARAMETER;
    h->AceType = type; h->AceFlags = flags; h->AceSize = (USHORT)total;
    *(u32 *)(buf + 4) = mask;
    memcpy(buf + 8, sid, sl);
    return RtlAddAce(acl, acl->AclRevision, acl->AceCount, buf, total);
}
EXPORT u32 RtlAddAccessAllowedAce(ACL *acl, u32 revision, u32 mask, const SID *sid)
{
    (void)revision;
    return t_add_ace_with_sid(acl, 0, 0, mask, sid);
}
EXPORT u32 RtlAddAccessAllowedAceEx(ACL *acl, u32 revision, u32 flags, u32 mask, const SID *sid)
{
    (void)revision;
    return t_add_ace_with_sid(acl, 0, (u8)flags, mask, sid);
}
EXPORT u32 RtlAddAccessDeniedAceEx(ACL *acl, u32 revision, u32 flags, u32 mask, const SID *sid)
{
    (void)revision;
    return t_add_ace_with_sid(acl, 1, (u8)flags, mask, sid);
}
EXPORT u32 RtlGetAce(ACL *acl, u32 index, void **ace)
{
    u32 i, off = sizeof(ACL);
    if (!acl || !ace || index >= acl->AceCount) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < index; i++) {
        ACE_HEADER *h = (ACE_HEADER *)((u8 *)acl + off);
        if (h->AceSize < sizeof(ACE_HEADER) || off + h->AceSize > acl->AclSize) return STATUS_INVALID_PARAMETER;
        off += h->AceSize;
    }
    *ace = (u8 *)acl + off;
    return 0;
}
EXPORT u8 RtlValidAcl(ACL *acl)
{
    u32 i, off = sizeof(ACL);
    if (!acl || acl->AclRevision < 2 || acl->AclRevision > 4) return 0;
    if (acl->AclSize < sizeof(ACL) || acl->AclSize < 8 + acl->AceCount * 4) return 0;
    for (i = 0; i < acl->AceCount; i++) {
        ACE_HEADER *h = (ACE_HEADER *)((u8 *)acl + off);
        if (h->AceSize < 4 || off + h->AceSize > acl->AclSize) return 0;
        off += h->AceSize;
    }
    return 1;
}
EXPORT u32 RtlQueryInformationAcl(ACL *acl, void *out, u32 len, u32 info_class)
{
    if (!acl || !out) return STATUS_INVALID_PARAMETER;
    if (info_class == 0) { /* AclBasicInformation */
        if (len < sizeof(ACL)) return STATUS_BUFFER_TOO_SMALL;
        memcpy(out, acl, sizeof(ACL)); return 0;
    }
    if (info_class == 1) { /* AclSizeInformation: 16 bytes */
        if (len < 16) return STATUS_BUFFER_TOO_SMALL;
        *(u32 *)out = acl->AceCount;
        *((u32 *)out + 1) = acl->AclSize;
        *((u32 *)out + 2) = sizeof(ACL);
        *((u32 *)out + 3) = acl->AclSize - sizeof(ACL);
        return 0;
    }
    return STATUS_INVALID_INFO_CLASS;
}
EXPORT u8 RtlFirstFreeAce(ACL *acl, void **ace)
{
    u32 i, off = sizeof(ACL);
    if (!acl || !ace) return 0;
    for (i = 0; i < acl->AceCount; i++) {
        ACE_HEADER *h = (ACE_HEADER *)((u8 *)acl + off);
        if (h->AceSize < 4 || off + h->AceSize > acl->AclSize) return 0;
        off += h->AceSize;
    }
    *ace = (u8 *)acl + off;
    return 1;
}
EXPORT u32 RtlCreateSecurityDescriptor(SECURITY_DESCRIPTOR *sd, u32 revision)
{
    if (!sd) return STATUS_INVALID_PARAMETER;
    memset(sd, 0, sizeof(*sd));
    sd->Revision = (BYTE)revision;
    sd->Control = 0x8000; /* SE_SELF_RELATIVE? NT10 stores absolute pointers; mark none */
    return 0;
}
EXPORT u8 RtlValidSecurityDescriptor(const SECURITY_DESCRIPTOR *sd)
{
    if (!sd || sd->Revision != 1) return 0;
    if (sd->Owner && !RtlValidSid((const SID *)sd->Owner)) return 0;
    if (sd->Group && !RtlValidSid((const SID *)sd->Group)) return 0;
    if (sd->Dacl && !RtlValidAcl((ACL *)sd->Dacl)) return 0;
    if (sd->Sacl && !RtlValidAcl((ACL *)sd->Sacl)) return 0;
    return 1;
}
EXPORT u32 RtlLengthSecurityDescriptor(const SECURITY_DESCRIPTOR *sd) { return sd ? sizeof(*sd) : 0; }
EXPORT u32 RtlSetDaclSecurityDescriptor(SECURITY_DESCRIPTOR *sd, u8 present, ACL *dacl, u8 defaulted)
{
    if (!sd) return STATUS_INVALID_PARAMETER;
    if (present) { sd->Control |= 0x0004; sd->Dacl = dacl; } else { sd->Control &= ~0x0004; sd->Dacl = 0; }
    if (defaulted) sd->Control |= 0x0008; else sd->Control &= ~0x0008;
    return 0;
}
EXPORT u32 RtlGetDaclSecurityDescriptor(const SECURITY_DESCRIPTOR *sd, u8 *present, ACL **dacl, u8 *defaulted)
{
    if (!sd) return STATUS_INVALID_PARAMETER;
    if (present) *present = (sd->Control & 0x0004) ? 1 : 0;
    if (dacl) *dacl = (ACL *)sd->Dacl;
    if (defaulted) *defaulted = (sd->Control & 0x0008) ? 1 : 0;
    return 0;
}
EXPORT u32 RtlSetOwnerSecurityDescriptor(SECURITY_DESCRIPTOR *sd, SID *owner, u8 defaulted)
{
    if (!sd) return STATUS_INVALID_PARAMETER;
    if (owner) sd->Control |= 0x0001; else sd->Control &= ~0x0001;
    sd->Owner = owner;
    if (defaulted) sd->Control |= 0x0002; else sd->Control &= ~0x0002;
    return 0;
}
EXPORT u32 RtlGetOwnerSecurityDescriptor(const SECURITY_DESCRIPTOR *sd, SID **owner, u8 *defaulted)
{
    if (!sd) return STATUS_INVALID_PARAMETER;
    if (owner) *owner = (SID *)sd->Owner;
    if (defaulted) *defaulted = (sd->Control & 0x0002) ? 1 : 0;
    return 0;
}
EXPORT u32 RtlSetGroupSecurityDescriptor(SECURITY_DESCRIPTOR *sd, SID *group, u8 defaulted)
{
    if (!sd) return STATUS_INVALID_PARAMETER;
    if (group) sd->Control |= 0x0002; else sd->Control &= ~0x0002;
    sd->Group = group;
    if (defaulted) sd->Control |= 0x0002;
    return 0;
}
EXPORT u32 RtlGetGroupSecurityDescriptor(const SECURITY_DESCRIPTOR *sd, SID **group, u8 *defaulted)
{
    if (!sd) return STATUS_INVALID_PARAMETER;
    if (group) *group = (SID *)sd->Group;
    if (defaulted) *defaulted = (sd->Control & 0x0002) ? 1 : 0;
    return 0;
}
EXPORT u32 RtlSetControlSecurityDescriptor(SECURITY_DESCRIPTOR *sd, u16 bits, u16 value)
{
    if (!sd) return STATUS_INVALID_PARAMETER;
    sd->Control = (USHORT)((sd->Control & ~bits) | (value & bits));
    return 0;
}
EXPORT u32 RtlGetControlSecurityDescriptor(const SECURITY_DESCRIPTOR *sd, u16 *control, u32 *revision)
{
    if (!sd) return STATUS_INVALID_PARAMETER;
    if (control) *control = sd->Control;
    if (revision) *revision = sd->Revision;
    return 0;
}
EXPORT u32 RtlSetSaclSecurityDescriptor(SECURITY_DESCRIPTOR *sd, u8 present, ACL *sacl, u8 defaulted)
{
    if (!sd) return STATUS_INVALID_PARAMETER;
    if (present) { sd->Control |= 0x0010; sd->Sacl = sacl; } else { sd->Control &= ~0x0010; sd->Sacl = 0; }
    if (defaulted) sd->Control |= 0x0020; else sd->Control &= ~0x0020;
    return 0;
}
EXPORT u32 RtlGetSaclSecurityDescriptor(const SECURITY_DESCRIPTOR *sd, u8 *present, ACL **sacl, u8 *defaulted)
{
    if (!sd) return STATUS_INVALID_PARAMETER;
    if (present) *present = (sd->Control & 0x0010) ? 1 : 0;
    if (sacl) *sacl = (ACL *)sd->Sacl;
    if (defaulted) *defaulted = (sd->Control & 0x0020) ? 1 : 0;
    return 0;
}
EXPORT u8 RtlOwnerAcesPresent(ACL *acl)
{
    u32 i, off = sizeof(ACL);
    if (!acl) return 0;
    for (i = 0; i < acl->AceCount; i++) {
        ACE_HEADER *h = (ACE_HEADER *)((u8 *)acl + off);
        if (h->AceSize < 4 || off + h->AceSize > acl->AclSize) break;
        if (h->AceType == 0 && (h->AceFlags & 0x08)) return 1; /* INHERIT_ONLY? OWNER_DEFAULTED-like ACE flag */
        off += h->AceSize;
    }
    return 0;
}
EXPORT void *RtlFindAceByType(ACL *acl, u32 type, u32 *index)
{
    u32 i, off = sizeof(ACL);
    if (!acl) return 0;
    for (i = 0; i < acl->AceCount; i++) {
        ACE_HEADER *h = (ACE_HEADER *)((u8 *)acl + off);
        if (h->AceSize < 4 || off + h->AceSize > acl->AclSize) break;
        if (h->AceType == type) { if (index) *index = i; return h; }
        off += h->AceSize;
    }
    return 0;
}
EXPORT u32 RtlDeleteAce(ACL *acl, u32 index)
{
    u32 i, off = sizeof(ACL); ACE_HEADER *h; u32 sz;
    if (!acl || index >= acl->AceCount) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < index; i++) { h = (ACE_HEADER *)((u8 *)acl + off); off += h->AceSize; }
    h = (ACE_HEADER *)((u8 *)acl + off); sz = h->AceSize;
    if (off + sz > acl->AclSize) return STATUS_INVALID_PARAMETER;
    memmove((u8 *)acl + off, (u8 *)acl + off + sz, acl->AclSize - off - sz);
    acl->AceCount--;
    return 0;
}
EXPORT void RtlMapGenericMask(u32 *mask, const u32 *mapping)
{
    u32 v = mask ? *mask : 0, out = v, generic;
    if (!mask || !mapping) return;
    for (u32 i = 0; i < 4; i++) {
        generic = v & (0xf0000000u >> (i * 4) & 0xf0000000u);
        (void)generic;
    }
    if (v & 0x80000000u) out |= mapping[0]; /* GENERIC_READ */
    if (v & 0x40000000u) out |= mapping[1]; /* GENERIC_WRITE */
    if (v & 0x20000000u) out |= mapping[2]; /* GENERIC_EXECUTE */
    if (v & 0x10000000u) out |= mapping[3]; /* GENERIC_ALL */
    *mask = out & ~0xf0000000u;
}

/* ---------------- version / status / image ---------------- */
typedef struct { u32 osver_size; u32 major; u32 minor; u32 build; u32 platform; u16 csd_len; u16 pad; char csd[128]; } OSVERSIONINFOW_T;
EXPORT u32 RtlGetVersion(OSVERSIONINFOW_T *v)
{
    if (!v) return STATUS_INVALID_PARAMETER;
    v->major = 10; v->minor = 0; v->build = 19045; v->platform = 2; v->csd_len = 0; v->csd[0] = 0;
    return 0;
}
EXPORT u32 RtlGetNtGlobalFlags(void) { return 0; }
EXPORT u32 RtlGetNtProductType(void) { return 1; /* NtProductWinNt */ }
EXPORT u32 RtlGetSuiteMask(void) { return 0x100; /* VER_SUITE_SINGLEUSERTS */ }
EXPORT u8 RtlIsNtDdiVersionAvailable(u32 ver) { return ver <= 0x0a000008u; }
EXPORT u8 RtlGetProductInfo(u32 major, u32 minor, u32 sp, u32 edition, u32 *type)
{
    (void)sp; (void)edition;
    if (!type) return 0;
    *type = (major == 10 && minor == 0) ? 0x30 : 0; /* Windows 10 */
    return 1;
}
EXPORT u32 RtlVerifyVersionInfo(void *info, u32 type_mask, u64 cond_mask)
{
    (void)type_mask; (void)cond_mask;
    if (!info) return STATUS_INVALID_PARAMETER;
    return 0; /* NT10 reports Windows 10 19045, matches any 10.0 request */
}
EXPORT u32 RtlNtStatusToDosErrorNoTeb(u32 status);
EXPORT u32 RtlNtStatusToDosError(u32 status) { return RtlNtStatusToDosErrorNoTeb(status); }
EXPORT u32 RtlNtStatusToDosErrorNoTeb(u32 status)
{
    switch (status) {
    case 0: return 0;
    case STATUS_ACCESS_DENIED: return 5;
    case STATUS_INVALID_HANDLE: return 6;
    case STATUS_INVALID_PARAMETER: return 87;
    case STATUS_BUFFER_TOO_SMALL: return 122;
    case STATUS_NOT_IMPLEMENTED: return 120;
    case STATUS_NOT_FOUND: return 2;
    case STATUS_INVALID_INFO_CLASS: return 124;
    default: return 317; /* ERROR_MR_MID_NOT_FOUND */
    }
}
static u8 *t_image_base(u64 base, u32 *out_size)
{
    u32 e_lfanew, nsects, opt_size; u8 *b = (u8 *)base;
    if (!b || b[0] != 'M' || b[1] != 'Z') return 0;
    e_lfanew = *(u32 *)(b + 0x3c);
    if (*(u32 *)(b + e_lfanew) != 0x00004550u) return 0;
    nsects = *(u16 *)(b + e_lfanew + 6);
    opt_size = *(u16 *)(b + e_lfanew + 20);
    if (out_size) *out_size = *(u32 *)(b + e_lfanew + 24 + 56);
    if (!out_size) { (void)nsects; (void)opt_size; }
    return b + e_lfanew;
}
EXPORT void *RtlImageNtHeader(u64 base)
{
    u8 *b = (u8 *)base;
    u32 off;
    if (!b || b[0] != 'M' || b[1] != 'Z') return 0;
    off = *(u32 *)(b + 0x3c);
    if (*(u32 *)(b + off) != 0x00004550u) return 0;
    return b + off;
}
EXPORT u32 RtlImageNtHeaderEx(u32 flags, u64 base, u64 size, void **out)
{
    u32 e_lfanew;
    (void)flags;
    if (!base || !size || !out) return STATUS_INVALID_PARAMETER;
    if (base + size < base || base + size < base + 0x40) return STATUS_INVALID_PARAMETER;
    if (((u8 *)base)[0] != 'M' || ((u8 *)base)[1] != 'Z') return STATUS_INVALID_PARAMETER;
    e_lfanew = *(u32 *)((u8 *)base + 0x3c);
    if (e_lfanew + 0x108 > size) return STATUS_INVALID_PARAMETER;
    if (*(u32 *)((u8 *)base + e_lfanew) != 0x00004550u) return STATUS_INVALID_PARAMETER;
    *out = (u8 *)base + e_lfanew;
    return 0;
}
EXPORT void *RtlImageDirectoryEntryToData(u64 base, u8 mapped_as_image, u32 dir_index, u32 *out_size)
{
    u8 *nt = (u8 *)RtlImageNtHeader(base);
    u32 num_dirs, off, sec_off, nsects, opt_size, idx;
    if (!nt || dir_index >= 16) return 0;
    num_dirs = *(u32 *)(nt + 0x84);
    if (dir_index >= num_dirs) return 0;
    off = *(u32 *)(nt + 0x88 + dir_index * 8); /* DataDirectory RVA */
    if (out_size) *out_size = *(u32 *)(nt + 0x8c + dir_index * 8);
    if (!off) return 0;
    if (mapped_as_image) return (u8 *)base + off;
    opt_size = *(u16 *)(nt + 20);
    nsects = *(u16 *)(nt + 6);
    sec_off = (u32)((nt - (u8 *)base) + 24 + opt_size);
    for (idx = 0; idx < nsects; idx++) {
        u8 *s = (u8 *)base + sec_off + idx * 40;
        u32 va = *(u32 *)(s + 12), raw_size = *(u32 *)(s + 16), raw = *(u32 *)(s + 20);
        u32 vsize = *(u32 *)(s + 8);
        if (off >= va && off < va + (vsize ? vsize : raw_size)) {
            u32 delta = off - va;
            if (delta >= raw_size) return 0;
            return (u8 *)base + raw + delta;
        }
    }
    return 0;
}
EXPORT u64 RtlPcToFileHeader(u64 pc, u64 *base)
{
    u32 i, n = pe_module_count();
    for (i = 0; i < n; i++) {
        const char *name; u64 b, sz, ent;
        if (pe_module_get(i, &name, &b, &sz, &ent) && pc >= b && pc < b + sz) {
            if (base) *base = b;
            return b;
        }
    }
    if (pc >= g_nt10_image_base && pc < g_nt10_image_base + 0x1000000ULL) {
        if (base) *base = g_nt10_image_base;
        return g_nt10_image_base;
    }
    if (base) *base = 0;
    return 0;
}

/* ---------------- run-once ---------------- */
EXPORT void RtlRunOnceInitialize(u64 *once) { if (once) *once = 0; }
EXPORT u32 RtlRunOnceBeginInitialize(u64 *once, u32 flags, void **context)
{
    if (!once) return STATUS_INVALID_PARAMETER;
    if (context) *context = (void *)once[1];
    if (flags & 1) { if (*once == 2) return STATUS_SUCCESS; *once = 2; return STATUS_SUCCESS; }
    if (*once == 0) { *once = 1; return STATUS_PENDING; }
    if (*once == 2) return STATUS_SUCCESS;
    return STATUS_PENDING;
}
EXPORT u32 RtlRunOnceComplete(u64 *once, u32 flags, void *context)
{
    if (!once) return STATUS_INVALID_PARAMETER;
    if (flags & 0x80000000u) { *once = 0; return 0; }
    once[1] = (u64)context;
    *once = 2;
    return 0;
}
EXPORT u32 RtlRunOnceExecuteOnce(u64 *once, u64 callback, void *param, void **context)
{
    u32 r;
    if (!once || !callback) return STATUS_INVALID_PARAMETER;
    if (*once == 2) { if (context) *context = (void *)once[1]; return 0; }
    r = RtlRunOnceBeginInitialize(once, 0, context);
    if (r == STATUS_SUCCESS) return 0;
    typedef u32 (*init_fn)(u64 *, void *, void **);
    r = ((init_fn)callback)(once, param, context);
    if (r == STATUS_SUCCESS) RtlRunOnceComplete(once, 0, context ? *context : 0);
    return r;
}

/* ---------------- UTF8 / multibyte ---------------- */
EXPORT u32 RtlUTF8ToUnicodeN(WCHAR *dst, u32 dst_bytes, u32 *written, const char *src, u32 src_bytes)
{
    u32 i = 0, o = 0; u32 w = 0;
    while (i < src_bytes) {
        u8 c = (u8)src[i++]; u32 cp;
        if (c < 0x80) cp = c;
        else if ((c & 0xe0) == 0xc0 && i < src_bytes) { cp = ((c & 0x1f) << 6) | ((u8)src[i++] & 0x3f); }
        else if ((c & 0xf0) == 0xe0 && i + 1 < src_bytes) {
            cp = ((c & 0x0f) << 12) | (((u8)src[i] & 0x3f) << 6);
            cp |= (u32)((u8)src[i + 1] & 0x3f); i += 2;
        } else if ((c & 0xf8) == 0xf0 && i + 2 < src_bytes) {
            cp = ((c & 0x07) << 18) | (((u8)src[i] & 0x3f) << 12) | (((u8)src[i + 1] & 0x3f) << 6);
            cp |= (u32)((u8)src[i + 2] & 0x3f); i += 3;
        } else cp = 0xfffd;
        if (cp <= 0xffff) {
            if (o + 2 > dst_bytes) break;
            dst[o / 2] = (WCHAR)cp; o += 2;
        } else {
            cp -= 0x10000;
            if (o + 4 > dst_bytes) break;
            dst[o / 2] = (WCHAR)(0xd800 + (cp >> 10));
            dst[o / 2 + 1] = (WCHAR)(0xdc00 + (cp & 0x3ff)); o += 4;
        }
    }
    w = o;
    if (written) *written = w;
    return 0;
}
EXPORT u32 RtlUnicodeToUTF8N(char *dst, u32 dst_bytes, u32 *written, const WCHAR *src, u32 src_bytes)
{
    u32 i = 0, o = 0, n = src_bytes / 2;
    while (i < n) {
        u32 cp = src[i++], need;
        if (cp >= 0xd800 && cp <= 0xdbff && i < n) {
            u32 lo = src[i]; if (lo >= 0xdc00 && lo <= 0xdfff) { cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00); i++; }
        }
        if (cp < 0x80) need = 1;
        else if (cp < 0x800) need = 2;
        else if (cp < 0x10000) need = 3;
        else need = 4;
        if (o + need > dst_bytes) break;
        if (need == 1) dst[o++] = (char)cp;
        else if (need == 2) { dst[o++] = (char)(0xc0 | (cp >> 6)); dst[o++] = (char)(0x80 | (cp & 0x3f)); }
        else if (need == 3) { dst[o++] = (char)(0xe0 | (cp >> 12)); dst[o++] = (char)(0x80 | ((cp >> 6) & 0x3f)); dst[o++] = (char)(0x80 | (cp & 0x3f)); }
        else { dst[o++] = (char)(0xf0 | (cp >> 18)); dst[o++] = (char)(0x80 | ((cp >> 12) & 0x3f)); dst[o++] = (char)(0x80 | ((cp >> 6) & 0x3f)); dst[o++] = (char)(0x80 | (cp & 0x3f)); }
    }
    if (written) *written = o;
    return 0;
}
EXPORT u32 RtlUTF8StringToUnicodeString(UNICODE_STRING *dst, const UTF8_STRING *src, u8 alloc)
{
    u32 need, written = 0, r;
    if (!dst || !src) return STATUS_INVALID_PARAMETER;
    need = (src->Length + 1) * 2;
    if (alloc) { dst->Buffer = (WCHAR *)kmalloc(need + 2); if (!dst->Buffer) return STATUS_INSUFFICIENT_RESOURCES; dst->MaximumLength = (USHORT)need; }
    else if (dst->MaximumLength < need) return STATUS_BUFFER_TOO_SMALL;
    r = RtlUTF8ToUnicodeN(dst->Buffer, need, &written, src->Buffer, src->Length);
    dst->Length = (USHORT)written;
    return r;
}
EXPORT u32 RtlUnicodeStringToUTF8String(UTF8_STRING *dst, const UNICODE_STRING *src, u8 alloc)
{
    u32 need = src ? src->Length * 2 + 4 : 0, written = 0, r;
    if (!dst || !src) return STATUS_INVALID_PARAMETER;
    if (alloc) { dst->Buffer = (char *)kmalloc(need + 1); if (!dst->Buffer) return STATUS_INSUFFICIENT_RESOURCES; dst->MaximumLength = (USHORT)need; }
    else if (dst->MaximumLength < need) return STATUS_BUFFER_TOO_SMALL;
    r = RtlUnicodeToUTF8N(dst->Buffer, need, &written, src->Buffer, src->Length);
    dst->Length = (USHORT)written;
    if (dst->Buffer) dst->Buffer[written] = 0;
    return r;
}
EXPORT u32 RtlMultiByteToUnicodeN(WCHAR *dst, u32 dst_bytes, u32 *written, const char *src, u32 src_bytes)
{
    u32 i, n = src_bytes;
    if (n * 2 > dst_bytes) n = dst_bytes / 2;
    for (i = 0; i < n; i++) dst[i] = (WCHAR)(u8)src[i];
    if (written) *written = n * 2;
    return 0;
}
EXPORT u32 RtlUnicodeToMultiByteN(char *dst, u32 dst_bytes, u32 *written, const WCHAR *src, u32 src_bytes)
{
    u32 i, n = src_bytes / 2;
    if (n > dst_bytes) n = dst_bytes;
    for (i = 0; i < n; i++) dst[i] = (char)(src[i] & 0xff);
    if (written) *written = n;
    return 0;
}
EXPORT u32 RtlMultiByteToUnicodeSize(u32 *size, const char *src, u32 src_bytes) { (void)src; *size = src_bytes * 2; return 0; }
EXPORT u32 RtlUnicodeToMultiByteSize(u32 *size, const WCHAR *src, u32 src_bytes) { (void)src; *size = src_bytes / 2; return 0; }
EXPORT u32 RtlOemToUnicodeN(WCHAR *dst, u32 dst_bytes, u32 *written, const char *src, u32 src_bytes) { return RtlMultiByteToUnicodeN(dst, dst_bytes, written, src, src_bytes); }
EXPORT u32 RtlUnicodeToOemN(char *dst, u32 dst_bytes, u32 *written, const WCHAR *src, u32 src_bytes) { return RtlUnicodeToMultiByteN(dst, dst_bytes, written, src, src_bytes); }
EXPORT u32 RtlCustomCPToUnicodeN(WCHAR *dst, u32 dst_bytes, u32 *written, const char *src, u32 src_bytes) { return RtlMultiByteToUnicodeN(dst, dst_bytes, written, src, src_bytes); }
EXPORT u32 RtlUnicodeToCustomCPN(char *dst, u32 dst_bytes, u32 *written, const WCHAR *src, u32 src_bytes) { return RtlUnicodeToMultiByteN(dst, dst_bytes, written, src, src_bytes); }
EXPORT u32 RtlUpcaseUnicodeToMultiByteN(char *dst, u32 dst_bytes, u32 *written, const WCHAR *src, u32 src_bytes)
{
    u32 i, n = src_bytes / 2;
    if (n > dst_bytes) n = dst_bytes;
    for (i = 0; i < n; i++) dst[i] = (char)(t_unicode_upper(src[i]) & 0xff);
    if (written) *written = n;
    return 0;
}
EXPORT u32 RtlUpcaseUnicodeToOemN(char *dst, u32 dst_bytes, u32 *written, const WCHAR *src, u32 src_bytes) { return RtlUpcaseUnicodeToMultiByteN(dst, dst_bytes, written, src, src_bytes); }

EXPORT u32 RtlUpcaseUnicodeStringToAnsiString(ANSI_STRING *dst, const UNICODE_STRING *src, u8 alloc)
{
    u32 r, i;
    r = RtlUnicodeStringToAnsiString(dst, src, alloc);
    if (r == 0) for (i = 0; i < dst->Length; i++) dst->Buffer[i] = (char)t_ascii_lower((u8)dst->Buffer[i]);
    return r;
}
EXPORT u32 RtlUnicodeStringToOemString(ANSI_STRING *dst, const UNICODE_STRING *src, u8 alloc) { return RtlUnicodeStringToAnsiString(dst, src, alloc); }
EXPORT u32 RtlOemStringToUnicodeString(UNICODE_STRING *dst, const ANSI_STRING *src, u8 alloc) { return RtlAnsiStringToUnicodeString(dst, src, alloc); }
EXPORT u32 RtlUnicodeStringToCountedOemString(ANSI_STRING *dst, const UNICODE_STRING *src, u8 alloc) { return RtlUnicodeStringToAnsiString(dst, src, alloc); }
EXPORT u32 RtlOemStringToCountedUnicodeString(UNICODE_STRING *dst, const ANSI_STRING *src, u8 alloc) { return RtlAnsiStringToUnicodeString(dst, src, alloc); }

/* ---------------- access masks / correlation vector ---------------- */
EXPORT u8 RtlAreAllAccessesGranted(u32 granted, u32 desired) { return (granted & desired) == desired; }
EXPORT u8 RtlAreAnyAccessesGranted(u32 granted, u32 desired) { return (granted & desired) != 0; }

typedef struct { u8 value[16]; u8 length; u8 version; } NT10_CV;
EXPORT u32 RtlInitializeCorrelationVector(NT10_CV *cv, u32 version, const GUID *guid)
{
    u64 r = 0;
    if (!cv) return STATUS_INVALID_PARAMETER;
    memset(cv, 0, sizeof(*cv));
    cv->version = (u8)version;
    cv->length = 0;
    if (guid) memcpy(cv->value, guid, 8);
    (void)r;
    return 0;
}
EXPORT u32 RtlIncrementCorrelationVector(NT10_CV *cv)
{
    int i;
    if (!cv || cv->length >= 16) return STATUS_INVALID_PARAMETER;
    for (i = (int)cv->length - 1; i >= 0; i--) {
        if (cv->value[i] < 9) { cv->value[i]++; return 0; }
        cv->value[i] = 0;
    }
    if (cv->length < 16) { cv->value[0] = 1; cv->length++; }
    return 0;
}
EXPORT u32 RtlValidateCorrelationVector(NT10_CV *cv)
{
    u32 i;
    if (!cv || cv->length > 16) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < cv->length; i++) if (cv->value[i] > 9) return STATUS_INVALID_PARAMETER;
    return 0;
}
EXPORT u32 RtlExtendCorrelationVector(NT10_CV *cv) { return RtlIncrementCorrelationVector(cv); }

#pragma code_seg()
