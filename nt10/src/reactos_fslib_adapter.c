/* reactos_fslib_adapter.c — NT10 kernel-side adapter + selftests for the
 * unmodified ReactOS sdk/lib/fslib cdfslib and vfatxlib libraries (Batch 6).
 * The whole fslib tree is copied under src/reactos_fslib_full/; cdfslib is
 * fully compiled, vfatxlib compiles and formats a real FATX volume through
 * the NT10 kernel I/O manager bridge. Other fslib sub-libraries (btrfslib,
 * ext2lib, ntfslib, vfatlib) are preserved in-tree for later batches. */
#include "reactos_fslib_full/reactos_fslib_port.h"
#include "reactos_fslib_full/vfatxlib/vfatxlib.h"
#define __REACTOS__ 1
#include "reactos_fslib_full/drivers_btrfs/btrfs.h"
#undef __REACTOS__
extern u32 calc_crc32c_sw(u32 seed, u8 *msg, u32 len);

extern void *nt10_io_file_from_handle(u64 handle);
extern int nt10_io_sys_create(const char *low_path, u64 access, u64 share, u64 disp,
                              u64 opts, u64 attrs, u64 *out_handle, u64 *out_info);
extern int nt10_io_read(void *fo, i64 *offset_ptr, void *buf, u32 len, u32 *done);
extern int nt10_io_write(void *fo, i64 *offset_ptr, void *buf, u32 len, u32 *done);
extern int nt10_io_close_handle(u64 handle);

/* cdfslib exports (no public header in ReactOS). */
BOOLEAN NTAPI CdfsFormat(IN PUNICODE_STRING DriveRoot, IN PFMIFSCALLBACK Callback,
                         IN BOOLEAN QuickFormat, IN BOOLEAN BackwardCompatible,
                         IN MEDIA_TYPE MediaType, IN PUNICODE_STRING Label,
                         IN ULONG ClusterSize);
BOOLEAN NTAPI CdfsChkdsk(IN PUNICODE_STRING DriveRoot, IN PFMIFSCALLBACK Callback,
                         IN BOOLEAN FixErrors, IN BOOLEAN Verbose,
                         IN BOOLEAN CheckOnlyIfDirty, IN BOOLEAN ScanDrive,
                         IN PVOID pUnknown1, IN PVOID pUnknown2,
                         IN PVOID pUnknown3, IN PVOID pUnknown4,
                         IN PULONG ExitStatus);

BOOLEAN NTAPI Ext2Format(IN PUNICODE_STRING DriveRoot, IN PFMIFSCALLBACK Callback,
                         IN BOOLEAN QuickFormat, IN BOOLEAN BackwardCompatible,
                         IN MEDIA_TYPE MediaType, IN PUNICODE_STRING Label,
                         IN ULONG ClusterSize);

/* vfatlib exports (no public prototype in the ReactOS header). */
BOOLEAN NTAPI VfatFormat(IN PUNICODE_STRING DriveRoot, IN PFMIFSCALLBACK Callback,
                         IN BOOLEAN QuickFormat, IN BOOLEAN BackwardCompatible,
                         IN MEDIA_TYPE MediaType, IN PUNICODE_STRING Label,
                         IN ULONG ClusterSize);
BOOLEAN NTAPI VfatChkdsk(IN PUNICODE_STRING DriveRoot, IN PFMIFSCALLBACK Callback,
                         IN BOOLEAN FixErrors, IN BOOLEAN Verbose,
                         IN BOOLEAN CheckOnlyIfDirty, IN BOOLEAN ScanDrive,
                         IN PVOID pUnknown1, IN PVOID pUnknown2,
                         IN PVOID pUnknown3, IN PVOID pUnknown4,
                         IN PULONG ExitStatus);

/* ReactOS fslib/ntfslib exports (no public header declaration). */
BOOLEAN NTAPI NtfsFormat(IN PUNICODE_STRING DriveRoot, IN PFMIFSCALLBACK Callback,
                         IN BOOLEAN QuickFormat, IN BOOLEAN BackwardCompatible,
                         IN MEDIA_TYPE MediaType, IN PUNICODE_STRING Label,
                         IN ULONG ClusterSize);
BOOLEAN NTAPI NtfsChkdsk(IN PUNICODE_STRING DriveRoot, IN PFMIFSCALLBACK Callback,
                         IN BOOLEAN FixErrors, IN BOOLEAN Verbose,
                         IN BOOLEAN CheckOnlyIfDirty, IN BOOLEAN ScanDrive,
                         IN PVOID pUnknown1, IN PVOID pUnknown2,
                         IN PVOID pUnknown3, IN PVOID pUnknown4,
                         IN PULONG ExitStatus);

/* ReactOS fslib/btrfslib exports (no public header declaration). */
BOOLEAN NTAPI BtrfsFormat(IN PUNICODE_STRING DriveRoot, IN PFMIFSCALLBACK Callback,
                          IN BOOLEAN QuickFormat, IN BOOLEAN BackwardCompatible,
                          IN MEDIA_TYPE MediaType, IN PUNICODE_STRING Label,
                          IN ULONG ClusterSize);

/* Raw disk geometry exposed to VfatxFormat() for the test volume. */
#define VFATX_DISK_SECTORS 2048u /* 1 MiB, 512-byte sectors */
#define VFATX_DISK_BYTES   ((u64)VFATX_DISK_SECTORS * 512u)

/* ---- Sparse virtual block device for large-filesystem selftests --------
 * NT10's kernel heap is only 4 MiB and RAMFS keeps whole files in memory.
 * NTFS/Btrfs formatting allocates multi-MB zero/metadata regions, so their
 * selftests use a sparse 1 KiB-block virtual disk instead: zero blocks are
 * dropped and only non-zero blocks are retained. Reads of holes return zero.
 * This is a test block device only; it does not change any fs library code. */
#define SPARSE_BLK_SIZE      1024u
#define SPARSE_MAX_BLOCKS    1024u
#define SPARSE_MAX_DISKS     2u
#define SPARSE_MAX_HANDLES   4u
#define SPARSE_HANDLE_MAGIC  0x535041524B000000ULL
#define SPARSE_NTFS_DISK_ID  0u
#define SPARSE_BTRFS_DISK_ID 1u
#define SPARSE_NTFS_BYTES    (16ULL * 1024 * 1024)   /* 16 MiB */
#define SPARSE_BTRFS_BYTES   (80ULL * 1024 * 1024)   /* 80 MiB: fits both superblocks (0x10000, 0x4000000) */

typedef struct {
    u64 block;
    u8 *data;
} SparseBlock;

typedef struct {
    int present;
    u64 size;
    u8 partition_type;
    u32 nblocks;
    SparseBlock blocks[SPARSE_MAX_BLOCKS];
} SparseDisk;

typedef struct {
    int used;
    u32 disk_id;
} SparseHandle;

static SparseDisk g_sparse_disks[SPARSE_MAX_DISKS];
static SparseHandle g_sparse_handles[SPARSE_MAX_HANDLES];

static int sparse_contains(const char *hay, const char *needle)
{
    u32 i, j;
    if (!hay || !needle) return 0;
    for (i = 0; hay[i]; i++) {
        for (j = 0; needle[j] && hay[i + j] == needle[j]; j++) {}
        if (!needle[j]) return 1;
    }
    return 0;
}

static int sparse_path_id(const char *low)
{
    if (sparse_contains(low, "ntfs_sparse.img")) return (int)SPARSE_NTFS_DISK_ID;
    if (sparse_contains(low, "btrfs_sparse.img")) return (int)SPARSE_BTRFS_DISK_ID;
    return -1;
}

static void sparse_reset_disk(u32 id)
{
    SparseDisk *d;
    u32 i;
    if (id >= SPARSE_MAX_DISKS) return;
    d = &g_sparse_disks[id];
    if (d->present) {
        for (i = 0; i < d->nblocks; i++)
            if (d->blocks[i].data)
                RtlFreeHeap(RtlGetProcessHeap(), 0, d->blocks[i].data);
    }
    memset(d, 0, sizeof(*d));
    d->present = 1;
    if (id == SPARSE_NTFS_DISK_ID) {
        d->size = SPARSE_NTFS_BYTES;
        d->partition_type = PARTITION_IFS;
    } else {
        d->size = SPARSE_BTRFS_BYTES;
        d->partition_type = 0x83; /* Linux native */
    }
}

static SparseBlock *sparse_find_block(SparseDisk *d, u64 block)
{
    u32 i;
    for (i = 0; i < d->nblocks; i++)
        if (d->blocks[i].block == block) return &d->blocks[i];
    return NULL;
}

