/* reactos_io_selftest.c — kernel self-tests for the ReactOS-ported I/O manager,
 * the built-in RAMFS driver, IRP completion, device stacks, queues and IRP
 * builders. Called from reactos_port_selftest().
 */
#include "reactos_io.h"

extern void *memset(void *d, int c, u64 n);
extern void *memcpy(void *d, const void *s, u64 n);
extern int memcmp(const void *a, const void *b, u64 n);
extern u32 KeSetEvent(void *ev, u32 inc, u8 wait);
extern void KeInitializeEvent(void *ev, u32 type, u8 state);
extern void nt10_io_timer_tick(void);

#define IOCTL_TEST_ECHO CTL_CODE(0x8001, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_TEST_FAIL CTL_CODE(0x8001, 0x901, METHOD_BUFFERED, FILE_ANY_ACCESS)

static int g_tst_fail;
static PDRIVER_OBJECT g_tst_drv;
static PDEVICE_OBJECT g_tst_dev;
static PDEVICE_OBJECT g_tst_filter_dev;
static PDEVICE_OBJECT g_ramfs_dev_selftest;

static u8 g_tst_hold;
static u32 g_tst_order[16];
static u32 g_tst_order_count;
static u32 g_tst_timer_hits;

static void tst_failf(const char *what, u64 a, u64 b)
{
    g_tst_fail++;
    kprintf("[io-test] FAIL %s (a=0x%llx b=0x%llx)\n", what, a, b);
}

#define TST_CHECK(cond, what) do { if (!(cond)) tst_failf(what, (u64)(cond), 0); } while (0)

static UNICODE_STRING tst_ustr(u16 *buf, const char *s)
{
    UNICODE_STRING u;
    u32 n = 0;
    while (s[n]) { buf[n] = (u16)(u8)s[n]; n++; }
    buf[n] = 0;
    u.Length = (USHORT)(n * 2);
    u.MaximumLength = (USHORT)((n + 1) * 2);
    u._pad = 0;
    u.Buffer = buf;
    return u;
}

static void tst_zero_event(KEVENT7 *ev)
{
    memset(ev, 0, sizeof(*ev));
    KeInitializeEvent(ev, 0, 0);
}

static int tst_event_signaled(KEVENT7 *ev)
{
    return *(volatile u32 *)((u8 *)ev + 4) != 0;
}

static void tst_timer_cb(PDEVICE_OBJECT dev, void *ctx)
{
    (void)dev;
    if (ctx) (*(u32 *)ctx)++;
}

/* ------------------------------------------------------------------ */
/* test driver 1: \Device\IoTest                                      */
/* ------------------------------------------------------------------ */
static NTSTATUS tst_default_dispatch(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, 0);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static void tst_start_io(PDEVICE_OBJECT dev, PIRP irp)
{
    if (g_tst_hold) return; /* keep the first packet in flight */
    u32 tag = irp->UserBuffer ? *(u32 *)irp->UserBuffer : 0xFFFFFFFFu;
    if (g_tst_order_count < 16) g_tst_order[g_tst_order_count++] = tag;
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 4;
    IoCompleteRequest(irp, 0);
    IoStartNextPacket(dev, 0);
}

static NTSTATUS tst_dispatch_ioctl(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    u32 code = sp->Parameters.DeviceIoControl.IoControlCode;
    u32 inlen = sp->Parameters.DeviceIoControl.InputBufferLength;
    u32 outlen = sp->Parameters.DeviceIoControl.OutputBufferLength;
    u8 *sb = (u8 *)irp->AssociatedIrp.SystemBuffer;
    if (code == IOCTL_TEST_ECHO) {
        u8 tmp[32];
        u32 n = outlen > sizeof(tmp) ? (u32)sizeof(tmp) : outlen;
        for (u32 i = 0; i < n; i++) tmp[i] = (i < inlen && sb) ? (u8)(sb[i] ^ 0x20) : 0;
        if (sb && outlen <= sizeof(tmp)) memcpy(sb, tmp, n);
        irp->IoStatus.Status = STATUS_SUCCESS;
        irp->IoStatus.Information = outlen;
        IoCompleteRequest(irp, 0);
        return STATUS_SUCCESS;
    }
    if (code == IOCTL_TEST_FAIL) {
        irp->IoStatus.Status = STATUS_ACCESS_DENIED;
        irp->IoStatus.Information = 0;
        IoCompleteRequest(irp, 0);
        return STATUS_ACCESS_DENIED;
    }
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, 0);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static NTSTATUS tst_dispatch_internal_lower(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    if (g_tst_order_count < 16) g_tst_order[g_tst_order_count++] = 0x10; /* lower dispatch */
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0x77;
    IoCompleteRequest(irp, 0);
    return STATUS_SUCCESS;
}

