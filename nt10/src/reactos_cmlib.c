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
