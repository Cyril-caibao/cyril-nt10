/* compat_io.c — NT10 I/O manager (Io*) compatibility exports in PAGE.
 * Implements real IRP/MDL/work-item storage and WDM device/driver bookkeeping. */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("PAGE")

extern u64 PsGetCurrentProcess(void);
extern u64 PsGetCurrentThread(void);
extern u32 MmSizeOfMdl(u64, u64);
extern void MmInitializeMdl(void *, u64, u64);

typedef struct {
    u32 size;
    u32 stack_count;
    u32 current;
    u32 status;
    u64 user[6];
    u8 stack[16][0x40];
} io_irp_t;

typedef struct {
    u64 driver;
    u64 next;
    u64 flags;
    u64 extension;
    u64 name_ptr;
} io_device_t;

typedef struct {
    u64 size;
    u64 flags;
    u64 driver_start;
    u64 extension;
    u64 name_ptr;
} io_driver_t;

typedef struct {
    u64 routine;
    u64 context;
    u64 device;
    u32 queued;
    u32 pad;
} io_work_t;

typedef struct { i32 count; u32 tag; u64 owner; } io_remove_lock_t;

static u64 g_top_level_irp;
static u8 g_io_config[64];
static u8 g_io_driver_dir[32];
static u8 g_io_device_dir[32];

EXPORT io_irp_t *IoAllocateIrp(u8 stack_count, u8 charge_quota)
{
    (void)charge_quota;
    if (stack_count > 16) stack_count = 16;
    io_irp_t *irp = (io_irp_t *)kmalloc(sizeof(io_irp_t));
    if (!irp) return 0;
    memset(irp, 0, sizeof(*irp));
    irp->size = (u32)sizeof(*irp);
    irp->stack_count = stack_count;
    irp->current = 0;
    return irp;
}
EXPORT io_irp_t *IoAllocateIrpEx(void *device, u8 stack_count, u8 charge_quota)
{
    (void)device;
    return IoAllocateIrp(stack_count, charge_quota);
}
EXPORT void IoFreeIrp(io_irp_t *irp) { if (irp) kfree(irp); }
EXPORT void IoInitializeIrp(io_irp_t *irp, u16 size, u8 stack_count)
{
    if (!irp) return;
    memset(irp, 0, size < sizeof(*irp) ? size : sizeof(*irp));
    irp->size = size;
    irp->stack_count = stack_count > 16 ? 16 : stack_count;
}
EXPORT void IoInitializeIrpEx(io_irp_t *irp, u64 size, u8 stack_count)
{
    IoInitializeIrp(irp, (u16)size, stack_count);
}
EXPORT void IoReuseIrp(io_irp_t *irp, u32 status)
{
    if (irp) { irp->current = 0; irp->status = status; }
}
u8 *IoGetCurrentIrpStackLocation(io_irp_t *irp)
{
    if (!irp) return 0;
    if (irp->current >= 16) irp->current = 15;
    return irp->stack[irp->current];
}
u8 *IoGetNextIrpStackLocation(io_irp_t *irp)
{
    if (!irp) return 0;
    u32 idx = irp->current + 1;
    if (idx >= 16) idx = 15;
    return irp->stack[idx];
}
void IoSetNextIrpStackLocation(io_irp_t *irp)
{
    if (irp && irp->current < 15) irp->current++;
}
void IoSkipCurrentIrpStackLocation(io_irp_t *irp)
{
    if (irp && irp->current > 0) irp->current--;
}
EXPORT u32 IoCallDriver(io_device_t *dev, io_irp_t *irp)
{
    (void)dev;
    if (irp) irp->status = 0;
    return 0;
}
EXPORT u32 IofCallDriver(io_device_t *dev, io_irp_t *irp) { return IoCallDriver(dev, irp); }
EXPORT void IoCompleteRequest(io_irp_t *irp, u8 boost)
{
    (void)boost;
    if (!irp) return;
    irp->status = 0;
    if (irp->user[0]) {
        typedef void (*comp_t)(void *, io_irp_t *, void *);
        ((comp_t)irp->user[0])((void *)irp->user[1], irp, (void *)irp->user[2]);
    }
}
EXPORT void IofCompleteRequest(io_irp_t *irp, u8 boost) { IoCompleteRequest(irp, boost); }

EXPORT void *IoAllocateMdl(void *va, u32 length, u8 secondary, u8 charge, void *irp)
{
    (void)secondary; (void)charge; (void)irp;
    u32 sz = MmSizeOfMdl(0, length);
    u8 *p = (u8 *)kmalloc(sz);
    if (!p) return 0;
    MmInitializeMdl((void *)p, (u64)va, length);
    return p;
}
EXPORT void IoFreeMdl(void *mdl) { if (mdl) kfree(mdl); }
EXPORT void IoBuildPartialMdl(void *src, void *dst, u64 va, u32 length)
{
    if (!dst) return;
    MmInitializeMdl(dst, va, length);
    (void)src;
}