static int sparse_block_all_zero(const u8 *p, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (p[i] != 0) return 0;
    return 1;
}

static void sparse_remove_block(SparseDisk *d, u32 idx)
{
    if (idx >= d->nblocks) return;
    if (d->blocks[idx].data)
        RtlFreeHeap(RtlGetProcessHeap(), 0, d->blocks[idx].data);
    d->blocks[idx] = d->blocks[d->nblocks - 1];
    d->nblocks--;
}

static int sparse_read_disk(u32 id, u64 off, void *buf, u32 len)
{
    SparseDisk *d;
    u8 *out = (u8 *)buf;
    if (id >= SPARSE_MAX_DISKS || !buf) return -1;
    d = &g_sparse_disks[id];
    if (!d->present) return -1;
    if (off > d->size || (u64)len > d->size - off) return -1;
    memset(out, 0, len);
    while (len) {
        u64 bi = off / SPARSE_BLK_SIZE;
        u32 bo = (u32)(off % SPARSE_BLK_SIZE);
        u32 n = SPARSE_BLK_SIZE - bo;
        SparseBlock *b;
        if (n > len) n = len;
        b = sparse_find_block(d, bi);
        if (b) memcpy(out, b->data + bo, n);
        off += n; out += n; len -= n;
    }
    return 0;
}

static int sparse_write_disk(u32 id, u64 off, const void *buf, u32 len)
{
    SparseDisk *d;
    const u8 *in = (const u8 *)buf;
    if (id >= SPARSE_MAX_DISKS) return -1;
    d = &g_sparse_disks[id];
    if (!d->present) return -1;
    if (!buf && len) return -1;
    if (off > d->size || (u64)len > d->size - off) return -1;
    while (len) {
        u64 bi = off / SPARSE_BLK_SIZE;
        u32 bo = (u32)(off % SPARSE_BLK_SIZE);
        u32 n = SPARSE_BLK_SIZE - bo;
        SparseBlock *b;
        if (n > len) n = len;
        b = sparse_find_block(d, bi);
        if (sparse_block_all_zero(in, n)) {
            if (b) {
                if (bo == 0 && n == SPARSE_BLK_SIZE) {
                    sparse_remove_block(d, (u32)(b - d->blocks));
                } else {
                    memset(b->data + bo, 0, n);
                    if (sparse_block_all_zero(b->data, SPARSE_BLK_SIZE)) {
                        sparse_remove_block(d, (u32)(b - d->blocks));
                    }
                }
            }
        } else {
            u32 idx;
            if (!b) {
                if (d->nblocks >= SPARSE_MAX_BLOCKS) return -1;
                b = &d->blocks[d->nblocks];
                b->data = (u8 *)RtlAllocateHeap(RtlGetProcessHeap(), 0, SPARSE_BLK_SIZE);
                if (!b->data) return -1;
                memset(b->data, 0, SPARSE_BLK_SIZE);
                b->block = bi;
                idx = d->nblocks;
                d->nblocks++;
                b = &d->blocks[idx];
            }
            memcpy(b->data + bo, in, n);
            if (sparse_block_all_zero(b->data, SPARSE_BLK_SIZE)) {
                sparse_remove_block(d, (u32)(b - d->blocks));
            }
        }
        off += n; in += n; len -= n;
    }
    return 0;
}

static HANDLE sparse_alloc_handle(int disk_id)
{
    SparseHandle *sh;
    u32 i;
    if (disk_id < 0 || (u32)disk_id >= SPARSE_MAX_DISKS) return NULL;
    if (!g_sparse_disks[disk_id].present) sparse_reset_disk((u32)disk_id);
    for (i = 0; i < SPARSE_MAX_HANDLES; i++) {
        sh = &g_sparse_handles[i];
        if (!sh->used) {
            sh->used = 1;
            sh->disk_id = (u32)disk_id;
            return (HANDLE)(ULONG_PTR)(SPARSE_HANDLE_MAGIC | i);
        }
    }
    return NULL;
}

static SparseHandle *sparse_get_handle(HANDLE h)
{
    u64 v = (u64)(ULONG_PTR)h;
    u32 idx;
    if ((v & ~0xFULL) != SPARSE_HANDLE_MAGIC) return NULL;
    idx = (u32)(v & 0xFULL);
    if (idx >= SPARSE_MAX_HANDLES || !g_sparse_handles[idx].used) return NULL;
    return &g_sparse_handles[idx];
}

NTSTATUS nt10_fslib_InitializeObjectAttributes(POBJECT_ATTRIBUTES oa,
                                               UNICODE_STRING *name,
                                               ULONG attrs, HANDLE root,
                                               PVOID sd)
{
    if (!oa) return STATUS_INVALID_PARAMETER;
    oa->Length = sizeof(OBJECT_ATTRIBUTES);
    oa->_pad0 = 0;
    oa->RootDirectory = root;
    oa->ObjectName = name;
    oa->Attributes = attrs;
    oa->_pad1 = 0;
    oa->SecurityDescriptor = sd;
    oa->SecurityQualityOfService = NULL;
    return STATUS_SUCCESS;
}

static void vfatx_oa_to_lower_ascii(const UNICODE_STRING *us, char *out, u32 cap)
{
    u32 i, n = 0;
    if (cap == 0) return;
    if (us && us->Buffer) {
        u32 chars = (u32)(us->Length / sizeof(WCHAR));
        for (i = 0; i < chars && n + 1 < cap; i++) {
            WCHAR c = us->Buffer[i];
            out[n++] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)(c & 0x7F);
        }
    }
    out[n] = 0;
}

NTSTATUS nt10_fslib_NtOpenFile(PHANDLE FileHandle, ULONG DesiredAccess,
                               POBJECT_ATTRIBUTES ObjectAttributes,
                               PIO_STATUS_BLOCK IoStatusBlock,
                               ULONG ShareAccess, ULONG OpenOptions)
{
    char low[260];
    u64 h = 0, info = 0;
    u32 disp;
    NTSTATUS st;
    if (!FileHandle) return STATUS_INVALID_PARAMETER;
    *FileHandle = NULL;
    if (!ObjectAttributes || !ObjectAttributes->ObjectName)
        return STATUS_INVALID_PARAMETER;
    vfatx_oa_to_lower_ascii(ObjectAttributes->ObjectName, low, sizeof(low));
    if (!low[0]) return STATUS_INVALID_PARAMETER;
    {
        int sid = sparse_path_id(low);
        if (sid >= 0) {
            HANDLE sh = sparse_alloc_handle(sid);
            st = sh ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
            if (IoStatusBlock) {
                IoStatusBlock->Status = st;
                IoStatusBlock->Information = NT_SUCCESS(st) ? FILE_OPENED : 0;
            }
            if (NT_SUCCESS(st)) *FileHandle = sh;
            return st;
        }
    }
    disp = (DesiredAccess & (FILE_WRITE_DATA | FILE_APPEND_DATA | GENERIC_WRITE)) ? FILE_OVERWRITE_IF : FILE_OPEN;
    st = (NTSTATUS)nt10_io_sys_create(low, (u64)DesiredAccess, (u64)ShareAccess, disp,
                                      (u64)OpenOptions, 0x80u, &h, &info);
    if (IoStatusBlock) {
        IoStatusBlock->Status = st;
        IoStatusBlock->Information = NT_SUCCESS(st) ? info : 0;
    }
    if (NT_SUCCESS(st)) *FileHandle = (HANDLE)(ULONG_PTR)h;
    return st;
}

