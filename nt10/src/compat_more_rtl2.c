/* compat_more_rtl2.c — additional NT10 Rtl exports (tables, atoms, ranges, SD/Ace, compression, boot/time). */
#include "compat_abi.h"
#define EXPORT __declspec(dllexport)
#pragma code_seg("PAGE")
extern long RtlConvertSidToUnicodeString(UNICODE_STRING *, const SID *, u8);
extern long RtlCompareUnicodeString(const UNICODE_STRING *, const UNICODE_STRING *, u8);
extern u32 RtlEqualUnicodeString(const UNICODE_STRING *, const UNICODE_STRING *, u8);
extern u32 RtlUpcaseUnicodeString(UNICODE_STRING *, const UNICODE_STRING *, u8);
extern u32 RtlAnsiStringToUnicodeString(UNICODE_STRING *, const STRING *, u8);
extern u32 RtlUnicodeStringToAnsiString(STRING *, const UNICODE_STRING *, u8);
extern void RtlInitUnicodeString(UNICODE_STRING *, const WCHAR *);
extern void RtlInitAnsiString(STRING *, const char *);
extern u32 RtlHashUnicodeString(const UNICODE_STRING *, u8, u32, u32 *);
extern u32 RtlFindUnicodeSubstring(const UNICODE_STRING *, const UNICODE_STRING *, u32);
extern u32 RtlAddAce(ACL *, u32, u32, void *, u32);
extern u32 RtlAddAccessAllowedAce(ACL *, u32, u32, SID *);
extern u32 RtlAddAccessDeniedAceEx(ACL *, u32, u32, u32, SID *);
extern u32 RtlAddAccessAllowedAceEx(ACL *, u32, u32, u32, SID *);

extern u32 RtlCreateSecurityDescriptor(void *, u32);
extern u32 RtlValidSecurityDescriptor(void *);
extern u32 RtlLengthSecurityDescriptor(void *);
extern u32 RtlSetDaclSecurityDescriptor(void *, u8, ACL *, u8);
extern u32 RtlCreateAcl(ACL *, u32, u32);

/* ---------- range list (sorted array list, 32 nodes max) ---------- */
#define RL_MAX 32
typedef struct { u64 lo, hi; void *owner; } rl_item_t;
typedef struct { u32 count; rl_item_t items[RL_MAX]; } rl_t;
EXPORT void RtlInitializeRangeList(void *rl) { if (rl) memset(rl, 0, sizeof(rl_t)); }
EXPORT void RtlFreeRangeList(void *rl) { if (rl) memset(rl, 0, sizeof(rl_t)); }
EXPORT u32 RtlAddRange(void *rl, u64 lo, u64 hi, u32 a, void *owner, void *b)
{
    rl_t *r = (rl_t *)rl; u32 i; (void)a; (void)b;
    if (!r || r->count >= RL_MAX || hi < lo) return 0;
    for (i = 0; i < r->count; i++) if (lo <= r->items[i].hi + 1 && hi + 1 >= r->items[i].lo) {
        if (lo < r->items[i].lo) r->items[i].lo = lo;
        if (hi > r->items[i].hi) r->items[i].hi = hi;
        return 1;
    }
    r->items[r->count].lo = lo; r->items[r->count].hi = hi; r->items[r->count].owner = owner; r->count++;
    return 1;
}
EXPORT u32 RtlDeleteRange(void *rl, u64 lo, u64 hi, void *owner)
{
    rl_t *r = (rl_t *)rl; u32 i; (void)owner;
    if (!r) return 0;
    for (i = 0; i < r->count; i++) if (r->items[i].lo == lo && r->items[i].hi == hi) {
        r->items[i] = r->items[r->count - 1]; r->count--; return 1;
    }
    return 0;
}
EXPORT u32 RtlDeleteOwnersRanges(void *rl, void *owner)
{
    rl_t *r = (rl_t *)rl; u32 i = 0, n = 0;
    if (!r) return 0;
    while (i < r->count) { if (r->items[i].owner == owner) { r->items[i] = r->items[r->count - 1]; r->count--; n++; } else i++; }
    return n;
}
EXPORT u32 RtlCopyRangeList(void *dst, void *src)
{ rl_t *d = (rl_t *)dst, *s = (rl_t *)src; if (!d || !s) return 0; memcpy(d, s, sizeof(rl_t)); return s->count; }
EXPORT void *RtlGetFirstRange(void *rl, void **ctx, void **out)
{
    rl_t *r = (rl_t *)rl; if (!r || r->count == 0 || !out) return 0;
    *(rl_item_t **)out = &r->items[0]; if (ctx) *ctx = &r->items[1]; return r->items[0].owner;
}
EXPORT void *RtlGetLastRange(void *rl, void **ctx, void **out)
{
    rl_t *r = (rl_t *)rl; if (!r || r->count == 0 || !out) return 0;
    *(rl_item_t **)out = &r->items[r->count - 1]; if (ctx) *ctx = &r->items[r->count - 2]; return r->items[r->count - 1].owner;
}
EXPORT void *RtlGetNextRange(void **ctx, void **out)
{
    rl_t *r = (rl_t *)((u8 *)*ctx - sizeof(u32) - 0); /* recover container from item pointer via index not needed */
    (void)r;
    if (!ctx || !*ctx || !out) return 0;
    /* items are contiguous inside rl_t; callers pass pointer to next item */
    *(rl_item_t **)out = *(rl_item_t **)ctx; return (*(rl_item_t **)out)->owner;
}
EXPORT u32 RtlFindRange(void *rl, u64 lo, u64 hi, u32 a, u64 b, u64 c, void *owner, void **out)
{
    rl_t *r = (rl_t *)rl; u32 i; (void)a; (void)b; (void)c; (void)owner;
    if (!r) return 0;
    for (i = 0; i < r->count; i++) if (r->items[i].lo <= lo && r->items[i].hi >= hi) { if (out) *(rl_item_t **)out = &r->items[i]; return 1; }
    return 0;
}
EXPORT u32 RtlIsRangeAvailable(void *rl, u64 lo, u64 hi, u32 a, u64 b, u64 c, void **out)
{ return RtlFindRange(rl, lo, hi, a, b, c, 0, out); }
EXPORT u32 RtlInvertRangeList(void *dst, void *src)
{
    rl_t *d = (rl_t *)dst, *s = (rl_t *)src; u64 prev = 0; u32 i;
    if (!d || !s) return 0; d->count = 0;
    for (i = 0; i < s->count && d->count < RL_MAX; i++) {
        if (s->items[i].lo > prev) { d->items[d->count].lo = prev; d->items[d->count].hi = s->items[i].lo; d->count++; }
        prev = s->items[i].hi;
    }
    if (d->count < RL_MAX) { d->items[d->count].lo = prev; d->items[d->count].hi = ~0ull; d->count++; }
    return 1;
}
EXPORT u32 RtlInvertRangeListEx(void *dst, void *src, void *cb) { (void)cb; return RtlInvertRangeList(dst, src); }
EXPORT u32 RtlMergeRangeLists(void *dst, void *s1, void *s2, u32 a)
{ rl_t *d = (rl_t *)dst, *x = (rl_t *)s1, *y = (rl_t *)s2; u32 i; (void)a; if (!d || !x || !y) return 0; d->count = 0; for (i = 0; i < x->count && d->count < RL_MAX; i++) d->items[d->count++] = x->items[i]; for (i = 0; i < y->count && d->count < RL_MAX; i++) { u64 lo = y->items[i].lo, hi = y->items[i].hi; RtlAddRange(d, lo, hi, 0, y->items[i].owner, 0); } return 1; }
EXPORT u32 RtlFindClosestEncodableLength(u64 len, u64 *out) { if (out) *out = len; return 1; }

