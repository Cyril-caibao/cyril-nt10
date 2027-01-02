/* reactos_fslib_adapter.c — NT10 kernel-side adapter + selftests for the
 * unmodified ReactOS sdk/lib/fslib cdfslib and vfatxlib libraries (Batch 6).
 * The whole fslib tree is copied under src/reactos_fslib_full/; cdfslib is
 * fully compiled, vfatxlib compiles and formats a real FATX volume through
 * the NT10 kernel I/O manager bridge. Other fslib sub-libraries (btrfslib,
 * ext2lib, ntfslib, vfatlib) are preserved in-tree for later batches. */
#include "reactos_fslib_full/reactos_fslib_port.h"
#include "reactos_fslib_full/vfatxlib/vfatxlib.h"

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

/* Raw disk geometry exposed to VfatxFormat() for the test volume. */
#define VFATX_DISK_SECTORS 2048u /* 1 MiB, 512-byte sectors */
#define VFATX_DISK_BYTES   ((u64)VFATX_DISK_SECTORS * 512u)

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
    (void)Event; (void)ApcRoutine; (void)ApcContext;
    (void)InputBuffer; (void)InputBufferLength;
    if (!nt10_io_file_from_handle((u64)(ULONG_PTR)FileHandle))
        return STATUS_INVALID_HANDLE;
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
    void *fo = nt10_io_file_from_handle((u64)(ULONG_PTR)FileHandle);
    i64 off = 0;
    u32 done = 0;
    NTSTATUS st;
    (void)Event; (void)ApcRoutine; (void)ApcContext; (void)Key;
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
    void *fo = nt10_io_file_from_handle((u64)(ULONG_PTR)FileHandle);
    i64 off = 0;
    u32 done = 0;
    NTSTATUS st;
    (void)Event; (void)ApcRoutine; (void)ApcContext; (void)Key;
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
    if (!nt10_io_file_from_handle((u64)(ULONG_PTR)FileHandle))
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
    if (!nt10_io_file_from_handle((u64)(ULONG_PTR)Handle))
        return STATUS_INVALID_HANDLE;
    return (NTSTATUS)nt10_io_close_handle((u64)(ULONG_PTR)Handle);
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