NTSTATUS nt10_fslib_NtDeviceIoControlFile(HANDLE FileHandle, HANDLE Event,
                                          PVOID ApcRoutine, PVOID ApcContext,
                                          PIO_STATUS_BLOCK IoStatusBlock,
                                          ULONG IoControlCode, PVOID InputBuffer,
                                          ULONG InputBufferLength,
                                          PVOID OutputBuffer,
                                          ULONG OutputBufferLength)
{
    NTSTATUS st = STATUS_INVALID_DEVICE_REQUEST;
    SparseHandle *sh = sparse_get_handle(FileHandle);
    (void)Event; (void)ApcRoutine; (void)ApcContext;
    (void)InputBuffer; (void)InputBufferLength;
    if (!sh && !nt10_io_file_from_handle((u64)(ULONG_PTR)FileHandle))
        return STATUS_INVALID_HANDLE;
    if (sh) {
        SparseDisk *d = &g_sparse_disks[sh->disk_id];
        if (IoControlCode == IOCTL_DISK_GET_DRIVE_GEOMETRY) {
            DISK_GEOMETRY *g;
            if (!OutputBuffer || OutputBufferLength < sizeof(DISK_GEOMETRY))
                return STATUS_BUFFER_TOO_SMALL;
            g = (DISK_GEOMETRY *)OutputBuffer;
            memset(g, 0, sizeof(*g));
            g->Cylinders.u.LowPart = (ULONG)((d->size / 512u) / (1u * 63u));
            g->Cylinders.u.HighPart = 0;
            g->MediaType = FixedMedia;
            g->TracksPerCylinder = 1;
            g->SectorsPerTrack = 63;
            g->BytesPerSector = 512;
            st = STATUS_SUCCESS;
        } else if (IoControlCode == IOCTL_DISK_GET_LENGTH_INFO) {
            GET_LENGTH_INFORMATION *li;
            if (!OutputBuffer || OutputBufferLength < sizeof(GET_LENGTH_INFORMATION))
                return STATUS_BUFFER_TOO_SMALL;
            li = (GET_LENGTH_INFORMATION *)OutputBuffer;
            li->Length.QuadPart = (LONGLONG)d->size;
            st = STATUS_SUCCESS;
        } else if (IoControlCode == IOCTL_DISK_GET_PARTITION_INFO) {
            PARTITION_INFORMATION *pi;
            if (!OutputBuffer || OutputBufferLength < sizeof(PARTITION_INFORMATION))
                return STATUS_BUFFER_TOO_SMALL;
            pi = (PARTITION_INFORMATION *)OutputBuffer;
            memset(pi, 0, sizeof(*pi));
            pi->StartingOffset.QuadPart = 0;
            pi->PartitionLength.QuadPart = (LONGLONG)d->size;
            pi->PartitionNumber = 1;
            pi->PartitionType = d->partition_type;
            pi->RecognizedPartition = TRUE;
            st = STATUS_SUCCESS;
        } else if (IoControlCode == IOCTL_DISK_GET_PARTITION_INFO_EX) {
            PARTITION_INFORMATION_EX *pi;
            if (!OutputBuffer || OutputBufferLength < sizeof(PARTITION_INFORMATION_EX))
                return STATUS_BUFFER_TOO_SMALL;
            pi = (PARTITION_INFORMATION_EX *)OutputBuffer;
            memset(pi, 0, sizeof(*pi));
            pi->PartitionStyle = PARTITION_STYLE_MBR;
            pi->StartingOffset.QuadPart = 0;
            pi->PartitionLength.QuadPart = (LONGLONG)d->size;
            pi->PartitionNumber = 1;
            pi->Mbr.PartitionType = d->partition_type;
            pi->Mbr.RecognizedPartition = TRUE;
            st = STATUS_SUCCESS;
        }
        if (IoStatusBlock) {
            IoStatusBlock->Status = st;
            IoStatusBlock->Information = NT_SUCCESS(st) ? OutputBufferLength : 0;
        }
        return st;
    }
    if (IoControlCode == IOCTL_DISK_GET_DRIVE_GEOMETRY) {
        DISK_GEOMETRY *g;
        if (!OutputBuffer || OutputBufferLength < sizeof(DISK_GEOMETRY))
            return STATUS_BUFFER_TOO_SMALL;
        g = (DISK_GEOMETRY *)OutputBuffer;
        memset(g, 0, sizeof(*g));
        g->Cylinders.u.LowPart = VFATX_DISK_SECTORS / (1u * 63u);
        g->Cylinders.u.HighPart = 0;
        g->MediaType = FixedMedia;
        g->TracksPerCylinder = 1;
        g->SectorsPerTrack = 63;
        g->BytesPerSector = 512;
        st = STATUS_SUCCESS;
    } else if (IoControlCode == IOCTL_DISK_GET_LENGTH_INFO) {
        GET_LENGTH_INFORMATION *li;
        if (!OutputBuffer || OutputBufferLength < sizeof(GET_LENGTH_INFORMATION))
            return STATUS_BUFFER_TOO_SMALL;
        li = (GET_LENGTH_INFORMATION *)OutputBuffer;
        li->Length.QuadPart = (LONGLONG)VFATX_DISK_BYTES;
        st = STATUS_SUCCESS;
    } else if (IoControlCode == IOCTL_DISK_GET_PARTITION_INFO) {
        PARTITION_INFORMATION *p;
        if (!OutputBuffer || OutputBufferLength < sizeof(PARTITION_INFORMATION))
            return STATUS_BUFFER_TOO_SMALL;
        p = (PARTITION_INFORMATION *)OutputBuffer;
        memset(p, 0, sizeof(*p));
        p->StartingOffset.QuadPart = 0;
        p->PartitionLength.QuadPart = (LONGLONG)VFATX_DISK_BYTES;
        p->HiddenSectors = 0;
        p->PartitionNumber = 1;
        p->PartitionType = PARTITION_FAT_12;
        p->BootIndicator = FALSE;
        p->RecognizedPartition = TRUE;
        p->RewritePartition = FALSE;
        st = STATUS_SUCCESS;
    } else if (IoControlCode == IOCTL_DISK_GET_PARTITION_INFO_EX) {
        PARTITION_INFORMATION_EX *p;
        if (!OutputBuffer || OutputBufferLength < sizeof(PARTITION_INFORMATION_EX))
            return STATUS_BUFFER_TOO_SMALL;
        p = (PARTITION_INFORMATION_EX *)OutputBuffer;
        memset(p, 0, sizeof(*p));
        p->PartitionStyle = PARTITION_STYLE_MBR;
        p->StartingOffset.QuadPart = 0;
        p->PartitionLength.QuadPart = (LONGLONG)VFATX_DISK_BYTES;
        p->PartitionNumber = 1;
        p->RewritePartition = FALSE;
        p->Mbr.PartitionType = PARTITION_FAT_12;
        p->Mbr.BootIndicator = FALSE;
        p->Mbr.RecognizedPartition = TRUE;
        p->Mbr.HiddenSectors = 0;
        st = STATUS_SUCCESS;
    }
    if (IoStatusBlock) {
        IoStatusBlock->Status = st;
        IoStatusBlock->Information = NT_SUCCESS(st) ? OutputBufferLength : 0;
    }
    return st;
}

NTSTATUS nt10_fslib_NtWriteFile(HANDLE FileHandle, HANDLE Event,
                                PVOID ApcRoutine, PVOID ApcContext,
                                PIO_STATUS_BLOCK IoStatusBlock, PVOID Buffer,
                                ULONG Length, PLARGE_INTEGER ByteOffset,
                                PVOID Key)
{
    SparseHandle *sh = sparse_get_handle(FileHandle);
    void *fo;
    i64 off = 0;
    u32 done = 0;
    NTSTATUS st;
    (void)Event; (void)ApcRoutine; (void)ApcContext; (void)Key;
    if (sh) {
        if (!ByteOffset) return STATUS_INVALID_PARAMETER;
        off = (i64)ByteOffset->QuadPart;
        if (off < 0 || sparse_write_disk(sh->disk_id, (u64)off, Buffer, Length) != 0)
            return STATUS_END_OF_FILE;
        if (IoStatusBlock) { IoStatusBlock->Status = STATUS_SUCCESS; IoStatusBlock->Information = Length; }
        return STATUS_SUCCESS;
    }
    fo = nt10_io_file_from_handle((u64)(ULONG_PTR)FileHandle);
    if (!fo) return STATUS_INVALID_HANDLE;
    if (ByteOffset) off = (i64)ByteOffset->QuadPart;
    st = (NTSTATUS)nt10_io_write(fo, &off, Buffer, Length, &done);
    if (IoStatusBlock) {
        IoStatusBlock->Status = st;
        IoStatusBlock->Information = NT_SUCCESS(st) ? done : 0;
    }
    return st;
}

