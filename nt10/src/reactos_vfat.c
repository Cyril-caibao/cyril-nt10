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
#undef STATUS_NOT_FOUND
#define STATUS_NOT_FOUND 0xC0000034u
#ifndef STATUS_OBJECT_NAME_COLLISION
#define STATUS_OBJECT_NAME_COLLISION 0xC0000035u
#endif
#ifndef STATUS_DISK_FULL
#define STATUS_DISK_FULL 0xC000007Fu
#endif
#ifndef STATUS_DIRECTORY_NOT_EMPTY
#define STATUS_DIRECTORY_NOT_EMPTY 0xC0000101u
#endif
#ifndef STATUS_FILE_IS_A_DIRECTORY
#define STATUS_FILE_IS_A_DIRECTORY 0xC00000BAu
#endif
#ifndef STATUS_NOT_A_DIRECTORY
#define STATUS_NOT_A_DIRECTORY 0xC0000103u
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

/* ---- Round 39: FAT DOS date/time <-> NT FILETIME (100ns since 1601) ---- */
extern u64 KeQuerySystemTime(u64 *out);

static u64 vf_days_from_civil(u32 y, u32 m, u32 d)
{
    u64 era, yoe, doy, doe;
    if (m <= 2) y -= 1;
    era = y / 400u;
    yoe = y - era * 400u;
    doy = (153u * (m + (m > 2 ? (u32)-3 : 9u)) + 2u) / 5u + d - 1u;
    doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097u + doe - 719468u;
}

static void vf_civil_from_days(u64 z, u32 *y, u32 *m, u32 *d)
{
    u64 era;
    u32 doe, yoe, doy, mp;
    z += 719468u;
    era = z / 146097u;
    doe = (u32)(z - era * 146097u);
    yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    mp = (5u * doy + 2u) / 153u;
    *d = doy - (153u * mp + 2u) / 5u + 1u;
    *m = mp + (mp < 10u ? 3u : (u32)-9);
    *y = (u32)(era * 400u + yoe + (*m <= 2u ? 1u : 0u));
}

u64 nt10_vfat_dos_to_filetime(u16 date, u16 time)
{
    u32 y, m, d, hh, mm, ss;
    u64 days, secs;
    if (date < 0x21u) return 0;
    y = 1980u + ((date >> 9) & 0x7Fu);
    m = (date >> 5) & 0x0Fu;
    d = date & 0x1Fu;
    hh = (time >> 11) & 0x1Fu;
    mm = (time >> 5) & 0x3Fu;
    ss = (time & 0x1Fu) * 2u;
    if (m < 1 || m > 12 || d < 1 || d > 31 || hh > 23 || mm > 59 || ss > 59) return 0;
    days = vf_days_from_civil(y, m, d);
    secs = days * 86400ULL + (u64)hh * 3600ULL + (u64)mm * 60ULL + ss;
    return (secs + 11644473600ULL) * 10000000ULL;
}

void nt10_vfat_filetime_to_dos(u64 ft, u16 *date, u16 *time)
{
    u64 secs, days;
    u32 y = 1980, m = 1, d = 1, hh, mm, ss, rem;
    if (date) *date = 0;
    if (time) *time = 0;
    if (!ft) return;
    secs = ft / 10000000ULL;
    if (secs < 11644473600ULL) secs = 11644473600ULL;
    secs -= 11644473600ULL;
    days = secs / 86400ULL;
    rem = (u32)(secs % 86400ULL);
    vf_civil_from_days(days, &y, &m, &d);
    if (y < 1980) { y = 1980; m = 1; d = 1; }
    if (y > 2107) { y = 2107; m = 12; d = 31; }
    hh = rem / 3600u; mm = (rem % 3600u) / 60u; ss = rem % 60u;
    if (date) *date = (u16)(((y - 1980u) << 9) | (m << 5) | d);
    if (time) *time = (u16)((hh << 11) | (mm << 5) | (ss / 2u));
}

u64 nt10_vfat_now_filetime(void)
{
    u64 ft = 0;
    (void)KeQuerySystemTime(&ft);
    if (!ft) ft = 133500000000000000ULL;
    return ft;
}

static void vf_entry_times(const u8 *e, u64 *ct, u64 *at, u64 *wt)
{
    if (ct) *ct = nt10_vfat_dos_to_filetime(vf_r16(e + 16), vf_r16(e + 14));
    if (at) *at = nt10_vfat_dos_to_filetime(vf_r16(e + 18), 0);
    if (wt) *wt = nt10_vfat_dos_to_filetime(vf_r16(e + 24), vf_r16(e + 22));
}

static void vf_write_times(u8 *e, u64 ct, u64 at, u64 wt)
{
    u16 d, t;
    nt10_vfat_filetime_to_dos(ct, &d, &t);
    vf_w16(e + 16, d); vf_w16(e + 14, t);
    nt10_vfat_filetime_to_dos(at, &d, &t);
    vf_w16(e + 18, d);
    nt10_vfat_filetime_to_dos(wt, &d, &t);
    vf_w16(e + 24, d); vf_w16(e + 22, t);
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

    v->img = (u8 *)b;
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
    u32 nslots;
    u64 slot_offs[20]; /* absolute offsets of LFN entries in directory order */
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
    st->nslots = 0;
}

static WCHAR vfat_lfn_char(const u8 *e, u32 idx)
{
    /* 13 UTF-16 characters: 5 at offset 1, 6 at offset 14, 2 at offset 28 */
    if (idx < 5) return vf_r16(e + 1 + idx * 2);
    if (idx < 11) return vf_r16(e + 14 + (idx - 5) * 2);
    return vf_r16(e + 28 + (idx - 11) * 2);
}

static void vfat_lfn_entry(vfat_lfn_state *st, const u8 *e, u64 slot_off)
{
    u32 seq = e[0] & 0x1Fu;
    if (seq == 0 || seq > 20) { vfat_lfn_reset(st); return; }
    if (e[0] & 0x40u) {
        for (u32 i = 0; i < 260; i++) st->name[i] = 0;
        st->active = 1;
        st->count = seq;
        st->checksum = e[13];
        st->seen_mask = 0;
        st->nslots = 0;
    } else if (!st->active || st->checksum != e[13] || seq > st->count) {
        vfat_lfn_reset(st);
        return;
    }
    for (u32 i = 0; i < 13; i++) {
        u32 pos = (seq - 1) * 13 + i;
        if (pos < 260) st->name[pos] = vfat_lfn_char(e, i);
    }
    st->seen_mask |= (1u << (seq - 1));
    if (st->nslots < 20) st->slot_offs[st->nslots++] = slot_off;
}

static char vf_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static WCHAR vfat_wlower(WCHAR c)
{
    if (c >= 'A' && c <= 'Z') c = (WCHAR)(c + 32);
    return c;
}