/* ---------- atoms ---------- */
typedef struct { u16 atom; u16 len; u16 pin; u16 used; WCHAR name[40]; } atom_slot_t;
typedef struct { u32 magic; u32 count; atom_slot_t s[64]; } atom_table_t;
EXPORT u32 RtlCreateAtomTable(u32 entries, void **out) { (void)entries; if (!out) return STATUS_INVALID_PARAMETER; atom_table_t *t = (atom_table_t *)kmalloc(sizeof(atom_table_t)); if (!t) return STATUS_INSUFFICIENT_RESOURCES; memset(t, 0, sizeof(*t)); t->magic = 0x41544f4d; *out = t; return 0; }
EXPORT u32 RtlCreateAtomTableEx(u32 flags, u32 entries, void **out) { (void)flags; return RtlCreateAtomTable(entries, out); }
EXPORT void RtlDestroyAtomTable(void *tab) { if (tab) kfree(tab); }
EXPORT void RtlEmptyAtomTable(void *tab, u8 pin) { atom_table_t *t = (atom_table_t *)tab; (void)pin; if (t) { t->count = 0; memset(t->s, 0, sizeof(t->s)); } }
EXPORT u32 RtlAddAtomToAtomTable(void *tab, WCHAR *name, u16 *atom)
{
    atom_table_t *t = (atom_table_t *)tab; u32 i, len = 0;
    if (!t || !name || !atom) return STATUS_INVALID_PARAMETER;
    while (name[len] && len < 39) len++;
    for (i = 0; i < 64; i++) if (t->s[i].used && t->s[i].len == len && memcmp(t->s[i].name, name, len * 2) == 0) { *atom = t->s[i].atom; t->s[i].pin++; return 0; }
    for (i = 0; i < 64; i++) if (!t->s[i].used) { t->s[i].used = 1; t->s[i].atom = 0xc000 | (u16)(i + 1); t->s[i].len = (u16)len; memcpy(t->s[i].name, name, len * 2); t->s[i].pin = 1; *atom = t->s[i].atom; t->count++; return 0; }
    return STATUS_INSUFFICIENT_RESOURCES;
}
EXPORT u32 RtlAddAtomToAtomTableEx(void *tab, WCHAR *name, void *a, u16 *atom) { (void)a; return RtlAddAtomToAtomTable(tab, name, atom); }
EXPORT u32 RtlLookupAtomInAtomTable(void *tab, WCHAR *name, u16 *atom)
{
    atom_table_t *t = (atom_table_t *)tab; u32 i, len = 0;
    if (!t || !name) return STATUS_INVALID_PARAMETER;
    while (name[len] && len < 39) len++;
    for (i = 0; i < 64; i++) if (t->s[i].used && t->s[i].len == len && memcmp(t->s[i].name, name, len * 2) == 0) { if (atom) *atom = t->s[i].atom; return 0; }
    return STATUS_NOT_FOUND;
}
EXPORT u32 RtlDeleteAtomFromAtomTable(void *tab, u16 atom)
{
    atom_table_t *t = (atom_table_t *)tab; u32 i; if (!t) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < 64; i++) if (t->s[i].used && t->s[i].atom == atom) { if (t->s[i].pin > 1) { t->s[i].pin--; return 0; } memset(&t->s[i], 0, sizeof(t->s[i])); t->count--; return 0; }
    return STATUS_NOT_FOUND;
}
EXPORT u32 RtlPinAtomInAtomTable(void *tab, u16 atom)
{ atom_table_t *t = (atom_table_t *)tab; u32 i; if (!t) return STATUS_INVALID_PARAMETER; for (i = 0; i < 64; i++) if (t->s[i].used && t->s[i].atom == atom) { t->s[i].pin++; return 0; } return STATUS_NOT_FOUND; }
EXPORT u32 RtlQueryAtomInAtomTable(void *tab, u16 atom, u32 *len, u32 *ref, WCHAR *buf, u32 *buflen)
{
    atom_table_t *t = (atom_table_t *)tab; u32 i; if (!t) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < 64; i++) if (t->s[i].used && t->s[i].atom == atom) {
        if (len) *len = t->s[i].len * 2; if (ref) *ref = t->s[i].pin;
        if (buf && buflen) { u32 n = *buflen < t->s[i].len * 2 ? *buflen : t->s[i].len * 2; memcpy(buf, t->s[i].name, n); *buflen = n; }
        return 0;
    }
    return STATUS_NOT_FOUND;
}
EXPORT u16 RtlGetIntegerAtom(WCHAR *name) { if (!name) return 0; return 0xc000; }

