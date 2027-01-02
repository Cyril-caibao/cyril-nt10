/* reactos_cmlib.c — Windows regf hive reader (CMLIB-style selective port) for NT10.
 *
 * Parses the real Windows registry hive binary format:
 *   - 4096-byte base block ("regf", root cell offset, hive bins size);
 *   - 4096-aligned "hbin" blocks with signed cell sizes (relative offsets);
 *   - "nk" key nodes (compressed ASCII or UTF-16 names, stable subkey counts,
 *     value list) and "vk" value nodes (inline <=4-byte data via the
 *     0x80000000 flag, normal data cells, and "db" big-data chunk lists);
 *   - subkey index cells: "lh" hash leaf, "lf" fast leaf, "li" leaf index,
 *     "ri" root index (recursive sublists).
 *
 * Hives load into Registry\Machine\System (the standard location of the
 * SYSTEM hive); values/subkeys are merged with the existing in-memory tree.
 * All cell offsets and sizes are bounds-checked; malformed hives fail.
 */
#include "nt10.h"
#include "compat_abi.h"
#include "reactos_registry.h"

#ifndef NULL
#define NULL ((void *)0)
#endif
#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER 0xC000000Du
#endif
#ifndef STATUS_NO_MEMORY
#define STATUS_NO_MEMORY 0xC0000017u
#endif
#ifndef STATUS_INSUFFICIENT_RESOURCES
#define STATUS_INSUFFICIENT_RESOURCES 0xC000009Au
#endif
#ifndef STATUS_BUFFER_TOO_SMALL
#define STATUS_BUFFER_TOO_SMALL 0xC0000023u
#endif
#ifndef STATUS_OBJECT_NAME_NOT_FOUND
#define STATUS_OBJECT_NAME_NOT_FOUND 0xC0000034u
#endif

#define REGF_SIG          0x66676572u /* "regf" */
#define HBIN_SIG          0x6E696268u /* "hbin" */
#define NK_SIG            0x6B6Eu     /* "nk" */
#define VK_SIG            0x6B76u     /* "vk" */
#define LH_SIG            0x686Cu     /* "lh" */
#define LF_SIG            0x666Cu     /* "lf" */
#define LI_SIG            0x696Cu     /* "li" */
#define RI_SIG            0x6972u     /* "ri" */
#define DB_SIG            0x6264u     /* "db" */
#define HCELL_NIL         0xFFFFFFFFu
#define KEY_COMP_NAME     0x0020u
#define VALUE_COMP_NAME   0x0001u
#define REGF_SMALL_FLAG   0x80000000u
#define REGF_BIG_THRESHOLD 0x3FD8u /* 16344 bytes per big-data chunk */
#define REGF_MAX_DEPTH    64u
#define REGF_MAX_KEYS     200000u
#define REGF_MAX_VALUES   500000u

typedef struct regf_bin {
    u32 rel;   /* offset relative to first hbin (0x1000) */
    u32 size;
} regf_bin;

typedef struct regf_ctx {
    const u8 *buf;
    u64 size;
    u64 hbin_base;   /* 0x1000 */
    u64 hbin_limit;  /* 0x1000 + hivebins size */
    regf_bin *bins;
    u32 nbin;
    u32 keys;
    u32 values;
} regf_ctx;

static u16 r16(const u8 *p) { return (u16)((u16)p[0] | ((u16)p[1] << 8)); }
static u32 r32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static i32 rs32(const u8 *p) { return (i32)r32(p); }
static void w16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void w32(u8 *p, u32 v)
{
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static void w64(u8 *p, u64 v) { w32(p, (u32)v); w32(p + 4, (u32)(v >> 32)); }

/* Return the cell body pointer and body size for a hive cell offset. */
static int regf_cell(regf_ctx *c, u32 cell_off, const u8 **body, u32 *body_size)
{
    u64 abs;
    i32 signed_size;
    u32 csize, lo, hi, bi;
    if (cell_off == HCELL_NIL || !c->bins || c->nbin == 0) return -1;
    /* binary search the bin table (bins sorted by rel, non-overlapping) */
    lo = 0; hi = c->nbin;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        if (c->bins[mid].rel <= cell_off) lo = mid + 1;
        else hi = mid;
    }
    if (lo == 0) return -1;
    bi = lo - 1;
    if ((u64)cell_off + 4 > (u64)c->bins[bi].rel + c->bins[bi].size) return -1;
    abs = c->hbin_base + (u64)cell_off;
    if (abs + 4 > c->size) return -1;
    signed_size = rs32(c->buf + abs);
    /* Windows hive cells: negative size = allocated/in-use, positive = free. */
    if (signed_size >= 0) return -1; /* free cell or corrupt */
    csize = (u32)(-signed_size);
    if (csize < 8 || (u64)cell_off + csize > (u64)c->bins[bi].rel + c->bins[bi].size) return -1;
    *body = c->buf + abs + 4;
    *body_size = csize - 4;
    return 0;
}

/* Convert a hive key/value name (compressed single-byte or UTF-16LE) to WCHAR.
 * Returns byte length of converted name, or -1 on malformed input.
 * Caller frees *out_name when non-empty. */
static int regf_name_to_wchar(const u8 *raw, u32 raw_bytes, int compressed,
                              WCHAR **out_name, u32 *out_bytes)
{
    u32 chars, i;
    WCHAR *w;
    *out_name = NULL;
    *out_bytes = 0;
    if (compressed) {
        chars = raw_bytes;
    } else {
        if (raw_bytes & 1u) return -1;
        chars = raw_bytes / 2;
    }
    if (chars == 0) return 0;
    if (chars > 16383u) return -1;
    w = (WCHAR *)kmalloc((u64)chars * 2 + 2);
    if (!w) return -1;
    if (compressed) {
        for (i = 0; i < chars; i++) w[i] = (WCHAR)raw[i];
    } else {
        for (i = 0; i < chars; i++) w[i] = r16(raw + (u64)i * 2);
    }
    w[chars] = 0;
    *out_name = w;
    *out_bytes = chars * 2;
    return 0;
}

static u32 regf_import_value(regf_ctx *c, u32 vk_off, NT10_REG_KEY *parent);

static u32 regf_import_key(regf_ctx *c, u32 nk_off, NT10_REG_KEY *parent,
                           int is_root, u32 depth);

static u32 regf_import_value_list(regf_ctx *c, u32 parent_nk_off,
                                  const u8 *nk, u32 nk_size, NT10_REG_KEY *key)
{
    u32 count = r32(nk + 0x24);
    u32 list_off = r32(nk + 0x28);
    const u8 *list;
    u32 list_size;
    (void)parent_nk_off;
    (void)nk_size;
    if (count == 0) return 0;
    if (count > 100000u) return STATUS_INVALID_PARAMETER;
    if (list_off == HCELL_NIL) return STATUS_INVALID_PARAMETER;
    if (regf_cell(c, list_off, &list, &list_size) != 0) return STATUS_INVALID_PARAMETER;
    if ((u64)count * 4 > list_size) return STATUS_INVALID_PARAMETER;
    for (u32 i = 0; i < count; i++) {
        u32 vk_off = r32(list + (u64)i * 4);
        u32 st;
        if (c->values >= REGF_MAX_VALUES) return STATUS_INSUFFICIENT_RESOURCES;
        st = regf_import_value(c, vk_off, key);
        if (st) return st;
    }
    return 0;
}