EXPORT io_work_t *IoAllocateWorkItem(io_device_t *dev)
{
    io_work_t *w = (io_work_t *)kmalloc(sizeof(io_work_t));
    if (!w) return 0;
    memset(w, 0, sizeof(*w));
    w->device = (u64)dev;
    return w;
}
EXPORT void IoFreeWorkItem(io_work_t *w) { if (w) kfree(w); }
EXPORT void IoInitializeWorkItem(void *dev, io_work_t *w)
{
    if (w) { memset(w, 0, sizeof(*w)); w->device = (u64)dev; }
}
EXPORT void IoUninitializeWorkItem(io_work_t *w) { (void)w; }
EXPORT u32 IoSizeofWorkItem(void) { return (u32)sizeof(io_work_t); }
EXPORT void IoQueueWorkItem(io_work_t *w, u64 routine, u32 queue, void *context)
{
    if (!w) return;
    w->routine = routine; w->context = (u64)context; w->queued = 1;
    if (routine) {
        typedef void (*wq_t)(void *);
        ((wq_t)routine)(context);
    }
    w->queued = 0;
}
EXPORT void IoQueueWorkItemEx(io_work_t *w, u64 routine, u32 queue, void *context)
{
    (void)queue;
    IoQueueWorkItem(w, routine, queue, context);
}
EXPORT void IoQueueWorkItemToNode(io_work_t *w, u64 routine, u32 queue, u32 node, void *context)
{
    (void)node;
    IoQueueWorkItem(w, routine, queue, context);
}
EXPORT u32 IoSizeOfIrpEx(void *dev, u8 stack_count)
{
    (void)dev;
    return (u32)(sizeof(io_irp_t) + (stack_count > 16 ? 0 : stack_count * 0x40));
}

EXPORT u64 IoGetTopLevelIrp(void) { return g_top_level_irp; }
EXPORT u64 IoSetTopLevelIrp(u64 irp) { u64 old = g_top_level_irp; g_top_level_irp = irp; return old; }
EXPORT u64 IoGetRequestorProcess(io_irp_t *irp) { (void)irp; return PsGetCurrentProcess(); }
EXPORT u32 IoGetRequestorProcessId(io_irp_t *irp) { (void)irp; return 4; }
EXPORT u32 IoGetRequestorSessionId(io_irp_t *irp) { (void)irp; return 0; }
EXPORT u64 IoThreadToProcess(u64 thread) { (void)thread; return PsGetCurrentProcess(); }
EXPORT u64 IoGetCurrentProcess(void) { return PsGetCurrentProcess(); }
EXPORT u64 IoGetInitialStack(void)
{
    u64 x;
    return (u64)&x + 0x8000;
}
EXPORT void IoGetStackLimits(u64 *low, u64 *high)
{
    u64 x = (u64)&x;
    if (low) *low = x - 0x4000;
    if (high) *high = x + 0x4000;
}
EXPORT u8 IoWithinStackLimits(u64 addr, u64 size)
{
    u64 x = (u64)&x;
    return addr >= x - 0x4000 && addr + size <= x + 0x4000;
}
EXPORT u8 IoIs32bitProcess(io_irp_t *irp) { (void)irp; return 0; }
EXPORT u8 IoIsSystemThread(u64 thread) { (void)thread; return 1; }
EXPORT u8 IoIsInitiator32bitProcess(void *irp) { (void)irp; return 0; }

EXPORT io_device_t *IoGetAttachedDevice(io_device_t *dev) { return dev; }
EXPORT io_device_t *IoGetAttachedDeviceReference(io_device_t *dev) { return dev; }
EXPORT io_device_t *IoGetDeviceAttachmentBaseRef(io_device_t *dev) { return dev; }
EXPORT u32 IoGetDeviceObjectPointer(UNICODE_STRING *name, u32 access, void **file, void **dev)
{
    (void)name; (void)access;
    if (file) *file = 0;
    if (dev) *dev = 0;
    return 0xC0000034u; /* STATUS_OBJECT_NAME_NOT_FOUND */
}
EXPORT io_device_t *IoGetRelatedDeviceObject(void *file)
{
    (void)file;
    return 0;
}
EXPORT io_device_t *IoGetLowerDeviceObject(io_device_t *dev) { return dev ? (io_device_t *)dev->next : 0; }
EXPORT io_device_t *IoGetDeviceToVerify(void *thread) { (void)thread; return 0; }
EXPORT void IoSetDeviceToVerify(void *thread, io_device_t *dev) { (void)thread; (void)dev; }
EXPORT void *IoGetFileObjectGenericMapping(void) { return 0; }
EXPORT io_device_t *IoGetBaseFileSystemDeviceObject(void *file) { (void)file; return 0; }
EXPORT io_device_t *IoGetDiskDeviceObject(void *dev) { (void)dev; return 0; }

