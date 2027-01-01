/* reactos_iomgr.c — selective port of ReactOS ntoskrnl/io/iomgr core
 * (irp.c / iofunc.c / device.c / driver.c / symlink.c) onto the NT10 kernel.
 *
 * Original ReactOS semantics are kept for:
 *   - IRP allocation / stack-location walking and completion routine dispatch
 *     (IofCallDriver / IofCompleteRequest, GPL-2.0 ReactOS ntoskrnl/io/iomgr/irp.c)
 *   - driver / device object creation, device stack attach/detach and the
 *     named device / symbolic link lookup tables (ReactOS device.c, driver.c)
 *   - IRP_MJ_* dispatch, IoBuild*Request buffer setup, IoStartPacket queues
 *     (ReactOS irp.c/device.c/iofunc.c)
 * NT10 adaptations: single-CPU spin locks, synchronous completion instead of
 * queued APCs, owner tracking for IRPs built by IoBuild*Request.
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
extern volatile u64 g_ticks;
extern u64 g_timer_hz;

#define IOP_MAX_DRIVERS 32
#define IOP_MAX_DEVICES 96
#define IOP_MAX_SYMLINKS 32
#define IOP_MAX_DRV_EXT 16
#define IOP_MAX_FS 16
#define IOP_MAX_REINIT 16

typedef struct {
    char name[160];     /* lower-case ASCII */
    char target[160];
    u32 used;
} iop_symlink_t;

typedef struct {
    PDRIVER_OBJECT drv;
    u32 cookie;
    void *ptr;
    u32 used;
} iop_drv_ext_t;

typedef struct {
    PDRIVER_OBJECT drv;
    void *routine;
    void *context;
    u32 used;
} iop_reinit_t;

typedef struct {
    int used;
    void *routine;
} iop_shared_notify_t;

static PDRIVER_OBJECT g_drivers[IOP_MAX_DRIVERS];
static u32 g_driver_count;
static PDEVICE_OBJECT g_devices[IOP_MAX_DEVICES];
static u32 g_device_count;
static iop_symlink_t g_symlinks[IOP_MAX_SYMLINKS];
static iop_drv_ext_t g_drv_ext[IOP_MAX_DRV_EXT];
static iop_reinit_t g_reinit[IOP_MAX_REINIT];
static PDEVICE_OBJECT g_fs_list[IOP_MAX_FS];
static u32 g_fs_count;
static u32 g_auto_device_no;
static volatile u32 g_io_cancel_lock;
static volatile u32 g_io_vpb_lock;
static PIRP g_top_level_irp;
static u8 g_io_config[64];
static u32 g_ioctl_posts = 0;