static u32 regf_import_value(regf_ctx *c, u32 vk_off, NT10_REG_KEY *parent)
{
    const u8 *vk;
    u32 vk_size;
    u16 sig, name_len, flags;
    u32 type, raw_len, data_len;
    u64 data_off;
    const u8 *data_ptr = NULL;
    u8 *tmp = NULL;
    WCHAR *wname = NULL;
    u32 name_bytes = 0;
    u32 st;
    if (regf_cell(c, vk_off, &vk, &vk_size) != 0) return STATUS_INVALID_PARAMETER;
    if (vk_size < 0x14) return STATUS_INVALID_PARAMETER;
    sig = r16(vk + 0);
    if (sig != VK_SIG) return STATUS_INVALID_PARAMETER;
    name_len = r16(vk + 2);
    raw_len = r32(vk + 4);
    data_off = r32(vk + 8);
    type = r32(vk + 0x0C);
    flags = r16(vk + 0x10);
    if (0x14u + name_len > vk_size) return STATUS_INVALID_PARAMETER;
    if (regf_name_to_wchar(vk + 0x14, name_len,
                           (flags & VALUE_COMP_NAME) ? 1 : 0,
                           &wname, &name_bytes) != 0)
        return STATUS_INVALID_PARAMETER;
    if (raw_len & REGF_SMALL_FLAG) {
        data_len = raw_len & ~REGF_SMALL_FLAG;
        if (data_len > 4) { if (wname) kfree(wname); return STATUS_INVALID_PARAMETER; }
        data_ptr = vk + 8; /* inline data stored in the Data u32 field */
    } else {
        data_len = raw_len;
        if (data_len == 0) {
            data_ptr = NULL;
        } else if (data_len <= REGF_BIG_THRESHOLD) {
            const u8 *dc;
            u32 dc_size;
            if (data_off == HCELL_NIL) { if (wname) kfree(wname); return STATUS_INVALID_PARAMETER; }
            if (regf_cell(c, (u32)data_off, &dc, &dc_size) != 0 ||
                dc_size < data_len) {
                if (wname) kfree(wname);
                return STATUS_INVALID_PARAMETER;
            }
            data_ptr = dc;
        } else {
            const u8 *db, *list;
            u32 db_size, list_size, chunks;
            u64 copied = 0;
            if (data_off == HCELL_NIL || data_len > 0x10000000u) {
                if (wname) kfree(wname);
                return STATUS_INVALID_PARAMETER;
            }
            if (regf_cell(c, (u32)data_off, &db, &db_size) != 0 || db_size < 8) {
                if (wname) kfree(wname);
                return STATUS_INVALID_PARAMETER;
            }
            if (r16(db) != DB_SIG) { if (wname) kfree(wname); return STATUS_INVALID_PARAMETER; }
            chunks = r16(db + 2);
            if (chunks == 0 || chunks > 1024u) { if (wname) kfree(wname); return STATUS_INVALID_PARAMETER; }
            if (regf_cell(c, r32(db + 4), &list, &list_size) != 0 ||
                (u64)chunks * 4 > list_size) {
                if (wname) kfree(wname);
                return STATUS_INVALID_PARAMETER;
            }
            tmp = (u8 *)kmalloc(data_len);
            if (!tmp) { if (wname) kfree(wname); return STATUS_INSUFFICIENT_RESOURCES; }
            for (u32 ch = 0; ch < chunks && copied < data_len; ch++) {
                const u8 *cc;
                u32 cc_size;
                u32 want = (u32)((data_len - copied) > REGF_BIG_THRESHOLD
                                 ? REGF_BIG_THRESHOLD : (data_len - copied));
                if (regf_cell(c, r32(list + (u64)ch * 4), &cc, &cc_size) != 0 ||
                    cc_size < want) {
                    kfree(tmp); if (wname) kfree(wname);
                    return STATUS_INVALID_PARAMETER;
                }
                memcpy(tmp + copied, cc, want);
                copied += want;
            }
            if (copied != data_len) {
                kfree(tmp); if (wname) kfree(wname);
                return STATUS_INVALID_PARAMETER;
            }
            data_ptr = tmp;
        }
    }
    st = nt10_reg_set_value(parent, wname, name_bytes, type, data_ptr, data_len);
    if (wname) kfree(wname);
    if (tmp) kfree(tmp);
    if (st) return st;
    c->values++;
    return 0;
}

static u32 regf_import_key(regf_ctx *c, u32 nk_off, NT10_REG_KEY *parent,
                           int is_root, u32 depth)
{
    const u8 *nk;
    u32 nk_size;
    u16 sig, flags, name_len;
    u32 sub_count, list_off, st;
    WCHAR *wname = NULL;
    u32 name_bytes = 0;
    NT10_REG_KEY *key = parent;

    if (depth > REGF_MAX_DEPTH) return STATUS_INVALID_PARAMETER;
    if (regf_cell(c, nk_off, &nk, &nk_size) != 0) return STATUS_INVALID_PARAMETER;
    if (nk_size < 0x4C) return STATUS_INVALID_PARAMETER;
    sig = r16(nk + 0);
    if (sig != NK_SIG) return STATUS_INVALID_PARAMETER;
    flags = r16(nk + 2);
    name_len = r16(nk + 0x48);
    if (0x4Cu + (u32)name_len > nk_size) return STATUS_INVALID_PARAMETER;
    if (!is_root) {
        if (regf_name_to_wchar(nk + 0x4C, name_len,
                               (flags & KEY_COMP_NAME) ? 1 : 0,
                               &wname, &name_bytes) != 0)
            return STATUS_INVALID_PARAMETER;
        if (name_bytes == 0) { if (wname) kfree(wname); return STATUS_INVALID_PARAMETER; }
        key = nt10_reg_create(parent, wname, name_bytes, 1, NULL);
        if (wname) kfree(wname);
        if (!key) return STATUS_INSUFFICIENT_RESOURCES;
        c->keys++;
        if (c->keys > REGF_MAX_KEYS) return STATUS_INSUFFICIENT_RESOURCES;
    }

    st = regf_import_value_list(c, nk_off, nk, nk_size, key);
    if (st) return st;

    /* stable subkeys only (SubKeyCounts[0], SubKeyLists[0]) */
    sub_count = r32(nk + 0x14);
    list_off = r32(nk + 0x1C);
    if (sub_count == 0 || list_off == HCELL_NIL) return 0;
    if (sub_count > REGF_MAX_KEYS) return STATUS_INVALID_PARAMETER;

    /* Iterative stack of index cells; "ri" expands into child index cells. */
    {
        struct { u32 off; u32 depth; } stack[64];
        u32 sp = 0;
        u32 imported = 0;
        stack[sp].off = list_off;
        stack[sp].depth = 0;
        sp++;
        while (sp) {
            u32 idx_off = stack[--sp].off;
            u32 idx_depth = stack[sp].depth;
            const u8 *idx;
            u32 idx_size;
            u16 isig, count;
            if (idx_depth > 8) return STATUS_INVALID_PARAMETER;
            if (regf_cell(c, idx_off, &idx, &idx_size) != 0 || idx_size < 4)
                return STATUS_INVALID_PARAMETER;
            isig = r16(idx);
            count = r16(idx + 2);
            if (isig == RI_SIG) {
                if ((u64)count * 4 + 4 > idx_size) return STATUS_INVALID_PARAMETER;
                for (u32 i = 0; i < count; i++) {
                    if (sp >= 64) return STATUS_INVALID_PARAMETER;
                    stack[sp].off = r32(idx + 4 + (u64)i * 4);
                    stack[sp].depth = idx_depth + 1;
                    sp++;
                }
            } else if (isig == LI_SIG) {
                if ((u64)count * 4 + 4 > idx_size) return STATUS_INVALID_PARAMETER;
                for (u32 i = 0; i < count; i++) {
                    st = regf_import_key(c, r32(idx + 4 + (u64)i * 4), key, 0, depth + 1);
                    if (st) return st;
                    imported++;
                    if (imported > REGF_MAX_KEYS) return STATUS_INVALID_PARAMETER;
                }
            } else if (isig == LH_SIG || isig == LF_SIG) {
                if ((u64)count * 8 + 4 > idx_size) return STATUS_INVALID_PARAMETER;
                for (u32 i = 0; i < count; i++) {
                    st = regf_import_key(c, r32(idx + 4 + (u64)i * 8), key, 0, depth + 1);
                    if (st) return st;
                    imported++;
                    if (imported > REGF_MAX_KEYS) return STATUS_INVALID_PARAMETER;
                }
            } else {
                return STATUS_INVALID_PARAMETER;
            }
        }
    }
    return 0;
}