EXPORT u32 IoInitializeRemoveLockEx(io_remove_lock_t *l, u32 tag, u32 max, u32 high, u32 size)
{
    (void)tag; (void)max; (void)high; (void)size;
    if (l) { l->count = 0; l->tag = tag; l->owner = 0; }
    return 0;
}
EXPORT u32 IoAcquireRemoveLockEx(io_remove_lock_t *l, void *tag, const char *file, u32 line, u32 size)
{
    (void)tag; (void)file; (void)line; (void)size;
    if (!l) return STATUS_INVALID_PARAMETER;
    __atomic_add_fetch(&l->count, 1, __ATOMIC_ACQ_REL);
    return 0;
}
EXPORT void IoReleaseRemoveLockEx(io_remove_lock_t *l, void *tag, u32 size)
{
    (void)tag; (void)size;
    if (l) __atomic_sub_fetch(&l->count, 1, __ATOMIC_ACQ_REL);
}
EXPORT void IoReleaseRemoveLockAndWaitEx(io_remove_lock_t *l, void *tag, u32 size)
{
    (void)tag; (void)size;
    if (!l) return;
    while (__atomic_load_n(&l->count, __ATOMIC_ACQUIRE) > 0) __asm__ __volatile__("pause");
    l->count = -1;
}

EXPORT u32 IoCreateDevice(io_driver_t *driver, u32 ext_size, UNICODE_STRING *name, u32 type, u32 chars, u8 exclusive, io_device_t **out)
{
    io_device_t *dev;
    (void)chars; (void)exclusive;
    if (!out) return STATUS_INVALID_PARAMETER;
    dev = (io_device_t *)kmalloc(sizeof(io_device_t) + ext_size);
    if (!dev) return STATUS_INSUFFICIENT_RESOURCES;
    memset(dev, 0, sizeof(*dev) + ext_size);
    dev->driver = (u64)driver;
    dev->extension = ext_size ? (u64)(dev + 1) : 0;
    dev->name_ptr = (u64)name;
    (void)type;
    *out = dev;
    return 0;
}
EXPORT u32 IoCreateDeviceSecure(io_driver_t *driver, u32 ext_size, UNICODE_STRING *name, u32 type, u32 chars, u8 exclusive, u32 sddl, u32 guid, io_device_t **out)
{
    (void)sddl; (void)guid;
    return IoCreateDevice(driver, ext_size, name, type, chars, exclusive, out);
}
EXPORT void IoDeleteDevice(io_device_t *dev) { if (dev) kfree(dev); }
EXPORT void IoDeleteDriver(io_driver_t *drv) { if (drv) kfree(drv); }
EXPORT u32 IoCreateDriver(UNICODE_STRING *name, u64 init_routine)
{
    io_driver_t *drv = (io_driver_t *)kmalloc(sizeof(io_driver_t));
    (void)name;
    if (!drv) return STATUS_INSUFFICIENT_RESOURCES;
    memset(drv, 0, sizeof(*drv));
    drv->size = sizeof(*drv);
    if (init_routine) {
        typedef u32 (*drv_init_t)(io_driver_t *, UNICODE_STRING *);
        u32 st = ((drv_init_t)init_routine)(drv, name);
        if (st) { kfree(drv); return st; }
    }
    return 0;
}
EXPORT u32 IoCreateSymbolicLink(UNICODE_STRING *link, UNICODE_STRING *target) { (void)link; (void)target; return 0; }
EXPORT u32 IoCreateUnprotectedSymbolicLink(UNICODE_STRING *link, UNICODE_STRING *target) { (void)link; (void)target; return 0; }
EXPORT u32 IoDeleteSymbolicLink(UNICODE_STRING *link) { (void)link; return 0; }
EXPORT u32 IoRegisterDriverReinitialization(io_driver_t *drv, u64 routine, u64 context) { (void)drv; (void)routine; (void)context; return 0; }
EXPORT u32 IoRegisterBootDriverReinitialization(io_driver_t *drv, u64 routine, u64 context) { return IoRegisterDriverReinitialization(drv, routine, context); }
EXPORT u32 IoRegisterShutdownNotification(io_device_t *dev) { (void)dev; return 0; }
EXPORT u32 IoRegisterLastChanceShutdownNotification(io_device_t *dev) { (void)dev; return 0; }
EXPORT void IoUnregisterShutdownNotification(io_device_t *dev) { (void)dev; }
EXPORT u32 IoRegisterFileSystem(io_device_t *dev) { (void)dev; return 0; }
EXPORT void IoUnregisterFileSystem(io_device_t *dev) { (void)dev; }
EXPORT u32 IoRegisterFsRegistrationChange(io_driver_t *drv, u64 routine) { (void)drv; (void)routine; return 0; }
EXPORT void IoUnregisterFsRegistrationChange(io_driver_t *drv, u64 routine) { (void)drv; (void)routine; }
EXPORT void *IoAllocateErrorLogEntry(void *dev, u8 size)
{
    (void)dev;
    return kmalloc(size < 64 ? 64 : size);
}
EXPORT void IoFreeErrorLogEntry(void *entry) { if (entry) kfree(entry); }
EXPORT void IoWriteErrorLogEntry(void *entry) { (void)entry; }
EXPORT void *IoGetConfigurationInformation(void) { return g_io_config; }
EXPORT void *IoGetDriverObjectExtension(io_driver_t *drv, u32 cookie)
{
    (void)cookie;
    return drv ? (void *)drv->extension : 0;
}
EXPORT u32 IoAllocateDriverObjectExtension(io_driver_t *drv, u32 cookie, u32 size, void **out)
{
    (void)cookie;
    if (!drv || !out || size == 0) return STATUS_INVALID_PARAMETER;
    void *p = kmalloc(size);
    if (!p) return STATUS_INSUFFICIENT_RESOURCES;
    memset(p, 0, size);
    drv->extension = (u64)p;
    *out = p;
    return 0;
}
EXPORT void *IoGetDriverDirectory(io_driver_t *drv, u32 a2) { (void)drv; (void)a2; return g_io_driver_dir; }
EXPORT void *IoGetDeviceDirectory(io_device_t *dev, u32 a2) { (void)dev; (void)a2; return g_io_device_dir; }
EXPORT u32 IoSizeofGenericIrpExtension(void) { return 8; }
EXPORT void *IoGetGenericIrpExtension(io_irp_t *irp) { return irp ? (void *)&irp->user[5] : 0; }
EXPORT void IoSetGenericIrpExtension(io_irp_t *irp, void *ext) { if (irp) irp->user[5] = (u64)ext; }
EXPORT void *IoGetIrpExtraCreateParameter(io_irp_t *irp) { return irp ? (void *)irp->user[4] : 0; }
EXPORT void IoSetIrpExtraCreateParameter(io_irp_t *irp, void *ecp) { if (irp) irp->user[4] = (u64)ecp; }
EXPORT void IoClearIrpExtraCreateParameter(io_irp_t *irp) { if (irp) irp->user[4] = 0; }
EXPORT u32 IoSetIoPriorityHint(io_irp_t *irp, u32 hint) { (void)irp; (void)hint; return 0; }
EXPORT u32 IoGetIoPriorityHint(io_irp_t *irp) { (void)irp; return 0; }
EXPORT void IoSetIoPriorityHintIntoThread(void *thread, u32 hint) { (void)thread; (void)hint; }
EXPORT void IoSetIoPriorityHintIntoFileObject(void *file, u32 hint) { (void)file; (void)hint; }
EXPORT u32 IoCheckShareAccess(u32 desired, u32 share, void *file, u8 update) { (void)desired; (void)share; (void)file; (void)update; return 0; }
EXPORT u32 IoCheckShareAccessEx(u32 desired, u32 share, void *file, u8 update, void *context) { (void)context; return IoCheckShareAccess(desired, share, file, update); }
EXPORT void IoUpdateShareAccess(void *file, u32 share) { (void)file; (void)share; }
EXPORT void IoRemoveShareAccess(void *file, void *access) { (void)file; (void)access; }
EXPORT u32 IoCheckLinkShareAccess(u32 a1, u32 a2, void *a3, void *a4, void *a5, u32 a6) { (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6; return 0; }
EXPORT u32 IoGetDeviceProperty(u64 a1, u32 a2, u32 a3, void *buf, u64 a5, u32 *a6) { (void)a1; (void)a2; (void)a3; (void)buf; (void)a5; if (a6) *a6 = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoGetDevicePropertyData(u64 a1, u64 a2, u32 a3, u32 a4, u32 a5, void *buf, u32 a7, u32 *a8) { (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)buf; (void)a7; if (a8) *a8 = 0; return STATUS_NOT_SUPPORTED; }

#pragma code_seg()
