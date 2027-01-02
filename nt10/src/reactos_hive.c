/* reactos_hive.c — NT10 registry hive persistence (round 18).
 * Compact binary hive image derived from ReactOS CMLIB hive/key/value
 * semantics: recursive key records + typed value records with bounds and
 * magic/version checking.  This is NOT the full regf/CMLIB binary format;
 * it gives NT10 a tested save/restore path that can later be swapped to
 * regf cell serialization.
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
#ifndef STATUS_BUFFER_TOO_SMALL
#define STATUS_BUFFER_TOO_SMALL 0xC0000023u
#endif
#ifndef STATUS_OBJECT_NAME_NOT_FOUND
#define STATUS_OBJECT_NAME_NOT_FOUND 0xC0000034u
#endif

#define HIVE_MAGIC   0x3148544Eu /* "NTH1" */
#define HIVE_VERSION 1u
#define HDR_SIZE     40u
#define TAG_KEY      1u
#define TAG_VALUE    2u
#define TAG_END      3u

typedef struct hive_writer {
    u8 *buf;
    u64 cap;
    u64 pos;
    u32 overflow;
} hive_writer_t;

typedef struct hive_reader {
    const u8 *buf;
    u64 size;
    u64 pos;
    u32 error;
} hive_reader_t;

static u32 h_rd32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static u64 h_rd64(const u8 *p) { return (u64)h_rd32(p) | ((u64)h_rd32(p + 4) << 32); }
static void h_wr32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static void h_wr64(u8 *p, u64 v) { h_wr32(p, (u32)v); h_wr32(p + 4, (u32)(v >> 32)); }

static void w_put(hive_writer_t *w, const void *data, u64 n)
{
    if (w->pos + n > w->cap) { w->overflow = 1; return; }
    if (n && data) memcpy(w->buf + w->pos, data, n);
    w->pos += n;
}
static void w_u32(hive_writer_t *w, u32 v) { u8 b[4]; h_wr32(b, v); w_put(w, b, 4); }
static void w_u64(hive_writer_t *w, u64 v) { u8 b[8]; h_wr64(b, v); w_put(w, b, 8); }

/* recursive sizing / writing */
static u32 hive_size_key(NT10_REG_KEY *key, u64 *total)
{
    u32 idx = 0, nbytes = 0, type = 0, dlen = 0;
    const u8 *dp = NULL;
    u64 n = 16; /* key record: tag u32 + name_len u32 + last_write u64 */
    while (nt10_reg_enum_value(key, idx, NULL, 0, &nbytes, &type, &dp, &dlen) == 0) {
        if (nbytes > 65536 || dlen > 16 * 1024 * 1024) return STATUS_INVALID_PARAMETER;
        n += 16 + nbytes + dlen; /* value record: tag+name_len+type+dlen */
        idx++;
    }
    idx = 0;
    while (nt10_reg_enum_key(key, idx, NULL, 0, &nbytes, NULL) == 0) {
        NT10_REG_KEY *child;
        WCHAR cname[260];
        u32 copied = 0;
        (void)copied;
        if (nbytes > 520) return STATUS_INVALID_PARAMETER;
        if (nt10_reg_enum_key(key, idx, cname, 260, &nbytes, NULL) != 0) return STATUS_INVALID_PARAMETER;
        cname[nbytes / 2] = 0;
        child = nt10_reg_lookup(key, cname, nbytes, 0);
        if (!child) return STATUS_OBJECT_NAME_NOT_FOUND;
        n += nbytes;
        {
            u32 st = hive_size_key(child, &n);
            if (st) return st;
        }
        idx++;
    }
    n += 4; /* TAG_END */
    *total += n;
    return 0;
}

static u32 hive_write_key(hive_writer_t *w, NT10_REG_KEY *key, const WCHAR *name, u32 name_bytes, i64 last_write)
{
    u32 idx = 0, nbytes = 0, type = 0, dlen = 0;
    const u8 *dp = NULL;
    WCHAR vnbuf[260];

    w_u32(w, TAG_KEY); w_u32(w, name_bytes); w_u64(w, (u64)last_write);
    if (name_bytes) w_put(w, name, name_bytes);
    while (nt10_reg_enum_value(key, idx, vnbuf, 260, &nbytes, &type, &dp, &dlen) == 0) {
        w_u32(w, TAG_VALUE); w_u32(w, nbytes); w_u32(w, type); w_u32(w, dlen);
        if (nbytes) w_put(w, vnbuf, nbytes);
        if (dlen) w_put(w, dp, dlen);
        idx++;
    }
    idx = 0;
    while (nt10_reg_enum_key(key, idx, vnbuf, 260, &nbytes, NULL) == 0) {
        NT10_REG_KEY *child;
        WCHAR cname[260];
        i64 clw = 0;
        if (nt10_reg_enum_key(key, idx, cname, 260, &nbytes, &clw) != 0) return STATUS_INVALID_PARAMETER;
        cname[nbytes / 2] = 0;
        child = nt10_reg_lookup(key, cname, nbytes, 0);
        if (!child) return STATUS_OBJECT_NAME_NOT_FOUND;
        {
            u32 st = hive_write_key(w, child, cname, nbytes, clw);
            if (st) return st;
        }
        idx++;
    }
    w_u32(w, TAG_END);
    return w->overflow ? STATUS_BUFFER_TOO_SMALL : 0;
}

