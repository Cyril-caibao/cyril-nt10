/* reactos_vfat.c — NT10 read-only FAT12/16/32 (VFAT/LFN) parser.
 *
 * Selective port of the ReactOS VFAT filesystem logic:
 *   - BPB validation and FAT12/FAT16/FAT32 volume classification;
 *   - FAT12 (12-bit packed), FAT16 and FAT32 cluster chains;
 *   - fixed root directory (FAT12/16) and cluster-chain directories;
 *   - 8.3 short names and VFAT long file names (LFN checksum verified);
 *   - case-insensitive path lookup and file reads across cluster chains.
 *
 * The module works on an in-memory volume image and is wired into the
 * kernel selftests; it is the parser foundation for the NT10 block FS driver.
 */
#include "nt10.h"
#include "compat_abi.h"
#include "reactos_vfat.h"

#ifndef NULL
#define NULL ((void *)0)
#endif
#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER 0xC000000Du
#endif
#ifndef STATUS_NOT_FOUND
#define STATUS_NOT_FOUND 0xC0000225u
#endif

#define VFAT_ATTR_READONLY 0x01u
#define VFAT_ATTR_HIDDEN   0x02u
#define VFAT_ATTR_SYSTEM   0x04u
#define VFAT_ATTR_VOLUME   0x08u
#define VFAT_ATTR_DIR      0x10u
#define VFAT_ATTR_ARCHIVE  0x20u
#define VFAT_ATTR_LFN      0x0Fu

static u16 vf_r16(const u8 *p) { return (u16)((u16)p[0] | ((u16)p[1] << 8)); }
static u32 vf_r32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void vf_w16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void vf_w32(u8 *p, u32 v)
{
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}

