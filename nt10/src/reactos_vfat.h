/* reactos_vfat.h — NT10 read-only FAT12/16/32 (VFAT/LFN) filesystem parser.
 * Selective port of ReactOS vfat BPB/FAT/directory logic for NT10. */
#ifndef NT10_REACTOS_VFAT_H
#define NT10_REACTOS_VFAT_H

typedef struct nt10_vfat_vol {
    const u8 *img;
    u64 size;
    u32 bps;            /* bytes per sector */
    u32 spc;            /* sectors per cluster */
    u32 reserved;       /* reserved sectors before first FAT */
    u32 nfats;          /* number of FATs */
    u32 root_entries;   /* fixed root directory entries (FAT12/16) */
    u32 total_sec;
    u32 spf;            /* sectors per FAT */
    u32 fat_type;       /* 12, 16 or 32 */
    u32 nclusters;      /* data clusters (cluster numbers 2..nclusters+1) */
    u32 root_cluster;   /* FAT32 root directory cluster */
    u64 fat_off;        /* byte offset of first FAT */
    u64 root_off;       /* byte offset of fixed root dir (FAT12/16) */
    u32 root_bytes;
    u64 data_off;       /* byte offset of cluster 2 */
} nt10_vfat_vol;

typedef struct nt10_vfat_entry {
    u32 first_cluster;
    u32 size;
    u8 is_dir;
} nt10_vfat_entry;

#define NT10_VFAT_NO_MORE_FILES 0x80000006u

typedef struct nt10_vfat_dirent {
    char name[256];
    u32 name_len;
    u32 size;
    u32 first_cluster;
    u8 attrs;
    u8 is_dir;
} nt10_vfat_dirent;

u32 nt10_vfat_mount(const void *image, u64 size, nt10_vfat_vol *vol);
u32 nt10_vfat_open(const nt10_vfat_vol *vol, const char *path, nt10_vfat_entry *out);
u32 nt10_vfat_read(const nt10_vfat_vol *vol, const nt10_vfat_entry *entry,
                   u64 offset, void *buf, u32 len, u32 *out_len);
u32 nt10_vfat_enum_dir(const nt10_vfat_vol *vol, const char *path, u32 index,
                       nt10_vfat_dirent *out);
int reactos_vfat_selftest(void);

#endif