u32 nt10_reg_hive_save(void *buf, u64 cap, u64 *out_size)
{
    NT10_REG_KEY *root = nt10_reg_root();
    u64 total = HDR_SIZE;
    u32 st;
    hive_writer_t w;
    if (!out_size) return STATUS_INVALID_PARAMETER;
    *out_size = 0;
    st = hive_size_key(root, &total);
    if (st) return st;
    if (total > 0x10000000ULL) return STATUS_INVALID_PARAMETER;
    *out_size = total;
    if (!buf || cap < total) return (buf ? STATUS_BUFFER_TOO_SMALL : 0);
    w.buf = (u8 *)buf; w.cap = cap; w.pos = 0; w.overflow = 0;
    memset(buf, 0, HDR_SIZE);
    w.pos = HDR_SIZE;
    st = hive_write_key(&w, root, NULL, 0, 0);
    if (st) return st;
    if (w.pos != total) return STATUS_INVALID_PARAMETER;
    h_wr32((u8 *)buf + 0, HIVE_MAGIC);
    h_wr32((u8 *)buf + 4, HIVE_VERSION);
    h_wr32((u8 *)buf + 8, (u32)w.pos);
    h_wr32((u8 *)buf + 12, 0);
    h_wr64((u8 *)buf + 16, nt10_reg_count_keys());
    h_wr64((u8 *)buf + 24, nt10_reg_count_values());
    return 0;
}

static const u8 *r_bytes(hive_reader_t *r, u64 n)
{
    const u8 *p;
    if (r->error || n > r->size - r->pos) { r->error = 1; return NULL; }
    p = r->buf + r->pos;
    r->pos += n;
    return p;
}
static u32 r_u32(hive_reader_t *r)
{
    const u8 *p = r_bytes(r, 4);
    return p ? h_rd32(p) : 0;
}
static u64 r_u64(hive_reader_t *r)
{
    const u8 *p = r_bytes(r, 8);
    return p ? h_rd64(p) : 0;
}

static u32 hive_load_children(hive_reader_t *r, NT10_REG_KEY *parent, u32 depth)
{
    for (;;) {
        u32 tag = r_u32(r);
        if (r->error) return STATUS_INVALID_PARAMETER;
        if (tag == TAG_END) return 0;
        if (tag == TAG_VALUE) {
            u32 nlen = r_u32(r), type = r_u32(r), dlen = r_u32(r);
            const u8 *nb, *db;
            if (r->error || nlen > 65536 || dlen > 16 * 1024 * 1024) return STATUS_INVALID_PARAMETER;
            nb = r_bytes(r, nlen);
            db = r_bytes(r, dlen);
            if (r->error) return STATUS_INVALID_PARAMETER;
            if (!parent) return STATUS_INVALID_PARAMETER;
            if (nt10_reg_set_value(parent, (const WCHAR *)nb, nlen, type, db, dlen) != 0)
                return STATUS_INVALID_PARAMETER;
        } else if (tag == TAG_KEY) {
            u32 nlen = r_u32(r);
            i64 lw = (i64)r_u64(r);
            const u8 *nb;
            NT10_REG_KEY *k = parent;
            (void)lw;
            if (r->error || nlen > 65536) return STATUS_INVALID_PARAMETER;
            nb = r_bytes(r, nlen);
            if (r->error) return STATUS_INVALID_PARAMETER;
            if (nlen > 0) {
                if (depth >= 64 || !parent) return STATUS_INVALID_PARAMETER;
                k = nt10_reg_create(parent, (const WCHAR *)nb, nlen, 0, NULL);
                if (!k) return STATUS_NO_MEMORY;
            }
            {
                u32 st = hive_load_children(r, k, depth + 1);
                if (st) return st;
            }
        } else {
            return STATUS_INVALID_PARAMETER;
        }
    }
}

extern int reactos_cmlib_selftest(void);