NTSTATUS nt10_fslib_NtCreateFile(PHANDLE FileHandle, ULONG DesiredAccess,
                                 POBJECT_ATTRIBUTES ObjectAttributes,
                                 PIO_STATUS_BLOCK IoStatusBlock,
                                 void *AllocationSize, ULONG FileAttributes,
                                 ULONG ShareAccess, ULONG CreateDisposition,
                                 ULONG CreateOptions, PVOID EaBuffer,
                                 ULONG EaLength)
{
    char low[260];
    u64 h = 0, info = 0;
    u32 disp, try2 = 0;
    NTSTATUS st;
    (void)AllocationSize; (void)EaBuffer; (void)EaLength;
    if (!FileHandle) return STATUS_INVALID_PARAMETER;
    *FileHandle = NULL;
    if (!ObjectAttributes || !ObjectAttributes->ObjectName)
        return STATUS_INVALID_PARAMETER;
    vfatx_oa_to_lower_ascii(ObjectAttributes->ObjectName, low, sizeof(low));
    if (!low[0]) return STATUS_INVALID_PARAMETER;
    {
        int sid = sparse_path_id(low);
        if (sid >= 0) {
            HANDLE sh = sparse_alloc_handle(sid);
            st = sh ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
            if (IoStatusBlock) {
                IoStatusBlock->Status = st;
                IoStatusBlock->Information = NT_SUCCESS(st) ? FILE_OPENED : 0;
            }
            if (NT_SUCCESS(st)) *FileHandle = sh;
            return st;
        }
    }
    disp = CreateDisposition;
    if (disp < FILE_OPEN || disp > FILE_OVERWRITE_IF)
        disp = FILE_OPEN;
    st = (NTSTATUS)nt10_io_sys_create(low, (u64)DesiredAccess, (u64)ShareAccess, disp,
                                      (u64)CreateOptions, (u64)FileAttributes, &h, &info);
    if (!NT_SUCCESS(st) && disp == FILE_OPEN_IF) {
        try2 = 1;
        st = (NTSTATUS)nt10_io_sys_create(low, (u64)DesiredAccess, (u64)ShareAccess,
                                          FILE_OVERWRITE_IF, (u64)CreateOptions,
                                          (u64)FileAttributes, &h, &info);
    }
    (void)try2;
    if (IoStatusBlock) {
        IoStatusBlock->Status = st;
        IoStatusBlock->Information = NT_SUCCESS(st) ? info : 0;
    }
    if (NT_SUCCESS(st)) *FileHandle = (HANDLE)(ULONG_PTR)h;
    return st;
}

NTSTATUS nt10_fslib_NtReadFile(HANDLE FileHandle, HANDLE Event,
                               PVOID ApcRoutine, PVOID ApcContext,
                               PIO_STATUS_BLOCK IoStatusBlock, PVOID Buffer,
                               ULONG Length, PLARGE_INTEGER ByteOffset,
                               PVOID Key)
{
    SparseHandle *sh = sparse_get_handle(FileHandle);
    void *fo;
    i64 off = 0;
    u32 done = 0;
    NTSTATUS st;
    (void)Event; (void)ApcRoutine; (void)ApcContext; (void)Key;
    if (sh) {
        if (!ByteOffset || !Buffer) return STATUS_INVALID_PARAMETER;
        off = (i64)ByteOffset->QuadPart;
        if (off < 0) return STATUS_INVALID_PARAMETER;
        if ((u64)off >= g_sparse_disks[sh->disk_id].size) {
            memset(Buffer, 0, Length);
        } else if (sparse_read_disk(sh->disk_id, (u64)off, Buffer, Length) != 0) {
            /* Block-device semantics: trailing partial sector reads as zero. */
            u64 avail = g_sparse_disks[sh->disk_id].size - (u64)off;
            u32 n = (avail < Length) ? (u32)avail : Length;
            sparse_read_disk(sh->disk_id, (u64)off, Buffer, n);
            if (n < Length) memset((u8 *)Buffer + n, 0, Length - n);
        }
        if (IoStatusBlock) { IoStatusBlock->Status = STATUS_SUCCESS; IoStatusBlock->Information = Length; }
        return STATUS_SUCCESS;
    }
    fo = nt10_io_file_from_handle((u64)(ULONG_PTR)FileHandle);
    if (!fo) return STATUS_INVALID_HANDLE;
    if (ByteOffset) off = (i64)ByteOffset->QuadPart;
    st = (NTSTATUS)nt10_io_read(fo, &off, Buffer, Length, &done);
    if (NT_SUCCESS(st) && done < Length && Buffer) {
        /* Block-device semantics: reading beyond EOF yields zero-filled sectors. */
        memset((u8 *)Buffer + done, 0, (u64)(Length - done));
        done = Length;
    }
    if (IoStatusBlock) {
        IoStatusBlock->Status = st;
        IoStatusBlock->Information = NT_SUCCESS(st) ? done : 0;
    }
    return st;
}

NTSTATUS nt10_fslib_NtFsControlFile(HANDLE FileHandle, HANDLE Event,
                                    PVOID ApcRoutine, PVOID ApcContext,
                                    PIO_STATUS_BLOCK IoStatusBlock,
                                    ULONG FsControlCode, PVOID InputBuffer,
                                    ULONG InputBufferLength, PVOID OutputBuffer,
                                    ULONG OutputBufferLength)
{
    NTSTATUS st = STATUS_INVALID_DEVICE_REQUEST;
    (void)Event; (void)ApcRoutine; (void)ApcContext;
    (void)InputBuffer; (void)InputBufferLength; (void)OutputBuffer; (void)OutputBufferLength;
    if (!sparse_get_handle(FileHandle) && !nt10_io_file_from_handle((u64)(ULONG_PTR)FileHandle))
        return STATUS_INVALID_HANDLE;
    if (FsControlCode == FSCTL_LOCK_VOLUME ||
        FsControlCode == FSCTL_UNLOCK_VOLUME ||
        FsControlCode == FSCTL_DISMOUNT_VOLUME)
        st = STATUS_SUCCESS;
    else if (FsControlCode == FSCTL_IS_VOLUME_DIRTY) {
        if (OutputBuffer && OutputBufferLength >= sizeof(ULONG))
            *(ULONG *)OutputBuffer = 0; /* clean after VfatFormat */
        st = STATUS_SUCCESS;
    }
    if (IoStatusBlock) {
        IoStatusBlock->Status = st;
        IoStatusBlock->Information = 0;
    }
    return st;
}

u32 UuidCreate(UUID *uuid)
{
    extern u32 ExUuidCreate(GUID *guid);
    NTSTATUS st = (NTSTATUS)ExUuidCreate((GUID *)uuid);
    return NT_SUCCESS(st) ? 0 : 1;
}

NTSTATUS nt10_fslib_NtClose(HANDLE Handle)
{
    SparseHandle *sh = sparse_get_handle(Handle);
    if (sh) {
        sh->used = 0;
        sh->disk_id = 0;
        return STATUS_SUCCESS;
    }
    if (!nt10_io_file_from_handle((u64)(ULONG_PTR)Handle))
        return STATUS_INVALID_HANDLE;
    return (NTSTATUS)nt10_io_close_handle((u64)(ULONG_PTR)Handle);
}

ULONG nt10_fslib_NtGetTickCount(void)
{
    u64 t = (u64)KeQueryPerformanceCounter(NULL);
    return (ULONG)(t / 10000ULL);
}

NTSTATUS nt10_fslib_NtQuerySystemTime(PLARGE_INTEGER SystemTime)
{
    u64 v = KeQuerySystemTime(NULL);
    if (SystemTime) SystemTime->QuadPart = (LONGLONG)v;
    return STATUS_SUCCESS;
}

NTSTATUS nt10_fslib_NtTerminateProcess(HANDLE ProcessHandle, ULONG ExitStatus)
{
    (void)ProcessHandle;
    kprintf("[vfatlib] NtTerminateProcess(%u) requested\n", ExitStatus);
    return STATUS_SUCCESS;
}

u32 RtlStringCbPrintfA(char *buf, u64 cb, const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    (void)_vsnprintf(buf, cb, fmt, ap);
    __builtin_va_end(ap);
    return 0;
}

time_t time(time_t *t)
{
    LARGE_INTEGER now;
    ULONG secs = 0;
    now.QuadPart = (LONGLONG)KeQuerySystemTime(NULL);
    RtlTimeToSecondsSince1970(&now, &secs);
    if (t) *t = secs;
    return (time_t)secs;
}

struct tm *localtime(const time_t *t)
{
    static struct tm tm_out;
    LARGE_INTEGER li;
    TIME_FIELDS tf;
    time_t secs = t ? *t : time(NULL);
    li.QuadPart = (LONGLONG)((u64)secs + 11644473600ULL) * 10000000LL;
    RtlTimeToTimeFields(&li, &tf);
    tm_out.tm_sec = tf.Second;
    tm_out.tm_min = tf.Minute;
    tm_out.tm_hour = tf.Hour;
    tm_out.tm_mday = tf.Day;
    tm_out.tm_mon = tf.Month - 1;
    tm_out.tm_year = tf.Year - 1900;
    tm_out.tm_wday = tf.Weekday;
    tm_out.tm_yday = 0;
    tm_out.tm_isdst = 0;
    return &tm_out;
}