static int vfat_ci_eq_w(const WCHAR *a, u32 alen, const WCHAR *b, u32 blen)
{
    if (alen != blen) return 0;
    for (u32 i = 0; i < alen; i++)
        if (vfat_wlower(a[i]) != vfat_wlower(b[i])) return 0;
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

/* Build a UTF-16 short name "BASE.EXT" from an 8.3 directory entry. */
static u32 vfat_short_name_w(const u8 *e, WCHAR *out, u32 cap)
{
    u32 n = 0, base_len = 8, ext_len = 3;
    while (base_len > 0 && e[base_len - 1] == ' ') base_len--;
    while (ext_len > 0 && e[8 + ext_len - 1] == ' ') ext_len--;
    for (u32 i = 0; i < base_len && n + 1 < cap; i++) {
        u8 c = e[i];
        if (i == 0 && c == 0x05) c = 0xE5;
        out[n++] = (WCHAR)c;
    }
    if (ext_len) {
        if (n + 1 < cap) out[n++] = '.';
        for (u32 i = 0; i < ext_len && n + 1 < cap; i++)
            out[n++] = (WCHAR)e[8 + i];
    }
    out[n] = 0;
    return n;
}

/* Process one 32-byte directory entry.
 * Returns 1 if the component matched (fills out), 0 otherwise, -1 on end marker. */
static int vfat_process_entry(vfat_lfn_state *st, const u8 *e, u64 slot_off,
                              const nt10_vfat_vol *v, const WCHAR *component,
                              u32 comp_len, nt10_vfat_entry *out, int *found)
{
    u8 attr;
    WCHAR wname[256];
    u32 wlen = 0;
    int use_lfn = 0;
    if (e[0] == 0x00) return -1;
    if (e[0] == 0xE5) { vfat_lfn_reset(st); return 0; }
    attr = e[11];
    if (attr == VFAT_ATTR_LFN) { vfat_lfn_entry(st, e, slot_off); return 0; }
    if (attr & VFAT_ATTR_VOLUME) { vfat_lfn_reset(st); return 0; }

    if (st->active && st->count > 0 && st->count <= 20 &&
        st->checksum == vfat_sfn_checksum(e)) {
        u32 want_mask = (st->count == 20) ? 0xFFFFFu : ((1u << st->count) - 1u);
        if (st->seen_mask == want_mask) {
            use_lfn = 1;
            while (wlen < 256 && st->name[wlen]) wlen++;
            if (wlen == 0 || wlen > 255) use_lfn = 0;
            else for (u32 i = 0; i < wlen; i++) wname[i] = st->name[i];
        }
    }
    if (!use_lfn) {
        wlen = vfat_short_name_w(e, wname, 256);
        if (wlen > 255) wlen = 255;
    }
    if (vfat_ci_eq_w(component, comp_len, wname, wlen)) {
        memset(out, 0, sizeof(*out));
        out->first_cluster = vf_r16(e + 26);
        if (v->fat_type == 32)
            out->first_cluster |= ((u32)vf_r16(e + 20) << 16);
        out->size = vf_r32(e + 28);
        out->is_dir = (attr & VFAT_ATTR_DIR) ? 1 : 0;
        out->attrs = attr;
        vf_entry_times(e, &out->create_ft, &out->access_ft, &out->write_ft);
        out->name_len = wlen;
        for (u32 i = 0; i < wlen; i++) out->name[i] = wname[i];
        out->name[wlen] = 0;
        out->slot_count = 0;
        if (use_lfn) {
            for (u32 i = 0; i < st->nslots && out->slot_count < 20; i++)
                out->slot_offs[out->slot_count++] = st->slot_offs[i];
        }
        out->slot_offs[out->slot_count++] = slot_off;
        out->slot_off = slot_off;
        *found = 1;
        vfat_lfn_reset(st);
        return 1;
    }
    vfat_lfn_reset(st);
    return 0;
}

static u32 vfat_scan_block(vfat_lfn_state *st, const u8 *buf, u32 bytes, u64 base_off,
                           const nt10_vfat_vol *v, const WCHAR *component, u32 comp_len,
                           nt10_vfat_entry *out, int *found, int *stopped)
{
    *stopped = 0;
    for (u32 off = 0; off + 32 <= bytes; off += 32) {
        int r = vfat_process_entry(st, buf + off, base_off + off, v, component,
                                   comp_len, out, found);
        if (r < 0) { *stopped = 1; return 0; }
        if (r > 0) return 0;
    }
    return 0;
}

static u32 vfat_find_in_dir_w(const nt10_vfat_vol *v, u32 dir_cluster, int fixed_root,
                              const WCHAR *component, u32 comp_len,
                              nt10_vfat_entry *out, int *found)
{
    vfat_lfn_state st;
    u32 guard = 0;
    *found = 0;
    memset(&st, 0, sizeof(st));
    vfat_lfn_reset(&st);
    if (fixed_root) {
        int stopped = 0;
        if (!v->root_bytes || v->root_off + v->root_bytes > v->size)
            return STATUS_INVALID_PARAMETER;
        return vfat_scan_block(&st, v->img + v->root_off, v->root_bytes, v->root_off,
                               v, component, comp_len, out, found, &stopped);
    }
    {
        u32 cluster = dir_cluster;
        u32 clus_bytes = vf_clus_bytes(v);
        if (cluster < 2 || cluster >= v->nclusters + 2)
            return STATUS_INVALID_PARAMETER;
        while (guard++ <= v->nclusters) {
            u64 off = v->data_off + (u64)(cluster - 2) * clus_bytes;
            int stopped = 0;
            u32 next = 0, r;
            if (off + clus_bytes > v->size) return STATUS_INVALID_PARAMETER;
            r = vfat_scan_block(&st, v->img + off, clus_bytes, off, v, component,
                                comp_len, out, found, &stopped);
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

u32 nt10_vfat_open_w(const nt10_vfat_vol *v, const WCHAR *path, u32 path_len,
                     nt10_vfat_entry *out)
{
    u32 cur_cluster;
    int cur_fixed;
    u32 pos = 0;
    if (!v || !out || (!path && path_len)) return STATUS_INVALID_PARAMETER;
    while (pos < path_len && (path[pos] == '/' || path[pos] == '\\')) pos++;
    memset(out, 0, sizeof(*out));
    out->is_dir = 1;
    out->attrs = VFAT_ATTR_DIR;
    out->first_cluster = (v->fat_type == 32) ? v->root_cluster : 0;
    if (pos >= path_len) return 0;
    cur_cluster = out->first_cluster;
    cur_fixed = (v->fat_type == 32) ? 0 : 1;
    while (pos < path_len) {
        WCHAR comp[256];
        u32 n = 0, st;
        nt10_vfat_entry e;
        int found = 0;
        while (pos < path_len && path[pos] != '/' && path[pos] != '\\') {
            if (n >= 255) return STATUS_INVALID_PARAMETER;
            comp[n++] = path[pos++];
        }
        while (pos < path_len && (path[pos] == '/' || path[pos] == '\\')) pos++;
        if (n == 0) continue;
        comp[n] = 0;
        st = vfat_find_in_dir_w(v, cur_cluster, cur_fixed, comp, n, &e, &found);
        if (st) return st;
        if (!found) return STATUS_NOT_FOUND;
        if (pos < path_len) {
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

u32 nt10_vfat_open(const nt10_vfat_vol *v, const char *path, nt10_vfat_entry *out)
{
    WCHAR wpath[260];
    u32 n = 0;
    if (!v || !path || !out) return STATUS_INVALID_PARAMETER;
    while (*path && n + 1 < 260) {
        wpath[n++] = (WCHAR)(u8)*path;
        path++;
    }
    if (*path) return STATUS_INVALID_PARAMETER;
    wpath[n] = 0;
    return nt10_vfat_open_w(v, wpath, n, out);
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

/* ---------------- directory enumeration ---------------- */

typedef struct vfat_enum_ctx {
    const nt10_vfat_vol *v;
    u32 want;
    u32 seen;
    nt10_vfat_dirent *out;
} vfat_enum_ctx;

static int vfat_enum_process(vfat_lfn_state *st, const u8 *e, u64 slot_off,
                             vfat_enum_ctx *ctx)
{
    u8 attr;
    WCHAR wname[256];
    u32 wlen = 0;
    int use_lfn = 0;

    if (e[0] == 0x00) return -1;
    if (e[0] == 0xE5) { vfat_lfn_reset(st); return 0; }
    attr = e[11];
    if (attr == VFAT_ATTR_LFN) { vfat_lfn_entry(st, e, slot_off); return 0; }
    if (attr & VFAT_ATTR_VOLUME) { vfat_lfn_reset(st); return 0; }

    if (st->active && st->count > 0 && st->count <= 20 &&
        st->checksum == vfat_sfn_checksum(e)) {
        u32 want_mask = (st->count == 20) ? 0xFFFFFu : ((1u << st->count) - 1u);
        if (st->seen_mask == want_mask) {
            use_lfn = 1;
            while (wlen < 256 && st->name[wlen]) wlen++;
            if (wlen == 0 || wlen > 255) use_lfn = 0;
            else for (u32 i = 0; i < wlen; i++) wname[i] = st->name[i];
        }
    }
    if (!use_lfn) {
        wlen = vfat_short_name_w(e, wname, 256);
        if (wlen > 255) wlen = 255;
    }
    if ((wlen == 1 && wname[0] == '.') ||
        (wlen == 2 && wname[0] == '.' && wname[1] == '.')) {
        vfat_lfn_reset(st);
        return 0;
    }
    if (ctx->seen == ctx->want) {
        memset(ctx->out, 0, sizeof(*ctx->out));
        for (u32 i = 0; i < wlen; i++) {
            ctx->out->wname[i] = wname[i];
            ctx->out->name[i] = (wname[i] >= 32 && wname[i] < 127)
                              ? (char)wname[i] : '?';
        }
        ctx->out->wname[wlen] = 0;
        ctx->out->name[wlen] = 0;
        ctx->out->wname_len = wlen;
        ctx->out->name_len = wlen;
        ctx->out->first_cluster = vf_r16(e + 26);
        if (ctx->v->fat_type == 32)
            ctx->out->first_cluster |= ((u32)vf_r16(e + 20) << 16);
        ctx->out->size = vf_r32(e + 28);
        ctx->out->attrs = attr;
        ctx->out->is_dir = (attr & VFAT_ATTR_DIR) ? 1 : 0;
        vf_entry_times(e, &ctx->out->create_ft, &ctx->out->access_ft, &ctx->out->write_ft);
        ctx->out->slot_off = slot_off;
        vfat_lfn_reset(st);
        return 1;
    }
    ctx->seen++;
    vfat_lfn_reset(st);
    return 0;
}

static int vfat_enum_scan(vfat_lfn_state *st, const u8 *buf, u32 bytes, u64 base_off,
                          vfat_enum_ctx *ctx, int *stopped)
{
    *stopped = 0;
    for (u32 off = 0; off + 32 <= bytes; off += 32) {
        int r = vfat_enum_process(st, buf + off, base_off + off, ctx);
        if (r < 0) { *stopped = 1; return 0; }
        if (r > 0) return 1;
    }
    return 0;
}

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
        if (vfat_enum_scan(st, v->img + off, clus_bytes, off, ctx, &stopped)) return 1;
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

u32 nt10_vfat_enum_dir_w(const nt10_vfat_vol *v, const WCHAR *path, u32 path_len,
                         u32 index, nt10_vfat_dirent *out)
{
    nt10_vfat_entry rootent;
    vfat_lfn_state st;
    vfat_enum_ctx ctx;
    u32 pos = 0;
    int is_root = 1, found = 0;
    u32 ostatus;
    if (!v || !out || (!path && path_len)) return STATUS_INVALID_PARAMETER;
    ostatus = nt10_vfat_open_w(v, path, path_len, &rootent);
    if (ostatus != 0) return ostatus;
    if (!rootent.is_dir) return STATUS_INVALID_PARAMETER;
    while (pos < path_len) {
        if (path[pos] != '/' && path[pos] != '\\') { is_root = 0; break; }
        pos++;
    }
    memset(&st, 0, sizeof(st));
    vfat_lfn_reset(&st);
    ctx.v = v; ctx.want = index; ctx.seen = 0; ctx.out = out;
    if (is_root && v->fat_type != 32) {
        int stopped = 0;
        if (!v->root_bytes || v->root_off + v->root_bytes > v->size)
            return STATUS_INVALID_PARAMETER;
        found = vfat_enum_scan(&st, v->img + v->root_off, v->root_bytes, v->root_off,
                               &ctx, &stopped);
    } else {
        u32 cluster = is_root ? v->root_cluster : rootent.first_cluster;
        int r = vfat_enum_chain(v, cluster, &st, &ctx);
        if (r < 0) return STATUS_INVALID_PARAMETER;
        found = r;
    }
    return found ? 0 : NT10_VFAT_NO_MORE_FILES;
}

u32 nt10_vfat_enum_dir(const nt10_vfat_vol *v, const char *path, u32 index,
                       nt10_vfat_dirent *out)
{
    WCHAR wpath[260];
    u32 n = 0;
    if (!v || !path || !out) return STATUS_INVALID_PARAMETER;
    while (*path && n + 1 < 260) {
        wpath[n++] = (WCHAR)(u8)*path;
        path++;
    }
    if (*path) return STATUS_INVALID_PARAMETER;
    wpath[n] = 0;
    return nt10_vfat_enum_dir_w(v, wpath, n, index, out);
}

/* ---------------- Round 38: read-write FAT operations ---------------- */

static u32 vf_eoc_val(const nt10_vfat_vol *v)
{
    return (v->fat_type == 12) ? 0xFFFu : (v->fat_type == 16) ? 0xFFFFu : 0x0FFFFFFFu;
}

static int vf_is_eoc(const nt10_vfat_vol *v, u32 val)
{
    if (v->fat_type == 12) return val >= 0x0FF8u;
    if (v->fat_type == 16) return val >= 0xFFF8u;
    return (val & 0x0FFFFFFFu) >= 0x0FFFFFF8u;
}

static int vf_fat_get_raw(const nt10_vfat_vol *v, u32 cluster, u32 *val)
{
    u64 fat_bytes = (u64)v->spf * v->bps;
    const u8 *fat = v->img + v->fat_off;
    if (cluster < 2 || cluster >= v->nclusters + 2) return 0;
    if (v->fat_type == 12) {
        u64 off = (u64)cluster + (cluster >> 1);
        u16 word;
        if (off + 2 > fat_bytes) return 0;
        word = vf_r16(fat + off);
        *val = (cluster & 1u) ? (u32)(word >> 4) : (u32)(word & 0x0FFFu);
    } else if (v->fat_type == 16) {
        u64 off = (u64)cluster * 2;
        if (off + 2 > fat_bytes) return 0;
        *val = vf_r16(fat + off);
    } else {
        u64 off = (u64)cluster * 4;
        if (off + 4 > fat_bytes) return 0;
        *val = vf_r32(fat + off) & 0x0FFFFFFFu;
    }
    return 1;
}

static int vf_fat_set_raw(const nt10_vfat_vol *v, u32 cluster, u32 val)
{
    u64 fat_bytes = (u64)v->spf * v->bps;
    if (cluster < 2 || cluster >= v->nclusters + 2) return 0;
    for (u32 f = 0; f < v->nfats; f++) {
        u8 *fat = v->img + v->fat_off + (u64)f * fat_bytes;
        if (v->fat_type == 12) {
            u64 off = (u64)cluster + (cluster >> 1);
            u16 word;
            if (off + 2 > fat_bytes) return 0;
            word = vf_r16(fat + off);
            if (cluster & 1u) word = (u16)((word & 0x000Fu) | ((val & 0x0FFFu) << 4));
            else word = (u16)((word & 0xF000u) | (val & 0x0FFFu));
            vf_w16(fat + off, word);
        } else if (v->fat_type == 16) {
            u64 off = (u64)cluster * 2;
            if (off + 2 > fat_bytes) return 0;
            vf_w16(fat + off, (u16)val);
        } else {
            u64 off = (u64)cluster * 4;
            u32 old;
            if (off + 4 > fat_bytes) return 0;
            old = vf_r32(fat + off);
            vf_w32(fat + off, (old & 0xF0000000u) | (val & 0x0FFFFFFFu));
        }
    }
    return 1;
}

static void vfat_zero_cluster(const nt10_vfat_vol *v, u32 cluster)
{
    u32 clus_bytes = vf_clus_bytes(v);
    u64 off = v->data_off + (u64)(cluster - 2) * clus_bytes;
    if (cluster >= 2 && cluster < v->nclusters + 2 && off + clus_bytes <= v->size)
        memset(v->img + off, 0, clus_bytes);
}

static u32 vfat_alloc_cluster(const nt10_vfat_vol *v, u32 *out)
{
    for (u32 c = 2; c < v->nclusters + 2; c++) {
        u32 val = 0;
        if (!vf_fat_get_raw(v, c, &val)) continue;
        if (val == 0) {
            if (!vf_fat_set_raw(v, c, vf_eoc_val(v)))
                return STATUS_DISK_FULL;
            vfat_zero_cluster(v, c);
            *out = c;
            return 0;
        }
    }
    return STATUS_DISK_FULL;
}

static u32 vfat_free_chain(const nt10_vfat_vol *v, u32 first)
{
    u32 cluster = first, guard = 0;
    while (cluster >= 2 && cluster < v->nclusters + 2 && guard++ <= v->nclusters) {
        u32 next = 0, raw = 0;
        if (!vf_fat_get_raw(v, cluster, &raw)) return STATUS_INVALID_PARAMETER;
        if (raw == 0) break;
        vf_fat_set_raw(v, cluster, 0);
        if (vf_is_eoc(v, raw)) break;
        if (raw < 2 || raw >= v->nclusters + 2) break;
        next = raw;
        cluster = next;
    }
    return 0;
}

static u32 vfat_get_nth_cluster(const nt10_vfat_vol *v, u32 first, u32 nth, u32 *out)
{
    u32 cluster = first, guard = 0;
    if (cluster < 2 || cluster >= v->nclusters + 2) return STATUS_INVALID_PARAMETER;
    while (nth--) {
        u32 next = 0;
        int r = vf_next_cluster(v, cluster, &next);
        if (r != 0) return STATUS_INVALID_PARAMETER;
        cluster = next;
        if (++guard > v->nclusters) return STATUS_INVALID_PARAMETER;
    }
    *out = cluster;
    return 0;
}

static u32 vfat_ensure_clusters(const nt10_vfat_vol *v, nt10_vfat_entry *e, u32 needed)
{
    u32 count = 0, cluster = e->first_cluster, guard = 0;
    if (needed == 0) return 0;
    if (cluster >= 2 && cluster < v->nclusters + 2) {
        count = 1;
        while (count < v->nclusters) {
            u32 next = 0;
            int r = vf_next_cluster(v, cluster, &next);
            if (r == 1) break;
            if (r != 0) return STATUS_INVALID_PARAMETER;
            cluster = next;
            count++;
        }
    }
    if (count == 0) {
        u32 c = 0;
        u32 st = vfat_alloc_cluster(v, &c);
        if (st) return st;
        e->first_cluster = c;
        cluster = c;
        count = 1;
    }
    while (count < needed) {
        u32 c = 0, st = vfat_alloc_cluster(v, &c);
        if (st) return st;
        if (!vf_fat_set_raw(v, cluster, c)) {
            vf_fat_set_raw(v, c, 0);
            return STATUS_INVALID_PARAMETER;
        }
        cluster = c;
        count++;
    }
    (void)guard;
    return 0;
}

static u32 vfat_write_at(const nt10_vfat_vol *v, u32 first, u64 offset,
                         const u8 *buf, u32 len)
{
    u32 clus_bytes = vf_clus_bytes(v);
    u32 cluster, skip, done = 0, guard = 0;
    if (len == 0) return 0;
    if (vfat_get_nth_cluster(v, first, (u32)(offset / clus_bytes), &cluster) != 0)
        return STATUS_INVALID_PARAMETER;
    skip = (u32)(offset % clus_bytes);
    while (done < len) {
        u64 coff = v->data_off + (u64)(cluster - 2) * clus_bytes + skip;
        u32 chunk = clus_bytes - skip;
        if (chunk > len - done) chunk = len - done;
        if (cluster < 2 || cluster >= v->nclusters + 2 || coff + chunk > v->size)
            return STATUS_INVALID_PARAMETER;
        memcpy(v->img + coff, buf + done, chunk);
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
    return 0;
}

static u32 vfat_zero_range(const nt10_vfat_vol *v, u32 first, u64 offset, u64 len)
{
    static const u8 z[64] = {0};
    while (len) {
        u32 chunk = len > sizeof(z) ? sizeof(z) : (u32)len;
        u32 st = vfat_write_at(v, first, offset, z, chunk);
        if (st) return st;
        offset += chunk;
        len -= chunk;
    }
    return 0;
}

static void vfat_update_sfn_slot(const nt10_vfat_vol *v, const nt10_vfat_entry *e)
{
    u64 off = e->slot_off;
    u16 dd, dt;
    if (!off || off + 32 > v->size) return;
    vf_w16(v->img + off + 26, (u16)e->first_cluster);
    if (v->fat_type == 32)
        vf_w16(v->img + off + 20, (u16)(e->first_cluster >> 16));
    else
        vf_w16(v->img + off + 20, 0);
    vf_w32(v->img + off + 28, e->size);
    nt10_vfat_filetime_to_dos(nt10_vfat_now_filetime(), &dd, &dt);
    vf_w16(v->img + off + 22, dt);
    vf_w16(v->img + off + 24, dd);
    vf_w16(v->img + off + 18, dd);
}

static u32 vfat_dir_slot_count(const nt10_vfat_vol *v, u32 dir_cluster, int fixed_root,
                               u32 *count)
{
    if (fixed_root) {
        *count = v->root_bytes / 32;
        return 0;
    }
    {
        u32 cluster = dir_cluster, guard = 0, n = 0;
        u32 cbytes = vf_clus_bytes(v);
        if (cluster < 2 || cluster >= v->nclusters + 2) return STATUS_INVALID_PARAMETER;
        while (guard++ <= v->nclusters) {
            u32 next = 0;
            int r;
            n += cbytes / 32;
            r = vf_next_cluster(v, cluster, &next);
            if (r == 1) break;
            if (r != 0) return STATUS_INVALID_PARAMETER;
            cluster = next;
        }
        *count = n;
        return 0;
    }
}

static u32 vfat_dir_slot_off(const nt10_vfat_vol *v, u32 dir_cluster, int fixed_root,
                             u32 idx, u64 *off)
{
    if (fixed_root) {
        if (idx >= v->root_bytes / 32) return STATUS_INVALID_PARAMETER;
        *off = v->root_off + (u64)idx * 32;
        return 0;
    }
    {
        u32 cbytes = vf_clus_bytes(v);
        u32 per = cbytes / 32;
        u32 cl = 0, st;
        st = vfat_get_nth_cluster(v, dir_cluster, idx / per, &cl);
        if (st) return st;
        *off = v->data_off + (u64)(cl - 2) * cbytes + (u64)(idx % per) * 32;
        return 0;
    }
}

static u32 vfat_dir_extend(const nt10_vfat_vol *v, u32 dir_cluster, int fixed_root)
{
    u32 cluster = dir_cluster, guard = 0;
    if (fixed_root) return STATUS_DISK_FULL;
    if (cluster < 2 || cluster >= v->nclusters + 2) return STATUS_INVALID_PARAMETER;
    while (guard++ <= v->nclusters) {
        u32 next = 0;
        int r = vf_next_cluster(v, cluster, &next);
        if (r == 1) {
            u32 c = 0, st = vfat_alloc_cluster(v, &c);
            if (st) return st;
            if (!vf_fat_set_raw(v, cluster, c)) {
                vf_fat_set_raw(v, c, 0);
                return STATUS_INVALID_PARAMETER;
            }
            return 0;
        }
        if (r != 0) return STATUS_INVALID_PARAMETER;
        cluster = next;
    }
    return STATUS_INVALID_PARAMETER;
}

static u32 vfat_dir_find_free_run(const nt10_vfat_vol *v, u32 dir_cluster, int fixed_root,
                                  u32 need, u32 *slot_start)
{
    for (u32 attempt = 0; attempt <= v->nclusters; attempt++) {
        u32 count = 0, run = 0, start = 0, st;
        st = vfat_dir_slot_count(v, dir_cluster, fixed_root, &count);
        if (st) return st;
        for (u32 i = 0; i < count; i++) {
            u64 off = 0;
            u8 first;
            st = vfat_dir_slot_off(v, dir_cluster, fixed_root, i, &off);
            if (st) return st;
            first = v->img[off];
            if (first == 0x00 || first == 0xE5) {
                if (run == 0) start = i;
                run++;
                if (run >= need) { *slot_start = start; return 0; }
            } else {
                run = 0;
            }
        }
        if (fixed_root) break;
        st = vfat_dir_extend(v, dir_cluster, fixed_root);
        if (st) return st;
    }
    return STATUS_DISK_FULL;
}

static int vfat_sfn_in_use(const nt10_vfat_vol *v, u32 dir_cluster, int fixed_root,
                           const u8 sfn11[11])
{
    u32 count = 0;
    if (vfat_dir_slot_count(v, dir_cluster, fixed_root, &count) != 0) return 0;
    for (u32 i = 0; i < count; i++) {
        u64 off = 0;
        const u8 *e;
        if (vfat_dir_slot_off(v, dir_cluster, fixed_root, i, &off) != 0) break;
        e = v->img + off;
        if (e[0] == 0x00) break;
        if (e[0] == 0xE5) continue;
        if (e[11] == VFAT_ATTR_LFN || (e[11] & VFAT_ATTR_VOLUME)) continue;
        if (vf_mem_eq(e, sfn11, 11)) return 1;
    }
    return 0;
}

static int vfat_char_valid_83(WCHAR c, int upper_only)
{
    if (c >= 'A' && c <= 'Z') return 1;
    if (c >= '0' && c <= '9') return 1;
    if (!upper_only && c >= 'a' && c <= 'z') return 1;
    switch (c) {
    case '$': case '%': case '\'': case '-': case '_': case '@':
    case '~': case '!': case '#': case '&': case '^': case '(':
    case ')': case '{': case '}': case '`':
        return 1;
    default:
        return 0;
    }
}

static int vfat_name_valid(const WCHAR *name, u32 len)
{
    if (len == 0 || len > 255) return 0;
    if (name[0] == ' ' || name[len - 1] == ' ' || name[len - 1] == '.') return 0;
    for (u32 i = 0; i < len; i++) {
        WCHAR c = name[i];
        if (c < 32 || c == 0) return 0;
        switch (c) {
        case '<': case '>': case ':': case '"': case '/':
        case '\\': case '|': case '?': case '*':
            return 0;
        default:
            break;
        }
    }
    return 1;
}

/* Returns 1 when the name is already canonical uppercase 8.3 and fills sfn11. */
static int vfat_name_canonical_83(const WCHAR *name, u32 len, u8 sfn11[11])
{
    u32 dot = 0xFFFFFFFFu, base_len = 0, ext_len = 0;
    for (u32 i = 0; i < len; i++) {
        WCHAR c = name[i];
        if (c == '.') {
            if (dot != 0xFFFFFFFFu) return 0;
            dot = i;
        } else if (!vfat_char_valid_83(c, 1)) {
            return 0;
        }
    }
    base_len = (dot == 0xFFFFFFFFu) ? len : dot;
    ext_len = (dot == 0xFFFFFFFFu) ? 0 : (len - dot - 1);
    if (base_len == 0 || base_len > 8 || ext_len > 3) return 0;
    memset(sfn11, ' ', 11);
    for (u32 i = 0; i < base_len; i++) sfn11[i] = (u8)name[i];
    for (u32 i = 0; i < ext_len; i++) sfn11[8 + i] = (u8)name[dot + 1 + i];
    return 1;
}

static u32 vfat_make_sfn(const nt10_vfat_vol *v, u32 dir_cluster, int fixed_root,
                         const WCHAR *name, u32 len, u8 sfn11[11], int *needs_lfn)
{
    u32 dot = 0xFFFFFFFFu;
    WCHAR base[256], ext[16];
    u32 bn = 0, en = 0;
    if (vfat_name_canonical_83(name, len, sfn11)) {
        *needs_lfn = 0;
        return 0;
    }
    *needs_lfn = 1;
    for (u32 i = 0; i < len; i++) if (name[i] == '.') dot = i;
    {
        u32 bend = (dot == 0xFFFFFFFFu) ? len : dot;
        u32 estart = (dot == 0xFFFFFFFFu) ? len : dot + 1;
        for (u32 i = 0; i < bend; i++) {
            WCHAR c = name[i];
            if (c >= 'a' && c <= 'z') c = (WCHAR)(c - 32);
            if (c == ' ' || c == '.') continue;
            if (vfat_char_valid_83(c, 1) && bn < 8) base[bn++] = c;
        }
        for (u32 i = estart; i < len && en < 3; i++) {
            WCHAR c = name[i];
            if (c >= 'a' && c <= 'z') c = (WCHAR)(c - 32);
            if (c == ' ' || c == '.') continue;
            if (vfat_char_valid_83(c, 1)) ext[en++] = c;
        }
    }
    if (bn == 0) {
        base[0] = 'F'; base[1] = 'I'; base[2] = 'L'; base[3] = 'E';
        bn = 4;
    }
    for (u32 n = 1; n <= 9999; n++) {
        char tail[8];
        u32 tl = 0, digits = n, d = 0, max_base;
        while (digits) { d++; digits /= 10; }
        tl = 1 + d;
        max_base = 8 - tl;
        if (max_base > bn) max_base = bn;
        memset(sfn11, ' ', 11);
        for (u32 i = 0; i < max_base; i++) sfn11[i] = (u8)base[i];
        {
            char tmp[8];
            u32 v = n, p = d;
            tail[0] = '~';
            while (v) { tmp[--p] = (char)('0' + (v % 10)); v /= 10; }
            for (u32 i = 0; i < d; i++) tail[1 + i] = tmp[i];
            for (u32 i = 0; i < tl; i++) sfn11[max_base + i] = (u8)tail[i];
        }
        for (u32 i = 0; i < en; i++) sfn11[8 + i] = (u8)ext[i];
        if (!vfat_sfn_in_use(v, dir_cluster, fixed_root, sfn11)) return 0;
    }
    return STATUS_DISK_FULL;
}

static void vfat_fill_lfn_slot(u8 *e, u32 seq, int last, u8 checksum,
                               const WCHAR *name, u32 name_len)
{
    memset(e, 0, 32);
    e[0] = (u8)(seq | (last ? 0x40u : 0u));
    e[11] = VFAT_ATTR_LFN;
    e[13] = checksum;
    for (u32 i = 0; i < 13; i++) {
        u32 pos = (seq - 1) * 13 + i;
        WCHAR ch = (pos < name_len) ? name[pos] :
                   (pos == name_len ? 0 : (WCHAR)0xFFFFu);
        if (i < 5) vf_w16(e + 1 + i * 2, ch);
        else if (i < 11) vf_w16(e + 14 + (i - 5) * 2, ch);
        else vf_w16(e + 28 + (i - 11) * 2, ch);
    }
}

static u32 vfat_add_dir_entry(const nt10_vfat_vol *v, u32 dir_cluster, int fixed_root,
                              const WCHAR *name, u32 name_len, u8 attr,
                              u32 first_cluster, u32 size, u64 *out_slot)
{
    u8 sfn[11];
    u32 st, lfn_count, need, start = 0, checksum;
    int needs_lfn = 0;
    u64 offs[22];
    if (!vfat_name_valid(name, name_len)) return STATUS_INVALID_PARAMETER;
    st = vfat_make_sfn(v, dir_cluster, fixed_root, name, name_len, sfn, &needs_lfn);
    if (st) return st;
    lfn_count = needs_lfn ? (name_len + 12) / 13 : 0;
    if (lfn_count > 20) return STATUS_INVALID_PARAMETER;
    need = lfn_count + 1;
    st = vfat_dir_find_free_run(v, dir_cluster, fixed_root, need, &start);
    if (st) return st;
    for (u32 i = 0; i < need; i++) {
        st = vfat_dir_slot_off(v, dir_cluster, fixed_root, start + i, &offs[i]);
        if (st) return st;
    }
    checksum = vfat_sfn_checksum(sfn);
    for (u32 i = 0; i < lfn_count; i++) {
        u32 seq = lfn_count - i;
        vfat_fill_lfn_slot(v->img + offs[i], seq, i == 0, (u8)checksum,
                           name, name_len);
    }
    {
        u8 *e = v->img + offs[lfn_count];
        memset(e, 0, 32);
        memcpy(e, sfn, 11);
        e[11] = attr ? attr : VFAT_ATTR_ARCHIVE;
        if (v->fat_type == 32) vf_w16(e + 20, (u16)(first_cluster >> 16));
        vf_w16(e + 26, (u16)first_cluster);
        vf_w32(e + 28, size);
        {
            u64 now = nt10_vfat_now_filetime();
            vf_write_times(e, now, now, now);
        }
    }
    if (out_slot) *out_slot = offs[lfn_count];
    return 0;
}

static void vfat_mark_entry_deleted(const nt10_vfat_vol *v, const nt10_vfat_entry *e)
{
    u32 n = e->slot_count;
    if (n == 0) n = 1;
    for (u32 i = 0; i < n; i++) {
        u64 off = (i < e->slot_count) ? e->slot_offs[i] : e->slot_off;
        if (off && off < v->size) v->img[off] = 0xE5;
    }
}

static int vfat_dir_has_entries(const nt10_vfat_vol *v, u32 dir_cluster, int fixed_root)
{
    u32 count = 0;
    if (vfat_dir_slot_count(v, dir_cluster, fixed_root, &count) != 0) return 1;
    for (u32 i = 0; i < count; i++) {
        u64 off = 0;
        const u8 *e;
        WCHAR nm[16];
        u32 nl;
        if (vfat_dir_slot_off(v, dir_cluster, fixed_root, i, &off) != 0) break;
        e = v->img + off;
        if (e[0] == 0x00) break;
        if (e[0] == 0xE5) continue;
        if (e[11] == VFAT_ATTR_LFN || (e[11] & VFAT_ATTR_VOLUME)) continue;
        nl = vfat_short_name_w(e, nm, 16);
        if ((nl == 1 && nm[0] == '.') || (nl == 2 && nm[0] == '.' && nm[1] == '.'))
            continue;
        return 1;
    }
    return 0;
}

typedef struct vfat_loc {
    u32 dir_cluster;
    int fixed_root;
    WCHAR leaf[256];
    u32 leaf_len;
    int exists;
    nt10_vfat_entry ent;
} vfat_loc;

static u32 vfat_resolve_parent(const nt10_vfat_vol *v, const WCHAR *path, u32 path_len,
                               vfat_loc *loc)
{
    u32 start = 0, end = path_len, last_sep = 0xFFFFFFFFu, plen;
    nt10_vfat_entry parent;
    u32 st;
    int found = 0;
    if (!v || !path || !loc || path_len == 0) return STATUS_INVALID_PARAMETER;
    while (start < end && (path[start] == '/' || path[start] == '\\')) start++;
    while (end > start && (path[end - 1] == '/' || path[end - 1] == '\\')) end--;
    if (start >= end) return STATUS_INVALID_PARAMETER;
    for (u32 i = start; i < end; i++)
        if (path[i] == '/' || path[i] == '\\') last_sep = i;
    {
        u32 ls = (last_sep == 0xFFFFFFFFu) ? start : last_sep + 1;
        u32 llen = end - ls;
        if (llen == 0 || llen > 255) return STATUS_INVALID_PARAMETER;
        for (u32 i = 0; i < llen; i++) loc->leaf[i] = path[ls + i];
        loc->leaf[llen] = 0;
        loc->leaf_len = llen;
        plen = (last_sep == 0xFFFFFFFFu) ? 0 : (last_sep - start);
    }
    if (plen == 0) {
        memset(&parent, 0, sizeof(parent));
        parent.is_dir = 1;
        parent.attrs = VFAT_ATTR_DIR;
        parent.first_cluster = (v->fat_type == 32) ? v->root_cluster : 0;
    } else {
        st = nt10_vfat_open_w(v, path + start, plen, &parent);
        if (st) return st;
        if (!parent.is_dir) return STATUS_NOT_A_DIRECTORY;
    }
    loc->fixed_root = (plen == 0 && v->fat_type != 32) ? 1 : 0;
    loc->dir_cluster = loc->fixed_root ? 0 : parent.first_cluster;
    st = vfat_find_in_dir_w(v, loc->dir_cluster, loc->fixed_root,
                            loc->leaf, loc->leaf_len, &loc->ent, &found);
    if (st) return st;
    loc->exists = found;
    return 0;
}

static void vfat_update_dotdot(const nt10_vfat_vol *v, u32 dir_cluster, u32 new_parent)
{
    u32 cbytes = vf_clus_bytes(v);
    u64 off;
    int done = 0;
    if (dir_cluster < 2 || dir_cluster >= v->nclusters + 2) return;
    off = v->data_off + (u64)(dir_cluster - 2) * cbytes;
    if (off + 64 > v->size) return;
    for (u32 i = 0; i < 2 && !done; i++) {
        u8 *e = v->img + off + i * 32;
        if (e[0] == '.' && e[1] == '.' && e[2] == ' ' && (e[11] & VFAT_ATTR_DIR)) {
            vf_w16(e + 26, (u16)new_parent);
            if (v->fat_type == 32) vf_w16(e + 20, (u16)(new_parent >> 16));
            else vf_w16(e + 20, 0);
            done = 1;
        }
    }
}

u32 nt10_vfat_create(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                     u8 is_dir, u8 attrs)
{
    nt10_vfat_vol *v = (nt10_vfat_vol *)vol;
    vfat_loc loc;
    u32 st, first = 0, slot = 0;
    u8 attr;
    if (!v || !path) return STATUS_INVALID_PARAMETER;
    st = vfat_resolve_parent(v, path, path_len, &loc);
    if (st) return st;
    if (loc.exists) return STATUS_OBJECT_NAME_COLLISION;
    if (!vfat_name_valid(loc.leaf, loc.leaf_len)) return STATUS_INVALID_PARAMETER;
    if (is_dir) {
        u8 *e;
        attr = (u8)(VFAT_ATTR_DIR | (attrs & (VFAT_ATTR_READONLY | VFAT_ATTR_HIDDEN | VFAT_ATTR_SYSTEM)));
        st = vfat_alloc_cluster(v, &first);
        if (st) return st;
        e = v->img + v->data_off + (u64)(first - 2) * vf_clus_bytes(v);
        memset(e, 0, 64);
        memset(e, ' ', 11);
        e[0] = '.'; e[11] = VFAT_ATTR_DIR; vf_w16(e + 26, (u16)first);
        memset(e + 32, ' ', 11);
        e[32] = '.'; e[33] = '.'; e[32 + 11] = VFAT_ATTR_DIR;
        {
            u32 dotdot = 0;
            if (!loc.fixed_root && !(v->fat_type == 32 && loc.dir_cluster == v->root_cluster))
                dotdot = loc.dir_cluster;
            vf_w16(e + 32 + 26, (u16)dotdot);
            if (v->fat_type == 32) vf_w16(e + 32 + 20, (u16)(dotdot >> 16));
        }
        st = vfat_add_dir_entry(v, loc.dir_cluster, loc.fixed_root,
                                loc.leaf, loc.leaf_len, attr, first, 0, 0);
        if (st) { vfat_free_chain(v, first); return st; }
    } else {
        attr = (u8)(attrs & 0x3Fu & ~(VFAT_ATTR_DIR | VFAT_ATTR_VOLUME));
        if (!attr) attr = VFAT_ATTR_ARCHIVE;
        st = vfat_add_dir_entry(v, loc.dir_cluster, loc.fixed_root,
                                loc.leaf, loc.leaf_len, attr, 0, 0, &slot);
        if (st) return st;
    }
    (void)slot;
    return 0;
}

/* Round 39: change FAT directory-entry attributes (read-only/hidden/system/
 * archive); the directory bit itself is preserved and cannot be toggled. */
u32 nt10_vfat_set_attrs(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                        u32 attrs)
{
    nt10_vfat_entry ent;
    u32 st;
    u8 a;
    if (!vol || !path || !vol->img) return STATUS_INVALID_PARAMETER;
    st = nt10_vfat_open_w(vol, path, path_len, &ent);
    if (st) return st;
    if (!ent.slot_off || ent.slot_off + 32 > vol->size) return STATUS_INVALID_PARAMETER;
    a = (u8)(attrs & (VFAT_ATTR_READONLY | VFAT_ATTR_HIDDEN |
                      VFAT_ATTR_SYSTEM | VFAT_ATTR_ARCHIVE));
    if (ent.is_dir) a = (u8)((a & ~VFAT_ATTR_ARCHIVE) | VFAT_ATTR_DIR);
    else if (!a) a = VFAT_ATTR_ARCHIVE;
    vol->img[ent.slot_off + 11] = a;
    return 0;
}

u32 nt10_vfat_set_times(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                        u32 mask, u64 create_ft, u64 access_ft, u64 write_ft)
{
    nt10_vfat_entry ent;
    u32 st;
    u8 *e;
    u64 ct, at, wt;
    if (!vol || !path || !vol->img) return STATUS_INVALID_PARAMETER;
    st = nt10_vfat_open_w(vol, path, path_len, &ent);
    if (st) return st;
    if (!ent.slot_off || ent.slot_off + 32 > vol->size) return STATUS_INVALID_PARAMETER;
    e = ((nt10_vfat_vol *)vol)->img + ent.slot_off;
    vf_entry_times(e, &ct, &at, &wt);
    if (mask & NT10_VFAT_TIME_CREATE) ct = create_ft;
    if (mask & NT10_VFAT_TIME_ACCESS) at = access_ft;
    if (mask & NT10_VFAT_TIME_WRITE)  wt = write_ft;
    vf_write_times(e, ct, at, wt);
    return 0;
}

u32 nt10_vfat_dir_is_empty(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                           int *is_empty)
{
    nt10_vfat_entry e;
    u32 st;
    if (!vol || !path || !is_empty) return STATUS_INVALID_PARAMETER;
    *is_empty = 0;
    st = nt10_vfat_open_w(vol, path, path_len, &e);
    if (st) return st;
    if (!e.is_dir) return STATUS_NOT_A_DIRECTORY;
    *is_empty = vfat_dir_has_entries(vol, e.first_cluster, 0) ? 0 : 1;
    return 0;
}

u32 nt10_vfat_delete(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len)
{
    nt10_vfat_vol *v = (nt10_vfat_vol *)vol;
    vfat_loc loc;
    u32 st;
    if (!v || !path) return STATUS_INVALID_PARAMETER;
    st = vfat_resolve_parent(v, path, path_len, &loc);
    if (st) return st;
    if (!loc.exists) return STATUS_NOT_FOUND;
    if (loc.ent.is_dir) {
        if (vfat_dir_has_entries(v, loc.ent.first_cluster, 0))
            return STATUS_DIRECTORY_NOT_EMPTY;
    }
    vfat_mark_entry_deleted(v, &loc.ent);
    if (loc.ent.first_cluster >= 2) vfat_free_chain(v, loc.ent.first_cluster);
    return 0;
}

u32 nt10_vfat_rename(const nt10_vfat_vol *vol,
                     const WCHAR *oldpath, u32 old_len,
                     const WCHAR *newpath, u32 new_len, int replace)
{
    nt10_vfat_vol *v = (nt10_vfat_vol *)vol;
    vfat_loc oldloc, newloc;
    u32 st, saved_first, saved_size;
    u8 saved_attrs, saved_dir;
    u64 saved_ct, saved_at, saved_wt, newslot = 0;
    int same_parent;
    if (!v || !oldpath || !newpath) return STATUS_INVALID_PARAMETER;
    st = vfat_resolve_parent(v, oldpath, old_len, &oldloc);
    if (st) return st;
    if (!oldloc.exists) return STATUS_NOT_FOUND;
    st = vfat_resolve_parent(v, newpath, new_len, &newloc);
    if (st) return st;
    if (!vfat_name_valid(newloc.leaf, newloc.leaf_len)) return STATUS_INVALID_PARAMETER;
    if (newloc.exists) {
        if (newloc.ent.slot_off == oldloc.ent.slot_off) {
            if (vfat_ci_eq_w(oldloc.leaf, oldloc.leaf_len, newloc.leaf, newloc.leaf_len))
                return 0;
        } else {
            if (!replace) return STATUS_OBJECT_NAME_COLLISION;
            if (newloc.ent.is_dir &&
                vfat_dir_has_entries(v, newloc.ent.first_cluster, 0))
                return STATUS_DIRECTORY_NOT_EMPTY;
            vfat_mark_entry_deleted(v, &newloc.ent);
            if (newloc.ent.first_cluster >= 2)
                vfat_free_chain(v, newloc.ent.first_cluster);
        }
    }
    saved_first = oldloc.ent.first_cluster;
    saved_size = oldloc.ent.size;
    saved_attrs = oldloc.ent.attrs;
    saved_dir = oldloc.ent.is_dir;
    saved_ct = oldloc.ent.create_ft;
    saved_at = oldloc.ent.access_ft;
    saved_wt = oldloc.ent.write_ft;
    same_parent = (oldloc.fixed_root == newloc.fixed_root &&
                   oldloc.dir_cluster == newloc.dir_cluster);
    if (newloc.exists && newloc.ent.slot_off == oldloc.ent.slot_off) {
        /* Case-only / same-entry rename: drop old slots then re-add. */
        vfat_mark_entry_deleted(v, &oldloc.ent);
        st = vfat_add_dir_entry(v, newloc.dir_cluster, newloc.fixed_root,
                                newloc.leaf, newloc.leaf_len, saved_attrs,
                                saved_first, saved_size, &newslot);
        if (st == 0 && newslot && newslot + 32 <= v->size)
            vf_write_times(v->img + newslot, saved_ct, saved_at, saved_wt);
        return st;
    }
    st = vfat_add_dir_entry(v, newloc.dir_cluster, newloc.fixed_root,
                            newloc.leaf, newloc.leaf_len, saved_attrs,
                            saved_first, saved_size, &newslot);
    if (st && same_parent) {
        /* Same-directory rename when no room for two copies: free old slots first. */
        vfat_mark_entry_deleted(v, &oldloc.ent);
        newslot = 0;
        st = vfat_add_dir_entry(v, newloc.dir_cluster, newloc.fixed_root,
                                newloc.leaf, newloc.leaf_len, saved_attrs,
                                saved_first, saved_size, &newslot);
        if (st) return st;
    } else if (st) {
        return st;
    } else {
        vfat_mark_entry_deleted(v, &oldloc.ent);
    }
    if (newslot && newslot + 32 <= v->size)
        vf_write_times(v->img + newslot, saved_ct, saved_at, saved_wt);
    if (saved_dir && saved_first >= 2 &&
        (oldloc.dir_cluster != newloc.dir_cluster || oldloc.fixed_root != newloc.fixed_root)) {
        u32 dotdot = 0;
        if (!newloc.fixed_root && !(v->fat_type == 32 && newloc.dir_cluster == v->root_cluster))
            dotdot = newloc.dir_cluster;
        vfat_update_dotdot(v, saved_first, dotdot);
    }
    return 0;
}

u32 nt10_vfat_write(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                    u64 offset, const void *buf, u32 len, u32 *out_len)
{
    nt10_vfat_vol *v = (nt10_vfat_vol *)vol;
    nt10_vfat_entry e;
    u32 st, clus_bytes, needed;
    u64 old_size, end, new_size;
    if (!v || !path) return STATUS_INVALID_PARAMETER;
    if (out_len) *out_len = 0;
    if (len && !buf) return STATUS_INVALID_PARAMETER;
    st = nt10_vfat_open_w(v, path, path_len, &e);
    if (st) return st;
    if (e.is_dir) return STATUS_FILE_IS_A_DIRECTORY;
    if (offset > 0xFFFFFFFFULL || (u64)len > 0xFFFFFFFFULL - offset)
        return STATUS_DISK_FULL;
    old_size = e.size;
    end = offset + len;
    new_size = (end > old_size) ? end : old_size;
    clus_bytes = vf_clus_bytes(v);
    needed = (u32)((new_size + clus_bytes - 1) / clus_bytes);
    if (needed > v->nclusters) return STATUS_DISK_FULL;
    st = vfat_ensure_clusters(v, &e, needed);
    if (st) return st;
    if (offset > old_size) {
        st = vfat_zero_range(v, e.first_cluster, old_size, offset - old_size);
        if (st) return st;
    }
    if (len) {
        st = vfat_write_at(v, e.first_cluster, offset, (const u8 *)buf, len);
        if (st) return st;
    }
    e.size = (u32)new_size;
    vfat_update_sfn_slot(v, &e);
    if (out_len) *out_len = len;
    return 0;
}

u32 nt10_vfat_truncate(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                       u64 new_size)
{
    nt10_vfat_vol *v = (nt10_vfat_vol *)vol;
    nt10_vfat_entry e;
    u32 st, clus_bytes, keep;
    u64 old_size;
    if (!v || !path) return STATUS_INVALID_PARAMETER;
    if (new_size > 0xFFFFFFFFULL) return STATUS_DISK_FULL;
    st = nt10_vfat_open_w(v, path, path_len, &e);
    if (st) return st;
    if (e.is_dir) return STATUS_FILE_IS_A_DIRECTORY;
    old_size = e.size;
    clus_bytes = vf_clus_bytes(v);
    if (new_size > old_size) {
        u32 needed = (u32)((new_size + clus_bytes - 1) / clus_bytes);
        if (needed > v->nclusters) return STATUS_DISK_FULL;
        st = vfat_ensure_clusters(v, &e, needed);
        if (st) return st;
        st = vfat_zero_range(v, e.first_cluster, old_size, new_size - old_size);
        if (st) return st;
    } else if (new_size < old_size) {
        if (new_size == 0) {
            if (e.first_cluster >= 2) vfat_free_chain(v, e.first_cluster);
            e.first_cluster = 0;
        } else {
            keep = (u32)((new_size + clus_bytes - 1) / clus_bytes);
            if (e.first_cluster >= 2) {
                u32 last = 0, next = 0;
                st = vfat_get_nth_cluster(v, e.first_cluster, keep - 1, &last);
                if (st) return st;
                if (vf_next_cluster(v, last, &next) == 0)
                    vfat_free_chain(v, next);
                vf_fat_set_raw(v, last, vf_eoc_val(v));
            }
        }
    }
    e.size = (u32)new_size;
    vfat_update_sfn_slot(v, &e);
    return 0;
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


/* Round 38: FAT12 read-write, LFN creation (UTF-16), rename/truncate/delete. */
static int vfat_st_rw(void)
{
    const u32 bps = 512, total_sec = 64, img_size = bps * total_sec;
    u8 *img = (u8 *)kmalloc(img_size);
    nt10_vfat_vol vol;
    nt10_vfat_entry e;
    nt10_vfat_dirent de;
    u32 st, got = 0;
    int ok = 1;
    u8 buf[700];
    u32 i;
    static const WCHAR wdir[] = {0x65B0,0x5EFA,0x6587,0x4EF6,0x5939}; /* 新建文件夹 */
    static const WCHAR wfile[] = {0x4E2D,0x6587,0x62A5,0x544A,'.','t','x','t'}; /* 中文报告.txt */
    static const WCHAR wren[] = {0x91CD,0x547D,0x540D,0x6587,0x4EF6,'.','t','x','t'}; /* 重命名文件.txt */
    static const WCHAR wsubfile[] = {'I','N','S','I','D','E','.','B','I','N'};
    if (!img) return 1;
    memset(img, 0, img_size);
    img[0] = 0xEB; img[1] = 0x3C; img[2] = 0x90;
    memcpy(img + 3, "NT10RW  ", 8);
    vf_w16(img + 11, (u16)bps);
    img[13] = 1;
    vf_w16(img + 14, 1);
    img[16] = 1;
    vf_w16(img + 17, 64);
    vf_w16(img + 19, (u16)total_sec);
    img[21] = 0xF8;
    vf_w16(img + 22, 1);
    vf_w16(img + 24, 32);
    vf_w16(img + 26, 64);
    img[36] = 0x80;
    img[38] = 0x29;
    memcpy(img + 43, "NT10RW     ", 11);
    memcpy(img + 54, "FAT12   ", 8);
    img[510] = 0x55; img[511] = 0xAA;
    {
        u8 *fat = img + bps;
        vfat_st_set_fat12(fat, 0, 0xFF8);
        vfat_st_set_fat12(fat, 1, 0xFFF);
    }
    st = nt10_vfat_mount(img, img_size, &vol);
    if (st != 0 || vol.fat_type != 12) ok = 0;

    /* 1) create file with UTF-16 LFN, write 600 bytes (2 clusters), read back */
    if (ok) {
        st = nt10_vfat_create(&vol, wfile, 8, 0, VFAT_ATTR_ARCHIVE);
        if (st != 0) ok = 0;
    }
    if (ok) {
        st = nt10_vfat_open_w(&vol, wfile, 8, &e);
        if (st != 0 || e.is_dir || e.size != 0 || e.slot_count < 2) ok = 0;
        if (ok && e.slot_off < vol.root_off) ok = 0;
    }
    if (ok) {
        for (i = 0; i < sizeof(buf); i++) buf[i] = (u8)(i * 7 + 3);
        st = nt10_vfat_write(&vol, wfile, 8, 0, buf, 600, &got);
        if (st != 0 || got != 600) ok = 0;
    }
    if (ok) {
        u8 out[700];
        st = nt10_vfat_open_w(&vol, wfile, 8, &e);
        if (st != 0 || e.size != 600 || e.first_cluster < 2) ok = 0;
        else if (nt10_vfat_read(&vol, &e, 0, out, 700, &got) != 0 ||
                 got != 600 || !vf_mem_eq(out, buf, 600)) ok = 0;
    }
    if (ok) {
        nt10_vfat_dirent tmp;
        st = nt10_vfat_enum_dir_w(&vol, L"", 0, 0, &tmp);
        if (st != 0 || tmp.wname_len != 8 ||
            !vfat_ci_eq_w(tmp.wname, tmp.wname_len, wfile, 8) ||
            tmp.slot_off == 0) ok = 0;
    }
    /* 2) overwrite in-place, sparse write past EOF, truncate shrink/extend */
    if (ok) {
        u8 patch[5] = {9, 8, 7, 6, 5};
        u8 out[1010];
        st = nt10_vfat_write(&vol, wfile, 8, 10, patch, 5, &got);
        if (st != 0 || got != 5) ok = 0;
        if (ok) memcpy(buf + 10, patch, 5);
        if (ok) {
            st = nt10_vfat_open_w(&vol, wfile, 8, &e);
            if (st != 0 || e.size != 600) ok = 0;
            else if (nt10_vfat_read(&vol, &e, 0, out, 600, &got) != 0 ||
                     got != 600 || !vf_mem_eq(out, buf, 600)) ok = 0;
        }
        if (ok) {
            u8 tail[4] = {1, 2, 3, 4};
            st = nt10_vfat_write(&vol, wfile, 8, 1000, tail, 4, &got);
            if (st != 0 || got != 4) ok = 0;
        }
        if (ok) {
            st = nt10_vfat_open_w(&vol, wfile, 8, &e);
            if (st != 0 || e.size != 1004) ok = 0;
            else if (nt10_vfat_read(&vol, &e, 0, out, 1004, &got) != 0 ||
                     got != 1004) ok = 0;
            else {
                for (i = 600; i < 1000; i++) if (out[i] != 0) { ok = 0; break; }
                if (ok && (out[1000] != 1 || out[1003] != 4)) ok = 0;
            }
        }
        if (ok) {
            st = nt10_vfat_truncate(&vol, wfile, 8, 300);
            if (st != 0) ok = 0;
            st = nt10_vfat_open_w(&vol, wfile, 8, &e);
            if (st != 0 || e.size != 300) ok = 0;
            else if (nt10_vfat_read(&vol, &e, 0, out, 400, &got) != 0 ||
                     got != 300 || !vf_mem_eq(out, buf, 300)) ok = 0;
        }
        if (ok) {
            st = nt10_vfat_truncate(&vol, wfile, 8, 0);
            if (st != 0) ok = 0;
            st = nt10_vfat_open_w(&vol, wfile, 8, &e);
            if (st != 0 || e.size != 0 || e.first_cluster != 0) ok = 0;
        }
    }
    /* 3) directories: create, non-empty delete rejected, child create/write/delete */
    if (ok) {
        nt10_vfat_entry d;
        st = nt10_vfat_create(&vol, wdir, 5, 1, VFAT_ATTR_DIR);
        if (st != 0) ok = 0;
        if (ok) {
            st = nt10_vfat_open_w(&vol, wdir, 5, &d);
            if (st != 0 || !d.is_dir || d.first_cluster < 2) ok = 0;
        }
        if (ok) {
            WCHAR subpath[20];
            u32 n = 0;
            for (i = 0; i < 5; i++) subpath[n++] = wdir[i];
            subpath[n++] = '\\';
            for (i = 0; i < 9; i++) subpath[n++] = wsubfile[i];
            st = nt10_vfat_create(&vol, subpath, n, 0, VFAT_ATTR_ARCHIVE);
            if (st != 0) ok = 0;
            if (ok) {
                st = nt10_vfat_write(&vol, subpath, n, 0, "INSIDE", 6, &got);
                if (st != 0 || got != 6) ok = 0;
            }
            if (ok) {
                st = nt10_vfat_delete(&vol, wdir, 5);
                if (st != STATUS_DIRECTORY_NOT_EMPTY) ok = 0;
                st = nt10_vfat_delete(&vol, subpath, n);
                if (st != 0) ok = 0;
                st = nt10_vfat_delete(&vol, wdir, 5);
                if (st != 0) ok = 0;
            }
        }
    }
    /* 4) rename to a new UTF-16 LFN, verify content, delete, verify gone */
    if (ok) {
        st = nt10_vfat_create(&vol, L"OLD.TXT", 7, 0, VFAT_ATTR_ARCHIVE);
        if (st != 0) ok = 0;
        if (ok) {
            st = nt10_vfat_write(&vol, L"OLD.TXT", 7, 0, "RENAME-DATA", 11, &got);
            if (st != 0 || got != 11) ok = 0;
        }
        if (ok) {
            st = nt10_vfat_rename(&vol, L"OLD.TXT", 7, wren, 9, 0);
            if (st != 0) ok = 0;
        }
        if (ok) {
            u8 out[16];
            nt10_vfat_entry miss;
            if (nt10_vfat_open_w(&vol, L"OLD.TXT", 7, &miss) == 0) ok = 0;
            st = nt10_vfat_open_w(&vol, wren, 9, &e);
            if (st != 0 || e.size != 11) ok = 0;
            else if (nt10_vfat_read(&vol, &e, 0, out, sizeof(out), &got) != 0 ||
                     got != 11 || !vf_mem_eq(out, (const u8 *)"RENAME-DATA", 11)) ok = 0;
        }
        if (ok) {
            st = nt10_vfat_delete(&vol, wren, 9);
            if (st != 0) ok = 0;
            if (st == 0) {
                st = nt10_vfat_open_w(&vol, wren, 9, &e);
                if (st == 0) ok = 0;
            }
        }
    }
    /* 5) rename the original LFN file to short name and case-only rename back */
    if (ok) {
        st = nt10_vfat_rename(&vol, wfile, 8, L"REPORT.TXT", 10, 0);
        if (st != 0) ok = 0;
        if (ok) {
            st = nt10_vfat_rename(&vol, L"REPORT.TXT", 10, L"report.txt", 10, 0);
            if (st != 0) ok = 0;
        }
        if (ok) {
            st = nt10_vfat_open_w(&vol, L"report.txt", 10, &e);
            if (st != 0) ok = 0;
            st = nt10_vfat_open_w(&vol, L"REPORT.TXT", 10, &e);
            if (st != 0) ok = 0;
        }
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
    if (vfat_st_rw() != 0) ok = 0;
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