/* ------------------------------------------------------------------ */
/* small helpers                                                      */
/* ------------------------------------------------------------------ */
static int iop_ascii_ci(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

static void iop_lower(char *s)
{
    for (; *s; s++) if (*s >= 'A' && *s <= 'Z') *s = (char)(*s + 32);
}

static u32 iop_unicode_to_ascii_low(const UNICODE_STRING *u, char *out, u32 cap)
{
    u32 n = 0;
    if (!out || cap == 0) return 0;
    out[0] = 0;
    if (!u || !u->Buffer) return 0;
    u32 chars = u->Length / 2;
    for (u32 i = 0; i < chars && n + 1 < cap; i++) {
        u16 c = u->Buffer[i];
        if (c >= 'A' && c <= 'Z') c = (u16)(c + 32);
        out[n++] = (c < 128) ? (char)c : '?';
    }
    out[n] = 0;
    return n;
}

static u32 iop_copy_unicode(u16 *dst, u32 cap_chars, const UNICODE_STRING *u)
{
    if (!dst || cap_chars == 0) return 0;
    dst[0] = 0;
    if (!u || !u->Buffer) return 0;
    u32 chars = u->Length / 2;
    if (chars >= cap_chars) chars = cap_chars - 1;
    for (u32 i = 0; i < chars; i++) dst[i] = u->Buffer[i];
    dst[chars] = 0;
    return chars;
}

static u32 iop_ascii_to_unicode(u16 *dst, u32 cap_chars, const char *s)
{
    u32 n = 0;
    if (!dst || cap_chars == 0) return 0;
    while (s && s[n] && n + 1 < cap_chars) { dst[n] = (u16)(u8)s[n]; n++; }
    dst[n] = 0;
    return n;
}

static void iop_devq_init(KDEVICE_QUEUE *q)
{
    if (!q) return;
    memset(q, 0, sizeof(*q));
    q->Type = 0;
    q->Size = sizeof(KDEVICE_QUEUE);
    q->DeviceListHead.Flink = &q->DeviceListHead;
    q->DeviceListHead.Blink = &q->DeviceListHead;
}

static void iop_zero_event(KEVENT7 *ev)
{
    memset(ev, 0, sizeof(*ev));
    KeInitializeEvent(ev, 0, 0);
}

static void iop_wait_event(KEVENT7 *ev)
{
    volatile u32 *sig = (volatile u32 *)((u8 *)ev + 4);
    for (u32 i = 0; i < 2000000 && !*sig; i++) KeStallExecutionProcessor(10);
}

static PDEVICE_OBJECT iop_find_device_brute(const char *name)
{
    char low[160];
    u32 n = 0;
    while (name[n] && n + 1 < sizeof(low)) { low[n] = name[n]; n++; }
    low[n] = 0;
    iop_lower(low);
    for (u32 i = 0; i < IOP_MAX_DEVICES; i++) {
        PDEVICE_OBJECT d = g_devices[i];
        if (!d) continue;
        NT10_DEVOBJ_EXTENSION *ext = d->DeviceObjectExtension;
        if (!ext || !ext->DeviceNameBuffer) continue;
        char dn[160];
        u16 *p = (u16 *)ext->DeviceNameBuffer;
        u32 j = 0;
        while (p[j] && j < 150) { u16 c = p[j]; if (c >= 'A' && c <= 'Z') c = (u16)(c + 32); dn[j] = (char)c; j++; }
        dn[j] = 0;
        if (dn[0] && iop_ascii_ci(dn, low)) return d;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* IRP primitives                                                     */
/* ------------------------------------------------------------------ */
PIO_STACK_LOCATION IoGetCurrentIrpStackLocation(PIRP irp)
{
    return irp ? irp->Tail.CurrentStackLocation : 0;
}

PIO_STACK_LOCATION IoGetNextIrpStackLocation(PIRP irp)
{
    return irp ? (irp->Tail.CurrentStackLocation - 1) : 0;
}

void IoSetNextIrpStackLocation(PIRP irp)
{
    if (!irp) return;
    irp->CurrentLocation--;
    irp->Tail.CurrentStackLocation--;
}

void IoSkipCurrentIrpStackLocation(PIRP irp)
{
    if (!irp) return;
    irp->CurrentLocation++;
    irp->Tail.CurrentStackLocation++;
}

void IoCopyCurrentIrpStackLocationToNext(PIRP irp)
{
    if (!irp) return;
    PIO_STACK_LOCATION cur = IoGetCurrentIrpStackLocation(irp);
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(irp);
    if (!cur || !next) return;
    *next = *cur;
    next->Control = 0;
    next->CompletionRoutine = 0;
    next->Context = 0;
}

void IoMarkIrpPending(PIRP irp)
{
    if (!irp) return;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    if (sp) sp->Control |= SL_PENDING_RETURNED;
}

void IoSetCompletionRoutine(PIRP irp, PIO_COMPLETION_ROUTINE rtn, void *ctx,
                            u8 on_success, u8 on_error, u8 on_cancel)
{
    if (!irp) return;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    if (!sp) return;
    sp->CompletionRoutine = (void *)rtn;
    sp->Context = ctx;
    sp->Control = 0;
    if (on_success) sp->Control |= SL_INVOKE_ON_SUCCESS;
    if (on_error) sp->Control |= SL_INVOKE_ON_ERROR;
    if (on_cancel) sp->Control |= SL_INVOKE_ON_CANCEL;
}

void IoInitializeIrp(PIRP irp, u16 size, u8 stack_count)
{
    if (!irp) return;
    u64 total = sizeof(IRP) + (u64)stack_count * sizeof(IO_STACK_LOCATION);
    u64 clear = (u64)size < total ? (u64)size : total;
    memset(irp, 0, clear);
    irp->Type = 6; /* IO_TYPE_IRP */
    irp->Size = size;
    irp->StackCount = (i8)stack_count;
    irp->CurrentLocation = (i8)(stack_count + 1);
    irp->Tail.CurrentStackLocation = (IO_STACK_LOCATION *)((u8 *)irp + sizeof(IRP) + (u64)stack_count * sizeof(IO_STACK_LOCATION));
    irp->ThreadListEntry.Flink = &irp->ThreadListEntry;
    irp->ThreadListEntry.Blink = &irp->ThreadListEntry;
}

void IoInitializeIrpEx(PIRP irp, u64 size, u8 stack_count)
{
    IoInitializeIrp(irp, (u16)size, stack_count);
}

u16 IoSizeOfIrp7(u8 stack_count)
{
    return (u16)(sizeof(IRP) + (u64)stack_count * sizeof(IO_STACK_LOCATION));
}

u32 IoSizeOfIrpEx(PDEVICE_OBJECT dev, u8 stack_count)
{
    (void)dev;
    return (u32)sizeof(IRP) + (u32)stack_count * (u32)sizeof(IO_STACK_LOCATION);
}

PIRP IoAllocateIrp(u8 stack_count, u8 charge_quota)
{
    (void)charge_quota;
    if (stack_count == 0) stack_count = 1;
    if (stack_count > 16) stack_count = 16;
    u64 total = sizeof(IRP) + (u64)stack_count * sizeof(IO_STACK_LOCATION);
    PIRP irp = (PIRP)kmalloc(total);
    if (!irp) return 0;
    memset(irp, 0, total);
    IoInitializeIrp(irp, (u16)total, stack_count);
    return irp;
}

PIRP IoAllocateIrpEx(PDEVICE_OBJECT dev, u8 stack_count, u8 charge_quota)
{
    (void)dev;
    return IoAllocateIrp(stack_count, charge_quota);
}

void IoFreeIrp(PIRP irp)
{
    if (!irp) return;
    if ((irp->Flags & IRP_BUFFERED_IO) && (irp->Flags & IRP_DEALLOCATE_BUFFER) &&
        irp->AssociatedIrp.SystemBuffer) {
        kfree(irp->AssociatedIrp.SystemBuffer);
        irp->AssociatedIrp.SystemBuffer = 0;
    }
    kfree(irp);
}

void IoReuseIrp(PIRP irp, u32 status)
{
    if (!irp) return;
    u16 sz = irp->Size;
    u8 sc = (u8)irp->StackCount;
    IoInitializeIrp(irp, sz, sc);
    irp->IoStatus.Status = (NTSTATUS)status;
}

PIRP IoGetTopLevelIrp(void) { return g_top_level_irp; }
PIRP IoSetTopLevelIrp(PIRP irp)
{
    PIRP old = g_top_level_irp;
    g_top_level_irp = irp;
    return old;
}

static void iop_clear_stack(IO_STACK_LOCATION *sp)
{
    if (!sp) return;
    u8 keep = sp->Control & SL_ERROR_RETURNED;
    sp->MinorFunction = 0;
    sp->Flags = 0;
    sp->Control = keep;
    memset(&sp->Parameters, 0, sizeof(sp->Parameters));
    sp->FileObject = 0;
}

NTSTATUS IoCallDriver(PDEVICE_OBJECT dev, PIRP irp)
{
    if (!dev || !irp) return STATUS_INVALID_PARAMETER;
    PDRIVER_OBJECT drv = dev->DriverObject;
    if (!drv) return STATUS_INVALID_DEVICE_REQUEST;
    irp->CurrentLocation--;
    if (irp->CurrentLocation <= 0) {
        kprintf("[io] IRP stack overflow dev=%llx irp=%llx\n", (u64)dev, (u64)irp);
        irp->CurrentLocation = 1;
        irp->IoStatus.Status = STATUS_INVALID_PARAMETER;
        return STATUS_INVALID_PARAMETER;
    }
    PIO_STACK_LOCATION sp = irp->Tail.CurrentStackLocation - 1;
    irp->Tail.CurrentStackLocation = sp;
    sp->DeviceObject = dev;
    u8 major = sp->MajorFunction;
    PDRIVER_DISPATCH fn = (major <= IRP_MJ_MAXIMUM_FUNCTION) ? drv->MajorFunction[major] : 0;
    if (!fn) {
        irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
        irp->IoStatus.Information = 0;
        return STATUS_INVALID_DEVICE_REQUEST;
    }
    return fn(dev, irp);
}

NTSTATUS IofCallDriver(PDEVICE_OBJECT dev, PIRP irp)
{
    return IoCallDriver(dev, irp);
}

void IoCompleteRequest(PIRP irp, u8 boost)
{
    if (!irp) return;
    if (irp->CurrentLocation > (irp->StackCount + 1)) {
        kprintf("[io] double complete irp=%llx\n", (u64)irp);
        return;
    }
    IO_STACK_LOCATION *last = (IO_STACK_LOCATION *)(irp + 1);
    NTSTATUS error_code = STATUS_SUCCESS;
    if (last->Control & SL_ERROR_RETURNED) error_code = (NTSTATUS)(u64)last->Parameters.Others.Argument4;

    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    irp->CurrentLocation++;
    irp->Tail.CurrentStackLocation++;
    while (irp->CurrentLocation <= (irp->StackCount + 1) && sp) {
        irp->PendingReturned = (u8)(sp->Control & SL_PENDING_RETURNED);
        if (!NT_SUCCESS(irp->IoStatus.Status)) {
            if (irp->IoStatus.Status != error_code) {
                error_code = irp->IoStatus.Status;
                sp->Control |= SL_ERROR_RETURNED;
                last->Parameters.Others.Argument4 = (void *)(u64)error_code;
                last->Control |= SL_ERROR_RETURNED;
            }
        }
        int invoke = 0;
        if (NT_SUCCESS(irp->IoStatus.Status) && (sp->Control & SL_INVOKE_ON_SUCCESS)) invoke = 1;
        else if (!NT_SUCCESS(irp->IoStatus.Status) && (sp->Control & SL_INVOKE_ON_ERROR)) invoke = 1;
        else if (irp->Cancel && (sp->Control & SL_INVOKE_ON_CANCEL)) invoke = 1;

        if (invoke && sp->CompletionRoutine) {
            PDEVICE_OBJECT cb_dev = 0;
            if (irp->CurrentLocation != (irp->StackCount + 1)) cb_dev = IoGetCurrentIrpStackLocation(irp)->DeviceObject;
            PIO_COMPLETION_ROUTINE rtn = (PIO_COMPLETION_ROUTINE)sp->CompletionRoutine;
            void *ctx = sp->Context;
            iop_clear_stack(sp);
            NTSTATUS st = rtn(cb_dev, irp, ctx);
            if (st == STATUS_MORE_PROCESSING_REQUIRED) return;
        } else {
            if ((irp->CurrentLocation <= irp->StackCount) && irp->PendingReturned)
                IoMarkIrpPending(irp);
            iop_clear_stack(sp);
        }
        sp++;
        irp->CurrentLocation++;
        irp->Tail.CurrentStackLocation++;
    }

    /* finalize outside the stack walk */
    if (irp->UserIosb) *irp->UserIosb = irp->IoStatus;
    if (irp->UserEvent) KeSetEvent(irp->UserEvent, 0, 0);
    if ((irp->Flags & IRP_BUFFERED_IO) && (irp->Flags & IRP_INPUT_OPERATION) &&
        irp->UserBuffer && irp->AssociatedIrp.SystemBuffer) {
        u64 n = irp->IoStatus.Information;
        if (irp->Tail.Aux && n > irp->Tail.Aux) n = irp->Tail.Aux;
        if (n) memcpy(irp->UserBuffer, irp->AssociatedIrp.SystemBuffer, n);
    }

    if (irp->Flags & IRP_ASSOCIATED_IRP) {
        PIRP master = irp->AssociatedIrp.MasterIrp;
        i32 left = 0;
        if (master) {
            master->AssociatedIrp.IrpCount--;
            left = master->AssociatedIrp.IrpCount;
        }
        irp->Flags &= ~(IRP10_BUILT_BY_IO | IRP10_FREE_ON_COMPLETE);
        IoFreeIrp(irp);
        if (master && left <= 0) IofCompleteRequest(master, boost);
        return;
    }
    if (irp->Flags & IRP10_BUILT_BY_IO) {
        if ((irp->Flags & IRP_DEALLOCATE_BUFFER) && irp->AssociatedIrp.SystemBuffer) {
            kfree(irp->AssociatedIrp.SystemBuffer);
            irp->AssociatedIrp.SystemBuffer = 0;
            irp->Flags &= ~IRP_DEALLOCATE_BUFFER;
        }
        IoFreeIrp(irp);
    }
}

void IofCompleteRequest(PIRP irp, u8 boost) { IoCompleteRequest(irp, boost); }

/* ------------------------------------------------------------------ */
/* driver / device objects                                            */
/* ------------------------------------------------------------------ */
static void iop_unlink_device(PDEVICE_OBJECT dev)
{
    for (u32 i = 0; i < IOP_MAX_DEVICES; i++) if (g_devices[i] == dev) g_devices[i] = 0;
    for (u32 i = 0; i < IOP_MAX_FS; i++) if (g_fs_list[i] == dev) g_fs_list[i] = 0;
    if (dev->DriverObject) {
        PDEVICE_OBJECT *pp = &dev->DriverObject->DeviceObject;
        while (*pp) {
            if (*pp == dev) { *pp = dev->NextDevice; break; }
            pp = &(*pp)->NextDevice;
        }
    }
}

NTSTATUS IoCreateDevice(PDRIVER_OBJECT drv, u32 ext_size, UNICODE_STRING *name,
                        u32 type, u32 chars, u8 exclusive, PDEVICE_OBJECT *out)
{
    if (!drv || !out) return STATUS_INVALID_PARAMETER;
    *out = 0;
    u16 auto_name[24];
    char auto_ascii[40];
    if (chars & FILE_AUTOGENERATED_DEVICE_NAME) {
        u32 v = ++g_auto_device_no;
        const char *hex = "0123456789abcdef";
        u32 p = 0;
        const char *pre = "\\device\\dev";
        while (pre[p]) { auto_ascii[p] = pre[p]; p++; }
        auto_ascii[p++] = hex[(v >> 12) & 15];
        auto_ascii[p++] = hex[(v >> 8) & 15];
        auto_ascii[p++] = hex[(v >> 4) & 15];
        auto_ascii[p++] = hex[v & 15];
        auto_ascii[p] = 0;
        u32 n = iop_ascii_to_unicode(auto_name, 24, auto_ascii);
        UNICODE_STRING tmp;
        tmp.Length = (USHORT)(n * 2); tmp.MaximumLength = (USHORT)((n + 1) * 2); tmp._pad = 0; tmp.Buffer = auto_name;
        name = &tmp;
    }
    /* named device duplicate check (case-insensitive) */
    char nm_low[160];
    nm_low[0] = 0;
    if (name && name->Buffer) {
        iop_unicode_to_ascii_low(name, nm_low, sizeof(nm_low));
        if (iop_find_device_brute(nm_low)) return STATUS_OBJECT_NAME_COLLISION;
    }
    u64 aext = (ext_size + 7ULL) & ~7ULL;
    u64 total = sizeof(DEVICE_OBJECT) + aext + sizeof(NT10_DEVOBJ_EXTENSION) + 16;
    PDEVICE_OBJECT dev = (PDEVICE_OBJECT)kmalloc(total);
    if (!dev) return STATUS_INSUFFICIENT_RESOURCES;
    memset(dev, 0, total);
    NT10_DEVOBJ_EXTENSION *ext = (NT10_DEVOBJ_EXTENSION *)((u8 *)dev + sizeof(DEVICE_OBJECT) + aext);
    dev->Type = 3; /* IO_TYPE_DEVICE */
    dev->Size = (u16)(sizeof(DEVICE_OBJECT) + ext_size);
    dev->ReferenceCount = 1;
    dev->DriverObject = drv;
    dev->DeviceType = type;
    dev->Characteristics = chars;
    dev->DeviceExtension = ext_size ? (void *)(dev + 1) : 0;
    dev->StackSize = 1;
    dev->AlignmentRequirement = 0;
    dev->Flags = DO_DEVICE_INITIALIZING;
    if (exclusive) dev->Flags |= DO_EXCLUSIVE;
    if (type == FILE_DEVICE_DISK || type == DEVICE_TYPE_FILE_SYSTEM) dev->SectorSize = 512;
    dev->Vpb = 0;
    dev->DeviceObjectExtension = ext;
    ext->Type = 1;
    ext->Size = sizeof(NT10_DEVOBJ_EXTENSION);
    ext->DeviceObject = dev;
    ext->Exclusive = exclusive;
    iop_devq_init(&dev->DeviceQueue);
    ext->DeviceNameBuffer = 0;
    ext->DeviceNameMaxChars = 0;
    if (name && name->Buffer && name->Length) {
        u32 chars_n = name->Length / 2 + 1;
        u16 *buf = (u16 *)kmalloc((u64)chars_n * 2 + 4);
        if (!buf) { kfree(dev); return STATUS_INSUFFICIENT_RESOURCES; }
        iop_copy_unicode(buf, chars_n, name);
        ext->DeviceNameBuffer = buf;
        ext->DeviceNameMaxChars = chars_n;
    }
    /* link into driver device list (head) */
    dev->NextDevice = drv->DeviceObject;
    drv->DeviceObject = dev;
    int placed = 0;
    for (u32 i = 0; i < IOP_MAX_DEVICES; i++) if (!g_devices[i]) { g_devices[i] = dev; placed = 1; break; }
    if (!placed) {
        dev->NextDevice = 0;
        drv->DeviceObject = 0;
        if (ext->DeviceNameBuffer) kfree(ext->DeviceNameBuffer);
        kfree(dev);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    g_device_count++;
    *out = dev;
    return STATUS_SUCCESS;
}

NTSTATUS IoCreateDeviceSecure(PDRIVER_OBJECT drv, u32 ext_size, UNICODE_STRING *name,
                              u32 type, u32 chars, u8 exclusive, u32 sddl, u32 guid,
                              PDEVICE_OBJECT *out)
{
    (void)sddl; (void)guid;
    return IoCreateDevice(drv, ext_size, name, type, chars, exclusive, out);
}

void IoDeleteDevice(PDEVICE_OBJECT dev)
{
    if (!dev) return;
    iop_unlink_device(dev);
    NT10_DEVOBJ_EXTENSION *ext = dev->DeviceObjectExtension;
    if (ext && ext->DeviceNameBuffer) kfree(ext->DeviceNameBuffer);
    if (g_device_count) g_device_count--;
    kfree(dev);
}

void IoDeleteDriver(PDRIVER_OBJECT drv)
{
    if (!drv) return;
    for (u32 i = 0; i < IOP_MAX_DRIVERS; i++) if (g_drivers[i] == drv) g_drivers[i] = 0;
    for (u32 i = 0; i < IOP_MAX_DRV_EXT; i++) if (g_drv_ext[i].used && g_drv_ext[i].drv == drv) {
        if (g_drv_ext[i].ptr) kfree(g_drv_ext[i].ptr);
        g_drv_ext[i].used = 0;
    }
    if (drv->DriverExtension) kfree(drv->DriverExtension);
    if (g_driver_count) g_driver_count--;
    kfree(drv);
}

NTSTATUS IoCreateDriver(UNICODE_STRING *name, void *init_routine)
{
    PDRIVER_OBJECT drv = (PDRIVER_OBJECT)kmalloc(sizeof(DRIVER_OBJECT));
    if (!drv) return STATUS_INSUFFICIENT_RESOURCES;
    memset(drv, 0, sizeof(*drv));
    drv->Type = 4; /* IO_TYPE_DRIVER */
    drv->Size = sizeof(DRIVER_OBJECT);
    drv->Flags = DO_DEVICE_INITIALIZING;
    DRIVER_EXTENSION7 *de = (DRIVER_EXTENSION7 *)kmalloc(sizeof(DRIVER_EXTENSION7));
    if (!de) { kfree(drv); return STATUS_INSUFFICIENT_RESOURCES; }
    memset(de, 0, sizeof(*de));
    de->Type = 2; de->Size = sizeof(DRIVER_EXTENSION7); de->DriverObject = drv;
    drv->DriverExtension = de;
    if (name && name->Buffer) {
        /* shallow reference to caller's UNICODE_STRING buffer; keep pointer */
        drv->DriverName = *name;
    }
    int placed = 0;
    for (u32 i = 0; i < IOP_MAX_DRIVERS; i++) if (!g_drivers[i]) { g_drivers[i] = drv; placed = 1; break; }
    if (!placed) { kfree(de); kfree(drv); return STATUS_INSUFFICIENT_RESOURCES; }
    g_driver_count++;
    drv->DriverInit = (PDRIVER_INITIALIZE)init_routine;
    NTSTATUS st = STATUS_SUCCESS;
    if (init_routine) {
        typedef NTSTATUS (*init_fn)(PDRIVER_OBJECT, UNICODE_STRING *);
        st = ((init_fn)init_routine)(drv, name);
    }
    if (!NT_SUCCESS(st)) {
        IoDeleteDriver(drv);
        return st;
    }
    drv->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* symbolic links & path resolution                                   */
/* ------------------------------------------------------------------ */
static void iop_unicode_to_ascii_raw(const UNICODE_STRING *u, char *out, u32 cap)
{
    u32 n = 0; out[0] = 0;
    if (!u || !u->Buffer) return;
    u32 chars = u->Length / 2;
    for (u32 i = 0; i < chars && n + 1 < cap; i++) {
        u16 c = u->Buffer[i];
        if (c >= 'A' && c <= 'Z') c = (u16)(c + 32);
        out[n++] = (c < 128) ? (char)c : '?';
    }
    out[n] = 0;
}

NTSTATUS IoCreateSymbolicLink(UNICODE_STRING *link, UNICODE_STRING *target)
{
    if (!link || !target) return STATUS_INVALID_PARAMETER;
    char ln[160], tg[160];
    iop_unicode_to_ascii_raw(link, ln, sizeof(ln));
    iop_unicode_to_ascii_raw(target, tg, sizeof(tg));
    if (!ln[0] || !tg[0]) return STATUS_OBJECT_NAME_INVALID;
    for (u32 i = 0; i < IOP_MAX_SYMLINKS; i++) {
        if (g_symlinks[i].used && iop_ascii_ci(g_symlinks[i].name, ln)) {
            if (iop_ascii_ci(g_symlinks[i].target, tg)) return STATUS_SUCCESS;
            return STATUS_OBJECT_NAME_COLLISION;
        }
    }
    for (u32 i = 0; i < IOP_MAX_SYMLINKS; i++) {
        if (!g_symlinks[i].used) {
            u32 j = 0; while (ln[j] && j < 159) { g_symlinks[i].name[j] = ln[j]; j++; } g_symlinks[i].name[j] = 0;
            j = 0; while (tg[j] && j < 159) { g_symlinks[i].target[j] = tg[j]; j++; } g_symlinks[i].target[j] = 0;
            g_symlinks[i].used = 1;
            return STATUS_SUCCESS;
        }
    }
    return STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS IoCreateUnprotectedSymbolicLink(UNICODE_STRING *link, UNICODE_STRING *target)
{
    return IoCreateSymbolicLink(link, target);
}

NTSTATUS IoDeleteSymbolicLink(UNICODE_STRING *link)
{
    if (!link) return STATUS_INVALID_PARAMETER;
    char ln[160];
    iop_unicode_to_ascii_raw(link, ln, sizeof(ln));
    for (u32 i = 0; i < IOP_MAX_SYMLINKS; i++) {
        if (g_symlinks[i].used && iop_ascii_ci(g_symlinks[i].name, ln)) {
            g_symlinks[i].used = 0;
            return STATUS_SUCCESS;
        }
    }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

/* nt10_io_path_to_device: resolve a lower-case path to a device + relative path.
 *   \??\c:\Python312\python312.zip -> symlink \??\c: -> \device\ramfs
 *   \device\ramfs\foo             -> direct
 * Returns STATUS_SUCCESS and writes device (top of attached stack), rel path. */
NTSTATUS nt10_io_path_to_device(const char *low_path, PDEVICE_OBJECT *out_dev,
                                char *rel_path, u32 rel_cap)
{
    char cur[320];
    if (!low_path || !out_dev || !rel_path) return STATUS_INVALID_PARAMETER;
    u32 n = 0;
    while (low_path[n] && n + 1 < sizeof(cur)) { cur[n] = low_path[n]; n++; }
    cur[n] = 0;
    iop_lower(cur);
    /* convert "c:\\..." or "\\??\\c:\\..." to canonical "\\??\\c:\\..." */
    if (!(cur[0] == '\\' && cur[1] == '?' && cur[2] == '?')) {
        if (cur[0] == '\\' && cur[1] == '\\' && cur[2] == '?' && cur[3] == '\\') {
            /* \\?\c:\... -> \??\c:\... */
            char tmp[320];
            u32 p = 0;
            tmp[p++] = '\\'; tmp[p++] = '?'; tmp[p++] = '?'; tmp[p++] = '\\';
            for (u32 i = 4; cur[i] && p + 1 < sizeof(tmp); i++) tmp[p++] = cur[i];
            tmp[p] = 0;
            for (u32 i = 0; i <= p && i < sizeof(cur); i++) cur[i] = tmp[i];
        } else if (cur[0] && cur[1] == ':') {
            char tmp[320];
            u32 p = 0;
            tmp[p++] = '\\'; tmp[p++] = '?'; tmp[p++] = '?'; tmp[p++] = '\\';
            for (u32 i = 0; cur[i] && p + 1 < sizeof(tmp); i++) tmp[p++] = cur[i];
            tmp[p] = 0;
            for (u32 i = 0; i <= p && i < sizeof(cur); i++) cur[i] = tmp[i];
        }
    }
    /* expand up to 4 symbolic links */
    for (int round = 0; round < 4; round++) {
        int expanded = 0;
        for (u32 i = 0; i < IOP_MAX_SYMLINKS; i++) {
            if (!g_symlinks[i].used) continue;
            u64 ll = strlen(g_symlinks[i].name);
            if (ll == 0) continue;
            int match = 1;
            for (u64 k = 0; k < ll; k++) if (cur[k] != g_symlinks[i].name[k]) { match = 0; break; }
            if (!match) continue;
            char tmp[320];
            u32 p = 0;
            for (u32 k = 0; g_symlinks[i].target[k] && p + 1 < sizeof(tmp); k++) tmp[p++] = g_symlinks[i].target[k];
            const char *rest = cur + ll;
            if (*rest && *rest != '\\' && p + 1 < sizeof(tmp)) tmp[p++] = '\\';
            while (*rest && p + 1 < sizeof(tmp)) tmp[p++] = *rest++;
            tmp[p] = 0;
            for (u32 k = 0; k <= p && k < sizeof(cur); k++) cur[k] = tmp[k];
            expanded = 1;
            break;
        }
        if (!expanded) break;
    }
    /* match a named device by prefix */
    for (u32 i = 0; i < IOP_MAX_DEVICES; i++) {
        PDEVICE_OBJECT d = g_devices[i];
        if (!d) continue;
        NT10_DEVOBJ_EXTENSION *ext = d->DeviceObjectExtension;
        if (!ext || !ext->DeviceNameBuffer) continue;
        char dn[160];
        u16 *p = (u16 *)ext->DeviceNameBuffer;
        u32 j = 0;
        while (p[j] && j < 150) { u16 c = p[j]; if (c >= 'A' && c <= 'Z') c = (u16)(c + 32); dn[j] = (char)c; j++; }
        dn[j] = 0;
        u64 dl = strlen(dn);
        if (dl == 0) continue;
        int match = 1;
        for (u64 k = 0; k < dl; k++) if (cur[k] != dn[k]) { match = 0; break; }
        if (!match) continue;
        const char *rest = cur + dl;
        if (*rest && *rest != '\\') continue;
        PDEVICE_OBJECT top = IoGetAttachedDevice(d);
        *out_dev = top;
        u32 rp = 0;
        if (*rest == '\\') rest++;
        while (*rest && rp + 1 < rel_cap) { rel_path[rp++] = *rest++; }
        rel_path[rp] = 0;
        return STATUS_SUCCESS;
    }
    return STATUS_OBJECT_PATH_NOT_FOUND;
}

PDEVICE_OBJECT IoGetAttachedDevice(PDEVICE_OBJECT dev)
{
    if (!dev) return 0;
    while (dev->AttachedDevice) dev = dev->AttachedDevice;
    return dev;
}

PDEVICE_OBJECT IoGetAttachedDeviceReference(PDEVICE_OBJECT dev)
{
    dev = IoGetAttachedDevice(dev);
    if (dev) __atomic_add_fetch(&dev->ReferenceCount, 1, __ATOMIC_ACQ_REL);
    return dev;
}

PDEVICE_OBJECT IoGetDeviceAttachmentBaseRef(PDEVICE_OBJECT dev)
{
    if (!dev) return 0;
    /* walk down via AttachedTo links until base */
    for (int i = 0; i < 32; i++) {
        NT10_DEVOBJ_EXTENSION *ext = dev->DeviceObjectExtension;
        if (!ext || !ext->AttachedTo) break;
        dev = ext->AttachedTo;
    }
    __atomic_add_fetch(&dev->ReferenceCount, 1, __ATOMIC_ACQ_REL);
    return dev;
}

PDEVICE_OBJECT IoGetLowerDeviceObject(PDEVICE_OBJECT dev)
{
    if (!dev) return 0;
    NT10_DEVOBJ_EXTENSION *ext = dev->DeviceObjectExtension;
    return (ext && ext->AttachedTo) ? ext->AttachedTo : 0;
}

NTSTATUS IoGetDeviceObjectPointer(UNICODE_STRING *name, u32 access, void **file, void **dev)
{
    (void)access;
    if (file) *file = 0;
    if (dev) *dev = 0;
    if (!name) return STATUS_INVALID_PARAMETER;
    char low[200], rel[200];
    iop_unicode_to_ascii_raw(name, low, sizeof(low));
    PDEVICE_OBJECT d = 0;
    NTSTATUS st = nt10_io_path_to_device(low, &d, rel, sizeof(rel));
    if (!NT_SUCCESS(st)) return st;
    if (rel[0]) {
        /* opening a named path: let IoCreateFile handle it */
        return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    if (dev) *dev = d;
    if (file) {
        /* minimal anonymous FILE_OBJECT referencing the device */
        PFILE_OBJECT fo = (PFILE_OBJECT)kmalloc(sizeof(FILE_OBJECT));
        if (!fo) return STATUS_INSUFFICIENT_RESOURCES;
        memset(fo, 0, sizeof(*fo));
        fo->Type = 5; fo->Size = sizeof(FILE_OBJECT); fo->ReferenceCount = 1;
        fo->DeviceObject = d;
        fo->Flags = FO_SYNCHRONOUS_IO;
        fo->IrpList.Flink = &fo->IrpList; fo->IrpList.Blink = &fo->IrpList;
        *file = fo;
    }
    return STATUS_SUCCESS;
}

PDEVICE_OBJECT IoGetRelatedDeviceObject(PFILE_OBJECT file)
{
    if (!file) return 0;
    return file->DeviceObject ? IoGetAttachedDevice(file->DeviceObject) : 0;
}

PDEVICE_OBJECT IoGetBaseFileSystemDeviceObject(PFILE_OBJECT file)
{
    if (!file) return 0;
    return IoGetDeviceAttachmentBaseRef(file->DeviceObject);
}

PDEVICE_OBJECT IoGetDiskDeviceObject(PDEVICE_OBJECT dev)
{
    (void)dev;
    return 0;
}

/* ------------------------------------------------------------------ */
/* attach / detach                                                    */
/* ------------------------------------------------------------------ */
NTSTATUS IoAttachDevice(PDEVICE_OBJECT src, PDEVICE_OBJECT target, PDEVICE_OBJECT *attached)
{
    if (!src || !target) return STATUS_INVALID_PARAMETER;
    PDEVICE_OBJECT top = IoGetAttachedDevice(target);
    if (!top) return STATUS_INVALID_PARAMETER;
    NT10_DEVOBJ_EXTENSION *sext = src->DeviceObjectExtension;
    if (!sext) return STATUS_INVALID_PARAMETER;
    if (sext->AttachedTo) return STATUS_INVALID_DEVICE_STATE;
    top->AttachedDevice = src;
    src->StackSize = (i8)(top->StackSize + 1);
    src->AlignmentRequirement = top->AlignmentRequirement;
    src->SectorSize = top->SectorSize;
    sext->AttachedTo = top;
    if (attached) *attached = top;
    return STATUS_SUCCESS;
}

NTSTATUS IoAttachDeviceByPointer(PDEVICE_OBJECT src, PDEVICE_OBJECT target)
{
    return IoAttachDevice(src, target, 0);
}

PDEVICE_OBJECT IoAttachDeviceToDeviceStack(PDEVICE_OBJECT src, PDEVICE_OBJECT target)
{
    PDEVICE_OBJECT attached = 0;
    if (!NT_SUCCESS(IoAttachDevice(src, target, &attached))) return 0;
    return attached;
}

NTSTATUS IoAttachDeviceToDeviceStackSafe(PDEVICE_OBJECT src, PDEVICE_OBJECT target, PDEVICE_OBJECT *attached)
{
    PDEVICE_OBJECT lower = 0;
    NTSTATUS st = IoAttachDevice(src, target, &lower);
    if (NT_SUCCESS(st) && attached) *attached = lower;
    return st;
}

void IoDetachDevice(PDEVICE_OBJECT target)
{
    if (!target) return;
    /* target is the lower device that has AttachedDevice pointing to filter */
    PDEVICE_OBJECT filter = target->AttachedDevice;
    if (!filter) return;
    NT10_DEVOBJ_EXTENSION *fext = filter->DeviceObjectExtension;
    if (fext && fext->AttachedTo == target) fext->AttachedTo = 0;
    target->AttachedDevice = 0;
}

NTSTATUS IoEnumerateDeviceObjectList(PDRIVER_OBJECT drv, void **list, u32 len, u32 *out)
{
    u32 n = 0;
    if (!drv || !out) return STATUS_INVALID_PARAMETER;
    for (PDEVICE_OBJECT d = drv->DeviceObject; d; d = d->NextDevice) {
        if (list && n < len) list[n] = d;
        n++;
    }
    *out = n;
    return (n > len && len > 0) ? STATUS_BUFFER_TOO_SMALL : STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* registration helpers                                               */
/* ------------------------------------------------------------------ */
NTSTATUS IoRegisterDriverReinitialization(PDRIVER_OBJECT drv, void *rtn, void *ctx)
{
    if (!drv || !rtn) return STATUS_INVALID_PARAMETER;
    for (u32 i = 0; i < IOP_MAX_REINIT; i++) {
        if (!g_reinit[i].used) {
            g_reinit[i].used = 1; g_reinit[i].drv = drv;
            g_reinit[i].routine = rtn; g_reinit[i].context = ctx;
            return STATUS_SUCCESS;
        }
    }
    return STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS IoRegisterBootDriverReinitialization(PDRIVER_OBJECT drv, void *rtn, void *ctx)
{
    return IoRegisterDriverReinitialization(drv, rtn, ctx);
}

NTSTATUS IoRegisterShutdownNotification(PDEVICE_OBJECT dev)
{
    if (!dev) return STATUS_INVALID_PARAMETER;
    dev->Flags |= DO_SHUTDOWN_REGISTERED;
    return STATUS_SUCCESS;
}

NTSTATUS IoRegisterLastChanceShutdownNotification(PDEVICE_OBJECT dev)
{
    return IoRegisterShutdownNotification(dev);
}

void IoUnregisterShutdownNotification(PDEVICE_OBJECT dev)
{
    if (dev) dev->Flags &= ~DO_SHUTDOWN_REGISTERED;
}

NTSTATUS IoRegisterFileSystem(PDEVICE_OBJECT dev)
{
    if (!dev) return STATUS_INVALID_PARAMETER;
    for (u32 i = 0; i < IOP_MAX_FS; i++) if (g_fs_list[i] == dev) return STATUS_SUCCESS;
    for (u32 i = 0; i < IOP_MAX_FS; i++) {
        if (!g_fs_list[i]) { g_fs_list[i] = dev; g_fs_count++; return STATUS_SUCCESS; }
    }
    return STATUS_INSUFFICIENT_RESOURCES;
}

void IoUnregisterFileSystem(PDEVICE_OBJECT dev)
{
    for (u32 i = 0; i < IOP_MAX_FS; i++) if (g_fs_list[i] == dev) {
        g_fs_list[i] = 0; if (g_fs_count) g_fs_count--;
    }
}

NTSTATUS IoRegisterFsRegistrationChange(PDRIVER_OBJECT drv, void *rtn)
{
    (void)drv; (void)rtn;
    return STATUS_SUCCESS;
}

void IoUnregisterFsRegistrationChange(PDRIVER_OBJECT drv, void *rtn)
{
    (void)drv; (void)rtn;
}

void *IoGetConfigurationInformation(void)
{
    memset(g_io_config, 0, sizeof(g_io_config));
    ((u32 *)g_io_config)[0] = g_device_count;
    ((u32 *)g_io_config)[1] = g_driver_count;
    ((u32 *)g_io_config)[2] = g_fs_count;
    return g_io_config;
}

void *IoGetDriverObjectExtension(PDRIVER_OBJECT drv, u32 cookie)
{
    for (u32 i = 0; i < IOP_MAX_DRV_EXT; i++)
        if (g_drv_ext[i].used && g_drv_ext[i].drv == drv && g_drv_ext[i].cookie == cookie)
            return g_drv_ext[i].ptr;
    return 0;
}

NTSTATUS IoAllocateDriverObjectExtension(PDRIVER_OBJECT drv, u32 cookie, u32 size, void **out)
{
    if (!drv || !out) return STATUS_INVALID_PARAMETER;
    *out = 0;
    void *p = IoGetDriverObjectExtension(drv, cookie);
    if (p) { *out = p; return STATUS_SUCCESS; }
    for (u32 i = 0; i < IOP_MAX_DRV_EXT; i++) {
        if (!g_drv_ext[i].used) {
            void *mem = kmalloc(size ? size : 8);
            if (!mem) return STATUS_INSUFFICIENT_RESOURCES;
            memset(mem, 0, size ? size : 8);
            g_drv_ext[i].used = 1; g_drv_ext[i].drv = drv;
            g_drv_ext[i].cookie = cookie; g_drv_ext[i].ptr = mem;
            *out = mem;
            return STATUS_SUCCESS;
        }
    }
    return STATUS_INSUFFICIENT_RESOURCES;
}

void *IoGetGenericIrpExtension(PIRP irp) { return irp ? irp->Tail.DriverContext0 : 0; }
void IoSetGenericIrpExtension(PIRP irp, void *ext) { if (irp) irp->Tail.DriverContext0 = ext; }
void *IoGetIrpExtraCreateParameter(PIRP irp) { return irp ? irp->ExtraCreateParameter : 0; }
void IoSetIrpExtraCreateParameter(PIRP irp, void *ecp) { if (irp) irp->ExtraCreateParameter = ecp; }
void IoClearIrpExtraCreateParameter(PIRP irp) { if (irp) irp->ExtraCreateParameter = 0; }

/* ------------------------------------------------------------------ */
/* cancel / vpb spin locks & cancellation                             */
/* ------------------------------------------------------------------ */
void IoAcquireCancelSpinLock(u8 *old_irql)
{
    while (__atomic_exchange_n(&g_io_cancel_lock, 1, __ATOMIC_ACQUIRE)) { }
    if (old_irql) *old_irql = 0;
}

void IoReleaseCancelSpinLock(u8 new_irql)
{
    (void)new_irql;
    __atomic_store_n(&g_io_cancel_lock, 0, __ATOMIC_RELEASE);
}

void IoAcquireVpbSpinLock(u8 *old_irql)
{
    while (__atomic_exchange_n(&g_io_vpb_lock, 1, __ATOMIC_ACQUIRE)) { }
    if (old_irql) *old_irql = 2;
}

void IoReleaseVpbSpinLock(u8 new_irql)
{
    (void)new_irql;
    __atomic_store_n(&g_io_vpb_lock, 0, __ATOMIC_RELEASE);
}

u8 IoCancelIrp(PIRP irp)
{
    if (!irp) return 0;
    u8 old_irql = 0;
    IoAcquireCancelSpinLock(&old_irql);
    PDRIVER_CANCEL cancel = (PDRIVER_CANCEL)irp->CancelRoutine;
    if (!cancel) {
        IoReleaseCancelSpinLock(old_irql);
        return 0;
    }
    irp->Cancel = 1;
    irp->CancelRoutine = 0;
    irp->CancelIrql = old_irql;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    PDEVICE_OBJECT dev = sp ? sp->DeviceObject : 0;
    IoReleaseCancelSpinLock(old_irql);
    cancel(dev, irp);
    return 1;
}

NTSTATUS IoCancelFileOpen(PDEVICE_OBJECT dev, PFILE_OBJECT file)
{
    (void)dev; (void)file;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* IRP build helpers                                                  */
/* ------------------------------------------------------------------ */
static void iop_irp_common_init(PIRP irp, u64 user_iosb, void *user_event, u32 extra_flags)
{
    irp->RequestorMode = 0; /* KernelMode */
    irp->UserIosb = (PIO_STATUS_BLOCK)user_iosb;
    irp->UserEvent = user_event;
    irp->Flags |= IRP10_BUILT_BY_IO | IRP10_FREE_ON_COMPLETE | extra_flags;
}

PIRP IoBuildSynchronousFsdRequest(u8 major, PDEVICE_OBJECT dev, void *buf, u32 len,
                                  i64 *off, void *event, PIO_STATUS_BLOCK iosb)
{
    if (!dev) return 0;
    PIRP irp = IoAllocateIrp(dev->StackSize ? (u8)dev->StackSize : 1, 0);
    if (!irp) return 0;
    irp->MdlAddress = 0;
    irp->UserBuffer = buf;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    sp->MajorFunction = major;
    sp->Flags = 1; /* SL_EXCLUSIVE? 0 */
    sp->Flags = 0;
    if (major == IRP_MJ_READ) {
        sp->Parameters.Read.Length = len;
        sp->Parameters.Read.Key = 0;
        sp->Parameters.Read.ByteOffset = off ? *off : 0;
    } else if (major == IRP_MJ_WRITE) {
        sp->Parameters.Write.Length = len;
        sp->Parameters.Write.Key = 0;
        sp->Parameters.Write.ByteOffset = off ? *off : 0;
    } else if (major == IRP_MJ_FLUSH_BUFFERS) {
        /* no params */
    }
    iop_irp_common_init(irp, (u64)iosb, event, IRP_SYNCHRONOUS_API);
    return irp;
}

PIRP IoBuildAsynchronousFsdRequest(u8 major, PDEVICE_OBJECT dev, void *buf, u32 len,
                                   i64 *off, PIO_STATUS_BLOCK iosb)
{
    PIRP irp = IoBuildSynchronousFsdRequest(major, dev, buf, len, off, 0, iosb);
    if (irp) irp->Flags &= ~IRP_SYNCHRONOUS_API;
    return irp;
}

PIRP IoBuildDeviceIoControlRequest(u32 code, PDEVICE_OBJECT dev, void *inbuf, u32 inlen,
                                   void *outbuf, u32 outlen, u8 internal_ioctl,
                                   void *event, PIO_STATUS_BLOCK iosb)
{
    if (!dev) return 0;
    PIRP irp = IoAllocateIrp(dev->StackSize ? (u8)dev->StackSize : 1, 0);
    if (!irp) return 0;
    PIO_STACK_LOCATION sp = IoGetNextIrpStackLocation(irp);
    sp->MajorFunction = internal_ioctl ? IRP_MJ_INTERNAL_DEVICE_CONTROL : IRP_MJ_DEVICE_CONTROL;
    sp->Parameters.DeviceIoControl.IoControlCode = code;
    sp->Parameters.DeviceIoControl.InputBufferLength = inlen;
    sp->Parameters.DeviceIoControl.OutputBufferLength = outlen;
    u32 method = IO_METHOD_FROM_CTL_CODE(code);
    if (method == METHOD_BUFFERED) {
        u32 bl = inlen > outlen ? inlen : outlen;
        if (bl) {
            void *sb = kmalloc(bl);
            if (!sb) { IoFreeIrp(irp); return 0; }
            memset(sb, 0, bl);
            if (inbuf && inlen) memcpy(sb, inbuf, inlen);
            irp->AssociatedIrp.SystemBuffer = sb;
            irp->Flags |= IRP_BUFFERED_IO | IRP_DEALLOCATE_BUFFER;
            if (outbuf) irp->Flags |= IRP_INPUT_OPERATION;
            irp->UserBuffer = outbuf;
            irp->Tail.Aux = outlen;
        }
    } else {
        /* METHOD_NEITHER / direct: pass buffers through Type3InputBuffer / UserBuffer */
        sp->Parameters.DeviceIoControl.Type3InputBuffer = inbuf;
        irp->UserBuffer = outbuf;
    }
    iop_irp_common_init(irp, (u64)iosb, event, 0);
    return irp;
}

PIRP IoMakeAssociatedIrp(PIRP irp, u8 stack)
{
    PIRP child = IoAllocateIrp(stack, 0);
    if (!child || !irp) return child;
    child->Flags |= IRP_ASSOCIATED_IRP;
    child->AssociatedIrp.MasterIrp = irp;
    if (irp->AssociatedIrp.IrpCount <= 0) irp->AssociatedIrp.IrpCount = 0;
    irp->AssociatedIrp.IrpCount++;
    return child;
}

PIRP IoMakeAssociatedIrpEx(PDEVICE_OBJECT dev, PIRP irp, u8 stack)
{
    (void)dev;
    return IoMakeAssociatedIrp(irp, stack);
}

static NTSTATUS iop_sync_completion(PDEVICE_OBJECT dev, PIRP irp, void *context)
{
    (void)dev; (void)irp;
    if (context) KeSetEvent(context, 0, 0);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

NTSTATUS IoForwardIrpSynchronously(PDEVICE_OBJECT dev, PIRP irp)
{
    if (!dev || !irp) return STATUS_INVALID_PARAMETER;
    if (irp->CurrentLocation > irp->StackCount || irp->CurrentLocation <= 1) return STATUS_INVALID_PARAMETER;
    KEVENT7 ev;
    iop_zero_event(&ev);
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, iop_sync_completion, &ev, 1, 1, 1);
    NTSTATUS st = IoCallDriver(dev, irp);
    if (st == STATUS_PENDING) {
        iop_wait_event(&ev);
        st = irp->IoStatus.Status;
    } else if (irp->PendingReturned || *(volatile u32 *)((u8 *)&ev + 4)) {
        st = irp->IoStatus.Status;
    }
    return st;
}

NTSTATUS IoForwardAndCatchIrp(PDEVICE_OBJECT dev, PIRP irp)
{
    return IoCallDriver(dev, irp);
}

NTSTATUS IoSynchronousCallDriver(PDEVICE_OBJECT dev, PIRP irp)
{
    return IoForwardIrpSynchronously(dev, irp);
}

u8 IoIsOperationSynchronous(PIRP irp)
{
    if (!irp) return 0;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    u8 synch = 0;
    if (sp && sp->FileObject && (sp->FileObject->Flags & FO_SYNCHRONOUS_IO)) synch = 1;
    if (irp->Flags & (IRP_SYNCHRONOUS_API | IRP_SYNCHRONOUS_PAGING_IO)) synch = 1;
    if ((irp->Flags & IRP_PAGING_IO) && !(irp->Flags & IRP_SYNCHRONOUS_PAGING_IO)) synch = 0;
    return synch;
}

u8 IoIsValidIrpStatus(u32 status)
{
    return (status == 0 || status == STATUS_PENDING || (status & 0xC0000000u) == 0xC0000000u || (status & 0x80000000u)) ? 1 : 0;
}

void IoSetMasterIrpStatus(PIRP irp, u32 status)
{
    if (irp) irp->IoStatus.Status = (NTSTATUS)status;
}

void IoSetIoCompletion(PIRP irp, void *key, void *ctx, u32 status, u64 info, u8 boost)
{
    if (!irp) return;
    irp->Tail.Aux = (u64)key;
    irp->IoStatus.Information = info;
    irp->IoStatus.Status = (NTSTATUS)status;
    irp->Overlay.AsynchronousParameters.UserApcContext = ctx;
    IoCompleteRequest(irp, boost);
}

void IoSetIoCompletionEx(PIRP irp, void *key, void *ctx, u32 status, u64 info, u8 boost, void *fn, void *ctx2)
{
    (void)fn; (void)ctx2;
    IoSetIoCompletion(irp, key, ctx, status, info, boost);
}

void IoCleanupIrp(PIRP irp)
{
    if (!irp) return;
    irp->Flags &= ~(IRP10_BUILT_BY_IO | IRP10_FREE_ON_COMPLETE);
    IoFreeIrp(irp);
}

void IoEnqueueIrp(PIRP irp) { (void)irp; }
void IoQueueThreadIrp(PIRP irp) { (void)irp; }

/* ------------------------------------------------------------------ */
/* device queues (ReactOS IopStartPacket / IopStartNextPacket)        */
/* ------------------------------------------------------------------ */
static void iop_devq_insert_entry(KDEVICE_QUEUE *q, PIRP irp, u32 key)
{
    LIST_ENTRY *e = (LIST_ENTRY *)irp->Tail.DeviceQueueEntry;
    KDEVICE_QUEUE_ENTRY *ke = (KDEVICE_QUEUE_ENTRY *)irp->Tail.DeviceQueueEntry;
    ke->SortKey = key;
    ke->Inserted = 1;
    if (key == 0) {
        LIST_ENTRY *head = &q->DeviceListHead;
        e->Flink = head;
        e->Blink = head->Blink;
        head->Blink->Flink = e;
        head->Blink = e;
        return;
    }
    LIST_ENTRY *head = &q->DeviceListHead;
    LIST_ENTRY *pos = head->Flink;
    while (pos != head) {
        KDEVICE_QUEUE_ENTRY *cur = (KDEVICE_QUEUE_ENTRY *)pos;
        if (cur->SortKey > key) break;
        pos = pos->Flink;
    }
    e->Flink = pos;
    e->Blink = pos->Blink;
    pos->Blink->Flink = e;
    pos->Blink = e;
}

static PIRP iop_devq_remove_entry(KDEVICE_QUEUE *q, u32 key, int use_key)
{
    LIST_ENTRY *head = &q->DeviceListHead;
    LIST_ENTRY *pos = head->Flink;
    while (pos != head) {
        KDEVICE_QUEUE_ENTRY *cur = (KDEVICE_QUEUE_ENTRY *)pos;
        if (!use_key || cur->SortKey == key) {
            pos->Blink->Flink = pos->Flink;
            pos->Flink->Blink = pos->Blink;
            cur->Inserted = 0;
            return (PIRP)((u8 *)pos - (u64)__builtin_offsetof(IRP, Tail.DeviceQueueEntry));
        }
        pos = pos->Flink;
    }
    return 0;
}

void IoStartPacket(PDEVICE_OBJECT dev, PIRP irp, u32 *key, PDRIVER_CANCEL cancel)
{
    if (!dev || !irp) return;
    u8 old_irql = 0;
    if (cancel) {
        IoAcquireCancelSpinLock(&old_irql);
        irp->CancelRoutine = (void *)cancel;
    }
    KDEVICE_QUEUE *q = &dev->DeviceQueue;
    u32 sort_key = key ? *key : 0;
    if (!q->Busy) {
        q->Busy = 1;
        dev->CurrentIrp = irp;
        if (dev->DriverObject && dev->DriverObject->DriverStartIo)
            dev->DriverObject->DriverStartIo(dev, irp);
    } else {
        iop_devq_insert_entry(q, irp, sort_key);
        if (cancel && irp->Cancel) {
            irp->CancelRoutine = 0;
            cancel(dev, irp);
            if (old_irql || cancel) IoReleaseCancelSpinLock(old_irql);
            return;
        }
    }
    if (cancel) IoReleaseCancelSpinLock(old_irql);
}

static void iop_start_next_packet(PDEVICE_OBJECT dev, int use_key, u32 key)
{
    if (!dev) return;
    KDEVICE_QUEUE *q = &dev->DeviceQueue;
    dev->CurrentIrp = 0;
    if (!q->Busy) return;
    PIRP next = iop_devq_remove_entry(q, key, use_key);
    if (next) {
        dev->CurrentIrp = next;
        if (next->CancelRoutine && 0) {}
        if (dev->DriverObject && dev->DriverObject->DriverStartIo)
            dev->DriverObject->DriverStartIo(dev, next);
    } else {
        q->Busy = 0;
    }
}

void IoStartNextPacket(PDEVICE_OBJECT dev, u8 cancelable)
{
    (void)cancelable;
    iop_start_next_packet(dev, 0, 0);
}

void IoStartNextPacketByKey(PDEVICE_OBJECT dev, u8 cancelable, u32 key)
{
    (void)cancelable;
    iop_start_next_packet(dev, 1, key);
}

/* ------------------------------------------------------------------ */
/* device timers (IoInitializeTimer / IoStartTimer / IoStopTimer)     */
/* ------------------------------------------------------------------ */
NTSTATUS IoInitializeTimer(PDEVICE_OBJECT dev, void *rtn, void *ctx)
{
    if (!dev || !dev->DeviceObjectExtension) return STATUS_INVALID_PARAMETER;
    dev->DeviceObjectExtension->TimerRoutine = rtn;
    dev->DeviceObjectExtension->TimerContext = ctx;
    dev->DeviceObjectExtension->TimerActive = 0;
    return STATUS_SUCCESS;
}

void IoStartTimer(PDEVICE_OBJECT dev)
{
    if (!dev || !dev->DeviceObjectExtension) return;
    NT10_DEVOBJ_EXTENSION *ext = dev->DeviceObjectExtension;
    if (!ext->TimerRoutine) return;
    ext->TimerActive = 1;
    ext->TimerNextTick = g_ticks + 1;
}

void IoStopTimer(PDEVICE_OBJECT dev)
{
    if (dev && dev->DeviceObjectExtension) dev->DeviceObjectExtension->TimerActive = 0;
}

void nt10_io_timer_tick(void)
{
    u64 period = g_timer_hz ? g_timer_hz : 100;
    for (u32 i = 0; i < IOP_MAX_DEVICES; i++) {
        PDEVICE_OBJECT d = g_devices[i];
        if (!d || !d->DeviceObjectExtension) continue;
        NT10_DEVOBJ_EXTENSION *ext = d->DeviceObjectExtension;
        if (!ext->TimerActive || !ext->TimerRoutine) continue;
        if (g_ticks >= ext->TimerNextTick) {
            ext->TimerNextTick = g_ticks + period;
            typedef void (*iotimer_fn)(PDEVICE_OBJECT, void *);
            ((iotimer_fn)ext->TimerRoutine)(d, ext->TimerContext);
        }
    }
}

/* ------------------------------------------------------------------ */
/* init / shutdown                                                    */
/* ------------------------------------------------------------------ */
extern void nt10_ramfs_init(void);
static int g_io_inited;

void nt10_io_init(void)
{
    if (g_io_inited) return;
    g_io_inited = 1;
    nt10_ramfs_init();
}

void nt10_io_shutdown(void)
{
    (void)g_ioctl_posts;
}