/* ---------------- selftests ---------------- */

int reactos_cdfslib_full_selftest(void)
{
    static const WCHAR cdfs_root[] = { '\\','?','?','\\','D',':','\\', 0 };
    UNICODE_STRING drive;
    ULONG exit_status = 0xDEADBEEFu;
    BOOLEAN fmt, chk;
    int ok = 1;

    drive.Buffer = (WCHAR *)cdfs_root;
    drive.Length = (USHORT)(19 * sizeof(WCHAR));
    drive.MaximumLength = (USHORT)((19 + 1) * sizeof(WCHAR));
    fmt = CdfsFormat(&drive, NULL, TRUE, FALSE, FixedMedia, NULL, 0);
    if (fmt != FALSE) ok = 0; /* CDFS (ISO-9660) cannot be formatted by ReactOS */
    chk = CdfsChkdsk(&drive, NULL, FALSE, FALSE, FALSE, FALSE,
                     NULL, NULL, NULL, NULL, &exit_status);
    if (chk != TRUE || exit_status != 0) ok = 0;

    if (ok)
        kprintf("[cdfslib-full] PASS full ReactOS sdk/lib/fslib/cdfslib: CdfsFormat refuses CDFS, CdfsChkdsk returns success\n");
    else
        kprintf("[cdfslib-full] FAIL full ReactOS sdk/lib/fslib/cdfslib\n");
    return ok ? 0 : 1;
}

static u32 g_vfatx_progress_calls;
static BOOLEAN NTAPI vfatx_test_callback(CALLBACKCOMMAND Command, ULONG SubAction, PVOID ActionInfo)
{
    (void)SubAction; (void)ActionInfo;
    if (Command == PROGRESS) g_vfatx_progress_calls++;
    return TRUE;
}

int reactos_vfatxlib_full_selftest(void)
{
    static const WCHAR img_path[] = {
        '\\','?','?','\\','c',':','\\','t','e','m','p','\\',
        'v','f','a','t','x','.','i','m','g', 0
    };
    UNICODE_STRING drive;
    BOOLEAN okfmt;
    u64 h = 0, info = 0;
    void *fo;
    u8 *buf;
    i64 off = 0;
    u32 done = 0;
    int ok = 1;

    drive.Buffer = (WCHAR *)img_path;
    drive.Length = (USHORT)((sizeof(img_path) / sizeof(WCHAR) - 1) * sizeof(WCHAR));
    drive.MaximumLength = (USHORT)(sizeof(img_path));
    g_vfatx_progress_calls = 0;

    okfmt = VfatxFormat(&drive, vfatx_test_callback, TRUE, FALSE, FixedMedia, NULL, 0);
    if (!okfmt) ok = 0;
    if (g_vfatx_progress_calls == 0) ok = 0;

    /* Reopen the image and verify the real FATX structures written by fatx.c */
    if (ok) {
        if (nt10_io_sys_create("c:\\temp\\vfatx.img", GENERIC_READ, FILE_SHARE_READ,
                               FILE_OPEN, 0, 0x80u, &h, &info) != 0) {
            ok = 0;
        } else {
            buf = (u8 *)RtlAllocateHeap(RtlGetProcessHeap(), 0, 16384);
            if (!buf) {
                ok = 0;
            } else {
                fo = nt10_io_file_from_handle(h);
                off = 0; done = 0;
                if (!fo || nt10_io_read(fo, &off, buf, 16384, &done) != 0 || done < 16384) {
                    ok = 0;
                } else {
                    if (buf[0] != 'F' || buf[1] != 'A' || buf[2] != 'T' || buf[3] != 'X')
                        ok = 0;
                    /* SectorsPerCluster (offset 8) = 32; FATCount (offset 12) = 1 */
                    if (buf[8] != 32 || buf[9] != 0 || buf[10] != 0 || buf[11] != 0)
                        ok = 0;
                    if (buf[12] != 1 || buf[13] != 0)
                        ok = 0;
                    /* FAT first entry at offset 4096: media 0xF8 + EOC 0xFFFF/0xFFFFFFFF */
                    if (buf[4096] != 0xF8 || buf[4097] != 0xFF ||
                        buf[4098] != 0xFF || buf[4099] != 0xFF)
                        ok = 0;
                    /* Root directory starts at sector 8 + FATSectors(8) = 16 -> offset 8192, 0xFF-filled */
                    if (buf[8192] != 0xFF || buf[8192 + 16383 - 8192 - 1] != 0xFF)
                        ok = 0;
                }
                RtlFreeHeap(RtlGetProcessHeap(), 0, buf);
            }
            nt10_io_close_handle(h);
        }
    }

    if (ok)
        kprintf("[vfatxlib-full] PASS full ReactOS sdk/lib/fslib/vfatxlib: VfatxFormat wrote FATX boot sector/FAT/root dir to NT10 RAMFS\n");
    else
        kprintf("[vfatxlib-full] FAIL full ReactOS sdk/lib/fslib/vfatxlib\n");
    return ok ? 0 : 1;
}

static u32 g_ext2_progress_calls;
static BOOLEAN NTAPI ext2_test_callback(CALLBACKCOMMAND Command, ULONG SubAction, PVOID ActionInfo)
{
    (void)SubAction; (void)ActionInfo;
    if (Command == PROGRESS) g_ext2_progress_calls++;
    return TRUE;
}

int reactos_ext2lib_full_selftest(void)
{
    static const WCHAR img_path[] = {
        '\\','?','?','\\','c',':','\\','t','e','m','p','\\',
        'e','x','t','2','.','i','m','g', 0
    };
    static const WCHAR label_str[] = { 'N','T','1','0','E','X','T','2', 0 };
    UNICODE_STRING drive, label;
    BOOLEAN okfmt;
    u64 h = 0, info = 0;
    void *fo;
    u8 *buf;
    i64 off = 0;
    u32 done = 0;
    int ok = 1;

    drive.Buffer = (WCHAR *)img_path;
    drive.Length = (USHORT)((sizeof(img_path) / sizeof(WCHAR) - 1) * sizeof(WCHAR));
    drive.MaximumLength = (USHORT)sizeof(img_path);
    label.Buffer = (WCHAR *)label_str;
    label.Length = (USHORT)((sizeof(label_str) / sizeof(WCHAR) - 1) * sizeof(WCHAR));
    label.MaximumLength = (USHORT)sizeof(label_str);

    /* Create a zero-length backing file, then let Ext2OpenDevice open it. */
    if (nt10_io_sys_create("c:\\temp\\ext2.img", GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OVERWRITE_IF,
                           0, 0x80u, &h, &info) != 0) {
        kprintf("[ext2lib-full] FAIL cannot create backing image\n");
        return 1;
    }
    nt10_io_close_handle(h);

    g_ext2_progress_calls = 0;
    okfmt = Ext2Format(&drive, ext2_test_callback, TRUE, FALSE, FixedMedia, &label, 1024);
    if (!okfmt) ok = 0;
    if (g_ext2_progress_calls == 0) ok = 0;

    /* Reopen and verify the ext2 superblock at byte offset 1024. */
    if (ok) {
        if (nt10_io_sys_create("c:\\temp\\ext2.img", GENERIC_READ, FILE_SHARE_READ,
                               FILE_OPEN, 0, 0x80u, &h, &info) != 0) {
            ok = 0;
        } else {
            buf = (u8 *)RtlAllocateHeap(RtlGetProcessHeap(), 0, 2048);
            if (!buf) {
                ok = 0;
            } else {
                fo = nt10_io_file_from_handle(h);
                off = 1024; done = 0;
                if (!fo || nt10_io_read(fo, &off, buf, 1024, &done) != 0 || done < 1024) {
                    ok = 0;
                } else {
                    u16 magic = (u16)(buf[0x38] | ((u16)buf[0x39] << 8));
                    u32 log_bs = buf[0x18] | ((u32)buf[0x19] << 8) |
                                 ((u32)buf[0x1A] << 16) | ((u32)buf[0x1B] << 24);
                    u32 blocks = buf[0x04] | ((u32)buf[0x05] << 8) |
                                 ((u32)buf[0x06] << 16) | ((u32)buf[0x07] << 24);
                    if (magic != 0xEF53) ok = 0;
                    if (log_bs != 0) ok = 0; /* 1024 << 0 */
                    if (blocks != 1024) ok = 0; /* 1 MiB / 1024 */
                    if (buf[0x78] != 'N' || buf[0x79] != 'T' || buf[0x7A] != '1' ||
                        buf[0x7B] != '0' || buf[0x7C] != 'E' || buf[0x7D] != 'X' ||
                        buf[0x7E] != 'T' || buf[0x7F] != '2')
                        ok = 0;
                }
                RtlFreeHeap(RtlGetProcessHeap(), 0, buf);
            }
            nt10_io_close_handle(h);
        }
    }

    if (ok)
        kprintf("[ext2lib-full] PASS full ReactOS sdk/lib/fslib/ext2lib: Ext2Format wrote valid ext2 superblock/label to NT10 RAMFS\n");
    else
        kprintf("[ext2lib-full] FAIL full ReactOS sdk/lib/fslib/ext2lib\n");
    return ok ? 0 : 1;
}