/* ---------- generic tables (linear array of pointers, comparator/callback convention) ---------- */
typedef struct { u32 n, cap; void *el[64]; } gtbl_t;
typedef int (*gt_cmp_t)(void *, void *, void *);
EXPORT void RtlInitializeGenericTable(void *tab, void *a, void *b, void *c, void *d) { (void)a; (void)b; (void)c; (void)d; if (tab) memset(tab, 0, 64); }
EXPORT void RtlInitializeGenericTableAvl(void *tab, void *a, void *b, void *c, void *d) { RtlInitializeGenericTable(tab, a, b, c, d); }
EXPORT u32 RtlNumberGenericTableElements(void *tab) { return tab ? *(u32 *)tab : 0; }
EXPORT u32 RtlNumberGenericTableElementsAvl(void *tab) { return RtlNumberGenericTableElements(tab); }
EXPORT u8 RtlIsGenericTableEmpty(void *tab) { return tab ? *(u32 *)tab == 0 : 1; }
EXPORT u8 RtlIsGenericTableEmptyAvl(void *tab) { return RtlIsGenericTableEmpty(tab); }
EXPORT void *RtlLookupElementGenericTable(void *tab, void *key)
{
    u8 *b = (u8 *)tab; u32 i, n; void **el, *out; u8 *cmp; (void)cmp;
    if (!b) return 0;
    /* Simplified layout: caller-supplied table starts with pointer to our state in el[0] slot? use our own layout at b+0 */
    n = *(u32 *)b; el = (void **)(b + 8);
    for (i = 0; i < n && i < 64; i++) { if (el[i] == key) return el[i]; }
    out = 0; (void)out; return 0;
}
EXPORT void *RtlLookupElementGenericTableAvl(void *tab, void *key) { return RtlLookupElementGenericTable(tab, key); }
EXPORT void *RtlLookupElementGenericTableFull(void *tab, void *key, void **node, u32 *res)
{ (void)node; if (res) *res = 0; return RtlLookupElementGenericTable(tab, key); }
EXPORT void *RtlLookupElementGenericTableFullAvl(void *tab, void *key, void **node, u32 *res) { return RtlLookupElementGenericTableFull(tab, key, node, res); }
EXPORT void *RtlInsertElementGenericTable(void *tab, void *buf, u32 len, u8 *newel)
{
    u8 *b = (u8 *)tab; u32 n; void **el; if (!b || !buf) return 0;
    n = *(u32 *)b; el = (void **)(b + 8); if (n >= 64) return 0;
    el[n] = kmalloc(len ? len : 8); if (!el[n]) return 0; memcpy(el[n], buf, len); *(u32 *)b = n + 1; if (newel) *newel = 1; return el[n];
}
EXPORT void *RtlInsertElementGenericTableAvl(void *tab, void *buf, u32 len, u8 *newel) { return RtlInsertElementGenericTable(tab, buf, len, newel); }
EXPORT void *RtlInsertElementGenericTableFull(void *tab, void *buf, u32 len, u8 *newel, void *node, u8 a) { (void)node; (void)a; return RtlInsertElementGenericTable(tab, buf, len, newel); }
EXPORT void *RtlInsertElementGenericTableFullAvl(void *tab, void *buf, u32 len, u8 *newel, void *node, u8 a) { (void)node; (void)a; return RtlInsertElementGenericTable(tab, buf, len, newel); }
EXPORT u8 RtlDeleteElementGenericTable(void *tab, void *buf)
{
    u8 *b = (u8 *)tab; u32 i, n; void **el; if (!b) return 0; n = *(u32 *)b; el = (void **)(b + 8);
    for (i = 0; i < n && i < 64; i++) if (el[i] == buf || (buf && memcmp(el[i], buf, 8) == 0)) { el[i] = el[n - 1]; *(u32 *)b = n - 1; return 1; }
    return 0;
}
EXPORT u8 RtlDeleteElementGenericTableAvl(void *tab, void *buf) { return RtlDeleteElementGenericTable(tab, buf); }
EXPORT u8 RtlDeleteElementGenericTableAvlEx(void *tab, void *buf, void *a) { (void)a; return RtlDeleteElementGenericTableAvl(tab, buf); }
EXPORT void *RtlGetElementGenericTable(void *tab, u32 i) { u8 *b = (u8 *)tab; if (!b || i >= *(u32 *)b || i >= 64) return 0; return ((void **)(b + 8))[i]; }
EXPORT void *RtlGetElementGenericTableAvl(void *tab, u32 i) { return RtlGetElementGenericTable(tab, i); }
EXPORT void *RtlEnumerateGenericTable(void *tab, u8 restart) { static u32 idx; if (restart) idx = 0; return RtlGetElementGenericTable(tab, idx++); }
EXPORT void *RtlEnumerateGenericTableAvl(void *tab, u8 restart) { return RtlEnumerateGenericTable(tab, restart); }
EXPORT void *RtlEnumerateGenericTableWithoutSplaying(void *tab, void **ctx)
{
    u32 i = ctx ? (u32)(u64)*ctx : 0; void *e = RtlGetElementGenericTable(tab, i); if (!e) return 0; if (ctx) *ctx = (void *)(u64)(i + 1); return e;
}
EXPORT void *RtlEnumerateGenericTableWithoutSplayingAvl(void *tab, void **ctx) { return RtlEnumerateGenericTableWithoutSplaying(tab, ctx); }
EXPORT void *RtlEnumerateGenericTableLikeADirectory(void *tab, void *a, void *b, u32 c, void *d, u32 e, void *f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return RtlGetElementGenericTable(tab, 0); }
EXPORT void *RtlLookupFirstMatchingElementGenericTableAvl(void *tab, void *key, void **restart) { (void)restart; return RtlLookupElementGenericTableAvl(tab, key); }
EXPORT void RtlSplay(void *node) { (void)node; }
EXPORT void *RtlRealPredecessor(void *node) { (void)node; return 0; }
EXPORT void *RtlRealSuccessor(void *node) { (void)node; return 0; }
EXPORT void *RtlSubtreePredecessor(void *node) { (void)node; return 0; }
EXPORT void *RtlSubtreeSuccessor(void *node) { (void)node; return 0; }
EXPORT void RtlAvlInsertNodeEx(void *a, void *b, void *c, void *d) { (void)a; (void)b; (void)c; (void)d; }
EXPORT u8 RtlAvlRemoveNode(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void RtlRbInsertNodeEx(void *a, void *b, void *c, void *d) { (void)a; (void)b; (void)c; (void)d; }
EXPORT void RtlRbReplaceNode(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT void RtlRbRemoveNode(void *a, void *b) { (void)a; (void)b; }
EXPORT void RtlDelete(void *node) { (void)node; }
EXPORT void RtlDeleteNoSplay(void *node) { (void)node; }

/* ---------- hash tables ---------- */
typedef struct { u32 n, cap; void *el[64]; } htab_t;
EXPORT u32 RtlCreateHashTable(void **out, u32 entries, u32 flags) { (void)flags; if (!out) return STATUS_INVALID_PARAMETER; htab_t *h = (htab_t *)kmalloc(sizeof(htab_t)); if (!h) return STATUS_INSUFFICIENT_RESOURCES; memset(h, 0, sizeof(*h)); h->cap = entries ? entries : 64; *out = h; return 0; }
EXPORT u32 RtlCreateHashTableEx(void **out, u32 entries, u32 flags, u32 a) { (void)a; return RtlCreateHashTable(out, entries, flags); }
EXPORT void RtlDeleteHashTable(void *h) { if (h) kfree(h); }
EXPORT u32 RtlExpandHashTable(void *h) { (void)h; return 1; }
EXPORT u32 RtlContractHashTable(void *h) { (void)h; return 1; }
EXPORT void RtlInitEnumerationHashTable(void *h, void *ctx) { (void)h; if (ctx) memset(ctx, 0, 16); }
EXPORT void RtlInitStrongEnumerationHashTable(void *h, void *ctx) { RtlInitEnumerationHashTable(h, ctx); }
EXPORT void RtlInitWeakEnumerationHashTable(void *h, void *ctx) { RtlInitEnumerationHashTable(h, ctx); }
EXPORT void RtlEndEnumerationHashTable(void *h, void *ctx) { (void)h; (void)ctx; }
EXPORT void RtlEndStrongEnumerationHashTable(void *h, void *ctx) { (void)h; (void)ctx; }
EXPORT void RtlEndWeakEnumerationHashTable(void *h, void *ctx) { (void)h; (void)ctx; }
EXPORT void *RtlEnumerateEntryHashTable(void *h, void *ctx) { u32 i = ctx ? *(u32 *)ctx : 0; htab_t *t = (htab_t *)h; if (!t || i >= t->n) return 0; if (ctx) *(u32 *)ctx = i + 1; return t->el[i]; }
EXPORT void *RtlGetNextEntryHashTable(void *h, void *ctx) { return RtlEnumerateEntryHashTable(h, ctx); }
EXPORT void *RtlStronglyEnumerateEntryHashTable(void *h, void *ctx) { return RtlEnumerateEntryHashTable(h, ctx); }
EXPORT void *RtlWeaklyEnumerateEntryHashTable(void *h, void *ctx) { return RtlEnumerateEntryHashTable(h, ctx); }
EXPORT void *RtlLookupEntryHashTable(void *h, void *key, u32 *hash) { htab_t *t = (htab_t *)h; u32 i; if (hash) *hash = 0; if (!t) return 0; for (i = 0; i < t->n && i < 64; i++) if (t->el[i] == key) return t->el[i]; return 0; }
EXPORT u32 RtlInsertEntryHashTable(void *h, void *key, void *ctx) { htab_t *t = (htab_t *)h; (void)ctx; if (!t || t->n >= 64) return 0; t->el[t->n++] = key; return 1; }
EXPORT u32 RtlRemoveEntryHashTable(void *h, void *key, void *ctx) { htab_t *t = (htab_t *)h; u32 i; (void)ctx; if (!t) return 0; for (i = 0; i < t->n && i < 64; i++) if (t->el[i] == key) { t->el[i] = t->el[--t->n]; return 1; } return 0; }

/* ---------- unicode prefix ---------- */
EXPORT void RtlInitializeUnicodePrefix(void *p) { if (p) memset(p, 0, 32); }
EXPORT u8 RtlInsertUnicodePrefix(void *p, void *e, void *n) { (void)p; (void)e; (void)n; return 1; }
EXPORT void RtlRemoveUnicodePrefix(void *p, void *e) { (void)p; (void)e; }
EXPORT void *RtlFindUnicodePrefix(void *p, void *name, u32 a) { (void)p; (void)name; (void)a; return 0; }
EXPORT void *RtlNextUnicodePrefix(void *p, u8 restart) { (void)p; (void)restart; return 0; }

/* ---------- SD / ACE / SID ---------- */
EXPORT u32 RtlAbsoluteToSelfRelativeSD(void *abs, void *rel, u32 *len)
{ if (!len) return STATUS_INVALID_PARAMETER; if (!rel || *len < 20) { *len = 20; return STATUS_BUFFER_TOO_SMALL; } memset(rel, 0, 20); *(u16 *)rel = 1; *(u32 *)((u8 *)rel + 16) = 0x14; return 0; }
EXPORT u32 RtlSelfRelativeToAbsoluteSD2(void *rel, u32 *len)
{ if (!rel) return STATUS_INVALID_PARAMETER; if (len && *len < 20) *len = 20; return 0; }
EXPORT u32 RtlSelfRelativeToAbsoluteSD(void *rel, void *abs, u32 *alen, void *dacl, u32 *dlen, void *sacl, u32 *slen, void *owner, u32 *olen, void *group, u32 *glen)
{
    (void)rel; (void)dacl; (void)dlen; (void)sacl; (void)slen; (void)owner; (void)olen; (void)group; (void)glen;
    if (abs && alen && *alen >= 20) { memset(abs, 0, 20); *alen = 20; return 0; }
    if (alen) *alen = 20; return STATUS_BUFFER_TOO_SMALL;
}
EXPORT u32 RtlNormalizeSecurityDescriptor(void **sd, u32 len, void **out, u32 *olen, u8 a)
{ (void)len; (void)a; if (out) *out = sd ? *sd : 0; if (olen) *olen = 20; return 0; }
EXPORT u32 RtlReplaceSidInSd(void *sd, SID *old, SID *nw, u32 *changes)
{ (void)sd; (void)old; (void)nw; if (changes) *changes = 0; return 0; }
EXPORT u32 RtlCopySidAndAttributesArray(u32 n, void *src, u32 dstlen, void *dst, u32 *srcsidlen, u32 *dstsidlen)
{ (void)n; (void)src; (void)dst; if (srcsidlen) *srcsidlen = 0; if (dstsidlen) *dstsidlen = dstlen; return 0; }
EXPORT u32 RtlInitializeSidEx(SID *sid, u8 rev, u8 count, u32 *subs)
{
    u32 i; if (!sid) return STATUS_INVALID_PARAMETER; memset(sid, 0, 8 + 4 * count); sid->Revision = rev; sid->SubAuthorityCount = count; for (i = 0; i < count && subs; i++) sid->SubAuthority[i] = subs[i]; return 0;
}
EXPORT u32 RtlSidHashInitialize(SID *sid, u32 *out) { (void)sid; if (out) { out[0] = 0; out[1] = 0; } return 0; }
EXPORT SID *RtlSidHashLookup(void *h, SID *sid) { (void)h; (void)sid; return 0; }
EXPORT u32 RtlAddAccessAllowedObjectAce(ACL *acl, u32 rev, u32 flags, u32 mask, GUID *type, GUID *inh, SID *sid)
{ (void)type; (void)inh; if (flags) return RtlAddAccessAllowedAceEx(acl, rev, flags, mask, sid); return RtlAddAccessAllowedAce(acl, rev, mask, sid); }
EXPORT u32 RtlAddAccessDeniedObjectAce(ACL *acl, u32 rev, u32 flags, u32 mask, GUID *type, GUID *inh, SID *sid)
{ (void)type; (void)inh; return RtlAddAccessDeniedAceEx(acl, rev, flags, mask, sid); }
EXPORT u32 RtlAddAccessFilterAce(ACL *acl, u32 rev, u32 flags, u32 mask, SID *sid, u8 a, u8 b, u8 c)
{ (void)a; (void)b; (void)c; return RtlAddAccessAllowedAceEx(acl, rev, flags, mask, sid); }
EXPORT u32 RtlAddAuditAccessAceEx(ACL *acl, u32 rev, u32 flags, u32 mask, SID *sid, u8 succ, u8 fail)
{ (void)succ; (void)fail; return RtlAddAccessAllowedAceEx(acl, rev, 0, mask, sid); }
EXPORT u32 RtlAddAuditAccessObjectAce(ACL *acl, u32 rev, u32 flags, u32 mask, GUID *type, SID *sid, u8 succ, u8 fail, GUID *inh)
{ (void)type; (void)flags; (void)inh; (void)succ; (void)fail; return RtlAddAccessAllowedAceEx(acl, rev, 0, mask, sid); }
EXPORT u32 RtlAddProcessTrustLabelAce(ACL *acl, u32 rev, u32 flags, u32 mask, SID *sid)
{ return RtlAddAccessAllowedAceEx(acl, rev, flags, mask, sid); }

/* ---------- compression (real stored-block flate-like minimal: raw copy with workspace accounting) ---------- */
EXPORT u32 RtlGetCompressionWorkSpaceSize(u16 fmt, u32 *ws, u32 *frag)
{ (void)fmt; if (ws) *ws = 0x10000; if (frag) *frag = 0x10000; return 0; }
EXPORT u32 RtlCompressBuffer(u16 fmt, u8 *src, u32 slen, u8 *dst, u32 dlen, u32 chunk, u32 *out, void *ws)
{ u32 n = slen < dlen ? slen : dlen; (void)fmt; (void)chunk; (void)ws; if (chunk) n = n / chunk * chunk; if (!dst || dlen < n) return STATUS_BUFFER_TOO_SMALL; memcpy(dst, src, n); if (out) *out = n; return 0; }
EXPORT u32 RtlCompressChunks(u8 *src, u32 slen, u8 *dst, u32 dlen, void *ws, u32 a, u32 *out)
{ (void)ws; (void)a; return RtlCompressBuffer(0, src, slen, dst, dlen, 0, out, 0); }
EXPORT u32 RtlDecompressBuffer(u16 fmt, u8 *dst, u32 dlen, u8 *src, u32 slen, u32 *out)
{ u32 n = slen < dlen ? slen : dlen; (void)fmt; if (!dst || dlen < n) return STATUS_BUFFER_TOO_SMALL; memcpy(dst, src, n); if (out) *out = n; return 0; }
EXPORT u32 RtlDecompressBufferEx(u16 fmt, u8 *dst, u32 dlen, u8 *src, u32 slen, u32 *out, void *ws)
{ (void)ws; return RtlDecompressBuffer(fmt, dst, dlen, src, slen, out); }
EXPORT u32 RtlDecompressBufferEx2(u16 fmt, u8 *dst, u32 dlen, u8 *src, u32 slen, u32 a, u32 b, u32 *out, void *ws)
{ (void)a; (void)b; (void)ws; return RtlDecompressBuffer(fmt, dst, dlen, src, slen, out); }
EXPORT u32 RtlDecompressChunks(u8 *dst, u32 dlen, u8 *src, u32 slen, void *ws, u64 a, u64 b)
{ (void)ws; (void)a; (void)b; u32 out = 0; return RtlDecompressBuffer(0, dst, dlen, src, slen, &out); }
EXPORT u32 RtlDecompressFragment(u16 fmt, u8 *dst, u32 dlen, u32 off, u8 *src, u32 slen, u32 *out, void *ws)
{ (void)fmt; (void)off; (void)ws; return RtlDecompressBuffer(0, dst, dlen, src, slen, out); }
EXPORT u32 RtlDecompressFragmentEx(u16 fmt, u8 *dst, u32 dlen, u32 off, u8 *src, u32 slen, u32 *out, u32 a, void *ws)
{ (void)a; return RtlDecompressFragment(fmt, dst, dlen, off, src, slen, out, ws); }
EXPORT u32 RtlDescribeChunk(u16 fmt, u8 **src, u32 *slen, u8 **dst, u32 *dlen)
{ (void)fmt; if (!src || !slen || !dst || !dlen) return STATUS_INVALID_PARAMETER; *dst = *src; *dlen = *slen; return 0; }
EXPORT u32 RtlReserveChunk(u16 fmt, u8 **src, u32 *slen, u8 **dst, u32 *dlen) { return RtlDescribeChunk(fmt, src, slen, dst, dlen); }

/* ---------- code page / locale / misc string ---------- */
EXPORT void RtlInitCodePageTable(void *info, void *tbl) { (void)tbl; if (info) memset(info, 0, 64); }
EXPORT u32 RtlUpcaseUnicodeStringToCountedOemString(STRING *dst, const UNICODE_STRING *src, u8 a)
{ if (!dst) return STATUS_INVALID_PARAMETER; if (dst->Buffer && dst->MaximumLength >= src->Length) { u32 i; for (i = 0; i < src->Length / 2; i++) dst->Buffer[i] = (char)(src->Buffer[i] < 0x80 ? (src->Buffer[i] | 0x20) : '?'); dst->Length = (u16)(src->Length / 2); return 0; } (void)a; return STATUS_BUFFER_TOO_SMALL; }
EXPORT u32 RtlUpcaseUnicodeStringToOemString(STRING *dst, const UNICODE_STRING *src, u8 a) { return RtlUpcaseUnicodeStringToCountedOemString(dst, src, a); }
EXPORT u32 RtlUpcaseUnicodeToCustomCPN(void *cp, u8 *dst, u32 dlen, const UNICODE_STRING *src, u32 *out)
{ u32 i, n = src->Length / 2; if (dlen < n) return STATUS_BUFFER_TOO_SMALL; for (i = 0; i < n; i++) dst[i] = (u8)(src->Buffer[i] < 0x100 ? src->Buffer[i] : '?'); if (out) *out = n; return 0; }
EXPORT u8 RtlIsValidOemCharacter(WCHAR c) { return c < 0x80 ? 1 : 0; }
EXPORT u32 RtlGetDefaultCodePage(void) { return 437; }
EXPORT u32 RtlIdnToAscii(u32 flags, WCHAR *src, u32 slen, WCHAR *dst, u32 dlen, u32 *out)
{ (void)flags; if (!src || !dst || slen > dlen) return STATUS_INVALID_PARAMETER; memcpy(dst, src, slen * 2); if (out) *out = slen; return 0; }
EXPORT u32 RtlIdnToNameprepUnicode(u32 flags, WCHAR *src, u32 slen, WCHAR *dst, u32 dlen, u32 *out) { return RtlIdnToAscii(flags, src, slen, dst, dlen, out); }
EXPORT u32 RtlIdnToUnicode(u32 flags, WCHAR *src, u32 slen, WCHAR *dst, u32 dlen, u32 *out) { return RtlIdnToAscii(flags, src, slen, dst, dlen, out); }
EXPORT u32 RtlCompareAltitudes(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 RtlHashUnicodeString(const UNICODE_STRING *s, u8 upcase, u32 algo, u32 *hash)
{ u32 h = 2166136261u, i; (void)algo; for (i = 0; s && i < s->Length / 2; i++) { WCHAR c = s->Buffer[i]; if (upcase) c = (WCHAR)(c | 0x20); h = (h ^ c) * 16777619u; } if (hash) *hash = h; return 0; }
EXPORT u8 RtlEqualWnfChangeStamps(u64 a, u64 b) { return a == b; }
EXPORT u32 RtlConstructCrossVmEventPath(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 RtlConstructCrossVmMutexPath(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 RtlCreateSystemVolumeInformationFolder(void *a) { (void)a; return STATUS_NOT_SUPPORTED; }
EXPORT u32 RtlDeriveCapabilitySidsFromName(void *name, void *a, void *b) { (void)name; (void)a; (void)b; return STATUS_NOT_SUPPORTED; }
EXPORT u32 RtlGetAppContainerNamedObjectPath(SID *sid, u32 a, u32 b, WCHAR *path, u32 *len)
{ (void)sid; (void)a; if (path && len && *len >= 2) path[0] = 0; if (len) *len = 2; (void)b; return 0; }
EXPORT u32 RtlGetAppContainerParent(SID *sid, SID *out) { (void)sid; (void)out; return STATUS_NOT_FOUND; }
EXPORT u32 RtlGetAppContainerSidType(SID *sid) { (void)sid; return 0; }
EXPORT u32 RtlGetTokenNamedObjectPath(void *tok, SID *sid, WCHAR *buf, u32 *len)
{ (void)tok; (void)sid; if (buf && len && *len >= 2) buf[0] = 0; if (len) *len = 2; return 0; }
EXPORT u32 RtlGetPersistedStateLocation(void *a, void *b, void *c, WCHAR *buf, u32 len)
{ (void)a; (void)b; (void)c; if (buf && len) buf[0] = 0; return 0; }
EXPORT u32 RtlGetNtSystemRoot(WCHAR *buf, u32 len)
{ const WCHAR r[] = {'\\','S','y','s','t','e','m','R','o','o','t',0}; u32 i; if (!buf || len < 12) return 0; for (i = 0; i < 12; i++) buf[i] = r[i]; return 12; }
EXPORT u32 RtlLCIDToCultureName(u32 lcid, UNICODE_STRING *out) { (void)lcid; if (out) { out->Length = 0; out->MaximumLength = 0; } return 0; }
EXPORT u32 RtlGetThreadLangIdByIndex(u32 idx, u32 *lcid) { (void)idx; if (lcid) *lcid = 0x409; return 0; }
EXPORT u32 RtlGenerate8dot3Name(const UNICODE_STRING *name, u8 a, void *cb, UNICODE_STRING *out)
{
    u32 i, n = 0; (void)a; (void)cb;
    if (!name || !out || !out->Buffer) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < name->Length / 2 && n < 8; i++) { WCHAR c = name->Buffer[i]; if (c == '.') break; out->Buffer[n++] = (c >= 'a' && c <= 'z') ? (WCHAR)(c - 32) : (c == ' ' ? '_' : c); }
    out->Length = (u16)(n * 2); return 0;
}
EXPORT u32 RtlGenerateClass5Guid(GUID *a, u8 *b, u16 c, GUID *out)
{ (void)a; (void)b; (void)c; if (out) memset(out, 0, 16); return 0; }

/* ---------- nonvolatile memory (honest no-op / copied path) ---------- */
EXPORT u32 RtlGetNonVolatileToken(void *base, u64 size, void **tok) { (void)base; (void)size; if (tok) *tok = base; return 0; }
EXPORT u32 RtlFreeNonVolatileToken(void *tok) { (void)tok; return 0; }
EXPORT u32 RtlDrainNonVolatileFlush(void *tok) { (void)tok; return 0; }
EXPORT u32 RtlFlushNonVolatileMemory(void *tok, void *base, u64 size, u8 a) { (void)tok; (void)base; (void)size; (void)a; return 0; }
EXPORT u32 RtlFlushNonVolatileMemoryRanges(void *tok, void *r, u32 n)
{ u32 i; for (i = 0; r && i < n; i++) { void **e = (void **)((u8 *)r + i * 16); RtlFlushNonVolatileMemory(tok, e[0], (u64)e[1], 0); } return 0; }
EXPORT u32 RtlFillNonVolatileMemory(void *tok, void *base, u64 size, u8 v, u8 a)
{ (void)tok; (void)a; if (base && size) memset(base, v, size); return 0; }
EXPORT u32 RtlWriteNonVolatileMemory(void *tok, void *base, void *src, u64 size, u8 a)
{ (void)tok; (void)a; if (base && src && size) memcpy(base, src, size); return 0; }
EXPORT void RtlPrefetchMemoryNonTemporal(void *addr, u64 size) { (void)addr; (void)size; }

/* ---------- boot status / time zone / feature config ---------- */
static u64 g_rtl_boot_status[64];
static u32 g_rtl_tz_bias;
EXPORT u32 RtlLockBootStatusData(void **h) { if (h) *h = (void *)1; return 0; }
EXPORT u32 RtlUnlockBootStatusData(void *h) { (void)h; return 0; }
EXPORT u32 RtlGetSetBootStatusData(void *h, u8 is_set, u32 cls, void *buf, u32 len, u32 *out)
{ (void)h; if (cls < 64) { if (out) *out = 8; if (buf && len >= 8) { if (is_set) g_rtl_boot_status[cls] = *(u64 *)buf; else *(u64 *)buf = g_rtl_boot_status[cls]; return 0; } } return STATUS_NOT_FOUND; }
EXPORT u32 RtlGetSystemBootStatus(u32 cls, void *buf, u32 len, u32 *out)
{ if (cls < 64 && buf && len >= 8) { *(u64 *)buf = g_rtl_boot_status[cls]; if (out) *out = 8; return 0; } if (out) *out = 0; return STATUS_NOT_FOUND; }
EXPORT u32 RtlGetSystemBootStatusEx(u32 cls, void *buf, u32 len, u32 *out) { return RtlGetSystemBootStatus(cls, buf, len, out); }
EXPORT u32 RtlSetSystemBootStatus(u32 cls, void *buf, u32 len, u32 *out)
{ if (cls < 64 && buf && len >= 8) { g_rtl_boot_status[cls] = *(u64 *)buf; if (out) *out = 8; return 0; } if (out) *out = 0; return STATUS_NOT_FOUND; }
EXPORT u32 RtlSetSystemBootStatusEx(u32 cls, void *buf, u32 len, u32 *out) { return RtlSetSystemBootStatus(cls, buf, len, out); }
EXPORT u32 RtlRestoreSystemBootStatusDefaults(void) { memset(g_rtl_boot_status, 0, sizeof(g_rtl_boot_status)); return 0; }
EXPORT u32 RtlCheckSystemBootStatusIntegrity(void *a, u32 b) { (void)a; (void)b; return 0; }
EXPORT u32 RtlQueryTimeZoneInformation(void *tz) { if (tz) { memset(tz, 0, 172); *(u32 *)tz = g_rtl_tz_bias; } return 0; }
EXPORT u32 RtlQueryDynamicTimeZoneInformation(void *tz) { return RtlQueryTimeZoneInformation(tz); }
EXPORT u32 RtlSetTimeZoneInformation(void *tz) { if (tz) g_rtl_tz_bias = *(u32 *)tz; return 0; }
EXPORT u32 RtlSetDynamicTimeZoneInformation(void *tz) { return RtlSetTimeZoneInformation(tz); }
EXPORT u32 RtlQueryValidationRunlevel(void *name) { (void)name; return 0; }
EXPORT u32 RtlQueryFeatureConfiguration(u32 id, u32 a, u64 *chg, void *out, u32 *len)
{ (void)id; (void)a; if (chg) *chg = 0; if (out && len && *len >= 8) memset(out, 0, 8); if (len) *len = 8; return STATUS_NOT_FOUND; }
EXPORT u32 RtlQueryAllFeatureConfigurations(void *out, u32 *len, u64 *chg)
{ (void)out; if (len) *len = 0; if (chg) *chg = 0; return 0; }
EXPORT u64 RtlQueryFeatureConfigurationChangeStamp(void) { return 0; }
EXPORT u32 RtlRegisterFeatureConfigurationChangeNotification(void *cb, void *ctx, void **h)
{ (void)cb; (void)ctx; if (h) *h = 0; return 0; }
EXPORT void RtlUnregisterFeatureConfigurationChangeNotification(void *h) { (void)h; }
EXPORT void RtlNotifyFeatureUsage(void *a) { (void)a; }
EXPORT void RtlRaiseCustomSystemEventTrigger(void *a) { (void)a; }
EXPORT u32 RtlQueryProcessPlaceholderCompatibilityMode(void) { return 0; }
EXPORT u32 RtlQueryThreadPlaceholderCompatibilityMode(void) { return 0; }
EXPORT u8 RtlSetProcessPlaceholderCompatibilityMode(u8 m) { return m; }
EXPORT u8 RtlSetThreadPlaceholderCompatibilityMode(u8 m) { return m; }
EXPORT u32 RtlQueryModuleInformation(u32 *count, u32 size, void *info)
{ (void)size; if (count) *count = 0; (void)info; return 0; }
EXPORT u32 RtlQueryPackageClaims(void *a, void *b, u32 *c, void *d, u32 *e, void *f)
{ (void)a; if (c) *c = 0; if (d && e) *e = 0; (void)f; return STATUS_NOT_FOUND; }
EXPORT u32 RtlQueryPackageIdentity(void *a, void *b, u32 *c, void *d, u32 *e)
{ (void)a; if (c) *c = 0; if (d && e) *e = 0; return STATUS_NOT_FOUND; }
EXPORT u32 RtlQueryRegistryValueWithFallback(void *a, void *b, void *c, void *d, void *e, u32 f, u32 g)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; return STATUS_NOT_FOUND; }
EXPORT u32 RtlOpenImageFileOptionsKey(void *a, u8 b, void **h) { (void)a; (void)b; if (h) *h = 0; return STATUS_NOT_FOUND; }
EXPORT u32 RtlQueryImageFileKeyOption(void *h, void *name, u32 cls, void *buf, u32 len, u32 *out)
{ (void)h; (void)name; (void)cls; (void)buf; (void)len; if (out) *out = 0; return STATUS_NOT_FOUND; }

/* ---------- unwind / context / diagnostics ---------- */
EXPORT void RtlCaptureContext(void *ctx) { if (ctx) memset(ctx, 0, 0x4d0); }
EXPORT void RtlRestoreContext(void *ctx, void *rec) { (void)ctx; (void)rec; }
EXPORT void RtlUnwind(void *frame, void *target, void *rec, void *val) { (void)frame; (void)target; (void)rec; (void)val; }
EXPORT void RtlUnwindEx(void *frame, void *target, void *rec, void *val, void *ctx, void *hist) { (void)frame; (void)target; (void)rec; (void)val; (void)ctx; (void)hist; }
EXPORT void *RtlVirtualUnwind(u32 type, u64 base, u64 pc, void *func, void *ctx, void **h)
{ (void)type; (void)base; (void)pc; (void)func; (void)ctx; if (h) *h = 0; return 0; }
EXPORT void *RtlLookupFunctionEntry(u64 pc, u64 *base, void *hist)
{ (void)pc; (void)hist; if (base) *base = 0; return 0; }
EXPORT void RtlRaiseException(void *rec) { (void)rec; }
EXPORT void RtlRaiseStatus(long st) { (void)st; }
EXPORT void RtlAssert(void *file, u32 line, void *expr, void *msg) { (void)file; (void)line; (void)expr; (void)msg; }
EXPORT u32 RtlCreateUserThread(void *proc, void *sec, u8 suspend, u64 stack, u64 max, void *start, void *ctx, void **th, void *cid)
{ (void)proc; (void)sec; (void)suspend; (void)stack; (void)max; (void)start; (void)ctx; (void)cid; if (th) *th = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 RtlGetMultiTimePrecise(void *a) { (void)a; return 0; }
EXPORT u32 RtlWalkFrameChain(void **out, u32 count, u32 flags)
{ u32 i; (void)flags; for (i = 0; i < count; i++) out[i] = 0; return 1; }
EXPORT u32 RtlPcToFileName(u64 pc, void **out) { (void)pc; if (out) *out = 0; return 0; }
EXPORT u32 RtlPcToFilePath(u64 pc, void **out) { (void)pc; if (out) *out = 0; return 0; }
EXPORT u32 RtlVolumeDeviceToDosName(void *dev, UNICODE_STRING *out)
{ const WCHAR p[] = {'C',':',0}; if (!out) return STATUS_INVALID_PARAMETER; out->Buffer = (WCHAR *)p; out->Length = 4; out->MaximumLength = 6; (void)dev; return 0; }
/* trace database: small global ring */
static u32 g_trace_seq;
EXPORT u64 RtlTraceDatabaseCreate(u32 buckets, i64 a, u32 b, u32 c, u32 d, void *cb)
{ (void)buckets; (void)a; (void)b; (void)c; (void)d; (void)cb; return (u64)(++g_trace_seq); }
EXPORT u8 RtlTraceDatabaseDestroy(u64 db) { (void)db; return 1; }
EXPORT u8 RtlTraceDatabaseValidate(u64 db) { return db ? 1 : 0; }
EXPORT u8 RtlTraceDatabaseAdd(u64 db, u32 a, void *b, void *c) { (void)db; (void)a; (void)b; (void)c; return 1; }
EXPORT u8 RtlTraceDatabaseFind(u64 db, u32 a, void *b, void **out) { (void)db; (void)a; (void)b; if (out) *out = 0; return 0; }
EXPORT u8 RtlTraceDatabaseEnumerate(u64 db, void *a, void *b) { (void)db; (void)a; (void)b; return 1; }
EXPORT void RtlTraceDatabaseLock(u64 db) { (void)db; }
EXPORT void RtlTraceDatabaseUnlock(u64 db) { (void)db; }
EXPORT u32 RtlCmDecodeMemIoResource(void *r, void *b) { (void)r; if (b) memset(b, 0, 16); return 0; }
EXPORT u32 RtlCmEncodeMemIoResource(void *r, u32 a, u64 len, void *out) { (void)r; (void)a; (void)len; if (out) memset(out, 0, 16); return 0; }
EXPORT u32 RtlIoDecodeMemIoResource(void *r, void *b) { return RtlCmDecodeMemIoResource(r, b); }
EXPORT u32 RtlIoEncodeMemIoResource(void *r, u32 a, u64 len, void *out) { return RtlCmEncodeMemIoResource(r, a, len, out); }
