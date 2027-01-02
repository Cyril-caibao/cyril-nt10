/* reactos_vfat.h — NT10 FAT12/16/32 (VFAT/LFN) read-write filesystem core.
 * Selective port of ReactOS vfat BPB/FAT/directory logic for NT10. */
#ifndef NT10_REACTOS_VFAT_H
#define NT10_REACTOS_VFAT_H

typedef struct nt10_vfat_vol {
    u8 *img;            /* mutable in-memory volume image */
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
    u8 attrs;
    u32 name_len;
    WCHAR name[256];
    u64 slot_off;        /* absolute byte offset of the SFN directory entry */
    u64 slot_offs[21];   /* LFN entry slots followed by the SFN slot */
    u32 slot_count;
    u64 create_ft;       /* FILETIME derived from the FAT date/time fields */
    u64 access_ft;
    u64 write_ft;
} nt10_vfat_entry;

#define NT10_VFAT_NO_MORE_FILES 0x80000006u

typedef struct nt10_vfat_dirent {
    char name[256];      /* legacy ASCII view (non-ASCII shown as '?') */
    u32 name_len;
    WCHAR wname[256];    /* exact UTF-16 long name */
    u32 wname_len;
    u32 size;
    u32 first_cluster;
    u64 slot_off;        /* absolute byte offset of the SFN entry */
    u8 attrs;
    u8 is_dir;
    u64 create_ft;
    u64 access_ft;
    u64 write_ft;
} nt10_vfat_dirent;

u32 nt10_vfat_mount(const void *image, u64 size, nt10_vfat_vol *vol);
u32 nt10_vfat_open(const nt10_vfat_vol *vol, const char *path, nt10_vfat_entry *out);
u32 nt10_vfat_open_w(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                     nt10_vfat_entry *out);
u32 nt10_vfat_read(const nt10_vfat_vol *vol, const nt10_vfat_entry *entry,
                   u64 offset, void *buf, u32 len, u32 *out_len);
u32 nt10_vfat_enum_dir(const nt10_vfat_vol *vol, const char *path, u32 index,
                       nt10_vfat_dirent *out);
u32 nt10_vfat_enum_dir_w(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                         u32 index, nt10_vfat_dirent *out);

/* Round 38 read-write operations (in-memory image, FAT mirrors kept in sync). */
u32 nt10_vfat_create(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                     u8 is_dir, u8 attrs);
u32 nt10_vfat_delete(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len);
u32 nt10_vfat_dir_is_empty(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                           int *is_empty);
u32 nt10_vfat_rename(const nt10_vfat_vol *vol,
                     const WCHAR *oldpath, u32 old_len,
                     const WCHAR *newpath, u32 new_len, int replace);
u32 nt10_vfat_write(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                    u64 offset, const void *buf, u32 len, u32 *out_len);
u32 nt10_vfat_truncate(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                       u64 new_size);
u32 nt10_vfat_set_attrs(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                        u32 attrs);
#define NT10_VFAT_TIME_CREATE 1u
#define NT10_VFAT_TIME_ACCESS 2u
#define NT10_VFAT_TIME_WRITE  4u
u32 nt10_vfat_set_times(const nt10_vfat_vol *vol, const WCHAR *path, u32 path_len,
                        u32 mask, u64 create_ft, u64 access_ft, u64 write_ft);
u64 nt10_vfat_now_filetime(void);
u64 nt10_vfat_dos_to_filetime(u16 date, u16 time);
void nt10_vfat_filetime_to_dos(u64 ft, u16 *date, u16 *time);

int reactos_vfat_selftest(void);

#endif