static u32 g_vfat_progress_calls;
static u32 g_vfat_output_calls;
static BOOLEAN NTAPI vfat_test_callback(CALLBACKCOMMAND Command, ULONG SubAction, PVOID ActionInfo)
{
    (void)SubAction;
    if (Command == PROGRESS) g_vfat_progress_calls++;
    else if (Command == OUTPUT) {
        TEXTOUTPUT *out = (TEXTOUTPUT *)ActionInfo;
        if (out && out->Output) g_vfat_output_calls++;
    }
    return TRUE;
}

int reactos_vfatlib_full_selftest(void)
{
    static const WCHAR img_path[] = {
        '\\','?','?','\\','c',':','\\','t','e','m','p','\\',
        'f','a','t','1','2','.','i','m','g', 0
    };
    static const WCHAR label_str[] = { 'N','T','1','0','F','A','T','1','2', 0 };
    UNICODE_STRING drive, label;
    BOOLEAN okfmt, okchk;
    ULONG exit_status = 0xDEADBEEFu;
    u64 h = 0, info = 0;
    void *fo;
    u8 *buf;
    i64 off;
    u32 done;
    int ok = 1;

    drive.Buffer = (WCHAR *)img_path;
    drive.Length = (USHORT)((sizeof(img_path) / sizeof(WCHAR) - 1) * sizeof(WCHAR));
    drive.MaximumLength = (USHORT)sizeof(img_path);
    label.Buffer = (WCHAR *)label_str;
    label.Length = (USHORT)((sizeof(label_str) / sizeof(WCHAR) - 1) * sizeof(WCHAR));
    label.MaximumLength = (USHORT)sizeof(label_str);

    if (nt10_io_sys_create("c:\\temp\\fat12.img", GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OVERWRITE_IF,
                           0, 0x80u, &h, &info) != 0) {
        kprintf("[vfatlib-full] FAIL cannot create backing image\n");
        return 1;
    }
    nt10_io_close_handle(h);

    g_vfat_progress_calls = 0;
    g_vfat_output_calls = 0;
    okfmt = VfatFormat(&drive, vfat_test_callback, TRUE, FALSE, FixedMedia, &label, 0);
    if (!okfmt || g_vfat_progress_calls == 0) ok = 0;

    if (ok) {
        if (nt10_io_sys_create("c:\\temp\\fat12.img", GENERIC_READ, FILE_SHARE_READ,
                               FILE_OPEN, 0, 0x80u, &h, &info) != 0) {
            ok = 0;
        } else {
            buf = (u8 *)RtlAllocateHeap(RtlGetProcessHeap(), 0, 2048);
            if (!buf) {
                ok = 0;
            } else {
                fo = nt10_io_file_from_handle(h);
                off = 0; done = 0;
                if (!fo || nt10_io_read(fo, &off, buf, 512, &done) != 0 || done < 512) {
                    ok = 0;
                } else {
                    u16 bps = (u16)(buf[11] | ((u16)buf[12] << 8));
                    u8 spc = buf[13];
                    u16 rsvd = (u16)(buf[14] | ((u16)buf[15] << 8));
                    u8 nfats = buf[16];
                    u16 rootents = (u16)(buf[17] | ((u16)buf[18] << 8));
                    u8 media = buf[21];
                    u16 fatsz = (u16)(buf[22] | ((u16)buf[23] << 8));
                    if (buf[3] != 'M' || buf[4] != 'S' || buf[5] != 'W' || buf[6] != 'I' ||
                        buf[7] != 'N' || buf[8] != '4' || buf[9] != '.' || buf[10] != '1')
                        ok = 0;
                    if (bps != 512 || spc != 8 || rsvd != 1 || nfats != 2)
                        ok = 0;
                    if (rootents != 512 || media != 0xF8 || fatsz != 1)
                        ok = 0;
                    if (buf[54] != 'F' || buf[55] != 'A' || buf[56] != 'T' ||
                        buf[57] != '1' || buf[58] != '2')
                        ok = 0;
                    if (buf[43] != 'N' || buf[44] != 'T' || buf[45] != '1' ||
                        buf[46] != '0' || buf[47] != 'F' || buf[48] != 'A' ||
                        buf[49] != 'T' || buf[50] != '1' || buf[51] != '2')
                        ok = 0;
                    if (buf[510] != 0x55 || buf[511] != 0xAA) ok = 0;
                }
                if (ok) {
                    /* FAT1 starts at sector 1 (512), FAT2 at sector 2 (1024). */
                    off = 512; done = 0;
                    if (nt10_io_read(fo, &off, buf, 512, &done) != 0 || done < 512) ok = 0;
                    else if (buf[0] != 0xF8 || buf[1] != 0xFF || buf[2] != 0xFF) ok = 0;
                    off = 1024; done = 0;
                    if (ok && (nt10_io_read(fo, &off, buf, 512, &done) != 0 || done < 512)) ok = 0;
                    else if (ok && (buf[0] != 0xF8 || buf[1] != 0xFF || buf[2] != 0xFF)) ok = 0;
                }
                if (ok) {
                    /* Root directory starts at sector 3 (1536) and is zeroed. */
                    u32 i;
                    off = 1536; done = 0;
                    if (nt10_io_read(fo, &off, buf, 512, &done) != 0 || done < 512) ok = 0;
                    else {
                        for (i = 0; i < 512; i++)
                            if (buf[i] != 0) { ok = 0; break; }
                    }
                }
                RtlFreeHeap(RtlGetProcessHeap(), 0, buf);
            }
            nt10_io_close_handle(h);
        }
    }

    if (ok) {
        g_vfat_progress_calls = 0;
        g_vfat_output_calls = 0;
        okchk = VfatChkdsk(&drive, vfat_test_callback, FALSE, FALSE, FALSE, FALSE,
                           NULL, NULL, NULL, NULL, &exit_status);
        if (!okchk || exit_status != 0 || g_vfat_output_calls == 0) ok = 0;
    }

    if (ok)
        kprintf("[vfatlib-full] PASS full ReactOS sdk/lib/fslib/vfatlib: VfatFormat wrote FAT12 boot/FAT/root dir and VfatChkdsk verified it clean\n");
    else
        kprintf("[vfatlib-full] FAIL full ReactOS sdk/lib/fslib/vfatlib (exit_status=%lu)\n", exit_status);
    return ok ? 0 : 1;
}


static u32 g_ntfs_done_ok;
static BOOLEAN NTAPI ntfs_test_callback(CALLBACKCOMMAND Command, ULONG SubAction, PVOID ActionInfo)
{
    (void)SubAction;
    if (Command == PROGRESS) g_vfat_progress_calls++;
    else if (Command == DONE) {
        if (ActionInfo && *(BOOL *)ActionInfo) g_ntfs_done_ok = 1;
        g_vfat_output_calls++;
    } else if (Command == OUTPUT) {
        TEXTOUTPUT *out = (TEXTOUTPUT *)ActionInfo;
        if (out && out->Output) g_vfat_output_calls++;
    }
    return TRUE;
}

static u64 ntfs_le64(const u8 *p)
{
    return (u64)p[0] | ((u64)p[1] << 8) | ((u64)p[2] << 16) | ((u64)p[3] << 24) |
           ((u64)p[4] << 32) | ((u64)p[5] << 40) | ((u64)p[6] << 48) | ((u64)p[7] << 56);
}