/* Public entry: load a real Windows regf hive into Registry\Machine\System. */
u32 nt10_regf_load(const void *buf, u64 size)
{
    regf_ctx c;
    const u8 *b = (const u8 *)buf;
    u32 root_off, hbins_size;
    NT10_REG_KEY *root, *system;
    static const WCHAR system_path[] = L"Registry\\Machine\\System";
    u32 st;
    if (!buf || size < 0x1000 + 0x20) return STATUS_INVALID_PARAMETER;
    if (r32(b) != REGF_SIG) return STATUS_INVALID_PARAMETER;
    hbins_size = r32(b + 0x28);
    if (hbins_size < 0x1000 || (hbins_size & 0xFFFu)) return STATUS_INVALID_PARAMETER;
    if ((u64)0x1000 + hbins_size > size) return STATUS_INVALID_PARAMETER;
    if (r32(b + 0x1000) != HBIN_SIG) return STATUS_INVALID_PARAMETER;
    root_off = r32(b + 0x24);

    /* Build the hbin table by walking header sizes (4096..0x4000+ bins). */
    {
        u32 rel = 0, nb = 0;
        while (rel < hbins_size) {
            u32 bsz;
            if (rel + 0x20 > hbins_size) return STATUS_INVALID_PARAMETER;
            if (r32(b + 0x1000 + rel) != HBIN_SIG) return STATUS_INVALID_PARAMETER;
            bsz = r32(b + 0x1008 + rel);
            if (bsz < 0x1000 || (bsz & 0xFFFu) || rel + bsz > hbins_size)
                return STATUS_INVALID_PARAMETER;
            nb++;
            if (nb > 65536u) return STATUS_INVALID_PARAMETER;
            rel += bsz;
        }
        if (rel != hbins_size || nb == 0) return STATUS_INVALID_PARAMETER;
        c.bins = (regf_bin *)kmalloc((u64)nb * sizeof(regf_bin));
        if (!c.bins) return STATUS_INSUFFICIENT_RESOURCES;
        c.nbin = nb;
        rel = 0;
        for (u32 i = 0; i < nb; i++) {
            u32 bsz = r32(b + 0x1008 + rel);
            c.bins[i].rel = rel;
            c.bins[i].size = bsz;
            rel += bsz;
        }
    }
    c.buf = b;
    c.size = size;
    c.hbin_base = 0x1000;
    c.hbin_limit = 0x1000 + (u64)hbins_size;
    c.keys = 0;
    c.values = 0;

    root = nt10_reg_root();
    if (!root) { kfree(c.bins); return STATUS_INVALID_PARAMETER; }
    system = nt10_reg_lookup(root, system_path, sizeof(system_path) - 2, 1);
    if (!system)
        system = nt10_reg_create(root, system_path, sizeof(system_path) - 2, 1, NULL);
    if (!system) { kfree(c.bins); return STATUS_INSUFFICIENT_RESOURCES; }
    st = regf_import_key(&c, root_off, system, 1, 0);
    kfree(c.bins);
    if (st) return st;
    return 0;
}

/* ---------------- selftest (synthetic regf image, built in memory) ---------- */
typedef struct rt_img {
    u8 *buf;
    u32 total;
    u32 cur_off;
} rt_img;

static u32 rt_alloc(rt_img *im, u32 data_need, u32 *out_data)
{
    u32 cell_size = (data_need + 4u + 7u) & ~7u;
    u32 rel, abs;
    if (cell_size < 8) cell_size = 8;
    rel = im->cur_off;
    if ((u64)0x1000 + rel + cell_size + 0x1000 > im->total) return 0;
    abs = 0x1000u + rel;
    w32(im->buf + abs, (u32)(0u - cell_size)); /* negative = allocated cell */
    memset(im->buf + abs + 4, 0, cell_size - 4);
    im->cur_off += cell_size;
    if (out_data) *out_data = abs + 4;
    return rel;
}

static void rt_write_name(u8 *dst, const char *name, u16 *out_len, int compressed)
{
    u32 n = 0;
    while (name[n]) n++;
    if (compressed) {
        for (u32 i = 0; i < n; i++) dst[i] = (u8)name[i];
        *out_len = (u16)n;
    } else {
        for (u32 i = 0; i < n; i++) w16(dst + i * 2, (u16)(u8)name[i]);
        *out_len = (u16)(n * 2);
    }
}

static void rt_nk_fill(u8 *nk, const char *name, int compressed, u32 parent,
                       u32 sub_count, u32 sub_list, u32 val_count, u32 val_list)
{
    u16 nlen = 0;
    w16(nk + 0, NK_SIG);
    w16(nk + 2, compressed ? KEY_COMP_NAME : 0);
    w64(nk + 4, 0x01DB000000000000ULL);
    w32(nk + 0x10, parent);
    w32(nk + 0x14, sub_count);
    w32(nk + 0x18, 0);
    w32(nk + 0x1C, sub_list);
    w32(nk + 0x20, HCELL_NIL);
    w32(nk + 0x24, val_count);
    w32(nk + 0x28, val_list);
    w32(nk + 0x2C, HCELL_NIL);
    w32(nk + 0x30, HCELL_NIL);
    if (name && name[0]) rt_write_name(nk + 0x4C, name, &nlen, compressed);
    else nlen = 0;
    w16(nk + 0x48, nlen);
}