u32 nt10_reg_hive_load(const void *buf, u64 size)
{
    hive_reader_t r;
    NT10_REG_KEY *root;
    u32 magic, ver;
    if (!buf) return STATUS_INVALID_PARAMETER;
    /* Windows registry hive binary ("regf") is routed to the CMLIB reader. */
    if (size >= 8 && h_rd32((const u8 *)buf) == 0x66676572u)
        return nt10_regf_load(buf, size);
    if (size < HDR_SIZE) return STATUS_INVALID_PARAMETER;
    magic = h_rd32((const u8 *)buf);
    ver = h_rd32((const u8 *)buf + 4);
    if (magic != HIVE_MAGIC || ver != HIVE_VERSION) return STATUS_INVALID_PARAMETER;
    if (h_rd32((const u8 *)buf + 8) > size) return STATUS_INVALID_PARAMETER;
    root = nt10_reg_root();
    r.buf = (const u8 *)buf; r.size = size; r.pos = HDR_SIZE; r.error = 0;
    {
        u32 tag = r_u32(&r), nlen = r_u32(&r);
        (void)r_u64(&r); /* last_write */
        if (r.error || tag != TAG_KEY || nlen != 0) return STATUS_INVALID_PARAMETER;
        return hive_load_children(&r, root, 0);
    }
}

/* ---------------- selftest ---------------- */
int reactos_hive_selftest(void)
{
    int ok = 1;
    NT10_REG_KEY *root, *k, *sub;
    static const WCHAR path[] = L"Registry\\Machine\\Software\\NT10HiveTest";
    static const WCHAR vname[] = L"Probe";
    u8 data[16];
    u8 *img = NULL;
    u64 size = 0, need = 0;
    u32 type = 0, dl = 0, st;
    u8 out[16];
    nt10_reg_init();
    root = nt10_reg_root();
    if (!root) return 1;
    k = nt10_reg_create(root, path, sizeof(path) - 2, 1, NULL);
    if (!k) { ok = 0; goto done; }
    for (int i = 0; i < 16; i++) data[i] = (u8)(0xa0 + i);
    if (nt10_reg_set_value(k, vname, sizeof(vname) - 2, 3, data, 16) != 0) ok = 0;
    sub = nt10_reg_create(k, L"Child", 10, 1, NULL);
    if (!sub) ok = 0;
    if (sub && nt10_reg_set_value(sub, L"Dword", 10, 4, &(u32){0x12345678u}, 4) != 0) ok = 0;
    if (nt10_reg_hive_save(NULL, 0, &need) != 0 || need == 0) ok = 0;
    img = (u8 *)kmalloc(need + 16);
    if (!img) { ok = 0; goto done; }
    if (nt10_reg_hive_save(img, need + 16, &size) != 0 || size != need) ok = 0;
    /* delete subtree and verify gone */
    if (nt10_reg_lookup(root, path, sizeof(path) - 2, 1) != NULL) {
        NT10_REG_KEY *victim = nt10_reg_lookup(root, path, sizeof(path) - 2, 1);
        (void)nt10_reg_delete_key(victim, 1);
    }
    if (nt10_reg_lookup(root, path, sizeof(path) - 2, 1) != NULL) ok = 0;
    /* restore from image */
    st = nt10_reg_hive_load(img, size);
    if (st != 0) ok = 0;
    k = nt10_reg_lookup(root, path, sizeof(path) - 2, 1);
    if (!k) ok = 0;
    if (k) {
        if (nt10_reg_query_value_raw(k, vname, sizeof(vname) - 2, &type, out, sizeof(out), &dl) != 0) ok = 0;
        if (type != 3 || dl != 16) ok = 0;
        for (int i = 0; i < 16; i++) if (out[i] != (u8)(0xa0 + i)) ok = 0;
        sub = nt10_reg_lookup(k, L"Child", 10, 1);
        if (!sub) ok = 0;
        if (sub) {
            u32 dw = 0;
            if (nt10_reg_query_value_raw(sub, L"Dword", 10, &type, &dw, 4, &dl) != 0 ||
                type != 4 || dw != 0x12345678u) ok = 0;
        }
    }
    /* corrupt header must be rejected */
    if (img) {
        u32 save = h_rd32(img);
        h_wr32(img, 0xdeadbeefu);
        if (nt10_reg_hive_load(img, size) == 0) ok = 0;
        h_wr32(img, save);
    }
done:
    if (img) kfree(img);
    kprintf("[reactos-port] registry hive image save/delete/restore + corruption reject : %s\n",
            ok ? "PASS" : "FAIL");
    {
        int cfail = reactos_cmlib_selftest();
        if (cfail) ok = 0;
    }
    return ok ? 0 : 1;
}