int reactos_ntfslib_full_selftest(void)
{
    static const WCHAR img_path[] = {
        '\\','?','?','\\','c',':','\\','t','e','m','p','\\',
        'n','t','f','s','_','s','p','a','r','s','e','.','i','m','g', 0
    };
    static const WCHAR label_str[] = { 'N','T','1','0','N','T','F','S', 0 };
    UNICODE_STRING drive, label;
    BOOLEAN okfmt, okchk;
    ULONG exit_status = 0xDEADBEEFu;
    u8 *sec, *mft0, *mft1;
    u8 up[2];
    int ok = 1;

    drive.Buffer = (WCHAR *)img_path;
    drive.Length = (USHORT)((sizeof(img_path) / sizeof(WCHAR) - 1) * sizeof(WCHAR));
    drive.MaximumLength = (USHORT)sizeof(img_path);
    label.Buffer = (WCHAR *)label_str;
    label.Length = (USHORT)((sizeof(label_str) / sizeof(WCHAR) - 1) * sizeof(WCHAR));
    label.MaximumLength = (USHORT)sizeof(label_str);

    
    sparse_reset_disk(SPARSE_NTFS_DISK_ID);
    

    g_vfat_progress_calls = 0;
    g_vfat_output_calls = 0;
    g_ntfs_done_ok = 0;
    
    okfmt = NtfsFormat(&drive, ntfs_test_callback, TRUE, FALSE, FixedMedia, &label, 0);
    
    if (!okfmt || g_vfat_progress_calls == 0 || !g_ntfs_done_ok) ok = 0;

    
    sec = (u8 *)RtlAllocateHeap(RtlGetProcessHeap(), 0, 512);
    mft0 = (u8 *)RtlAllocateHeap(RtlGetProcessHeap(), 0, 1024);
    mft1 = (u8 *)RtlAllocateHeap(RtlGetProcessHeap(), 0, 1024);
    if (!sec || !mft0 || !mft1) ok = 0;

    if (ok) {
        /* Primary boot sector. */
        if (sparse_read_disk(SPARSE_NTFS_DISK_ID, 0, sec, 512) != 0) ok = 0;
        else {
            
            if (sec[3] != 'N' || sec[4] != 'T' || sec[5] != 'F' || sec[6] != 'S') ok = 0;
            if ((u16)(sec[0x0B] | ((u16)sec[0x0C] << 8)) != 512) ok = 0;
            if (sec[0x0D] != 1) ok = 0;
            if (ntfs_le64(sec + 0x28) != 32767ULL) ok = 0;
            if (ntfs_le64(sec + 0x30) != 16ULL) ok = 0;
            if (ntfs_le64(sec + 0x38) != 8208ULL) ok = 0;
            if (sec[0x1FE] != 0x55 || sec[0x1FF] != 0xAA) ok = 0;
        }
    }
    if (ok) {
        /* Backup boot sector at the last sector must match the primary. */
        u8 sec2[512];
        if (sparse_read_disk(SPARSE_NTFS_DISK_ID, SPARSE_NTFS_BYTES - 512, sec2, 512) != 0) ok = 0;
        else if (memcmp(sec, sec2, 512) != 0) {  ok = 0; }
    }
    if (ok) {
        /* $MFT at cluster 16: records 0..3 have FILE magic; $MFTMirr copies record 0. */
        if (sparse_read_disk(SPARSE_NTFS_DISK_ID, 16ULL * 512ULL, mft0, 1024) != 0) ok = 0;
        else if (mft0[0] != 'F' || mft0[1] != 'I' || mft0[2] != 'L' || mft0[3] != 'E') {  ok = 0; }
        if (ok && sparse_read_disk(SPARSE_NTFS_DISK_ID, 16ULL * 512ULL + 1024ULL, mft1, 1024) != 0) ok = 0;
        else if (ok && (mft1[0] != 'F' || mft1[1] != 'I' || mft1[2] != 'L' || mft1[3] != 'E')) {  ok = 0; }
        if (ok && sparse_read_disk(SPARSE_NTFS_DISK_ID, 8208ULL * 512ULL, mft1, 1024) != 0) ok = 0;
        else if (ok && memcmp(mft0, mft1, 1024) != 0) {  ok = 0; }
    }
    if (ok) {
        /* $LogFile at cluster 8216 is filled with 0xFF. */
        if (sparse_read_disk(SPARSE_NTFS_DISK_ID, 8216ULL * 512ULL, up, 2) != 0) ok = 0;
        else if (up[0] != 0xFF || up[1] != 0xFF) {  ok = 0; }
    }
    if (ok) {
        /* $UpCase at cluster 8736: entry 'a' (0x61) maps to 'A' (0x41). */
        if (sparse_read_disk(SPARSE_NTFS_DISK_ID, 8736ULL * 512ULL + 0x61ULL * 2ULL, up, 2) != 0) ok = 0;
        else if ((u16)(up[0] | ((u16)up[1] << 8)) != 0x41) {  ok = 0; }
    }
    if (sec) RtlFreeHeap(RtlGetProcessHeap(), 0, sec);
    if (mft0) RtlFreeHeap(RtlGetProcessHeap(), 0, mft0);
    if (mft1) RtlFreeHeap(RtlGetProcessHeap(), 0, mft1);

    if (ok) {
        g_vfat_output_calls = 0;
        okchk = NtfsChkdsk(&drive, ntfs_test_callback, FALSE, FALSE, FALSE, FALSE,
                           NULL, NULL, NULL, NULL, &exit_status);
        if (!okchk || exit_status != 0 || g_vfat_output_calls == 0) ok = 0;
    }

    if (ok)
        kprintf("[ntfslib-full] PASS full ReactOS sdk/lib/fslib/ntfslib: NtfsFormat wrote NTFS boot/MFT/MFTMirr/UpCase metadata on sparse disk and NtfsChkdsk returned clean\n");
    else
        kprintf("[ntfslib-full] FAIL full ReactOS sdk/lib/fslib/ntfslib (exit_status=%lu)\n", exit_status);
    return ok ? 0 : 1;
}

static int btrfs_str_eq(const char *a, const char *b)
{
    u32 i;
    if (!a || !b) return 0;
    for (i = 0; ; i++) {
        if (a[i] != b[i]) return 0;
        if (!a[i]) return 1;
    }
}