static NTSTATUS tst_driver_entry(PDRIVER_OBJECT drv, UNICODE_STRING *name)
{
    (void)name;
    for (u32 i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) drv->MajorFunction[i] = tst_default_dispatch;
    drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = tst_dispatch_ioctl;
    drv->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = tst_dispatch_internal_lower;
    drv->DriverStartIo = tst_start_io;
    u16 nbuf[32];
    UNICODE_STRING dn = tst_ustr(nbuf, "\\device\\iotest");
    PDEVICE_OBJECT dev = 0;
    NTSTATUS st = IoCreateDevice(drv, 0, &dn, 0x8000, 0, 0, &dev);
    if (!NT_SUCCESS(st)) return st;
    g_tst_dev = dev;
    g_tst_drv = drv;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* test driver 2: \Device\IoTestFilter (attached on top of IoTest)    */
/* ------------------------------------------------------------------ */
static NTSTATUS tst_filter_done(PDEVICE_OBJECT dev, PIRP irp, void *ctx)
{
    (void)dev; (void)irp; (void)ctx;
    if (g_tst_order_count < 16) g_tst_order[g_tst_order_count++] = 0x30; /* filter completion */
    return STATUS_SUCCESS;
}

static NTSTATUS tst_caller_done(PDEVICE_OBJECT dev, PIRP irp, void *ctx)
{
    (void)dev; (void)irp; (void)ctx;
    if (g_tst_order_count < 16) g_tst_order[g_tst_order_count++] = 0x40; /* caller completion */
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS tst_filter_dispatch(PDEVICE_OBJECT dev, PIRP irp)
{
    if (g_tst_order_count < 16) g_tst_order[g_tst_order_count++] = 0x20; /* filter dispatch */
    PDEVICE_OBJECT lower = IoGetLowerDeviceObject(dev);
    if (!lower) {
        irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
        irp->IoStatus.Information = 0;
        IoCompleteRequest(irp, 0);
        return STATUS_INVALID_DEVICE_REQUEST;
    }
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, tst_filter_done, 0, 1, 1, 1);
    return IoCallDriver(lower, irp);
}

static NTSTATUS tst_filter_entry(PDRIVER_OBJECT drv, UNICODE_STRING *name)
{
    (void)name;
    for (u32 i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) drv->MajorFunction[i] = tst_default_dispatch;
    drv->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = tst_filter_dispatch;
    u16 nbuf[40];
    UNICODE_STRING dn = tst_ustr(nbuf, "\\device\\iotestfilter");
    PDEVICE_OBJECT dev = 0;
    NTSTATUS st = IoCreateDevice(drv, 0, &dn, 0x8000, 0, 0, &dev);
    if (!NT_SUCCESS(st)) return st;
    g_tst_filter_dev = dev;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* helpers for selftest                                               */
/* ------------------------------------------------------------------ */
static u64 tst_open_path(const char *lower_path, u32 access, u32 share, u32 disp, u32 opts,
                         NTSTATUS *out_st, u32 *out_info)
{
    u16 wbuf[260];
    UNICODE_STRING us = tst_ustr(wbuf, lower_path);
    OBJECT_ATTRIBUTES oa;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(OBJECT_ATTRIBUTES);
    oa.ObjectName = &us;
    oa.Attributes = 0x40; /* OBJ_CASE_INSENSITIVE */
    IO_STATUS_BLOCK iosb;
    memset(&iosb, 0, sizeof(iosb));
    void *h = 0;
    NTSTATUS st = IoCreateFile(&h, access, &oa, &iosb, 0, FILE_ATTRIBUTE_NORMAL,
                               share, disp, opts, 0, 0, 0);
    if (out_st) *out_st = st;
    if (out_info) *out_info = (u32)iosb.Information;
    if (!NT_SUCCESS(st)) return 0;
    return (u64)h;
}

static void tst_write_le32(u16 *w, u32 v)
{
    w[0] = (u16)(v & 0xFFFF);
}

/* ------------------------------------------------------------------ */
static void tst_io_core(void)
{
    nt10_io_init();

    /* RAMFS device pointer + symbolic link path resolution */
    u16 nbuf[40];
    UNICODE_STRING nm = tst_ustr(nbuf, "\\device\\ramfs");
    void *file = 0, *devp = 0;
    NTSTATUS st = IoGetDeviceObjectPointer(&nm, GENERIC_READ, &file, &devp);
    TST_CHECK(NT_SUCCESS(st) && devp != 0 && file != 0, "IoGetDeviceObjectPointer(\\Device\\RamFs)");
    g_ramfs_dev_selftest = (PDEVICE_OBJECT)devp;
    if (file) kfree(file);

    /* device enumeration on the RAMFS driver object */
    if (g_ramfs_dev_selftest) {
        PDRIVER_OBJECT rdrv = g_ramfs_dev_selftest->DriverObject;
        void *list[8];
        u32 count = 0;
        st = IoEnumerateDeviceObjectList(rdrv, list, 8, &count);
        TST_CHECK(NT_SUCCESS(st) && count >= 1 && list[0] != 0, "IoEnumerateDeviceObjectList");
    }

    /* path resolution through \??\C: to RAMFS */
    char rel[200];
    PDEVICE_OBJECT rdev = 0;
    st = nt10_io_path_to_device("\\??\\c:\\python312\\python312.zip", &rdev, rel, sizeof(rel));
    TST_CHECK(NT_SUCCESS(st) && rdev == g_ramfs_dev_selftest && rel[0] != 0, "path \\??\\c:\\python312\\python312.zip");
    if (NT_SUCCESS(st)) {
        const char *want = "python312\\python312.zip";
        int eq = 1;
        for (u32 i = 0; want[i] || rel[i]; i++) if (want[i] != rel[i]) { eq = 0; break; }
        TST_CHECK(eq, "relative path after \\??\\c: expansion");
    }

    /* symbolic link create/delete */
    u16 lbuf[32], tbuf[32];
    UNICODE_STRING link = tst_ustr(lbuf, "\\??\\ramfstst");
    UNICODE_STRING tgt = tst_ustr(tbuf, "\\device\\ramfs");
    st = IoCreateSymbolicLink(&link, &tgt);
    TST_CHECK(NT_SUCCESS(st), "IoCreateSymbolicLink");
    st = nt10_io_path_to_device("\\??\\ramfstst\\temp\\abc.bin", &rdev, rel, sizeof(rel));
    TST_CHECK(NT_SUCCESS(st) && rdev == g_ramfs_dev_selftest && rel[0] == 't', "path through new symlink");
    st = IoDeleteSymbolicLink(&link);
    TST_CHECK(NT_SUCCESS(st), "IoDeleteSymbolicLink");
    st = nt10_io_path_to_device("\\??\\ramfstst\\temp\\abc.bin", &rdev, rel, sizeof(rel));
    TST_CHECK(!NT_SUCCESS(st), "path through deleted symlink must fail");

    /* test driver + timer */
    u16 dbuf[32];
    UNICODE_STRING dname = tst_ustr(dbuf, "\\driver\\iotest");
    st = IoCreateDriver(&dname, (void *)tst_driver_entry);
    TST_CHECK(NT_SUCCESS(st) && g_tst_dev != 0, "IoCreateDriver(\\driver\\iotest)");
    if (g_tst_dev) {
        TST_CHECK(IoGetAttachedDevice(g_tst_dev) == g_tst_dev, "IoGetAttachedDevice self");
        st = IoInitializeTimer(g_tst_dev, (void *)tst_timer_cb, &g_tst_timer_hits);
        TST_CHECK(NT_SUCCESS(st), "IoInitializeTimer");
        g_tst_timer_hits = 0;
        IoStartTimer(g_tst_dev);
        g_tst_dev->DeviceObjectExtension->TimerNextTick = 0;
        nt10_io_timer_tick();
        TST_CHECK(g_tst_timer_hits == 1, "IoTimer callback tick");
        IoStopTimer(g_tst_dev);
        nt10_io_timer_tick();
        TST_CHECK(g_tst_timer_hits == 1, "IoTimer stopped");
    }

    /* driver object extension */
    if (g_tst_drv) {
        void *ext = 0;
        st = IoAllocateDriverObjectExtension(g_tst_drv, 0x1234, 16, &ext);
        TST_CHECK(NT_SUCCESS(st) && ext != 0, "IoAllocateDriverObjectExtension");
        void *ext2 = IoGetDriverObjectExtension(g_tst_drv, 0x1234);
        TST_CHECK(ext2 == ext, "IoGetDriverObjectExtension matches");
        if (ext) *(u32 *)ext = 0xCAFEBABE;
    }
}

static void tst_ramfs_basic(void)
{
    NTSTATUS st = 0;
    u32 info = 0;
    u64 h = tst_open_path("\\??\\c:\\python312\\python312.zip", GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, &st, &info);
    TST_CHECK(NT_SUCCESS(st) && h != 0 && nt10_io_file_from_handle(h) != 0, "IoCreateFile python312.zip");
    if (h) {
        PFILE_OBJECT fo = nt10_io_file_from_handle(h);
        u8 buf[256];
        u32 done = 0;
        memset(buf, 0, sizeof(buf));
        st = nt10_io_query_info(fo, FileBasicInformation, buf, 40, &done);
        TST_CHECK(NT_SUCCESS(st) && done == 40 && (*(u32 *)(buf + 32) & 0x80), "Query BasicInformation");
        memset(buf, 0, sizeof(buf));
        st = nt10_io_query_info(fo, FileStandardInformation, buf, 24, &done);
        TST_CHECK(NT_SUCCESS(st) && done == 24, "Query StandardInformation");
        memset(buf, 0, sizeof(buf));
        st = nt10_io_query_info(fo, FileNameInformation, buf, sizeof(buf), &done);
        TST_CHECK(NT_SUCCESS(st) && done > 16 && *(u32 *)buf > 0, "Query FileNameInformation");
        /* volume queries */
        memset(buf, 0, sizeof(buf));
        st = nt10_io_query_volume(fo, FileFsDeviceInformation, buf, 8, &done);
        TST_CHECK(NT_SUCCESS(st) && done == 8 && *(u32 *)buf == 7, "QueryVolume DeviceInformation");
        st = nt10_io_query_volume(fo, FileFsVolumeInformation, buf, 24, &done);
        TST_CHECK(NT_SUCCESS(st) && done == 24 && *(u32 *)(buf + 8) == 0x1234ABCDu, "QueryVolume VolumeInformation");
        st = nt10_io_query_volume(fo, FileFsSizeInformation, buf, 24, &done);
        TST_CHECK(NT_SUCCESS(st) && done == 24 && *(u64 *)buf == 0x10000ULL, "QueryVolume SizeInformation");
        memset(buf, 0, sizeof(buf));
        st = nt10_io_query_volume(fo, FileFsAttributeInformation, buf, sizeof(buf), &done);
        TST_CHECK(NT_SUCCESS(st) && done == 22 && (*(u32 *)buf & 1), "QueryVolume AttributeInformation");
        st = nt10_io_query_volume(fo, 99, buf, sizeof(buf), &done);
        TST_CHECK(st == STATUS_NOT_SUPPORTED, "QueryVolume invalid class");
        /* device ioctl stats */
        memset(buf, 0, sizeof(buf));
        st = nt10_io_device_ioctl(fo, IOCTL_RAMFS_QUERY_STATS, 0, 0, buf, 48, &done);
        TST_CHECK(NT_SUCCESS(st) && done == 48 && *(u32 *)buf == 1 && *(u32 *)(buf + 8) >= 10, "IOCTL_RAMFS_QUERY_STATS");
        st = nt10_io_device_ioctl(fo, 0x12345678, 0, 0, buf, 8, &done);
        TST_CHECK(st == STATUS_INVALID_DEVICE_REQUEST, "DeviceIoControl invalid code");
        st = nt10_io_close_handle(h);
        TST_CHECK(NT_SUCCESS(st), "close python312.zip handle");
    }

    /* query full attributes / basic attributes by path */
    u8 ai[0x40];
    memset(ai, 0, sizeof(ai));
    st = nt10_io_query_full_attributes("\\??\\c:\\python312\\python312.zip", ai, 0x38);
    TST_CHECK(NT_SUCCESS(st) && (*(u32 *)(ai + 48) & 0x80), "nt10_io_query_full_attributes");
    memset(ai, 0, sizeof(ai));
    st = nt10_io_query_attributes("\\??\\c:\\python312\\python312.zip", ai, 40);
    TST_CHECK(NT_SUCCESS(st) && (*(u32 *)(ai + 32) & 0x80), "nt10_io_query_attributes");
    st = nt10_io_query_attributes("\\??\\c:\\python312\\missing.bin", ai, 40);
    TST_CHECK(!NT_SUCCESS(st), "query attributes missing file fails");
}

static void tst_ramfs_write_read_delete(void)
{
    NTSTATUS st = 0; u32 info = 0;
    const char *path = "\\??\\c:\\temp\\io_selftest.bin";
    u64 h = tst_open_path(path, GENERIC_READ | GENERIC_WRITE | DELETE, 0,
                          FILE_OPEN_IF, FILE_SYNCHRONOUS_IO_NONALERT, &st, &info);
    TST_CHECK(NT_SUCCESS(st) && h != 0 && info == FILE_CREATED, "create temp\\io_selftest.bin");
    if (!h) return;
    PFILE_OBJECT fo = nt10_io_file_from_handle(h);
    const char *msg = "hello io";
    u32 done = 0;
    st = nt10_io_write(fo, 0, (void *)msg, 8, &done);
    TST_CHECK(NT_SUCCESS(st) && done == 8, "write 8 bytes");
    u8 sbuf[24];
    memset(sbuf, 0, sizeof(sbuf));
    st = nt10_io_query_info(fo, FileStandardInformation, sbuf, 24, &done);
    TST_CHECK(NT_SUCCESS(st) && *(u64 *)(sbuf + 8) == 8, "EOF == 8 after write");
    i64 zero = 0;
    st = nt10_io_set_info(fo, FilePositionInformation, &zero, 8);
    TST_CHECK(NT_SUCCESS(st) && fo->CurrentByteOffset == 0, "SetFilePosition 0");
    u8 rbuf[16];
    memset(rbuf, 0, sizeof(rbuf));
    st = nt10_io_read(fo, 0, rbuf, sizeof(rbuf), &done);
    TST_CHECK(NT_SUCCESS(st) && done == 8 && memcmp(rbuf, "hello io", 8) == 0, "read back hello io");
    st = nt10_io_read(fo, 0, rbuf, sizeof(rbuf), &done);
    TST_CHECK(NT_SUCCESS(st) && done == 0, "read at EOF returns 0 bytes");
    /* truncate / extend via FileEndOfFileInformation */
    u64 newsz = 16;
    st = nt10_io_set_info(fo, FileEndOfFileInformation, &newsz, 8);
    TST_CHECK(NT_SUCCESS(st), "FileEndOfFileInformation extend");
    memset(sbuf, 0, sizeof(sbuf));
    st = nt10_io_query_info(fo, FileStandardInformation, sbuf, 24, &done);
    TST_CHECK(NT_SUCCESS(st) && *(u64 *)(sbuf + 8) == 16, "EOF == 16 after extension");
    /* delete disposition + close */
    u8 del = 1;
    st = nt10_io_set_info(fo, FileDispositionInformation, &del, 1);
    TST_CHECK(NT_SUCCESS(st) && fo->DeletePending != 0, "set delete disposition");
    st = nt10_io_close_handle(h);
    TST_CHECK(NT_SUCCESS(st), "close deleted file handle");
    st = 0;
    u64 h2 = tst_open_path(path, GENERIC_READ, FILE_SHARE_READ, FILE_OPEN,
                           FILE_SYNCHRONOUS_IO_NONALERT, &st, &info);
    TST_CHECK(st == STATUS_OBJECT_NAME_NOT_FOUND && h2 == 0, "deleted file no longer opens");
}

static void tst_ramfs_dirs_share(void)
{
    NTSTATUS st = 0; u32 info = 0; u32 done = 0;
    /* create dir temp\dir1 */
    u64 dh = tst_open_path("\\??\\c:\\temp\\dir1", GENERIC_READ | GENERIC_WRITE | DELETE, 0,
                           FILE_OPEN_IF, FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, &st, &info);
    TST_CHECK(NT_SUCCESS(st) && dh != 0, "create directory temp\\dir1");
    if (dh) { st = nt10_io_close_handle(dh); TST_CHECK(NT_SUCCESS(st), "close dir1 handle"); }

    /* open temp dir and enumerate */
    u64 th = tst_open_path("\\??\\c:\\temp", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           FILE_OPEN, FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, &st, &info);
    TST_CHECK(NT_SUCCESS(st) && th != 0, "open temp directory");
    if (th) {
        PFILE_OBJECT dfo = nt10_io_file_from_handle(th);
        u8 dbuf[1024];
        memset(dbuf, 0, sizeof(dbuf));
        st = nt10_io_query_directory(dfo, FileDirectoryInformation, dbuf, sizeof(dbuf), 0, 0, &done, 1);
        TST_CHECK(NT_SUCCESS(st) && done >= 64, "QueryDirectory FileDirectoryInformation");
        int found = 0;
        if (NT_SUCCESS(st)) {
            u32 off = 0;
            for (u32 guard = 0; guard < 32 && off + 64 <= done; guard++) {
                u32 next = *(u32 *)(dbuf + off);
                u32 nlen = *(u32 *)(dbuf + off + 60);
                if (nlen == 8 && off + 64 + 8 <= sizeof(dbuf)) {
                    const char *nm = (const char *)(dbuf + off + 64);
                    char tmp[8];
                    for (int i = 0; i < 4; i++) tmp[i] = nm[i * 2];
                    if (tmp[0] == 'd' && tmp[1] == 'i' && tmp[2] == 'r' && tmp[3] == '1') found = 1;
                }
                if (!next) break;
                off += next;
            }
        }
        TST_CHECK(found, "QueryDirectory finds dir1");
        memset(dbuf, 0, sizeof(dbuf));
        done = 0;
        st = nt10_io_query_directory(dfo, FileFullDirectoryInformation, dbuf, sizeof(dbuf), 0, 0, &done, 1);
        TST_CHECK(NT_SUCCESS(st) && done >= 68, "QueryDirectory FileFullDirectoryInformation");
        st = nt10_io_close_handle(th);
        TST_CHECK(NT_SUCCESS(st), "close temp directory handle");
    }

    /* remove dir1 (empty) */
    u64 d2 = tst_open_path("\\??\\c:\\temp\\dir1", DELETE, FILE_SHARE_DELETE, FILE_OPEN,
                           FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, &st, &info);
    TST_CHECK(NT_SUCCESS(st) && d2 != 0, "reopen dir1 for delete");
    if (d2) {
        u8 del = 1;
        st = nt10_io_set_info(nt10_io_file_from_handle(d2), FileDispositionInformation, &del, 1);
        TST_CHECK(NT_SUCCESS(st), "delete empty dir1 disposition");
        st = nt10_io_close_handle(d2);
        TST_CHECK(NT_SUCCESS(st), "close deleted dir1");
    }

    /* sharing violation checks */
    const char *sp = "\\??\\c:\\temp\\share.bin";
    u64 sh1 = tst_open_path(sp, GENERIC_READ | GENERIC_WRITE, 0, FILE_OPEN_IF,
                            FILE_SYNCHRONOUS_IO_NONALERT, &st, &info);
    TST_CHECK(NT_SUCCESS(st) && sh1 != 0, "open share.bin exclusive");
    if (sh1) {
        NTSTATUS st2 = 0; u32 info2 = 0;
        u64 sh2 = tst_open_path(sp, GENERIC_READ, FILE_SHARE_READ, FILE_OPEN,
                                FILE_SYNCHRONOUS_IO_NONALERT, &st2, &info2);
        TST_CHECK(st2 == STATUS_SHARING_VIOLATION && sh2 == 0, "share violation on second open");
        st = nt10_io_close_handle(sh1);
        TST_CHECK(NT_SUCCESS(st), "close share.bin first handle");
        st2 = 0;
        sh2 = tst_open_path(sp, GENERIC_READ, FILE_SHARE_READ, FILE_OPEN,
                            FILE_SYNCHRONOUS_IO_NONALERT, &st2, &info2);
        TST_CHECK(NT_SUCCESS(st2) && sh2 != 0, "reopen share.bin after close");
        if (sh2) {
            u8 del = 1;
            st = nt10_io_set_info(nt10_io_file_from_handle(sh2), FileDispositionInformation, &del, 1);
            (void)st;
            nt10_io_close_handle(sh2);
        }
    }
}

static void tst_queue(void)
{
    if (!g_tst_dev) { TST_CHECK(0, "tst_queue without test device"); return; }
    u32 tags[4] = { 0xB, 0xC, 0xE, 0xD };
    PIRP irps[4];
    for (int i = 0; i < 4; i++) {
        irps[i] = IoAllocateIrp(1, 0);
        TST_CHECK(irps[i] != 0, "IoAllocateIrp for queue");
        if (irps[i]) irps[i]->UserBuffer = &tags[i];
    }
    g_tst_order_count = 0;
    g_tst_hold = 1;
    u32 k0 = 0, k5 = 5, k3 = 3;
    IoStartPacket(g_tst_dev, irps[0], &k0, 0); /* B starts (held in flight) */
    IoStartPacket(g_tst_dev, irps[1], &k0, 0); /* C key 0 */
    IoStartPacket(g_tst_dev, irps[3], &k5, 0); /* D key 5 */
    IoStartPacket(g_tst_dev, irps[2], &k3, 0); /* E key 3 */
    TST_CHECK(g_tst_dev->DeviceQueue.Busy != 0 && g_tst_dev->CurrentIrp == irps[0], "IoStartPacket first in flight");
    g_tst_hold = 0;
    tst_start_io(g_tst_dev, irps[0]); /* releases B then drains C, E, D */
    TST_CHECK(g_tst_order_count == 4, "queue drained 4 packets");
    if (g_tst_order_count == 4) {
        TST_CHECK(g_tst_order[0] == 0xB && g_tst_order[1] == 0xC &&
                  g_tst_order[2] == 0xE && g_tst_order[3] == 0xD, "queue FIFO + sort-key order");
    }
    TST_CHECK(g_tst_dev->DeviceQueue.Busy == 0 && g_tst_dev->CurrentIrp == 0, "device queue idle after drain");
    for (int i = 0; i < 4; i++) if (irps[i]) IoFreeIrp(irps[i]);
}

static void tst_stack(void)
{
    u16 dbuf[40];
    UNICODE_STRING dname = tst_ustr(dbuf, "\\driver\\iotestfilter");
    NTSTATUS st = IoCreateDriver(&dname, (void *)tst_filter_entry);
    TST_CHECK(NT_SUCCESS(st) && g_tst_filter_dev != 0, "IoCreateDriver(\\driver\\iotestfilter)");
    if (!g_tst_filter_dev || !g_tst_dev) return;
    PDEVICE_OBJECT attached = 0;
    st = IoAttachDeviceToDeviceStackSafe(g_tst_filter_dev, g_tst_dev, &attached);
    TST_CHECK(NT_SUCCESS(st) && attached == g_tst_dev, "IoAttachDeviceToDeviceStackSafe");
    TST_CHECK(g_tst_dev->AttachedDevice == g_tst_filter_dev, "lower->AttachedDevice == filter");
    TST_CHECK(g_tst_filter_dev->StackSize == g_tst_dev->StackSize + 1, "filter StackSize = lower+1");
    TST_CHECK(IoGetAttachedDevice(g_tst_dev) == g_tst_filter_dev, "IoGetAttachedDevice(top) == filter");
    TST_CHECK(IoGetLowerDeviceObject(g_tst_filter_dev) == g_tst_dev, "IoGetLowerDeviceObject(filter) == test");
    PDEVICE_OBJECT base = IoGetDeviceAttachmentBaseRef(g_tst_filter_dev);
    TST_CHECK(base == g_tst_dev, "IoGetDeviceAttachmentBaseRef");
    if (base) __atomic_sub_fetch(&base->ReferenceCount, 1, __ATOMIC_ACQ_REL);
    PDEVICE_OBJECT ref = IoGetAttachedDeviceReference(g_tst_dev);
    TST_CHECK(ref == g_tst_filter_dev, "IoGetAttachedDeviceReference");
    if (ref) __atomic_sub_fetch(&ref->ReferenceCount, 1, __ATOMIC_ACQ_REL);

    /* forward IRP through filter, check completion ordering */
    g_tst_order_count = 0;
    PIRP irp = IoAllocateIrp((u8)g_tst_filter_dev->StackSize, 0);
    TST_CHECK(irp != 0, "alloc IRP for filter stack");
    if (irp) {
        PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
        sp->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
        IoSetCompletionRoutine(irp, tst_caller_done, 0, 1, 1, 1);
        NTSTATUS fst = IoCallDriver(g_tst_filter_dev, irp);
        TST_CHECK(fst == STATUS_SUCCESS, "filtered IRP call status");
        TST_CHECK(g_tst_order_count == 4, "completion chain has 4 entries");
        if (g_tst_order_count == 4) {
            TST_CHECK(g_tst_order[0] == 0x20 && g_tst_order[1] == 0x10 &&
                      g_tst_order[2] == 0x30 && g_tst_order[3] == 0x40,
                      "dispatch/complete order filter,lower,filter-done,caller-done");
        }
        TST_CHECK(irp->IoStatus.Information == 0x77 && NT_SUCCESS(irp->IoStatus.Status), "filtered IRP status/info");
        IoFreeIrp(irp);
    }

    IoDetachDevice(g_tst_dev);
    TST_CHECK(g_tst_dev->AttachedDevice == 0 && IoGetLowerDeviceObject(g_tst_filter_dev) == 0, "IoDetachDevice");
    TST_CHECK(IoGetAttachedDevice(g_tst_dev) == g_tst_dev, "IoGetAttachedDevice after detach");
}

static void tst_builders(void)
{
    /* buffered IOCTL happy path */
    KEVENT7 ev; IO_STATUS_BLOCK iosb;
    tst_zero_event(&ev);
    memset(&iosb, 0, sizeof(iosb));
    u8 in[3] = { 'A', 'b', 'c' };
    u8 out[8];
    memset(out, 0, sizeof(out));
    PIRP irp = IoBuildDeviceIoControlRequest(IOCTL_TEST_ECHO, g_tst_dev, in, 3, out, 8, 0, &ev, &iosb);
    TST_CHECK(irp != 0, "IoBuildDeviceIoControlRequest alloc");
    if (irp) {
        NTSTATUS st = IoCallDriver(g_tst_dev, irp);
        TST_CHECK(st == STATUS_SUCCESS && NT_SUCCESS(iosb.Status) && iosb.Information == 8, "buffered IOCTL status/info");
        TST_CHECK(out[0] == 'a' && out[1] == 'B' && out[2] == 'C' && out[3] == 0, "buffered IOCTL output copyback");
        TST_CHECK(tst_event_signaled(&ev), "buffered IOCTL event signaled");
    }
    /* buffered IOCTL failure path */
    KEVENT7 ev2; IO_STATUS_BLOCK iosb2;
    tst_zero_event(&ev2);
    memset(&iosb2, 0, sizeof(iosb2));
    u8 out2[8];
    memset(out2, 0, sizeof(out2));
    irp = IoBuildDeviceIoControlRequest(IOCTL_TEST_FAIL, g_tst_dev, 0, 0, out2, 8, 0, &ev2, &iosb2);
    TST_CHECK(irp != 0, "IoBuildDeviceIoControlRequest fail alloc");
    if (irp) {
        NTSTATUS st = IoCallDriver(g_tst_dev, irp);
        TST_CHECK(st == STATUS_ACCESS_DENIED && iosb2.Status == STATUS_ACCESS_DENIED &&
                  iosb2.Information == 0 && tst_event_signaled(&ev2), "buffered IOCTL failure propagation");
    }

    /* IoBuildSynchronousFsdRequest READ through RAMFS */
    NTSTATUS st = 0; u32 ci = 0;
    u64 h = tst_open_path("\\??\\c:\\temp\\fsd_selftest.bin", GENERIC_READ | GENERIC_WRITE | DELETE, 0,
                          FILE_OPEN_IF, FILE_SYNCHRONOUS_IO_NONALERT, &st, &ci);
    TST_CHECK(NT_SUCCESS(st) && h != 0, "create temp\\fsd_selftest.bin");
    if (h && g_ramfs_dev_selftest) {
        PFILE_OBJECT fo = nt10_io_file_from_handle(h);
        u32 done = 0;
        const char *data = "ABCDEFGH";
        st = nt10_io_write(fo, 0, (void *)data, 8, &done);
        TST_CHECK(NT_SUCCESS(st) && done == 8, "write fsd_selftest data");
        i64 off = 0;
        KEVENT7 ev3; IO_STATUS_BLOCK iosb3;
        tst_zero_event(&ev3);
        memset(&iosb3, 0, sizeof(iosb3));
        u8 rbuf[8];
        memset(rbuf, 0, sizeof(rbuf));
        PIRP rirp = IoBuildSynchronousFsdRequest(IRP_MJ_READ, g_ramfs_dev_selftest, rbuf, 4, &off, &ev3, &iosb3);
        TST_CHECK(rirp != 0, "IoBuildSynchronousFsdRequest alloc");
        if (rirp) {
            PIO_STACK_LOCATION rsp = IoGetNextIrpStackLocation(rirp);
            rsp->FileObject = fo;
            NTSTATUS rst = IoCallDriver(g_ramfs_dev_selftest, rirp);
            TST_CHECK(rst == STATUS_SUCCESS && NT_SUCCESS(iosb3.Status) && iosb3.Information == 4, "FSD READ status/info");
            TST_CHECK(rbuf[0] == 'A' && rbuf[1] == 'B' && rbuf[2] == 'C' && rbuf[3] == 'D', "FSD READ buffer");
            TST_CHECK(tst_event_signaled(&ev3), "FSD READ event signaled");
        }
        u8 del = 1;
        nt10_io_set_info(fo, FileDispositionInformation, &del, 1);
        nt10_io_close_handle(h);
    }

    /* IoReuseIrp resets stack state */
    PIRP ri = IoAllocateIrp(1, 0);
    if (ri) {
        IoReuseIrp(ri, STATUS_UNSUCCESSFUL);
        TST_CHECK(ri->CurrentLocation == 2 && ri->StackCount == 1 && ri->IoStatus.Status == STATUS_UNSUCCESSFUL, "IoReuseIrp reset");
        IoFreeIrp(ri);
    }
    /* associated IRP bookkeeping */
    PIRP master = IoAllocateIrp(2, 0);
    if (master) {
        PIRP child = IoMakeAssociatedIrp(master, 1);
        TST_CHECK(child != 0 && child->Flags == IRP_ASSOCIATED_IRP &&
                  child->AssociatedIrp.MasterIrp == master && master->AssociatedIrp.IrpCount == 1, "IoMakeAssociatedIrp");
        if (child) IoFreeIrp(child);
        IoFreeIrp(master);
    }
}

int nt10_io_selftest(void)
{
    g_tst_fail = 0;
    kprintf("\n[io] NT10 I/O manager selftest (ReactOS selective port)...\n");
    nt10_io_init();

    int before = g_tst_fail;
    tst_io_core();
    kprintf("[reactos-port] I/O core (IRP/device/symlink/timer) : %s\n", g_tst_fail == before ? "PASS" : "FAIL");

    before = g_tst_fail;
    tst_ramfs_basic();
    tst_ramfs_write_read_delete();
    tst_ramfs_dirs_share();
    kprintf("[reactos-port] RAMFS + IoCreateFile/read/write/query/volume/ioctl/share : %s\n",
            g_tst_fail == before ? "PASS" : "FAIL");

    before = g_tst_fail;
    tst_queue();
    tst_stack();
    tst_builders();
    kprintf("[reactos-port] I/O queues + device stacks + IRP builders : %s\n",
            g_tst_fail == before ? "PASS" : "FAIL");

    return g_tst_fail;
}