static int vf_mem_eq(const u8 *a, const u8 *b, u32 n)
{
    for (u32 i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}

static int vf_is_pow2(u32 v)
{
    return v && ((v & (v - 1)) == 0);
}

static u32 vf_clus_bytes(const nt10_vfat_vol *v)
{
    return v->bps * v->spc;
}

/* Read the next cluster number. Returns 0 on success, 1 at end-of-chain,
 * 2 on bad cluster / out of range / corruption. */
static int vf_next_cluster(const nt10_vfat_vol *v, u32 cluster, u32 *next)
{
    u64 fat_bytes = (u64)v->spf * v->bps;
    const u8 *fat = v->img + v->fat_off;
    u32 val;
    if (cluster < 2 || cluster >= v->nclusters + 2) return 2;
    if (v->fat_type == 12) {
        u64 off = (u64)cluster + (cluster >> 1);
        u16 word;
        if (off + 2 > fat_bytes) return 2;
        word = vf_r16(fat + off);
        val = (cluster & 1u) ? (u32)(word >> 4) : (u32)(word & 0x0FFFu);
        if (val >= 0x0FF8u) return 1;
        if (val == 0x0FF7u) return 2;
    } else if (v->fat_type == 16) {
        u64 off = (u64)cluster * 2;
        if (off + 2 > fat_bytes) return 2;
        val = vf_r16(fat + off);
        if (val >= 0xFFF8u) return 1;
        if (val == 0xFFF7u) return 2;
    } else {
        u64 off = (u64)cluster * 4;
        if (off + 4 > fat_bytes) return 2;
        val = vf_r32(fat + off) & 0x0FFFFFFFu;
        if (val >= 0x0FFFFFF8u) return 1;
        if (val == 0x0FFFFFF7u) return 2;
    }
    if (val < 2 || val >= v->nclusters + 2) return 2;
    *next = val;
    return 0;
}

static u32 nt10_vfat_mount_internal(const void *image, u64 size, nt10_vfat_vol *v)
{
    const u8 *b = (const u8 *)image;
    u32 total_sec, spc, bps, reserved, nfats, root_entries, spf, root_dir_secs;
    u64 fat_bytes, data_sec, total_bytes;
    if (!image || !v || size < 512) return STATUS_INVALID_PARAMETER;
    memset(v, 0, sizeof(*v));
    if (b[510] != 0x55 || b[511] != 0xAA) return STATUS_INVALID_PARAMETER;
    bps = vf_r16(b + 11);
    if (bps != 512 && bps != 1024 && bps != 2048 && bps != 4096)
        return STATUS_INVALID_PARAMETER;
    spc = b[13];
    if (!vf_is_pow2(spc) || spc > 128) return STATUS_INVALID_PARAMETER;
    reserved = vf_r16(b + 14);
    nfats = b[16];
    root_entries = vf_r16(b + 17);
    total_sec = vf_r16(b + 19);
    if (total_sec == 0) total_sec = vf_r32(b + 32);
    spf = vf_r16(b + 22);
    if (reserved == 0 || nfats == 0 || nfats > 4 || total_sec == 0)
        return STATUS_INVALID_PARAMETER;
    total_bytes = (u64)total_sec * bps;
    if (total_bytes > size) return STATUS_INVALID_PARAMETER;

    v->img = b;
    v->size = size;
    v->bps = bps;
    v->spc = spc;
    v->reserved = reserved;
    v->nfats = nfats;
    v->total_sec = total_sec;

    if (spf == 0 || root_entries == 0) {
        /* FAT32 */
        u32 root_cluster = vf_r32(b + 44);
        spf = vf_r32(b + 36);
        if (spf == 0 || root_cluster < 2) return STATUS_INVALID_PARAMETER;
        v->fat_type = 32;
        v->spf = spf;
        v->root_entries = 0;
        v->root_bytes = 0;
        v->root_cluster = root_cluster;
        v->fat_off = (u64)reserved * bps;
        fat_bytes = (u64)spf * bps;
        if (v->fat_off + (u64)nfats * fat_bytes > size) return STATUS_INVALID_PARAMETER;
        data_sec = (u64)total_sec - ((u64)reserved + (u64)nfats * spf);
        v->nclusters = (u32)(data_sec / spc);
        if (v->nclusters == 0) return STATUS_INVALID_PARAMETER;
        if ((u64)(v->nclusters + 2) * 4 > fat_bytes) return STATUS_INVALID_PARAMETER;
        v->root_off = 0;
        v->data_off = ((u64)reserved + (u64)nfats * spf) * bps;
        if (root_cluster >= v->nclusters + 2) return STATUS_INVALID_PARAMETER;
    } else {
        /* FAT12 or FAT16 with fixed root directory */
        if ((root_entries * 32u) % bps != 0 && root_entries > 0) {
            /* non-integer root directory is allowed only if it fits; compute ceil */
        }
        root_dir_secs = (root_entries * 32u + bps - 1) / bps;
        v->spf = spf;
        v->root_entries = root_entries;
        v->root_bytes = root_dir_secs * bps;
        v->root_cluster = 0;
        v->fat_off = (u64)reserved * bps;
        fat_bytes = (u64)spf * bps;
        if (v->fat_off + (u64)nfats * fat_bytes > size) return STATUS_INVALID_PARAMETER;
        v->root_off = ((u64)reserved + (u64)nfats * spf) * bps;
        if (v->root_off + v->root_bytes > size) return STATUS_INVALID_PARAMETER;
        v->data_off = v->root_off + v->root_bytes;
        data_sec = (u64)total_sec - ((u64)reserved + (u64)nfats * spf + root_dir_secs);
        v->nclusters = (u32)(data_sec / spc);
        if (v->nclusters == 0) return STATUS_INVALID_PARAMETER;
        if (v->nclusters < 4085u) {
            v->fat_type = 12;
            if ((u64)(v->nclusters + 2) * 3 / 2 + 2 > fat_bytes)
                return STATUS_INVALID_PARAMETER;
        } else if (v->nclusters < 65525u) {
            v->fat_type = 16;
            if ((u64)(v->nclusters + 2) * 2 > fat_bytes)
                return STATUS_INVALID_PARAMETER;
        } else {
            return STATUS_INVALID_PARAMETER;
        }
    }
    if (v->data_off + (u64)v->nclusters * v->spc * bps > size)
        return STATUS_INVALID_PARAMETER;
    return 0;
}

u32 nt10_vfat_mount(const void *image, u64 size, nt10_vfat_vol *vol)
{
    return nt10_vfat_mount_internal(image, size, vol);
}

/* ---------------- directory / LFN handling ---------------- */

typedef struct vfat_lfn_state {
    WCHAR name[260];
    u32 checksum;
    u32 count;      /* sequence count from the entry with 0x40 bit */
    u32 seen_mask;
    u8 active;
} vfat_lfn_state;

static u8 vfat_sfn_checksum(const u8 *sfn11)
{
    u32 sum = 0;
    for (u32 i = 0; i < 11; i++)
        sum = (((sum & 1u) ? 0x80u : 0u) + (sum >> 1) + sfn11[i]) & 0xFFu;
    return (u8)sum;
}

static void vfat_lfn_reset(vfat_lfn_state *st)
{
    st->active = 0;
    st->count = 0;
    st->checksum = 0;
    st->seen_mask = 0;
}

static WCHAR vfat_lfn_char(const u8 *e, u32 idx)
{
    /* 13 UTF-16 characters: 5 at offset 1, 6 at offset 14, 2 at offset 28 */
    if (idx < 5) return vf_r16(e + 1 + idx * 2);
    if (idx < 11) return vf_r16(e + 14 + (idx - 5) * 2);
    return vf_r16(e + 28 + (idx - 11) * 2);
}

static void vfat_lfn_entry(vfat_lfn_state *st, const u8 *e)
{
    u32 seq = e[0] & 0x1Fu;
    if (seq == 0 || seq > 20) { vfat_lfn_reset(st); return; }
    if (e[0] & 0x40u) {
        for (u32 i = 0; i < 260; i++) st->name[i] = 0;
        st->active = 1;
        st->count = seq;
        st->checksum = e[13];
        st->seen_mask = 0;
    } else if (!st->active || st->checksum != e[13] || seq > st->count) {
        vfat_lfn_reset(st);
        return;
    }
    for (u32 i = 0; i < 13; i++) {
        u32 pos = (seq - 1) * 13 + i;
        if (pos < 260) st->name[pos] = vfat_lfn_char(e, i);
    }
    st->seen_mask |= (1u << (seq - 1));
}

static char vf_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int vfat_ci_eq_wchar(const char *ascii, const WCHAR *w, u32 wlen)
{
    u32 n = 0;
    if (!ascii) return 0;
    while (ascii[n]) n++;
    if (n != wlen) return 0;
    for (u32 i = 0; i < n; i++) {
        WCHAR c = w[i];
        if (c >= 'A' && c <= 'Z') c = (WCHAR)(c + 32);
        if ((u32)(u8)vf_lower(ascii[i]) != (u32)c) return 0;
    }
    return 1;
}

static int vfat_ascii_ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (vf_lower(*a) != vf_lower(*b)) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

/* Build a short name "BASE.EXT" from an 8.3 directory entry. */
static void vfat_short_name(const u8 *e, char *out, u32 cap)
{
    u32 n = 0;
    u32 base_len = 8, ext_len = 3;
    while (base_len > 0 && e[base_len - 1] == ' ') base_len--;
    while (ext_len > 0 && e[8 + ext_len - 1] == ' ') ext_len--;
    for (u32 i = 0; i < base_len && n + 1 < cap; i++) {
        u8 c = e[i];
        if (i == 0 && c == 0x05) c = 0xE5;
        out[n++] = (char)c;
    }
    if (ext_len) {
        if (n + 1 < cap) out[n++] = '.';
        for (u32 i = 0; i < ext_len && n + 1 < cap; i++)
            out[n++] = (char)e[8 + i];
    }
    out[n] = 0;
}

/* Process one 32-byte directory entry.
 * Returns 1 if the component matched (fills out), 0 otherwise, -1 on end marker. */
static int vfat_process_entry(vfat_lfn_state *st, const u8 *e,
                              const nt10_vfat_vol *v, const char *component,
                              nt10_vfat_entry *out, int *found)
{
    u8 attr;
    if (e[0] == 0x00) return -1;
    if (e[0] == 0xE5) { vfat_lfn_reset(st); return 0; }
    attr = e[11];
    if (attr == VFAT_ATTR_LFN) { vfat_lfn_entry(st, e); return 0; }
    if (attr & VFAT_ATTR_VOLUME) { vfat_lfn_reset(st); return 0; }

    {
        u32 name_len = 0;
        int use_lfn = 0;
        if (st->active && st->count > 0 && st->count <= 20 &&
            st->checksum == vfat_sfn_checksum(e)) {
            u32 want_mask = (st->count == 20) ? 0xFFFFFu : ((1u << st->count) - 1u);
            if (st->seen_mask == want_mask) {
                use_lfn = 1;
                while (name_len < 260 && st->name[name_len]) name_len++;
                if (name_len == 0 || name_len > 255) use_lfn = 0;
            }
        }
        if (use_lfn) {
            if (vfat_ci_eq_wchar(component, st->name, name_len)) {
                out->first_cluster = vf_r16(e + 26);
                if (v->fat_type == 32)
                    out->first_cluster |= ((u32)vf_r16(e + 20) << 16);
                out->size = vf_r32(e + 28);
                out->is_dir = (attr & VFAT_ATTR_DIR) ? 1 : 0;
                *found = 1;
                vfat_lfn_reset(st);
                return 1;
            }
        } else {
            char sfn[16];
            vfat_short_name(e, sfn, sizeof(sfn));
            if (vfat_ascii_ci_eq(component, sfn)) {
                out->first_cluster = vf_r16(e + 26);
                if (v->fat_type == 32)
                    out->first_cluster |= ((u32)vf_r16(e + 20) << 16);
                out->size = vf_r32(e + 28);
                out->is_dir = (attr & VFAT_ATTR_DIR) ? 1 : 0;
                *found = 1;
                vfat_lfn_reset(st);
                return 1;
            }
        }
    }
    vfat_lfn_reset(st);
    return 0;
}

static u32 vfat_scan_block(vfat_lfn_state *st, const u8 *buf, u32 bytes,
                           const nt10_vfat_vol *v, const char *component,
                           nt10_vfat_entry *out, int *found, int *stopped)
{
    *stopped = 0;
    for (u32 off = 0; off + 32 <= bytes; off += 32) {
        int r = vfat_process_entry(st, buf + off, v, component, out, found);
        if (r < 0) { *stopped = 1; return 0; }
        if (r > 0) return 0;
    }
    return 0;
}

static u32 vfat_find_in_dir(const nt10_vfat_vol *v, u32 dir_cluster, int fixed_root,
                            const char *component, nt10_vfat_entry *out, int *found)
{
    vfat_lfn_state st;
    u32 guard = 0;
    *found = 0;
    vfat_lfn_reset(&st);
    memset(&st.name[0], 0, sizeof(st.name));
    if (fixed_root) {
        int stopped = 0;
        if (!v->root_bytes || v->root_off + v->root_bytes > v->size)
            return STATUS_INVALID_PARAMETER;
        return vfat_scan_block(&st, v->img + v->root_off, v->root_bytes,
                               v, component, out, found, &stopped);
    }
    {
        u32 cluster = dir_cluster;
        u32 clus_bytes = vf_clus_bytes(v);
        if (cluster < 2 || cluster >= v->nclusters + 2)
            return STATUS_INVALID_PARAMETER;
        while (guard++ <= v->nclusters) {
            u64 off = v->data_off + (u64)(cluster - 2) * clus_bytes;
            int stopped = 0, r;
            u32 next = 0;
            if (off + clus_bytes > v->size) return STATUS_INVALID_PARAMETER;
            r = vfat_scan_block(&st, v->img + off, clus_bytes, v,
                                component, out, found, &stopped);
            if (r) return r;
            if (*found || stopped) return 0;
            r = vf_next_cluster(v, cluster, &next);
            if (r == 1) return 0;
            if (r != 0) return STATUS_INVALID_PARAMETER;
            cluster = next;
        }
    }
    return STATUS_INVALID_PARAMETER;
}

u32 nt10_vfat_open(const nt10_vfat_vol *v, const char *path, nt10_vfat_entry *out)
{
    u32 cur_cluster;
    int cur_fixed;
    if (!v || !path || !out) return STATUS_INVALID_PARAMETER;
    while (*path == '/' || *path == '\\') path++;
    out->is_dir = 1;
    out->size = 0;
    out->first_cluster = (v->fat_type == 32) ? v->root_cluster : 0;
    if (!*path) return 0;
    cur_cluster = out->first_cluster;
    cur_fixed = (v->fat_type == 32) ? 0 : 1;
    while (*path) {
        char comp[256];
        u32 n = 0, st;
        nt10_vfat_entry e;
        int found = 0;
        while (*path && *path != '/' && *path != '\\') {
            if (n >= 255) return STATUS_INVALID_PARAMETER;
            comp[n++] = *path++;
        }
        comp[n] = 0;
        while (*path == '/' || *path == '\\') path++;
        if (n == 0) continue;
        st = vfat_find_in_dir(v, cur_cluster, cur_fixed, comp, &e, &found);
        if (st) return st;
        if (!found) return STATUS_NOT_FOUND;
        if (*path) {
            if (!e.is_dir) return STATUS_NOT_FOUND;
            cur_cluster = e.first_cluster;
            cur_fixed = 0;
        } else {
            *out = e;
            return 0;
        }
    }
    return 0;
}

u32 nt10_vfat_read(const nt10_vfat_vol *v, const nt10_vfat_entry *entry,
                   u64 offset, void *buf, u32 len, u32 *out_len)
{
    u32 clus_bytes, cluster, done = 0, guard = 0;
    u64 skip;
    if (!v || !entry || !buf || !out_len) return STATUS_INVALID_PARAMETER;
    *out_len = 0;
    if (entry->is_dir) return STATUS_INVALID_PARAMETER;
    if (offset >= entry->size) return 0;
    if ((u64)len > (u64)entry->size - offset)
        len = (u32)((u64)entry->size - offset);
    if (len == 0) return 0;
    if (entry->first_cluster < 2) return STATUS_INVALID_PARAMETER;
    clus_bytes = vf_clus_bytes(v);
    cluster = entry->first_cluster;
    skip = offset;
    while (skip >= clus_bytes) {
        u32 next = 0;
        int r = vf_next_cluster(v, cluster, &next);
        if (r != 0) return STATUS_INVALID_PARAMETER;
        cluster = next;
        skip -= clus_bytes;
        if (++guard > v->nclusters) return STATUS_INVALID_PARAMETER;
    }
    while (done < len) {
        u64 coff = v->data_off + (u64)(cluster - 2) * clus_bytes + skip;
        u32 chunk = clus_bytes - (u32)skip;
        if (chunk > len - done) chunk = len - done;
        if (cluster < 2 || cluster >= v->nclusters + 2 ||
            coff + chunk > v->size)
            return STATUS_INVALID_PARAMETER;
        memcpy((u8 *)buf + done, v->img + coff, chunk);
        done += chunk;
        skip = 0;
        if (done < len) {
            u32 next = 0;
            int r = vf_next_cluster(v, cluster, &next);
            if (r != 0) return STATUS_INVALID_PARAMETER;
            cluster = next;
            if (++guard > v->nclusters) return STATUS_INVALID_PARAMETER;
        }
    }
    *out_len = done;
    return 0;
}

/* ---------------- directory enumeration (Round 37) ---------------- */

typedef struct vfat_enum_ctx {
    const nt10_vfat_vol *v;
    u32 want;
    u32 seen;
    nt10_vfat_dirent *out;
} vfat_enum_ctx;

static int vfat_enum_process(vfat_lfn_state *st, const u8 *e, vfat_enum_ctx *ctx)
{
    u8 attr;
    char nm[256];
    u32 n = 0, name_len = 0;
    int use_lfn = 0;

    if (e[0] == 0x00) return -1;
    if (e[0] == 0xE5) { vfat_lfn_reset(st); return 0; }
    attr = e[11];
    if (attr == VFAT_ATTR_LFN) { vfat_lfn_entry(st, e); return 0; }
    if (attr & VFAT_ATTR_VOLUME) { vfat_lfn_reset(st); return 0; }

    if (st->active && st->count > 0 && st->count <= 20 &&
        st->checksum == vfat_sfn_checksum(e)) {
        u32 want_mask = (st->count == 20) ? 0xFFFFFu : ((1u << st->count) - 1u);
        if (st->seen_mask == want_mask) {
            use_lfn = 1;
            while (name_len < 260 && st->name[name_len]) name_len++;
            if (name_len == 0 || name_len > 255) use_lfn = 0;
        }
    }
    if (use_lfn) {
        for (u32 i = 0; i < name_len && n < 255; i++) {
            WCHAR c = st->name[i];
            nm[n++] = (c >= 32 && c < 127) ? (char)c : '?';
        }
    } else {
        char sfn[16];
        vfat_short_name(e, sfn, sizeof(sfn));
        while (sfn[n] && n < 255) { nm[n] = sfn[n]; n++; }
    }
    vfat_lfn_reset(st);
    if (n == 0) return 0;
    if ((n == 1 && nm[0] == '.') ||
        (n == 2 && nm[0] == '.' && nm[1] == '.')) return 0;

    if (ctx->seen == ctx->want) {
        memset(ctx->out, 0, sizeof(*ctx->out));
        for (u32 i = 0; i < n; i++) ctx->out->name[i] = nm[i];
        ctx->out->name[n] = 0;
        ctx->out->name_len = n;
        ctx->out->first_cluster = vf_r16(e + 26);
        if (ctx->v->fat_type == 32)
            ctx->out->first_cluster |= ((u32)vf_r16(e + 20) << 16);
        ctx->out->size = vf_r32(e + 28);
        ctx->out->attrs = attr;
        ctx->out->is_dir = (attr & VFAT_ATTR_DIR) ? 1 : 0;
        return 1;
    }
    ctx->seen++;
    return 0;
}

static int vfat_enum_scan(vfat_lfn_state *st, const u8 *buf, u32 bytes,
                          vfat_enum_ctx *ctx, int *stopped)
{
    *stopped = 0;
    for (u32 off = 0; off + 32 <= bytes; off += 32) {
        int r = vfat_enum_process(st, buf + off, ctx);
        if (r < 0) { *stopped = 1; return 0; }
        if (r > 0) return 1;
    }
    return 0;
}

/* Returns 1 found, 0 end-of-directory, -1 malformed chain. */
static int vfat_enum_chain(const nt10_vfat_vol *v, u32 cluster,
                           vfat_lfn_state *st, vfat_enum_ctx *ctx)
{
    u32 guard = 0;
    u32 clus_bytes = vf_clus_bytes(v);
    if (cluster < 2 || cluster >= v->nclusters + 2) return -1;
    while (guard++ <= v->nclusters) {
        u64 off = v->data_off + (u64)(cluster - 2) * clus_bytes;
        int stopped = 0;
        if (off + clus_bytes > v->size) return -1;
        if (vfat_enum_scan(st, v->img + off, clus_bytes, ctx, &stopped)) return 1;
        if (stopped) return 0;
        {
            u32 nxt = 0;
            int r = vf_next_cluster(v, cluster, &nxt);
            if (r == 1) return 0;
            if (r != 0) return -1;
            cluster = nxt;
        }
    }
    return -1;
}

u32 nt10_vfat_enum_dir(const nt10_vfat_vol *v, const char *path, u32 index,
                       nt10_vfat_dirent *out)
{
    nt10_vfat_entry rootent;
    vfat_lfn_state st;
    vfat_enum_ctx ctx;
    const char *q;
    int is_root = 1, found = 0;
    u32 ostatus;

    if (!v || !path || !out) return STATUS_INVALID_PARAMETER;
    ostatus = nt10_vfat_open(v, path, &rootent);
    if (ostatus != 0) return ostatus;
    if (!rootent.is_dir) return STATUS_INVALID_PARAMETER;
    for (q = path; *q; q++) {
        if (*q != '/' && *q != '\\') { is_root = 0; break; }
    }

    memset(&st, 0, sizeof(st));
    vfat_lfn_reset(&st);
    ctx.v = v; ctx.want = index; ctx.seen = 0; ctx.out = out;
    if (is_root && v->fat_type != 32) {
        int stopped = 0;
        if (!v->root_bytes || v->root_off + v->root_bytes > v->size)
            return STATUS_INVALID_PARAMETER;
        found = vfat_enum_scan(&st, v->img + v->root_off, v->root_bytes,
                               &ctx, &stopped);
    } else {
        u32 cluster = is_root ? v->root_cluster : rootent.first_cluster;
        int r = vfat_enum_chain(v, cluster, &st, &ctx);
        if (r < 0) return STATUS_INVALID_PARAMETER;
        found = r;
    }
    return found ? 0 : NT10_VFAT_NO_MORE_FILES;
}

/* ---------------- kernel selftest (synthetic FAT12 image) ---------------- */

struct vfat_st_img {
    u8 *buf;
    u32 sectors;
};

static void vfat_st_set_fat12(u8 *fat, u32 cluster, u32 val)
{
    u32 off = cluster + (cluster >> 1);
    u16 word = vf_r16(fat + off);
    if (cluster & 1u) word = (u16)((word & 0x000Fu) | ((val & 0xFFFu) << 4));
    else word = (u16)((word & 0xF000u) | (val & 0xFFFu));
    vf_w16(fat + off, word);
}

static void vfat_st_short_entry(u8 *e, const char *base8, const char *ext3,
                                u8 attr, u32 cluster, u32 size)
{
    memset(e, 0, 32);
    memset(e, ' ', 11);
    for (u32 i = 0; i < 8 && base8[i]; i++) e[i] = (u8)base8[i];
    for (u32 i = 0; i < 3 && ext3[i]; i++) e[8 + i] = (u8)ext3[i];
    e[11] = attr;
    vf_w16(e + 26, (u16)cluster);
    vf_w32(e + 28, size);
}

static void vfat_st_lfn_entry(u8 *e, u8 seq, u8 last, u8 checksum,
                              const char *name, u32 name_len)
{
    memset(e, 0, 32);
    e[0] = (u8)(seq | (last ? 0x40u : 0u));
    e[11] = VFAT_ATTR_LFN;
    e[13] = checksum;
    for (u32 i = 0; i < 13; i++) {
        u32 pos = (u32)(seq - 1) * 13 + i;
        u16 ch = (pos < name_len) ? (u16)(u8)name[pos] : (pos == name_len ? 0u : 0xFFFFu);
        if (i < 5) vf_w16(e + 1 + i * 2, ch);
        else if (i < 11) vf_w16(e + 14 + (i - 5) * 2, ch);
        else vf_w16(e + 28 + (i - 11) * 2, ch);
    }
}


/* Additional synthetic FAT32 check in kernel (small volume: FAT32 root cluster,
 * 32-bit FAT entries, high cluster word). Uses 24 KiB heap. */
static int vfat_st_fat32(void)
{
    const u32 bps = 512, total_sec = 48, img_size = bps * total_sec;
    u8 *img = (u8 *)kmalloc(img_size);
    nt10_vfat_vol vol;
    nt10_vfat_entry e;
    u32 st, got = 0;
    int ok = 1;
    u8 out[16];
    if (!img) return 1;
    memset(img, 0, img_size);
    img[0] = 0xEB; img[1] = 0x58; img[2] = 0x90;
    memcpy(img + 3, "NT10FAT ", 8);
    vf_w16(img + 11, (u16)bps);
    img[13] = 1;              /* sectors per cluster */
    vf_w16(img + 14, 1);      /* reserved sectors */
    img[16] = 1;              /* one FAT */
    vf_w16(img + 17, 0);      /* root entries = 0 -> FAT32 */
    vf_w16(img + 19, 0);
    img[21] = 0xF8;
    vf_w16(img + 22, 0);      /* spf16 = 0 */
    vf_w16(img + 24, 32);
    vf_w16(img + 26, 64);
    vf_w32(img + 32, total_sec);
    vf_w32(img + 36, 1);      /* sectors per FAT (32-bit) */
    vf_w32(img + 44, 2);      /* root cluster */
    img[510] = 0x55; img[511] = 0xAA;
    {
        u8 *fat = img + bps;
        vf_w32(fat + 0, 0x0FFFFFF8u);
        vf_w32(fat + 4, 0x0FFFFFFFu);
        vf_w32(fat + 8, 0x0FFFFFFFu);  /* root cluster 2 */
        vf_w32(fat + 12, 0x0FFFFFFFu); /* FILE.TXT cluster 3 */
    }
    /* root dir = cluster 2 at sector 2 */
    vfat_st_short_entry(img + 2 * bps, "FILE", "TXT", VFAT_ATTR_ARCHIVE, 3, 5);
    /* cluster 3 at sector 3 */
    memcpy(img + 3 * bps, "F32OK", 5);
    st = nt10_vfat_mount(img, img_size, &vol);
    if (st != 0 || vol.fat_type != 32 || vol.nclusters != 46 || vol.root_cluster != 2) ok = 0;
    if (ok) {
        st = nt10_vfat_open(&vol, "/file.txt", &e);
        if (st != 0 || e.is_dir || e.size != 5 || e.first_cluster != 3) ok = 0;
    }
    if (ok) {
        st = nt10_vfat_read(&vol, &e, 0, out, sizeof(out), &got);
        if (st != 0 || got != 5 || !vf_mem_eq(out, (const u8 *)"F32OK", 5)) ok = 0;
    }
    if (ok) {
        nt10_vfat_dirent de;
        st = nt10_vfat_enum_dir(&vol, "", 0, &de);
        if (st != 0 || !vfat_ascii_ci_eq(de.name, "FILE.TXT") ||
            de.size != 5 || de.is_dir) ok = 0;
        st = nt10_vfat_enum_dir(&vol, "", 1, &de);
        if (st != NT10_VFAT_NO_MORE_FILES) ok = 0;
    }
    kfree(img);
    return ok ? 0 : 1;
}

int reactos_vfat_selftest(void)
{
    const u32 bps = 512, total_sec = 32;
    const u32 img_size = bps * total_sec;
    u8 *img = (u8 *)kmalloc(img_size);
    nt10_vfat_vol vol;
    nt10_vfat_entry e;
    u32 st;
    int ok = 1;
    u8 pattern[600];
    if (!img) return 1;
    memset(img, 0, img_size);

    /* boot sector / BPB: FAT12, 512B sectors, 1 sector/cluster, 1 FAT */
    img[0] = 0xEB; img[1] = 0x3C; img[2] = 0x90;
    memcpy(img + 3, "NT10FAT ", 8);
    vf_w16(img + 11, (u16)bps);
    img[13] = 1;                 /* sectors per cluster */
    vf_w16(img + 14, 1);         /* reserved sectors */
    img[16] = 1;                 /* number of FATs */
    vf_w16(img + 17, 16);        /* root entries */
    vf_w16(img + 19, (u16)total_sec);
    img[21] = 0xF8;              /* media descriptor */
    vf_w16(img + 22, 1);         /* sectors per FAT */
    vf_w16(img + 24, 32);        /* sectors/track */
    vf_w16(img + 26, 64);        /* heads */
    img[36] = 0x80;
    img[38] = 0x29;
    memcpy(img + 43, "NT10VOL    ", 11);
    memcpy(img + 54, "FAT12   ", 8);
    img[510] = 0x55; img[511] = 0xAA;

    /* FAT starts at sector 1 */
    {
        u8 *fat = img + bps;
        vfat_st_set_fat12(fat, 0, 0xFF8);
        vfat_st_set_fat12(fat, 1, 0xFFF);
        vfat_st_set_fat12(fat, 2, 0xFFF); /* SUBDIR */
        vfat_st_set_fat12(fat, 3, 4);     /* HELLO.TXT cluster 3 -> 4 */
        vfat_st_set_fat12(fat, 4, 0xFFF);
        vfat_st_set_fat12(fat, 5, 0xFFF); /* long name file */
        vfat_st_set_fat12(fat, 6, 0xFFF); /* SUBDIR/IN.TXT */
    }
    /* root directory at sector 2 (reserved 1 + FAT 1), data starts sector 3 */
    {
        u8 *root = img + 2 * bps;
        u32 eo = 0;
        /* volume label entry (must be skipped) */
        vfat_st_short_entry(root + eo, "NT10VOL", "", VFAT_ATTR_VOLUME, 0, 0); eo += 32;
        /* HELLO.TXT */
        vfat_st_short_entry(root + eo, "HELLO", "TXT", VFAT_ATTR_ARCHIVE, 3, 600); eo += 32;
        /* LFN "Long File Name.txt" -> short LONGFI~1.TXT, cluster 5, size 9 */
        {
            static const char longname[] = "Long File Name.txt";
            u8 sfn[32];
            u8 checksum;
            vfat_st_short_entry(sfn, "LONGFI~1", "TXT", VFAT_ATTR_ARCHIVE, 5, 9);
            checksum = vfat_sfn_checksum(sfn);
            vfat_st_lfn_entry(root + eo, 2, 1, checksum, longname, 19); eo += 32;
            vfat_st_lfn_entry(root + eo, 1, 0, checksum, longname, 19); eo += 32;
            memcpy(root + eo, sfn, 32); eo += 32;
        }
        /* SUBDIR */
        vfat_st_short_entry(root + eo, "SUBDIR", "", VFAT_ATTR_DIR, 2, 0); eo += 32;
    }
    /* cluster 2 (abs sector 3): SUBDIR directory */
    {
        u8 *dir = img + 3 * bps;
        vfat_st_short_entry(dir + 0, ".", "", VFAT_ATTR_DIR, 2, 0);
        vfat_st_short_entry(dir + 32, "..", "", VFAT_ATTR_DIR, 0, 0);
        vfat_st_short_entry(dir + 64, "IN", "TXT", VFAT_ATTR_ARCHIVE, 6, 5);
    }
    /* cluster 3/4 (abs sectors 4/5): HELLO.TXT 600 bytes */
    for (u32 i = 0; i < sizeof(pattern); i++)
        pattern[i] = (u8)('A' + (i % 26));
    memcpy(img + 4 * bps, pattern, 512);
    memcpy(img + 5 * bps, pattern + 512, 88);
    /* cluster 5 (abs sector 6): LFN file 9 bytes */
    memcpy(img + 6 * bps, "LFN-OK!!!", 9);
    /* cluster 6 (abs sector 7): SUBDIR/IN.TXT 5 bytes */
    memcpy(img + 7 * bps, "IN12!", 5);

    st = nt10_vfat_mount(img, img_size, &vol);
    if (st != 0 || vol.fat_type != 12 || vol.nclusters != 29) ok = 0;

    if (ok) {
        st = nt10_vfat_open(&vol, "/hello.txt", &e);
        if (st != 0 || e.is_dir || e.size != 600 || e.first_cluster != 3) ok = 0;
    }
    if (ok) {
        u8 out[600];
        u32 got = 0;
        st = nt10_vfat_read(&vol, &e, 0, out, 600, &got);
        if (st != 0 || got != 600) ok = 0;
        else for (u32 i = 0; i < 600; i++) if (out[i] != pattern[i]) { ok = 0; break; }
        if (ok) {
            st = nt10_vfat_read(&vol, &e, 500, out, 200, &got);
            if (st != 0 || got != 100 || out[0] != pattern[500]) ok = 0;
        }
    }
    if (ok) {
        u8 out[16];
        u32 got = 0;
        st = nt10_vfat_open(&vol, "\\Long File Name.txt", &e);
        if (st != 0 || e.size != 9) ok = 0;
        else {
            if (nt10_vfat_read(&vol, &e, 0, out, sizeof(out), &got) != 0 ||
                got != 9 || vf_mem_eq(out, (const u8 *)"LFN-OK!!!", 9) == 0) ok = 0;
        }
    }
    if (ok) {
        u8 out[16];
        u32 got = 0;
        st = nt10_vfat_open(&vol, "/subdir/in.txt", &e);
        if (st != 0 || e.size != 5) ok = 0;
        else if (nt10_vfat_read(&vol, &e, 0, out, sizeof(out), &got) != 0 ||
                 got != 5 || vf_mem_eq(out, (const u8 *)"IN12!", 5) == 0) ok = 0;
    }
    if (ok) {
        nt10_vfat_entry miss;
        if (nt10_vfat_open(&vol, "/NOPE.TXT", &miss) == 0) ok = 0;
    }
    if (ok) {
        nt10_vfat_dirent de;
        st = nt10_vfat_enum_dir(&vol, "", 0, &de);
        if (st != 0 || !vfat_ascii_ci_eq(de.name, "HELLO.TXT") ||
            de.size != 600 || de.is_dir || de.attrs != VFAT_ATTR_ARCHIVE) ok = 0;
        st = nt10_vfat_enum_dir(&vol, "", 1, &de);
        if (st != 0 || !vfat_ascii_ci_eq(de.name, "Long File Name.txt") ||
            de.size != 9 || de.is_dir) ok = 0;
        st = nt10_vfat_enum_dir(&vol, "", 2, &de);
        if (st != 0 || !vfat_ascii_ci_eq(de.name, "SUBDIR") ||
            !de.is_dir || !(de.attrs & VFAT_ATTR_DIR)) ok = 0;
        st = nt10_vfat_enum_dir(&vol, "", 3, &de);
        if (st != NT10_VFAT_NO_MORE_FILES) ok = 0;
        st = nt10_vfat_enum_dir(&vol, "/subdir", 0, &de);
        if (st != 0 || !vfat_ascii_ci_eq(de.name, "IN.TXT") ||
            de.size != 5 || de.is_dir) ok = 0;
        st = nt10_vfat_enum_dir(&vol, "/subdir", 1, &de);
        if (st != NT10_VFAT_NO_MORE_FILES) ok = 0;
    }
    if (vfat_st_fat32() != 0) ok = 0;
    /* corrupt BPB/signature must be rejected */
    {
        nt10_vfat_vol bad;
        u8 tmp[8];
        memcpy(tmp, img, 8);
        img[13] = 0; /* invalid sectors per cluster */
        if (nt10_vfat_mount(img, img_size, &bad) == 0) ok = 0;
        img[13] = 1;
        img[510] = 0;
        if (nt10_vfat_mount(img, img_size, &bad) == 0) ok = 0;
        memcpy(img, tmp, 8);
        img[510] = 0x55; img[511] = 0xAA;
    }
    kfree(img);
    kprintf("[reactos-port] VFAT/FAT12/16/32 parser (BPB validation, FAT12/16/32 chains, fixed+cluster dirs, LFN checksum, case-insensitive path open, multi-cluster read, directory enumeration incl. LFN/subdir/root, corruption reject) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