int reactos_btrfslib_full_selftest(void)
{
    static const WCHAR img_path[] = {
        '\\','?','?','\\','c',':','\\','t','e','m','p','\\',
        'b','t','r','f','s','_','s','p','a','r','s','e','.','i','m','g', 0
    };
    static const WCHAR label_str[] = { 'N','T','1','0','B','T','R','F','S', 0 };
    UNICODE_STRING drive, label;
    superblock *sb, *sb2;
    u8 *sb_buf = NULL, *sb2_buf = NULL, *tree = NULL;
    BOOLEAN okfmt;
    int ok = 1;
    const char *fail = "init";
    u32 crc;

    drive.Buffer = (WCHAR *)img_path;
    drive.Length = (USHORT)((sizeof(img_path) / sizeof(WCHAR) - 1) * sizeof(WCHAR));
    drive.MaximumLength = (USHORT)sizeof(img_path);
    label.Buffer = (WCHAR *)label_str;
    label.Length = (USHORT)((sizeof(label_str) / sizeof(WCHAR) - 1) * sizeof(WCHAR));
    label.MaximumLength = (USHORT)sizeof(label_str);

    sparse_reset_disk(SPARSE_BTRFS_DISK_ID);
    g_vfat_progress_calls = 0;
    g_vfat_output_calls = 0;
    okfmt = BtrfsFormat(&drive, ntfs_test_callback, TRUE, FALSE, FixedMedia, &label, 0);
    if (!okfmt) { ok = 0; fail = "BtrfsFormat returned FALSE"; }
    if (ok && g_vfat_progress_calls == 0) { ok = 0; fail = "no PROGRESS callback"; }

    sb_buf = (u8 *)RtlAllocateHeap(RtlGetProcessHeap(), 0, sizeof(superblock));
    sb2_buf = (u8 *)RtlAllocateHeap(RtlGetProcessHeap(), 0, sizeof(superblock));
    tree = (u8 *)RtlAllocateHeap(RtlGetProcessHeap(), 0, 0x4000);
    if (!sb_buf || !sb2_buf || !tree) { ok = 0; fail = "out of memory"; }

    if (ok) {
        sb = (superblock *)sb_buf;
        if (sparse_read_disk(SPARSE_BTRFS_DISK_ID, 0x10000ULL, sb_buf, sizeof(superblock)) != 0) {
            ok = 0; fail = "read primary superblock";
        } else if (sb->magic != BTRFS_MAGIC) { ok = 0; fail = "primary magic"; }
        else if (sb->total_bytes != SPARSE_BTRFS_BYTES) { ok = 0; fail = "primary total_bytes"; }
        else if (sb->sector_size != 0x1000u || sb->node_size != 0x4000u) { ok = 0; fail = "sector/node size"; }
        else if (sb->num_devices != 1) { ok = 0; fail = "num_devices"; }
        else if (sb->csum_type != CSUM_TYPE_CRC32C) { ok = 0; fail = "csum_type"; }
        else if (!btrfs_str_eq(sb->label, "NT10BTRFS")) { ok = 0; fail = "label"; }
        else if (sb->root_tree_addr == 0 || sb->chunk_tree_addr == 0) { ok = 0; fail = "tree addresses"; }
        else if ((sb->incompat_flags & (BTRFS_INCOMPAT_FLAGS_MIXED_BACKREF | BTRFS_INCOMPAT_FLAGS_BIG_METADATA)) !=
                 (BTRFS_INCOMPAT_FLAGS_MIXED_BACKREF | BTRFS_INCOMPAT_FLAGS_BIG_METADATA)) {
            ok = 0; fail = "incompat flags";
        } else {
            crc = ~calc_crc32c_sw(0xffffffffu, (u8 *)&sb->uuid,
                                  (u32)(sizeof(superblock) - sizeof(sb->checksum)));
            if (*(u32 *)sb->checksum != crc) { ok = 0; fail = "primary checksum"; }
        }
    }

    if (ok) {
        /* Second superblock copy lives at 64 MiB (0x4000000). */
        sb2 = (superblock *)sb2_buf;
        if (sparse_read_disk(SPARSE_BTRFS_DISK_ID, 0x4000000ULL, sb2_buf, sizeof(superblock)) != 0) {
            ok = 0; fail = "read backup superblock";
        } else if (sb2->magic != BTRFS_MAGIC || sb2->sb_phys_addr != 0x4000000ULL) {
            ok = 0; fail = "backup magic/phys addr";
        } else if (sb2->total_bytes != SPARSE_BTRFS_BYTES || !btrfs_str_eq(sb2->label, "NT10BTRFS")) {
            ok = 0; fail = "backup fields";
        } else {
            crc = ~calc_crc32c_sw(0xffffffffu, (u8 *)&sb2->uuid,
                                  (u32)(sizeof(superblock) - sizeof(sb2->checksum)));
            if (*(u32 *)sb2->checksum != crc) { ok = 0; fail = "backup checksum"; }
        }
    }

    if (ok) {
        /* Parse the system chunk from the superblock sys_chunk_array and map
         * the chunk tree (logical) onto the sparse device (physical). */
        sb = (superblock *)sb_buf;
        KEY *key = (KEY *)sb->sys_chunk_array;
        CHUNK_ITEM *ci = (CHUNK_ITEM *)(key + 1);
        CHUNK_ITEM_STRIPE *stripe = (CHUNK_ITEM_STRIPE *)(ci + 1);
        u64 logical = sb->chunk_tree_addr;
        u64 physical;
        tree_header *th = (tree_header *)tree;

        if (key->obj_id != 0x100ULL || key->obj_type != TYPE_CHUNK_ITEM ||
            ci->num_stripes < 1 || ci->size == 0) {
            ok = 0; fail = "sys_chunk_array header";
        } else if (logical < key->offset || logical + 0x4000ULL > key->offset + ci->size) {
            ok = 0; fail = "chunk tree not inside system chunk";
        } else {
            physical = stripe->offset + (logical - key->offset);
            if (sparse_read_disk(SPARSE_BTRFS_DISK_ID, physical, tree, 0x4000) != 0) {
                ok = 0; fail = "read chunk tree";
            } else if (th->tree_id != BTRFS_ROOT_CHUNK || th->num_items == 0) {
                ok = 0; fail = "chunk tree header";
            } else if (memcmp(&th->fs_uuid, &sb->uuid, sizeof(BTRFS_UUID)) != 0) {
                ok = 0; fail = "chunk tree fs_uuid";
            } else {
                crc = ~calc_crc32c_sw(0xffffffffu, (u8 *)&th->fs_uuid, 0x4000u - 32u);
                if (*(u32 *)th->csum != crc) { ok = 0; fail = "chunk tree checksum"; }
            }
        }
    }

    if (ok) {
        /* The root tree lives in the metadata chunk, not in the sys chunk array:
         * walk the chunk tree leaves to find the metadata CHUNK_ITEM. */
        sb = (superblock *)sb_buf;
        tree_header *cth = (tree_header *)tree;
        leaf_node *ln = (leaf_node *)(tree + sizeof(tree_header));
        u32 i;
        u64 meta_off = 0, meta_size = 0, meta_phys = 0;
        for (i = 0; i < cth->num_items; i++, ln++) {
            if (ln->key.obj_type == TYPE_CHUNK_ITEM) {
                CHUNK_ITEM *mci = (CHUNK_ITEM *)(tree + sizeof(tree_header) + ln->offset);
                if (mci->type & BLOCK_FLAG_METADATA) {
                    CHUNK_ITEM_STRIPE *ms = (CHUNK_ITEM_STRIPE *)(mci + 1);
                    meta_off = ln->key.offset;
                    meta_size = mci->size;
                    meta_phys = ms[0].offset;
                    break;
                }
            }
        }
        if (meta_size == 0) {
            ok = 0; fail = "metadata chunk item missing";
        } else {
            u64 logical = sb->root_tree_addr;
            if (logical < meta_off || logical + 0x4000ULL > meta_off + meta_size) {
                ok = 0; fail = "root tree not inside metadata chunk";
            } else {
                u64 physical = meta_phys + (logical - meta_off);
                tree_header *rth = (tree_header *)tree;
                if (sparse_read_disk(SPARSE_BTRFS_DISK_ID, physical, tree, 0x4000) != 0) {
                    ok = 0; fail = "read root tree";
                } else if (rth->tree_id != BTRFS_ROOT_ROOT || rth->num_items == 0) {
                    ok = 0; fail = "root tree header";
                } else {
                    crc = ~calc_crc32c_sw(0xffffffffu, (u8 *)&rth->fs_uuid, 0x4000u - 32u);
                    if (*(u32 *)rth->csum != crc) { ok = 0; fail = "root tree checksum"; }
                }
            }
        }
    }

    if (ok) {
        /* Hash primitive KATs for the btrfs checksum algorithms. */
        static const u8 sha_abc[32] = {
            0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
            0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad
        };
        static const u8 b2_abc[32] = {
            0xbd,0xdd,0x81,0x3c,0x63,0x42,0x39,0x72,0x31,0x71,0xef,0x3f,0xee,0x98,0x57,0x9b,
            0x94,0x96,0x4e,0x3b,0xb1,0xcb,0x3e,0x42,0x72,0x62,0xc8,0xc0,0x68,0xd5,0x23,0x19
        };
        u8 kat[32];
        extern unsigned long long XXH64(const void *, size_t, unsigned long long);
        extern void calc_sha256(u8 *, const void *, size_t);
        extern void blake2b(void *, size_t, const void *, size_t);
        if (~calc_crc32c_sw(0xffffffffu, (u8 *)"123456789", 9u) != 0xE3069283u) {
            ok = 0; fail = "CRC32C KAT";
        } else if (XXH64("", 0, 0) != 0xEF46DB3751D8E999ULL) {
            ok = 0; fail = "XXH64 KAT";
        } else {
            calc_sha256(kat, "abc", 3);
            if (memcmp(kat, sha_abc, 32) != 0) { ok = 0; fail = "SHA-256 KAT"; }
            blake2b(kat, 32, "abc", 3);
            if (ok && memcmp(kat, b2_abc, 32) != 0) { ok = 0; fail = "BLAKE2b KAT"; }
        }
    }

    if (sb_buf) RtlFreeHeap(RtlGetProcessHeap(), 0, sb_buf);
    if (sb2_buf) RtlFreeHeap(RtlGetProcessHeap(), 0, sb2_buf);
    if (tree) RtlFreeHeap(RtlGetProcessHeap(), 0, tree);

    if (ok)
        kprintf("[btrfslib-full] PASS full ReactOS sdk/lib/fslib/btrfslib: BtrfsFormat wrote CRC32C-verified superblocks + chunk/root trees on sparse disk\n");
    else
        kprintf("[btrfslib-full] FAIL full ReactOS sdk/lib/fslib/btrfslib (%s)\n", fail);
    return ok ? 0 : 1;
}
