/* reactos_io_file.c — FILE_OBJECT bookkeeping + IoCreateFile/IoRead/IoWrite/
 * IoQueryInformation style helpers layered on the ReactOS-ported I/O manager.
 * The public IoCreateFile/IoCreateFileEx/IoCreateFileSpecifyDeviceObjectHint
 * signatures follow sdk/include/xdk/iofuncs.h (ReactOS) and the NT10 headers.
 */
#include "reactos_io.h"

#define EXPORT __declspec(dllexport)
extern void *memcpy(void *d, const void *s, u64 n);
extern void *memset(void *d, int c, u64 n);
extern int strcmp(const char *a, const char *b);
extern u64 strlen(const char *s);
extern u32 KeSetEvent(void *ev, u32 inc, u8 wait);
extern void KeInitializeEvent(void *ev, u32 type, u8 state);
extern void KeStallExecutionProcessor(u32 us);

#define NT10_MAX_HANDLES 64
#define NT10_IO_HANDLE_BASE 0x50000ULL
#define NT10_IO_HANDLE_STEP 4ULL
#define FILE_EXECUTE7 0x00000020u
#define FILE_OPEN_FOR_BACKUP_INTENT7 0x00004000u
#define FILE_DELETE_ON_CLOSE7 0x00001000u
#define FILE_NO_INTERMEDIATE_BUFFERING7 0x00000008u

static PFILE_OBJECT g_file_table[NT10_MAX_HANDLES];

static void iof_zero_event(KEVENT7 *ev)
{
    memset(ev, 0, sizeof(*ev));
    KeInitializeEvent(ev, 0, 0);
}

static void iof_wait_event(KEVENT7 *ev)
{
    volatile u32 *sig = (volatile u32 *)((u8 *)ev + 4);
    for (u32 i = 0; i < 2000000 && !*sig; i++) KeStallExecutionProcessor(10);
}