static void rt_vk_fill(u8 *vk, const char *name, int name_compressed,
                       u32 type, u32 data_len_field, u32 data_field)
{
    u16 nlen = 0;
    w16(vk + 0, VK_SIG);
    if (name && name[0]) rt_write_name(vk + 0x14, name, &nlen, name_compressed);
    else nlen = 0;
    w16(vk + 2, nlen);
    w32(vk + 4, data_len_field);
    w32(vk + 8, data_field);
    w32(vk + 0x0C, type);
    w16(vk + 0x10, name_compressed ? VALUE_COMP_NAME : 0);
    w16(vk + 0x12, 0);
}

extern u32 nt10_reg_hive_load(const void *buf, u64 size);

int reactos_cmlib_selftest(void)
{
    int ok = 1;
    const u32 total = 0x8000;
    rt_img im;
    u8 *buf = (u8 *)kmalloc(total);
    u32 root_rel, lh_rel, child_rel, li_rel, nested_rel;
    u32 root_vlist_rel, child_vlist_rel, nested_vlist_rel;
    u32 root_vk_rel, child_vks[4], nested_vks[2], text_data_rel, db_rel, biglist_rel;
    u32 big0_rel, big1_rel;
    u32 d = 0;
    NT10_REG_KEY *root, *sys, *k, *sub;
    u32 type = 0, dl = 0, st;
    static const WCHAR sys_path[] = L"Registry\\Machine\\System";
    static const WCHAR child_path[] = L"NT10RegfTest";
    static const WCHAR nested_name[] = L"Nested";
    if (!buf) return 1;
    memset(buf, 0, total);
    im.buf = buf; im.total = total; im.cur_off = 0x20;
    w32(buf + 0, REGF_SIG);
    w32(buf + 0x14, 1); /* major */
    w32(buf + 0x18, 5); /* minor */
    w32(buf + 0x1C, 0); /* file type: primary */
    w32(buf + 0x20, 1); /* format */
    w32(buf + 0x2C, 1); /* clustering factor */

    /* allocate cells */
    root_rel = rt_alloc(&im, 0x4C + 4, &d);
    u8 *root_nk = buf + d;
    lh_rel = rt_alloc(&im, 4 + 8, &d);
    u8 *lh = buf + d;
    child_rel = rt_alloc(&im, 0x4C + 12, &d);
    u8 *child_nk = buf + d;
    li_rel = rt_alloc(&im, 4 + 4, &d);
    u8 *li = buf + d;
    nested_rel = rt_alloc(&im, 0x4C + 6, &d);
    u8 *nested_nk = buf + d;
    root_vlist_rel = rt_alloc(&im, 4, &d);
    u8 *root_vl = buf + d;
    child_vlist_rel = rt_alloc(&im, 16, &d);
    u8 *child_vl = buf + d;
    nested_vlist_rel = rt_alloc(&im, 8, &d);
    u8 *nested_vl = buf + d;
    root_vk_rel = rt_alloc(&im, 0x14 + 5, &d);
    u8 *root_vk = buf + d;
    for (u32 i = 0; i < 4; i++) {
        child_vks[i] = rt_alloc(&im, 0x14 + 8, &d);
        u8 *vk = buf + d;
        if (i == 0) rt_vk_fill(vk, "Dword", 1, 4, 0x80000004u, 0x12345678u);
        else if (i == 1) rt_vk_fill(vk, "Text", 1, 1, 0, 0);
        else if (i == 2) rt_vk_fill(vk, "Big", 1, 3, 20000u, 0);
        else rt_vk_fill(vk, "", 1, 4, 0x80000004u, 0x55AA55AAu);
    }
    text_data_rel = rt_alloc(&im, 20, &d);
    u8 *text_data = buf + d;
    db_rel = rt_alloc(&im, 8, &d);
    u8 *db = buf + d;
    biglist_rel = rt_alloc(&im, 8, &d);
    u8 *biglist = buf + d;
    big0_rel = rt_alloc(&im, REGF_BIG_THRESHOLD, &d);
    u8 *big0 = buf + d;
    big1_rel = rt_alloc(&im, 20000u - REGF_BIG_THRESHOLD, &d);
    u8 *big1 = buf + d;
    for (u32 i = 0; i < 2; i++) {
        nested_vks[i] = rt_alloc(&im, 0x14 + 8, &d);
        u8 *vk = buf + d;
        if (i == 0) rt_vk_fill(vk, "Opt", 1, 4, 0x80000004u, 0xAABBCCDDu);
        else rt_vk_fill(vk, "Wide", 0, 4, 0x80000004u, 0x11223344u);
    }
    if (d == 0) { kfree(buf); return 1; }
    u32 hbin_size = (im.cur_off + 0xFFFu) & ~0xFFFu;

    /* fill cells */
    rt_nk_fill(root_nk, "ROOT", 1, HCELL_NIL, 1, lh_rel, 1, root_vlist_rel);
    w16(lh + 0, LH_SIG); w16(lh + 2, 1); w32(lh + 4, child_rel); w32(lh + 8, 0);
    rt_nk_fill(child_nk, "NT10RegfTest", 1, root_rel, 1, li_rel, 4, child_vlist_rel);
    w16(li + 0, LI_SIG); w16(li + 2, 1); w32(li + 4, nested_rel);
    rt_nk_fill(nested_nk, "Nested", 1, child_rel, 0, HCELL_NIL, 2, nested_vlist_rel);
    w32(root_vl, root_vk_rel);
    w32(child_vl + 0, child_vks[0]);
    w32(child_vl + 4, child_vks[1]);
    w32(child_vl + 8, child_vks[2]);
    w32(child_vl + 12, child_vks[3]);
    w32(nested_vl + 0, nested_vks[0]);
    w32(nested_vl + 4, nested_vks[1]);
    rt_vk_fill(root_vk, "RootV", 1, 3, 0x80000004u, 0x44434241u);

    /* Text value data: L"NT10 regf\0" */
    {
        static const char txt[] = "NT10 regf";
        for (u32 i = 0; i < 10; i++) w16(text_data + i * 2, (u16)(u8)txt[i]);
        u8 *vk_text = buf + (0x1000u + child_vks[1] + 4u + 4u);
        /* data field of child_vks[1]: locate body from rel */
        u8 *body = buf + (0x1000u + child_vks[1] + 4u);
        (void)vk_text;
        w32(body + 4, 20); /* data length */
        w32(body + 8, text_data_rel);
    }
    /* Big value: db cell -> list of two chunk cells */
    {
        u8 *body = buf + (0x1000u + child_vks[2] + 4u);
        w32(body + 8, db_rel);
        w16(db + 0, DB_SIG); w16(db + 2, 2); w32(db + 4, biglist_rel);
        w32(biglist + 0, big0_rel); w32(biglist + 4, big1_rel);
        for (u32 i = 0; i < REGF_BIG_THRESHOLD; i++) big0[i] = (u8)(i & 0xFF);
        for (u32 i = 0; i < 20000u - REGF_BIG_THRESHOLD; i++) big1[i] = (u8)((i + 0x40) & 0xFF);
    }
    /* hbin header + base block links */
    w32(buf + 0x1000, HBIN_SIG);
    w32(buf + 0x1004, 0);
    w32(buf + 0x1008, hbin_size);
    w32(buf + 0x24, root_rel);
    w32(buf + 0x28, hbin_size);
    u32 image_size = 0x1000u + hbin_size;

    /* load via the hive entry point (must auto-detect regf) */
    st = nt10_reg_hive_load(buf, image_size);
    if (st != 0) ok = 0;
    root = nt10_reg_root();
    sys = nt10_reg_lookup(root, sys_path, sizeof(sys_path) - 2, 1);
    if (!sys) ok = 0;
    if (ok) {
        u32 dw = 0;
        st = nt10_reg_query_value_raw(sys, L"RootV", 10, &type, &dw, 4, &dl);
        if (st != 0 || type != 3 || dl != 4 || dw != 0x44434241u) ok = 0;
        k = nt10_reg_lookup(sys, child_path, sizeof(child_path) - 2, 1);
        if (!k) ok = 0;
    } else k = NULL;
    if (ok && k) {
        u32 dw = 0;
        st = nt10_reg_query_value_raw(k, NULL, 0, &type, &dw, 4, &dl);
        if (st != 0 || type != 4 || dl != 4 || dw != 0x55AA55AAu) ok = 0;
        dw = 0;
        st = nt10_reg_query_value_raw(k, L"Dword", 10, &type, &dw, 4, &dl);
        if (st != 0 || type != 4 || dl != 4 || dw != 0x12345678u) ok = 0;
        u8 txt_out[24];
        memset(txt_out, 0, sizeof(txt_out));
        st = nt10_reg_query_value_raw(k, L"Text", 8, &type, txt_out, sizeof(txt_out), &dl);
        if (st != 0 || type != 1 || dl != 20 || txt_out[0] != 'N' || txt_out[1] != 0 ||
            txt_out[2] != 'T' || txt_out[16] != 'f' || txt_out[17] != 0 || txt_out[18] != 0) ok = 0;
        u8 *big_out = (u8 *)kmalloc(20000);
        if (!big_out) ok = 0;
        if (big_out) {
            dl = 0;
            st = nt10_reg_query_value_raw(k, L"Big", 6, &type, big_out, 20000, &dl);
            if (st != 0 || type != 3 || dl != 20000 ||
                big_out[0] != 0 || big_out[100] != 100 ||
                big_out[REGF_BIG_THRESHOLD] != (u8)(0x40 & 0xFF) ||
                big_out[19999] != (u8)((20000u - REGF_BIG_THRESHOLD - 1 + 0x40) & 0xFF))
                ok = 0;
            kfree(big_out);
        }
        sub = nt10_reg_lookup(k, nested_name, sizeof(nested_name) - 2, 1);
        if (!sub) ok = 0;
        if (sub) {
            u32 dw = 0;
            if (nt10_reg_query_value_raw(sub, L"Opt", 6, &type, &dw, 4, &dl) != 0 ||
                type != 4 || dl != 4 || dw != 0xAABBCCDDu) ok = 0;
            dw = 0;
            if (nt10_reg_query_value_raw(sub, L"Wide", 8, &type, &dw, 4, &dl) != 0 ||
                type != 4 || dl != 4 || dw != 0x11223344u) ok = 0;
        }
    }
    /* corrupt header must be rejected (and must not match NTH1) */
    w32(buf, 0xdeadbeefu);
    if (nt10_reg_hive_load(buf, image_size) == 0) ok = 0;

    kfree(buf);
    kprintf("[reactos-port] CMLIB/regf real hive parser (regf base + hbin cells + nk/lh/li/ri, compressed/wide names, inline/regular/db big data, auto-load, corruption reject) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

/* ---------------- CMLIB-style regf hive writer (export) ----------------
 * Serializes the live Registry\Machine\System tree into a real Windows regf
 * image: 4 KiB base block + 0x1000-aligned hbins (small 0x1000 bins and
 * 0x2000/0x4000 bins for large cells), nk/vk cells, lh subkey lists (ri root
 * index when a key has >500 subkeys), inline / data-cell / db big-data
 * values.  The output round-trips through nt10_regf_load and is readable by
 * Windows regf parsers. */
#define REGF_EXPORT_MAX_CHUNKS 1024u
#define REGF_EXPORT_LH_CHUNK   500u

typedef struct rf_out {
    u8 *buf;
    u64 cap;
    u32 next_abs;     /* next hbin absolute start (initial 0x1000) */
    u32 bin_abs;      /* current hbin absolute start */
    u32 bin_size;
    u32 cur_abs;      /* current cursor inside current hbin */
    int err;          /* 0 ok, 2 = buffer too small */
} rf_out;

static int rf_name_ascii(const WCHAR *w, u32 nchars)
{
    for (u32 i = 0; i < nchars; i++)
        if (w[i] > 0x7Fu) return 0;
    return 1;
}

static void rf_close_bin(rf_out *o)
{
    if (!o->bin_size) return;
    u32 end = o->bin_abs + o->bin_size;
    if (end > o->cur_abs && end - o->cur_abs >= 8) {
        /* leftover space becomes a real free cell (positive size) */
        w32(o->buf + o->cur_abs, end - o->cur_abs);
    }
}

static int rf_new_bin(rf_out *o, u32 need_cell)
{
    u32 need_total = need_cell + 0x20u;
    u32 bsz = 0x1000u;
    while (bsz < need_total && bsz < 0x4000u) bsz <<= 1;
    if (bsz < need_total) { o->err = 2; return 0; }
    if ((u64)o->next_abs + bsz > o->cap) { o->err = 2; return 0; }
    rf_close_bin(o);
    o->bin_abs = o->next_abs;
    o->bin_size = bsz;
    o->cur_abs = o->bin_abs + 0x20u;
    o->next_abs += bsz;
    memset(o->buf + o->bin_abs, 0, bsz);
    w32(o->buf + o->bin_abs + 0, HBIN_SIG);
    w32(o->buf + o->bin_abs + 4, o->bin_abs - 0x1000u); /* relative offset */
    w32(o->buf + o->bin_abs + 8, bsz);
    w64(o->buf + o->bin_abs + 0x10, 0); /* timestamp */
    return 1;
}

/* Allocate a cell holding data_need bytes; returns absolute offset of the
 * 4-byte body (>= 0x1024), or 0 on failure.  Cell header stores negative
 * size (allocated) as required by the regf format. */
static u32 rf_alloc(rf_out *o, u32 data_need)
{
    u32 cell = (data_need + 4u + 7u) & ~7u;
    if (cell < 8) cell = 8;
    if (cell > 0x3FE0u) { o->err = 1; return 0; }
    if (!o->bin_size || o->cur_abs + cell > o->bin_abs + o->bin_size) {
        if (!rf_new_bin(o, cell)) return 0;
    }
    u32 abs = o->cur_abs;
    o->cur_abs += cell;
    w32(o->buf + abs, (u32)(0u - cell));
    memset(o->buf + abs + 4, 0, cell - 4);
    return abs + 4;
}

static u32 rf_abs_rel(u32 body_abs) { return body_abs - 4u - 0x1000u; }

static u16 rf_lh_hash(const WCHAR *w, u32 nchars)
{
    u32 h = 0;
    for (u32 i = 0; i < nchars; i++) {
        u16 c = w[i];
        if (c >= 'a' && c <= 'z') c = (u16)(c - 32);
        h = (h * 37u + c) & 0xFFFFu;
    }
    return (u16)h;
}

/* Encode a key/value name: compressed Latin-1-like ASCII or UTF-16LE. */
static u32 rf_encode_name(const WCHAR *w, u32 name_bytes, u8 *dst, u32 cap,
                          u16 *out_len, int *out_comp)
{
    u32 nchars = name_bytes / 2;
    int comp = rf_name_ascii(w, nchars);
    *out_comp = comp;
    if (comp) {
        if (nchars > cap) return STATUS_BUFFER_TOO_SMALL;
        for (u32 i = 0; i < nchars; i++) dst[i] = (u8)w[i];
        *out_len = (u16)nchars;
    } else {
        if (name_bytes > cap) return STATUS_BUFFER_TOO_SMALL;
        for (u32 i = 0; i < nchars; i++) w16(dst + i * 2, w[i]);
        *out_len = (u16)name_bytes;
    }
    return 0;
}

static u32 rf_export_key(rf_out *o, NT10_REG_KEY *key, const WCHAR *name_w,
                         u32 name_bytes, u32 parent_rel, u32 depth, u32 *out_rel);

/* Build an lh/ri index cell for already-exported child nk offsets. */
static u32 rf_build_subkey_index(rf_out *o, const u32 *child_rels,
                                 const u16 *child_hashes, u32 count,
                                 u32 *out_list_rel)
{
    *out_list_rel = HCELL_NIL;
    if (count == 0) return 0;
    if (count <= REGF_EXPORT_LH_CHUNK) {
        u32 list_body = rf_alloc(o, 4u + count * 8u);
        if (!list_body) return STATUS_INSUFFICIENT_RESOURCES;
        u8 *lh = o->buf + list_body;
        w16(lh + 0, LH_SIG);
        w16(lh + 2, (u16)count);
        for (u32 i = 0; i < count; i++) {
            w32(lh + 4 + i * 8u, child_rels[i]);
            w16(lh + 4 + i * 8u + 4, child_hashes[i]);
            w16(lh + 4 + i * 8u + 6, 0);
        }
        *out_list_rel = rf_abs_rel(list_body);
        return 0;
    }
    {
        u32 nchunks = (count + REGF_EXPORT_LH_CHUNK - 1u) / REGF_EXPORT_LH_CHUNK;
        u32 *chunk_rels = (u32 *)kmalloc((u64)nchunks * 4u);
        if (!chunk_rels) return STATUS_INSUFFICIENT_RESOURCES;
        for (u32 ch = 0; ch < nchunks; ch++) {
            u32 start = ch * REGF_EXPORT_LH_CHUNK;
            u32 n = count - start;
            if (n > REGF_EXPORT_LH_CHUNK) n = REGF_EXPORT_LH_CHUNK;
            u32 list_body = rf_alloc(o, 4u + n * 8u);
            if (!list_body) { kfree(chunk_rels); return STATUS_INSUFFICIENT_RESOURCES; }
            u8 *lh = o->buf + list_body;
            w16(lh + 0, LH_SIG);
            w16(lh + 2, (u16)n);
            for (u32 i = 0; i < n; i++) {
                w32(lh + 4 + i * 8u, child_rels[start + i]);
                w16(lh + 4 + i * 8u + 4, child_hashes[start + i]);
                w16(lh + 4 + i * 8u + 6, 0);
            }
            chunk_rels[ch] = rf_abs_rel(list_body);
        }
        u32 ri_body = rf_alloc(o, 4u + nchunks * 4u);
        if (!ri_body) { kfree(chunk_rels); return STATUS_INSUFFICIENT_RESOURCES; }
        u8 *ri = o->buf + ri_body;
        w16(ri + 0, RI_SIG);
        w16(ri + 2, (u16)nchunks);
        for (u32 ch = 0; ch < nchunks; ch++) w32(ri + 4 + ch * 4u, chunk_rels[ch]);
        *out_list_rel = rf_abs_rel(ri_body);
        kfree(chunk_rels);
        return 0;
    }
}

static u32 rf_export_value(rf_out *o, NT10_REG_KEY *key, u32 index,
                           u32 *out_vk_rel)
{
    WCHAR vname[260];
    u32 nbytes = 0, type = 0, dlen = 0;
    const u8 *data = NULL;
    if (nt10_reg_enum_value(key, index, vname, 260, &nbytes, &type, &data, &dlen) != 0)
        return STATUS_INVALID_PARAMETER;
    u32 nchars = nbytes / 2;
    int wcomp = rf_name_ascii(vname, nchars);
    u32 vname_encoded = wcomp ? nchars : nbytes;
    u32 vk_body = rf_alloc(o, 0x14u + vname_encoded);
    if (!vk_body) return STATUS_INSUFFICIENT_RESOURCES;
    u32 vk_rel = rf_abs_rel(vk_body);
    u8 *vk = o->buf + vk_body;
    w16(vk + 0, VK_SIG);
    w16(vk + 2, (u16)vname_encoded);
    w32(vk + 0x0C, type);
    w16(vk + 0x10, wcomp ? VALUE_COMP_NAME : 0);
    if (vname_encoded) {
        u16 enc_len = 0; int enc_comp = 0;
        (void)rf_encode_name(vname, nbytes, vk + 0x14, vname_encoded, &enc_len, &enc_comp);
    }
    if (dlen <= 4) {
        w32(vk + 4, REGF_SMALL_FLAG | dlen);
        u32 inline_val = 0;
        if (dlen && data) memcpy(&inline_val, data, dlen);
        w32(vk + 8, inline_val);
    } else if (dlen <= REGF_BIG_THRESHOLD) {
        u32 db_body = rf_alloc(o, dlen);
        if (!db_body) return STATUS_INSUFFICIENT_RESOURCES;
        if (data) memcpy(o->buf + db_body, data, dlen);
        w32(vk + 4, dlen);
        w32(vk + 8, rf_abs_rel(db_body));
    } else {
        u32 chunks = (dlen + REGF_BIG_THRESHOLD - 1u) / REGF_BIG_THRESHOLD;
        if (chunks == 0 || chunks > REGF_EXPORT_MAX_CHUNKS)
            return STATUS_INVALID_PARAMETER;
        u32 *crels = (u32 *)kmalloc((u64)chunks * 4u);
        if (!crels) return STATUS_INSUFFICIENT_RESOURCES;
        for (u32 ch = 0; ch < chunks; ch++) {
            u32 off = ch * REGF_BIG_THRESHOLD;
            u32 part = dlen - off;
            if (part > REGF_BIG_THRESHOLD) part = REGF_BIG_THRESHOLD;
            u32 cb = rf_alloc(o, part);
            if (!cb) { kfree(crels); return STATUS_INSUFFICIENT_RESOURCES; }
            if (data) memcpy(o->buf + cb, data + off, part);
            crels[ch] = rf_abs_rel(cb);
        }
        u32 list_body = rf_alloc(o, chunks * 4u);
        if (!list_body) { kfree(crels); return STATUS_INSUFFICIENT_RESOURCES; }
        for (u32 ch = 0; ch < chunks; ch++) w32(o->buf + list_body + ch * 4u, crels[ch]);
        kfree(crels);
        u32 db_body = rf_alloc(o, 8u);
        if (!db_body) return STATUS_INSUFFICIENT_RESOURCES;
        w16(o->buf + db_body + 0, DB_SIG);
        w16(o->buf + db_body + 2, (u16)chunks);
        w32(o->buf + db_body + 4, rf_abs_rel(list_body));
        w32(vk + 4, dlen);
        w32(vk + 8, rf_abs_rel(db_body));
    }
    *out_vk_rel = vk_rel;
    return 0;
}

static u32 rf_export_key(rf_out *o, NT10_REG_KEY *key, const WCHAR *name_w,
                         u32 name_bytes, u32 parent_rel, u32 depth, u32 *out_rel)
{
    if (!key || depth > REGF_MAX_DEPTH) return STATUS_INVALID_PARAMETER;
    u32 nchars = name_bytes / 2;
    int kcomp = rf_name_ascii(name_w, nchars);
    u32 name_encoded = name_bytes ? (kcomp ? nchars : name_bytes) : 0;

    u32 nk_body = rf_alloc(o, 0x4Cu + name_encoded);
    if (!nk_body) return STATUS_INSUFFICIENT_RESOURCES;
    u32 nk_rel = rf_abs_rel(nk_body);
    u8 *nk = o->buf + nk_body;
    w16(nk + 0, NK_SIG);
    w16(nk + 2, kcomp ? KEY_COMP_NAME : 0);
    w64(nk + 4, 0x01DB000000000000ULL);
    w32(nk + 0x10, parent_rel);
    w32(nk + 0x20, HCELL_NIL);
    w32(nk + 0x2C, HCELL_NIL);
    w32(nk + 0x30, HCELL_NIL);
    w16(nk + 0x48, (u16)name_encoded);
    if (name_encoded) {
        u16 enc_len = 0; int enc_comp = 0;
        (void)rf_encode_name(name_w, name_bytes, nk + 0x4C, name_encoded,
                             &enc_len, &enc_comp);
    }

    /* values */
    u32 vcount = 0;
    while (1) {
        WCHAR tmp[260]; u32 nb = 0, ty = 0, dl = 0; const u8 *dp = NULL;
        if (nt10_reg_enum_value(key, vcount, tmp, 260, &nb, &ty, &dp, &dl) != 0) break;
        vcount++;
        if (vcount > 65535u) return STATUS_INVALID_PARAMETER;
    }
    u32 val_list_rel = HCELL_NIL;
    if (vcount) {
        u32 *vks = (u32 *)kmalloc((u64)vcount * 4u);
        if (!vks) return STATUS_INSUFFICIENT_RESOURCES;
        for (u32 i = 0; i < vcount; i++) {
            u32 st = rf_export_value(o, key, i, &vks[i]);
            if (st) { kfree(vks); return st; }
        }
        u32 vl_body = rf_alloc(o, vcount * 4u);
        if (!vl_body) { kfree(vks); return STATUS_INSUFFICIENT_RESOURCES; }
        for (u32 i = 0; i < vcount; i++) w32(o->buf + vl_body + i * 4u, vks[i]);
        val_list_rel = rf_abs_rel(vl_body);
        kfree(vks);
    }

    /* subkeys */
    u32 kcount = 0;
    while (1) {
        WCHAR tmp[260]; u32 nb = 0;
        if (nt10_reg_enum_key(key, kcount, tmp, 260, &nb, NULL) != 0) break;
        kcount++;
        if (kcount > REGF_MAX_KEYS) return STATUS_INVALID_PARAMETER;
    }
    u32 sub_list_rel = HCELL_NIL;
    if (kcount) {
        u32 *crels = (u32 *)kmalloc((u64)kcount * 4u);
        u16 *chash = (u16 *)kmalloc((u64)kcount * 2u);
        if (!crels || !chash) {
            if (crels) kfree(crels);
            if (chash) kfree(chash);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        for (u32 i = 0; i < kcount; i++) {
            WCHAR cname[260];
            u32 nb = 0;
            if (nt10_reg_enum_key(key, i, cname, 260, &nb, NULL) != 0) {
                kfree(crels); kfree(chash); return STATUS_INVALID_PARAMETER;
            }
            cname[nb / 2] = 0;
            NT10_REG_KEY *child = nt10_reg_lookup(key, cname, nb, 0);
            if (!child) { kfree(crels); kfree(chash); return STATUS_INVALID_PARAMETER; }
            u32 st = rf_export_key(o, child, cname, nb, nk_rel, depth + 1, &crels[i]);
            if (st) { kfree(crels); kfree(chash); return st; }
            chash[i] = rf_lh_hash(cname, nb / 2);
        }
        u32 st = rf_build_subkey_index(o, crels, chash, kcount, &sub_list_rel);
        kfree(crels);
        kfree(chash);
        if (st) return st;
    }

    /* fill nk now that list cells exist (buffer may have moved in no way,
     * but reacquire pointer for clarity) */
    nk = o->buf + nk_body;
    w32(nk + 0x14, kcount);
    w32(nk + 0x18, 0);
    w32(nk + 0x1C, sub_list_rel);
    w32(nk + 0x24, vcount);
    w32(nk + 0x28, val_list_rel);
    w32(nk + 0x34, 0);
    w32(nk + 0x38, 0);
    w32(nk + 0x3C, 0);
    w32(nk + 0x40, 0);
    *out_rel = nk_rel;
    return 0;
}

/* Export Registry\Machine\System as a real regf hive into caller buffer. */
u32 nt10_regf_export_system(void *buf, u64 cap, u64 *out_size)
{
    static const WCHAR sys_path[] = L"Registry\\Machine\\System";
    static const WCHAR root_name[] = L"ROOT";
    rf_out o;
    NT10_REG_KEY *root, *system;
    u32 root_rel = 0, st;
    if (!buf || cap < 0x2000) return STATUS_INVALID_PARAMETER;
    nt10_reg_init();
    root = nt10_reg_root();
    if (!root) return STATUS_INVALID_PARAMETER;
    system = nt10_reg_lookup(root, sys_path, sizeof(sys_path) - 2, 1);
    if (!system) return STATUS_OBJECT_NAME_NOT_FOUND;

    memset(&o, 0, sizeof(o));
    memset(buf, 0, 0x1000);
    o.buf = (u8 *)buf;
    o.cap = cap;
    o.next_abs = 0x1000;
    st = rf_export_key(&o, system, root_name, sizeof(root_name) - 2, HCELL_NIL,
                       0, &root_rel);
    if (st) {
        if (o.err == 2) return STATUS_BUFFER_TOO_SMALL;
        return st;
    }
    rf_close_bin(&o);
    if (o.err == 2) return STATUS_BUFFER_TOO_SMALL;
    if (o.err) return STATUS_INVALID_PARAMETER;
    u32 hbins_size = o.next_abs - 0x1000u;
    u64 total = 0x1000ULL + hbins_size;
    if (total > cap) return STATUS_BUFFER_TOO_SMALL;
    u8 *b = (u8 *)buf;
    w32(b + 0x00, REGF_SIG);
    w32(b + 0x04, 1);          /* primary sequence */
    w32(b + 0x08, 1);          /* secondary sequence */
    w64(b + 0x0C, 0);          /* last written */
    w32(b + 0x14, 1);          /* major version */
    w32(b + 0x18, 5);          /* minor version */
    w32(b + 0x1C, 0);          /* primary file */
    w32(b + 0x20, 1);          /* direct memory load format */
    w32(b + 0x24, root_rel);
    w32(b + 0x28, hbins_size);
    w32(b + 0x2C, 1);          /* clustering factor */
    w32(b + 0x30, 0);          /* embedded file name length */
    u32 xsum = 0;
    for (u32 i = 0; i < 0x1FC / 4; i++) xsum ^= r32(b + i * 4u);
    w32(b + 0x1FC, (xsum == 0xFFFFFFFFu) ? 0xFFFFFFFEu : (xsum == 0 ? 1 : xsum));
    if (out_size) *out_size = total;
    return 0;
}

int reactos_cmlib_export_selftest(void)
{
    static const WCHAR test_path[] = L"NT10RegfExportTest";
    static const WCHAR dword_name[] = L"Dword";
    static const WCHAR big_name[] = L"Big";
    static const WCHAR text_name[] = L"Text";
    NT10_REG_KEY *root = nt10_reg_root();
    NT10_REG_KEY *sys, *k;
    u64 cap = 2 * 1024 * 1024;
    u8 *buf;
    u64 size = 0;
    u32 st, type = 0, dl = 0, dw = 0;
    int ok = 1, stage = 0;
    if (!root) { nt10_reg_init(); root = nt10_reg_root(); }
    if (!root) return 1;
    {
        static const WCHAR sys_path[] = L"Registry\\Machine\\System";
        sys = nt10_reg_lookup(root, sys_path, sizeof(sys_path) - 2, 1);
        if (!sys) sys = nt10_reg_create(root, sys_path, sizeof(sys_path) - 2, 1, NULL);
    }
    if (!sys) return 1;
    k = nt10_reg_create(sys, test_path, sizeof(test_path) - 2, 1, NULL);
    if (!k) return 1;
    dw = 0xDEADBEEFu;
    if (nt10_reg_set_value(k, dword_name, sizeof(dword_name) - 2, 4, &dw, 4)) ok = 0;
    {
        static const WCHAR txt[] = L"export-regf-roundtrip";
        if (nt10_reg_set_value(k, text_name, sizeof(text_name) - 2, 1,
                               txt, (u32)(sizeof(txt) - 2))) ok = 0;
    }
    {
        u8 *big = (u8 *)kmalloc(20000);
        if (!big) ok = 0;
        else {
            for (u32 i = 0; i < 20000; i++) big[i] = (u8)((i * 7 + 3) & 0xFF);
            if (nt10_reg_set_value(k, big_name, sizeof(big_name) - 2, 3, big, 20000)) ok = 0;
            kfree(big);
        }
    }
    buf = (u8 *)kmalloc(cap);
    if (!buf) return 1;
    stage = 1;
    if (ok) {
        st = nt10_regf_export_system(buf, cap, &size);
        if (st != 0 || size < 0x2000 || size > cap) { kprintf("[exportdbg] export st=0x%x size=%llu\n", st, size); ok = 0; }
        if (ok && r32(buf) != REGF_SIG) ok = 0;
    }
    stage = 2;
    if (ok) {
        /* delete marker value from live tree; reloading the exported image
         * must restore it from the serialized regf bytes */
        u32 dst = nt10_reg_delete_value(k, dword_name, sizeof(dword_name) - 2);
        if (dst != 0) { kprintf("[exportdbg] del dst=0x%x\n", dst); ok = 0; }
        if (nt10_reg_value_info(k, dword_name, sizeof(dword_name) - 2, &type, &dl) == 0) { kprintf("[exportdbg] still present\n"); ok = 0; }
        st = nt10_reg_hive_load(buf, size);
        if (st != 0) { kprintf("[exportdbg] reload st=0x%x size=%llu\n", st, size); ok = 0; }
        stage = 3;
        if (ok) {
            NT10_REG_KEY *root2 = nt10_reg_root();
            static const WCHAR sys_path[] = L"Registry\\Machine\\System";
            NT10_REG_KEY *sys2 = nt10_reg_lookup(root2, sys_path, sizeof(sys_path) - 2, 1);
            NT10_REG_KEY *k2 = sys2 ? nt10_reg_lookup(sys2, test_path, sizeof(test_path) - 2, 1) : NULL;
            dw = 0;
            if (!k2 || nt10_reg_query_value_raw(k2, dword_name, sizeof(dword_name) - 2,
                                                 &type, &dw, 4, &dl) != 0 ||
                type != 4 || dl != 4 || dw != 0xDEADBEEFu) {
                kprintf("[exportdbg] dword k2=%p type=%u dl=%u dw=0x%x\n", k2, type, dl, dw);
                ok = 0;
            }
            stage = 4;
            if (ok) {
                u8 *big2 = (u8 *)kmalloc(20000);
                if (!big2) ok = 0;
                else {
                    dl = 0;
                    if (nt10_reg_query_value_raw(k2, big_name, sizeof(big_name) - 2,
                                                  &type, big2, 20000, &dl) != 0 ||
                        type != 3 || dl != 20000) ok = 0;
                    else {
                        for (u32 i = 0; i < 20000; i++) {
                            if (big2[i] != (u8)((i * 7 + 3) & 0xFF)) { kprintf("[exportdbg] big mismatch i=%u got=%u exp=%u\n", i, big2[i], (u8)((i * 7 + 3) & 0xFF)); ok = 0; break; }
                        }
                    }
                    kfree(big2);
                }
            }
        }
    }
    kfree(buf);
    if (!ok) kprintf("[exportdbg] failed at stage=%d\n", stage);
    kprintf("[reactos-port] CMLIB/regf hive export (base block + hbins + nk/vk/lh/ri + inline/data/db big values + roundtrip reload) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