static NTSTATUS iof_sync_done(PDEVICE_OBJECT dev, PIRP irp, void *ctx)
{
    (void)dev; (void)irp;
    if (ctx) KeSetEvent(ctx, 0, 0);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static u64 iof_file_name_hash(PFILE_OBJECT fo)
{
    /* FNV-1a over the NT file name (ASCII lowered) */
    u64 h = 1469598103934665603ULL;
    if (!fo || !fo->NameBuffer) return h;
    for (u32 i = 0; fo->NameBuffer[i]; i++) {
        u16 c = fo->NameBuffer[i];
        if (c >= 'A' && c <= 'Z') c = (u16)(c + 32);
        h ^= (u8)c;
        h *= 1099511628211ULL;
    }
    return h;
}

static int iof_same_name_ci(PFILE_OBJECT a, PFILE_OBJECT b)
{
    if (!a || !b) return 0;
    if (!a->NameBuffer || !b->NameBuffer) return a->NameBuffer == b->NameBuffer;
    for (u32 i = 0; ; i++) {
        u16 ca = a->NameBuffer[i], cb = b->NameBuffer[i];
        if (ca >= 'A' && ca <= 'Z') ca = (u16)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (u16)(cb + 32);
        if (ca != cb) return 0;
        if (!ca) return 1;
    }
}

static PFILE_OBJECT iof_alloc_file_object(PDEVICE_OBJECT dev, const char *name, u32 opts)
{
    PFILE_OBJECT fo = (PFILE_OBJECT)kmalloc(sizeof(FILE_OBJECT));
    if (!fo) return 0;
    memset(fo, 0, sizeof(*fo));
    fo->Type = 5; /* IO_TYPE_FILE */
    fo->Size = sizeof(FILE_OBJECT);
    fo->ReferenceCount = 1;
    fo->DeviceObject = dev;
    fo->Flags = FO_SYNCHRONOUS_IO;
    fo->IrpList.Flink = &fo->IrpList;
    fo->IrpList.Blink = &fo->IrpList;
    fo->OpenOptions = opts;
    if (opts & (FILE_SYNCHRONOUS_IO_ALERT | FILE_SYNCHRONOUS_IO_NONALERT)) fo->Flags |= FO_SYNCHRONOUS_IO;
    if (name) {
        u32 n = (u32)strlen(name);
        u16 *buf = (u16 *)kmalloc((u64)(n + 1) * 2);
        if (!buf) { kfree(fo); return 0; }
        for (u32 i = 0; i <= n; i++) buf[i] = (u16)(u8)(i < n ? name[i] : 0);
        fo->NameBuffer = buf;
        fo->NameMaxChars = n + 1;
        fo->FileName.Length = (USHORT)(n * 2);
        fo->FileName.MaximumLength = (USHORT)((n + 1) * 2);
        fo->FileName._pad = 0;
        fo->FileName.Buffer = buf;
    }
    return fo;
}

static void iof_free_file_object(PFILE_OBJECT fo)
{
    if (!fo) return;
    if (fo->NameBuffer) { kfree(fo->NameBuffer); fo->NameBuffer = 0; }
    kfree(fo);
}

u64 nt10_io_handle_valid(u64 handle)
{
    return nt10_io_file_from_handle(handle) ? 1 : 0;
}

/* ASCII lowered path/name of an open file object; returns length. */
u32 nt10_io_handle_query_name(u64 handle, char *out, u32 cap)
{
    PFILE_OBJECT fo = nt10_io_file_from_handle(handle);
    const u16 *src = 0;
    u32 n = 0;
    if (cap) out[0] = 0;
    if (!fo) return 0;
    if (fo->NameBuffer && fo->NameBuffer[0]) src = fo->NameBuffer;
    else if (fo->DeviceObject && fo->DeviceObject->DeviceObjectExtension)
        src = (const u16 *)((NT10_DEVOBJ_EXTENSION *)fo->DeviceObject->DeviceObjectExtension)->DeviceNameBuffer;
    if (!src) return 0;
    for (; src[n] && n + 1 < cap; n++) {
        u16 c = src[n];
        if (c >= 'A' && c <= 'Z') c = (u16)(c - 'A' + 'a');
        out[n] = (c < 128) ? (char)c : '?';
    }
    if (cap) out[n] = 0;
    return n;
}

u64 nt10_io_file_handle_dup(u64 handle)
{
    PFILE_OBJECT fo = nt10_io_file_from_handle(handle);
    if (!fo) return 0;
    for (u32 i = 0; i < NT10_MAX_HANDLES; i++) {
        if (!g_file_table[i]) {
            g_file_table[i] = fo;
            return NT10_IO_HANDLE_BASE + (u64)i * NT10_IO_HANDLE_STEP;
        }
    }
    return 0;
}

PFILE_OBJECT nt10_io_file_from_handle(u64 handle)
{
    if (handle < NT10_IO_HANDLE_BASE) return 0;
    u64 d = handle - NT10_IO_HANDLE_BASE;
    if (d % NT10_IO_HANDLE_STEP) return 0;
    u64 idx = d / NT10_IO_HANDLE_STEP;
    if (idx >= NT10_MAX_HANDLES) return 0;
    return g_file_table[idx];
}

u64 nt10_io_file_handle_alloc(PFILE_OBJECT fo)
{
    if (!fo) return 0;
    for (u32 i = 0; i < NT10_MAX_HANDLES; i++) {
        if (!g_file_table[i]) {
            g_file_table[i] = fo;
            u64 h = NT10_IO_HANDLE_BASE + (u64)i * NT10_IO_HANDLE_STEP;
            fo->Handle = h;
            return h;
        }
    }
    return 0;
}

/* synchronous send helper: keeps IRP alive thanks to the completion routine,
 * copies METHOD_BUFFERED output back and frees the IRP. */
static NTSTATUS iof_send_sync(PDEVICE_OBJECT dev, PIRP irp, u64 *info_out)
{
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    KEVENT7 ev;
    iof_zero_event(&ev);
    IoSetCompletionRoutine(irp, iof_sync_done, &ev, 1, 1, 1);
    NTSTATUS st = IoCallDriver(dev, irp);
    if (st == STATUS_PENDING) {
        iof_wait_event(&ev);
        st = irp->IoStatus.Status;
    } else {
        /* synchronous completion also runs the completion routine; trust
         * Irp->IoStatus which every dispatch path fills in before completing */
        if (irp->IoStatus.Status != 0 || !NT_SUCCESS(st)) st = irp->IoStatus.Status;
        else st = irp->IoStatus.Status;
    }
    u64 info = irp->IoStatus.Information;
    if (irp->Flags & IRP_BUFFERED_IO) {
        if ((irp->Flags & IRP_INPUT_OPERATION) && irp->UserBuffer && irp->AssociatedIrp.SystemBuffer) {
            u64 n = info;
            if (irp->Tail.Aux && n > irp->Tail.Aux) n = irp->Tail.Aux;
            if (n) memcpy(irp->UserBuffer, irp->AssociatedIrp.SystemBuffer, n);
        }
        if ((irp->Flags & IRP_DEALLOCATE_BUFFER) && irp->AssociatedIrp.SystemBuffer) {
            kfree(irp->AssociatedIrp.SystemBuffer);
            irp->AssociatedIrp.SystemBuffer = 0;
            irp->Flags &= ~IRP_DEALLOCATE_BUFFER;
        }
    }
    irp->Flags &= ~(IRP10_BUILT_BY_IO | IRP10_FREE_ON_COMPLETE);
    IoFreeIrp(irp);
    if (info_out) *info_out = info;
    return st;
}

static PIRP iof_make_irp(PDEVICE_OBJECT dev, u8 major)
{
    u8 stack = (dev && dev->StackSize > 0) ? (u8)dev->StackSize : 1;
    PIRP irp = IoAllocateIrp(stack, 0);
    if (!irp) return 0;
    irp->RequestorMode = 0;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    sp->MajorFunction = major;
    sp->MinorFunction = 0;
    return irp;
}

/* low-level path create, returns file object + handle optionally */
static NTSTATUS iopf_create_object(const char *low_path, u64 access, u64 share, u64 disp,
                                   u64 opts, u64 attrs, PDEVICE_OBJECT hint_dev,
                                   const void *ea, u32 ealen,
                                   PFILE_OBJECT *out_fo, u64 *out_handle, u64 *out_create_info)
{
    if (out_fo) *out_fo = 0;
    if (out_handle) *out_handle = 0;
    if (out_create_info) *out_create_info = 0;
    char rel[220];
    PDEVICE_OBJECT dev = 0;
    NTSTATUS st;
    if (hint_dev) {
        dev = IoGetAttachedDevice(hint_dev);
        /* strip leading '\' from low_path; if it starts with '\device\...' skip prefix */
        const char *p = low_path ? low_path : "";
        while (*p == '\\') p++;
        u32 rp = 0;
        while (*p && rp + 1 < sizeof(rel)) rel[rp++] = *p++;
        rel[rp] = 0;
    } else {
        st = nt10_io_path_to_device(low_path, &dev, rel, sizeof(rel));
        if (!NT_SUCCESS(st)) return st;
    }
    if (!dev) return STATUS_OBJECT_PATH_NOT_FOUND;
    PFILE_OBJECT fo = iof_alloc_file_object(dev, rel, (u32)opts);
    if (!fo) return STATUS_INSUFFICIENT_RESOURCES;
    PIRP irp = iof_make_irp(dev, IRP_MJ_CREATE);
    if (!irp) { iof_free_file_object(fo); return STATUS_INSUFFICIENT_RESOURCES; }
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    sp->Parameters.Create.SecurityContext = 0;
    sp->Parameters.Create.Options = (u32)opts;
    sp->Parameters.Create.FileAttributes = (u16)attrs;
    sp->Parameters.Create.ShareAccess = (u16)share;
    sp->Parameters.Create.EaLength = ealen ? ealen : 0;
    sp->Parameters.Create.DesiredAccess = (u32)access;
    sp->Parameters.Create.CreateDisposition = (u32)disp;
    sp->FileObject = fo;
    void *ea_copy = 0;
    if (ea && ealen) {
        ea_copy = kmalloc(ealen);
        if (!ea_copy) { IoFreeIrp(irp); iof_free_file_object(fo); return STATUS_INSUFFICIENT_RESOURCES; }
        memcpy(ea_copy, ea, ealen);
        irp->Tail.AuxiliaryBuffer = ea_copy;
    }
    irp->UserBuffer = 0;
    u64 info = 0;
    st = iof_send_sync(dev, irp, &info);
    if (ea_copy) kfree(ea_copy);
    if (!NT_SUCCESS(st)) {
        iof_free_file_object(fo);
        if (out_create_info) *out_create_info = info;
        return st;
    }
    fo->FinalStatus = st;
    if (out_create_info) *out_create_info = info;
    if (out_fo) *out_fo = fo;
    if (out_handle) {
        u64 h = nt10_io_file_handle_alloc(fo);
        if (!h) {
            iof_free_file_object(fo);
            return STATUS_TOO_MANY_OPENED_FILES;
        }
        *out_handle = h;
    }
    return st;
}

NTSTATUS IoCreateFile(void **file_handle, u32 access, void *oa, void *iosb, i64 *alloc_size,
                      u32 attrs, u32 share, u32 disp, u32 opts, void *ea, u32 ealen, u32 unk)
{
    (void)alloc_size; (void)unk;
    if (!oa) return STATUS_INVALID_PARAMETER;
    POBJECT_ATTRIBUTES p = (POBJECT_ATTRIBUTES)oa;
    char nm[220], low[260];
    /* ObjectName is a pointer to UNICODE_STRING at OA+0x10 */
    UNICODE_STRING *us = p->ObjectName;
    nm[0] = 0; low[0] = 0;
    if (us && us->Buffer) {
        u32 n = us->Length / 2;
        for (u32 i = 0; i < n && i + 1 < sizeof(nm); i++) {
            u16 c = us->Buffer[i];
            if (c >= 'A' && c <= 'Z') c = (u16)(c + 32);
            nm[i] = (c < 128) ? (char)c : '?';
        }
        nm[n < sizeof(nm) - 1 ? n : sizeof(nm) - 1] = 0;
    }
    u32 l = 0;
    while (nm[l] && l + 1 < sizeof(low)) { low[l] = nm[l]; l++; }
    low[l] = 0;
    if (!low[0]) return STATUS_OBJECT_NAME_INVALID;
    PFILE_OBJECT fo = 0;
    u64 handle = 0, cinfo = 0;
    NTSTATUS st = iopf_create_object(low, access, share, disp, opts, attrs, 0,
                                     ea, ealen, &fo, &handle, &cinfo);
    if (iosb) {
        PIO_STATUS_BLOCK iosb7 = (PIO_STATUS_BLOCK)iosb;
        iosb7->Status = st;
        iosb7->Information = NT_SUCCESS(st) ? cinfo : 0;
    }
    if (NT_SUCCESS(st)) {
        if (file_handle) *file_handle = (void *)handle;
        if (fo && (opts & FILE_DELETE_ON_CLOSE7)) fo->DeletePending = 1;
    } else {
        if (file_handle) *file_handle = 0;
    }
    return st;
}

NTSTATUS IoCreateFileEx(void **file_handle, u32 access, void *oa, void *iosb, i64 *alloc_size,
                        u32 attrs, u32 share, u32 disp, u32 opts, void *ea, u32 ealen,
                        void *drv_ctx, u32 unk)
{
    (void)drv_ctx;
    return IoCreateFile(file_handle, access, oa, iosb, alloc_size, attrs, share, disp, opts, ea, ealen, unk);
}

NTSTATUS IoCreateFileSpecifyDeviceObjectHint(void **file_handle, u32 access, void *oa, void *iosb,
                                             i64 *alloc_size, u32 attrs, u32 share, u32 disp,
                                             u32 opts, void *ea, u32 ealen, void *dev, u32 unk)
{
    (void)alloc_size; (void)unk;
    if (!oa) return STATUS_INVALID_PARAMETER;
    POBJECT_ATTRIBUTES p = (POBJECT_ATTRIBUTES)oa;
    UNICODE_STRING *us = p->ObjectName;
    char nm[220], low[260];
    nm[0] = 0;
    if (us && us->Buffer) {
        u32 n = us->Length / 2;
        for (u32 i = 0; i < n && i + 1 < sizeof(nm); i++) {
            u16 c = us->Buffer[i];
            if (c >= 'A' && c <= 'Z') c = (u16)(c + 32);
            nm[i] = (c < 128) ? (char)c : '?';
        }
        nm[n < sizeof(nm) - 1 ? n : sizeof(nm) - 1] = 0;
    }
    u32 l = 0;
    while (nm[l] && l + 1 < sizeof(low)) { low[l] = nm[l]; l++; }
    low[l] = 0;
    PFILE_OBJECT fo = 0;
    u64 handle = 0, cinfo = 0;
    NTSTATUS st = iopf_create_object(low, access, share, disp, opts, attrs,
                                     (PDEVICE_OBJECT)dev, ea, ealen, &fo, &handle, &cinfo);
    if (iosb) {
        PIO_STATUS_BLOCK iosb7 = (PIO_STATUS_BLOCK)iosb;
        iosb7->Status = st;
        iosb7->Information = NT_SUCCESS(st) ? cinfo : 0;
    }
    if (NT_SUCCESS(st)) {
        if (file_handle) *file_handle = (void *)handle;
        if (fo && (opts & FILE_DELETE_ON_CLOSE7)) fo->DeletePending = 1;
    } else if (file_handle) *file_handle = 0;
    return st;
}

/* Kernel path open used by nt10_io_query_full_attributes / selftest:
 * dev is the target device (top of stack), rel_path relative to device. */
PFILE_OBJECT nt10_io_open_kernel_path(PDEVICE_OBJECT dev, const char *rel_path, u32 access,
                                      u32 share, u32 disp, u32 opts, u32 attrs,
                                      NTSTATUS *out_status, u32 *out_info)
{
    if (out_status) *out_status = STATUS_INVALID_PARAMETER;
    if (out_info) *out_info = 0;
    if (!dev) return 0;
    dev = IoGetAttachedDevice(dev);
    PFILE_OBJECT fo = iof_alloc_file_object(dev, rel_path ? rel_path : "", opts);
    if (!fo) { if (out_status) *out_status = STATUS_INSUFFICIENT_RESOURCES; return 0; }
    PIRP irp = iof_make_irp(dev, IRP_MJ_CREATE);
    if (!irp) { iof_free_file_object(fo); if (out_status) *out_status = STATUS_INSUFFICIENT_RESOURCES; return 0; }
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    sp->Parameters.Create.Options = opts;
    sp->Parameters.Create.FileAttributes = (u16)attrs;
    sp->Parameters.Create.ShareAccess = (u16)share;
    sp->Parameters.Create.DesiredAccess = access;
    sp->Parameters.Create.CreateDisposition = disp;
    sp->FileObject = fo;
    u64 info = 0;
    NTSTATUS st = iof_send_sync(dev, irp, &info);
    if (out_status) *out_status = st;
    if (out_info) *out_info = (u32)info;
    if (!NT_SUCCESS(st)) { iof_free_file_object(fo); return 0; }
    fo->FinalStatus = st;
    return fo;
}

static NTSTATUS iof_send_close(PFILE_OBJECT fo, u8 major)
{
    if (!fo) return STATUS_INVALID_PARAMETER;
    PDEVICE_OBJECT dev = fo->DeviceObject ? IoGetAttachedDevice(fo->DeviceObject) : 0;
    if (!dev) return STATUS_INVALID_PARAMETER;
    PIRP irp = iof_make_irp(dev, major);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    sp->FileObject = fo;
    u64 info = 0;
    return iof_send_sync(dev, irp, &info);
}

NTSTATUS nt10_io_close_handle(u64 handle)
{
    PFILE_OBJECT fo = nt10_io_file_from_handle(handle);
    if (!fo) return STATUS_INVALID_HANDLE;
    /* remove from table first so share checks no longer see it */
    u64 d = handle - NT10_IO_HANDLE_BASE;
    u64 idx = d / NT10_IO_HANDLE_STEP;
    if (idx < NT10_MAX_HANDLES && g_file_table[idx] == fo) g_file_table[idx] = 0;
    /* Still referenced by a duplicated handle?  Shared file object stays alive. */
    for (u32 i = 0; i < NT10_MAX_HANDLES; i++)
        if (g_file_table[i] == fo) return STATUS_SUCCESS;
    NTSTATUS st = iof_send_close(fo, IRP_MJ_CLEANUP);
    iof_send_close(fo, IRP_MJ_CLOSE);
    iof_free_file_object(fo);
    return st;
}

static NTSTATUS iof_close_anon(PFILE_OBJECT fo)
{
    if (!fo) return STATUS_INVALID_PARAMETER;
    iof_send_close(fo, IRP_MJ_CLEANUP);
    iof_send_close(fo, IRP_MJ_CLOSE);
    iof_free_file_object(fo);
    return STATUS_SUCCESS;
}

PFILE_OBJECT IoCreateStreamFileObject(PDEVICE_OBJECT dev)
{
    if (!dev) return 0;
    PFILE_OBJECT fo = iof_alloc_file_object(IoGetAttachedDevice(dev), "", 0);
    if (fo) { fo->Handle = 0; fo->Flags |= FO_SYNCHRONOUS_IO; }
    return fo;
}

PFILE_OBJECT IoCreateStreamFileObjectEx(PDEVICE_OBJECT dev, void *nul)
{
    (void)nul;
    return IoCreateStreamFileObject(dev);
}

PFILE_OBJECT IoCreateStreamFileObjectEx2(PDEVICE_OBJECT dev, void *a, void *b)
{
    (void)a; (void)b;
    return IoCreateStreamFileObject(dev);
}

PFILE_OBJECT IoCreateStreamFileObjectLite(PDEVICE_OBJECT dev)
{
    return IoCreateStreamFileObject(dev);
}

/* ------------------------------------------------------------------ */
/* syscall-facing helpers                                             */
/* ------------------------------------------------------------------ */
NTSTATUS nt10_io_sys_create_ea(const char *low_path, u64 access, u64 share, u64 disp,
                               u64 opts, u64 attrs, const void *ea, u32 ealen,
                               u64 *out_handle, u64 *out_info)
{
    PFILE_OBJECT fo = 0;
    u64 handle = 0, cinfo = 0;
    NTSTATUS st = iopf_create_object(low_path, access, share, disp, opts, attrs, 0,
                                     ea, ealen, &fo, &handle, &cinfo);
    if (out_handle) *out_handle = handle;
    if (out_info) *out_info = cinfo;
    return st;
}

NTSTATUS nt10_io_sys_create(const char *low_path, u64 access, u64 share, u64 disp,
                            u64 opts, u64 attrs, u64 *out_handle, u64 *out_info)
{
    return nt10_io_sys_create_ea(low_path, access, share, disp, opts, attrs, 0, 0,
                                 out_handle, out_info);
}

NTSTATUS nt10_io_sys_open(const char *low_path, u64 access, u64 share, u64 opts,
                          u64 *out_handle, u64 *out_info)
{
    return nt10_io_sys_create(low_path, access, share, FILE_OPEN, opts, FILE_ATTRIBUTE_NORMAL,
                              out_handle, out_info);
}

NTSTATUS nt10_io_read(PFILE_OBJECT fo, i64 *offset_ptr, void *buf, u32 len, u32 *done)
{
    if (done) *done = 0;
    if (!fo || !buf) return STATUS_INVALID_PARAMETER;
    PDEVICE_OBJECT dev = IoGetRelatedDeviceObject(fo);
    if (!dev) return STATUS_INVALID_DEVICE_REQUEST;
    PIRP irp = iof_make_irp(dev, IRP_MJ_READ);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    i64 used = offset_ptr ? *offset_ptr : fo->CurrentByteOffset;
    sp->Parameters.Read.Length = len;
    sp->Parameters.Read.Key = 0;
    sp->Parameters.Read.ByteOffset = used;
    sp->FileObject = fo;
    irp->UserBuffer = buf;
    u64 info = 0;
    NTSTATUS st = iof_send_sync(dev, irp, &info);
    if (NT_SUCCESS(st)) {
        if (done) *done = (u32)info;
        fo->CurrentByteOffset = used + (i64)info;
    }
    return st;
}

NTSTATUS nt10_io_write(PFILE_OBJECT fo, i64 *offset_ptr, void *buf, u32 len, u32 *done)
{
    if (done) *done = 0;
    if (!fo || (!buf && len)) return STATUS_INVALID_PARAMETER;
    PDEVICE_OBJECT dev = IoGetRelatedDeviceObject(fo);
    if (!dev) return STATUS_INVALID_DEVICE_REQUEST;
    PIRP irp = iof_make_irp(dev, IRP_MJ_WRITE);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    i64 used = offset_ptr ? *offset_ptr : fo->CurrentByteOffset;
    sp->Parameters.Write.Length = len;
    sp->Parameters.Write.Key = 0;
    sp->Parameters.Write.ByteOffset = used;
    sp->FileObject = fo;
    irp->UserBuffer = buf;
    u64 info = 0;
    NTSTATUS st = iof_send_sync(dev, irp, &info);
    if (NT_SUCCESS(st)) {
        if (done) *done = (u32)info;
        fo->CurrentByteOffset = used + (i64)info;
    }
    return st;
}

NTSTATUS nt10_io_query_info(PFILE_OBJECT fo, u32 cls, void *buf, u32 len, u32 *done)
{
    if (done) *done = 0;
    if (!fo) return STATUS_INVALID_HANDLE;
    PDEVICE_OBJECT dev = IoGetRelatedDeviceObject(fo);
    if (!dev) return STATUS_INVALID_DEVICE_REQUEST;
    PIRP irp = iof_make_irp(dev, IRP_MJ_QUERY_INFORMATION);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    sp->Parameters.QueryFile.Length = len;
    sp->Parameters.QueryFile.FileInformationClass = cls;
    sp->FileObject = fo;
    irp->UserBuffer = buf;
    u64 info = 0;
    NTSTATUS st = iof_send_sync(dev, irp, &info);
    if (done) *done = (u32)info;
    return st;
}

NTSTATUS nt10_io_set_info(PFILE_OBJECT fo, u32 cls, void *buf, u32 len)
{
    if (!fo) return STATUS_INVALID_HANDLE;
    PDEVICE_OBJECT dev = IoGetRelatedDeviceObject(fo);
    if (!dev) return STATUS_INVALID_DEVICE_REQUEST;
    PIRP irp = iof_make_irp(dev, IRP_MJ_SET_INFORMATION);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    sp->Parameters.SetFile.Length = len;
    sp->Parameters.SetFile.FileInformationClass = cls;
    sp->FileObject = fo;
    irp->UserBuffer = buf;
    u64 info = 0;
    return iof_send_sync(dev, irp, &info);
}

NTSTATUS nt10_io_query_volume(PFILE_OBJECT fo, u32 cls, void *buf, u32 len, u32 *done)
{
    if (done) *done = 0;
    PDEVICE_OBJECT dev = fo ? IoGetRelatedDeviceObject(fo) : 0;
    if (!dev) return STATUS_INVALID_HANDLE;
    PIRP irp = iof_make_irp(dev, IRP_MJ_QUERY_VOLUME_INFORMATION);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    sp->Parameters.QueryVolume.Length = len;
    sp->Parameters.QueryVolume.FsInformationClass = cls;
    sp->FileObject = fo;
    irp->UserBuffer = buf;
    u64 info = 0;
    NTSTATUS st = iof_send_sync(dev, irp, &info);
    if (done) *done = (u32)info;
    return st;
}

NTSTATUS nt10_io_device_ioctl(PFILE_OBJECT fo, u32 code, void *inbuf, u32 inlen,
                              void *outbuf, u32 outlen, u32 *done)
{
    if (done) *done = 0;
    PDEVICE_OBJECT dev = fo ? IoGetRelatedDeviceObject(fo) : 0;
    if (!dev) return STATUS_INVALID_HANDLE;
    PIRP irp = iof_make_irp(dev, IRP_MJ_DEVICE_CONTROL);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    sp->Parameters.DeviceIoControl.IoControlCode = code;
    sp->Parameters.DeviceIoControl.InputBufferLength = inlen;
    sp->Parameters.DeviceIoControl.OutputBufferLength = outlen;
    sp->FileObject = fo;
    u32 method = IO_METHOD_FROM_CTL_CODE(code);
    if (method == METHOD_BUFFERED) {
        u32 bl = inlen > outlen ? inlen : outlen;
        if (bl) {
            void *sb = kmalloc(bl);
            if (!sb) { IoFreeIrp(irp); return STATUS_INSUFFICIENT_RESOURCES; }
            memset(sb, 0, bl);
            if (inbuf && inlen) memcpy(sb, inbuf, inlen);
            irp->AssociatedIrp.SystemBuffer = sb;
            irp->Flags |= IRP_BUFFERED_IO | IRP_INPUT_OPERATION | IRP_DEALLOCATE_BUFFER;
            irp->UserBuffer = outbuf;
            irp->Tail.Aux = outlen;
        } else {
            irp->UserBuffer = outbuf;
        }
    } else {
        sp->Parameters.DeviceIoControl.Type3InputBuffer = inbuf;
        irp->UserBuffer = outbuf;
    }
    u64 info = 0;
    NTSTATUS st = iof_send_sync(dev, irp, &info);
    if (done) *done = (u32)info;
    return st;
}

NTSTATUS nt10_io_query_directory_ex(PFILE_OBJECT fo, u32 cls, void *buf, u32 len,
                                    void *name, u32 namelen, u32 *done, u8 restart, u8 single)
{
    if (done) *done = 0;
    PDEVICE_OBJECT dev = fo ? IoGetRelatedDeviceObject(fo) : 0;
    if (!dev) return STATUS_INVALID_HANDLE;
    PIRP irp = iof_make_irp(dev, IRP_MJ_DIRECTORY_CONTROL);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    sp->MinorFunction = IRP_MN_QUERY_DIRECTORY;
    sp->Flags = (restart ? 1 : 0) | (single ? 2 : 0);
    sp->Parameters.QueryDirectory.Length = len;
    sp->Parameters.QueryDirectory.FileName = name;
    sp->Parameters.QueryDirectory.FileInformationClass = cls;
    sp->Parameters.QueryDirectory.FileIndex = namelen;
    sp->FileObject = fo;
    irp->UserBuffer = buf;
    u64 info = 0;
    NTSTATUS st = iof_send_sync(dev, irp, &info);
    if (done) *done = (u32)info;
    return st;
}

NTSTATUS nt10_io_query_directory(PFILE_OBJECT fo, u32 cls, void *buf, u32 len,
                                 void *name, u32 namelen, u32 *done, u8 restart)
{
    return nt10_io_query_directory_ex(fo, cls, buf, len, name, namelen, done, restart, 0);
}

NTSTATUS nt10_io_query_full_attributes(const char *low_path, void *info, u32 len)
{
    char rel[220];
    PDEVICE_OBJECT dev = 0;
    NTSTATUS st = nt10_io_path_to_device(low_path, &dev, rel, sizeof(rel));
    if (!NT_SUCCESS(st)) return st;
    NTSTATUS ost = 0;
    u32 cinfo = 0;
    PFILE_OBJECT fo = nt10_io_open_kernel_path(dev, rel, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                               FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, FILE_ATTRIBUTE_NORMAL, &ost, &cinfo);
    if (!fo) return ost;
    u32 done = 0;
    if (len < 0x38) { iof_close_anon(fo); return STATUS_INFO_LENGTH_MISMATCH; }
    st = nt10_io_query_info(fo, 34 /* FileNetworkOpenInformation */, info, len, &done);
    iof_close_anon(fo);
    return st;
}

NTSTATUS nt10_io_query_attributes(const char *low_path, void *info, u32 len)
{
    char rel[220];
    PDEVICE_OBJECT dev = 0;
    NTSTATUS st = nt10_io_path_to_device(low_path, &dev, rel, sizeof(rel));
    if (!NT_SUCCESS(st)) return st;
    NTSTATUS ost = 0; u32 cinfo = 0;
    PFILE_OBJECT fo = nt10_io_open_kernel_path(dev, rel, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                               FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, FILE_ATTRIBUTE_NORMAL, &ost, &cinfo);
    if (!fo) return ost;
    u32 done = 0;
    st = nt10_io_query_info(fo, FileBasicInformation, info, len, &done);
    iof_close_anon(fo);
    return st;
}

/* ------------------------------------------------------------------ */
/* share access (approximate ReactOS IoCheckShareAccess semantics)    */
/* ------------------------------------------------------------------ */
static u8 iof_wants_read(u32 desired)
{
    return (desired & (FILE_READ_DATA | FILE_EXECUTE7 | GENERIC_READ | GENERIC_ALL | MAXIMUM_ALLOWED)) ? 1 : 0;
}
static u8 iof_wants_write(u32 desired)
{
    return (desired & (FILE_WRITE_DATA | FILE_APPEND_DATA | GENERIC_WRITE | GENERIC_ALL | MAXIMUM_ALLOWED)) ? 1 : 0;
}
static u8 iof_wants_delete(u32 desired)
{
    return (desired & (DELETE | GENERIC_ALL | MAXIMUM_ALLOWED)) ? 1 : 0;
}

static void iof_apply_share(PFILE_OBJECT file, u32 desired, u32 share)
{
    if (!file) return;
    file->ReadAccess = iof_wants_read(desired);
    file->WriteAccess = iof_wants_write(desired);
    file->DeleteAccess = iof_wants_delete(desired);
    file->SharedRead = (share & FILE_SHARE_READ) ? 1 : 0;
    file->SharedWrite = (share & FILE_SHARE_WRITE) ? 1 : 0;
    file->SharedDelete = (share & FILE_SHARE_DELETE) ? 1 : 0;
}

NTSTATUS IoCheckShareAccessEx(u32 desired, u32 share, PFILE_OBJECT file, u8 update, void *ctx)
{
    (void)ctx;
    return IoCheckShareAccess(desired, share, file, update);
}

NTSTATUS IoCheckShareAccess(u32 desired, u32 share, PFILE_OBJECT file, u8 update)
{
    if (!file) return STATUS_INVALID_PARAMETER;
    u32 dr = iof_wants_read(desired);
    u32 dw = iof_wants_write(desired);
    u32 dd = iof_wants_delete(desired);
    for (u32 i = 0; i < NT10_MAX_HANDLES; i++) {
        PFILE_OBJECT o = g_file_table[i];
        if (!o || o == file) continue;
        if (o->DeviceObject != file->DeviceObject) continue;
        if (!iof_same_name_ci(o, file)) continue;
        if (o->ReadAccess && !(share & FILE_SHARE_READ)) return STATUS_SHARING_VIOLATION;
        if (o->WriteAccess && !(share & FILE_SHARE_WRITE)) return STATUS_SHARING_VIOLATION;
        if (o->DeleteAccess && !(share & FILE_SHARE_DELETE)) return STATUS_SHARING_VIOLATION;
        if (dr && !o->SharedRead) return STATUS_SHARING_VIOLATION;
        if (dw && !o->SharedWrite) return STATUS_SHARING_VIOLATION;
        if (dd && !o->SharedDelete) return STATUS_SHARING_VIOLATION;
    }
    if (update) iof_apply_share(file, desired, share);
    return STATUS_SUCCESS;
}

void IoUpdateShareAccess(PFILE_OBJECT file, u32 share)
{
    if (!file) return;
    file->SharedRead = (share & FILE_SHARE_READ) ? 1 : 0;
    file->SharedWrite = (share & FILE_SHARE_WRITE) ? 1 : 0;
    file->SharedDelete = (share & FILE_SHARE_DELETE) ? 1 : 0;
}

void IoRemoveShareAccess(PFILE_OBJECT file, void *access)
{
    if (access) memset(access, 0, sizeof(NT10_SHARE_ACCESS7));
    if (file) {
        file->ReadAccess = 0; file->WriteAccess = 0; file->DeleteAccess = 0;
        file->SharedRead = 0; file->SharedWrite = 0; file->SharedDelete = 0;
    }
}

NTSTATUS IoSetShareAccessEx(u32 access, u32 share, PFILE_OBJECT file, void *access_out, u8 ignored)
{
    (void)ignored;
    return IoSetShareAccess(access, share, file, access_out);
}

NTSTATUS IoSetShareAccess(u32 access, u32 share, PFILE_OBJECT file, void *access_out)
{
    if (!file) return STATUS_INVALID_PARAMETER;
    iof_apply_share(file, access, share);
    if (access_out) {
        NT10_SHARE_ACCESS7 *st = (NT10_SHARE_ACCESS7 *)access_out;
        st->OpenCount++;
        st->Access = access;
        st->Share = share;
    }
    return STATUS_SUCCESS;
}

u32 IoCheckDesiredAccess(void *access_state, u32 desired)
{
    (void)access_state; (void)desired;
    return 0;
}

u32 IoCheckFunctionAccess(void *state, u8 major, u8 minor, void *type3, void *info, u8 mflag)
{
    (void)state; (void)major; (void)minor; (void)type3; (void)info; (void)mflag;
    return 0;
}

u32 IoCheckQuerySetFileInformation(u32 cls, u32 len, u8 set)
{
    (void)cls; (void)len; (void)set;
    return 0;
}

u32 IoCheckQuerySetVolumeInformation(u32 cls, u32 len, u8 set)
{
    (void)cls; (void)len; (void)set;
    return 0;
}

/* priority hints stored on the IRP (NT10 private field) */
NTSTATUS IoSetIoPriorityHint(PIRP irp, u32 hint)
{
    if (!irp) return STATUS_INVALID_PARAMETER;
    irp->IoPriorityHint = hint;
    return STATUS_SUCCESS;
}

u32 IoGetIoPriorityHint(PIRP irp)
{
    return irp ? irp->IoPriorityHint : 0;
}

void IoSetIoPriorityHintIntoThread(void *thread, u32 hint)
{
    (void)thread; (void)hint;
}

void IoSetIoPriorityHintIntoFileObject(PFILE_OBJECT file, u32 hint)
{
    (void)file; (void)hint;
}
