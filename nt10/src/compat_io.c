/* compat_io.c — remaining NT10 Io* compatibility exports that are not part of
 * the ReactOS-ported core I/O manager (reactos_iomgr.c / reactos_io_file.c /
 * reactos_ramfs.c).  MDL helpers, work items, requestor/thread helpers,
 * remove-locks, error log entries and miscellaneous device property stubs.
 */
#include "reactos_io.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("PAGE")

extern u64 PsGetCurrentProcess(void);
extern u64 PsGetCurrentThread(void);
extern u32 MmSizeOfMdl(u64, u64);
extern void MmInitializeMdl(void *, u64, u64);

typedef struct { i32 count; u32 tag; u64 owner; } io_remove_lock_t;

static u8 g_io_driver_dir[32];
static u8 g_io_device_dir[32];

/* ---- MDL helpers ---- */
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

/* ---- work items ---- */
EXPORT NT10_WORK_ITEM *IoAllocateWorkItem(void *dev)
{
    NT10_WORK_ITEM *w = (NT10_WORK_ITEM *)kmalloc(sizeof(NT10_WORK_ITEM));
    if (!w) return 0;
    memset(w, 0, sizeof(*w));
    w->DeviceObject = dev;
    return w;
}
EXPORT void IoFreeWorkItem(NT10_WORK_ITEM *w) { if (w) kfree(w); }
EXPORT void IoInitializeWorkItem(void *dev, NT10_WORK_ITEM *w)
{
    if (w) { memset(w, 0, sizeof(*w)); w->DeviceObject = dev; }
}
EXPORT void IoUninitializeWorkItem(NT10_WORK_ITEM *w) { (void)w; }
EXPORT u32 IoSizeofWorkItem(void) { return (u32)sizeof(NT10_WORK_ITEM); }
extern int nt10_workqueue_queue_io(void *routine, void *device, void *context, u32 queue);
EXPORT void IoQueueWorkItem(NT10_WORK_ITEM *w, u64 routine, u32 queue, void *context)
{
    if (!w) return;
    w->Routine = (void *)routine;
    w->Context = context;
    w->Queued = 1;
    if (routine) {
        /* asynchronous ReactOS iowork semantics: worker invokes
         * WorkerRoutine(DeviceObject, Context) on its own kernel thread */
        nt10_workqueue_queue_io((void *)routine, w->DeviceObject, context, queue);
    } else {
        w->Queued = 0;
    }
}
EXPORT void IoQueueWorkItemEx(NT10_WORK_ITEM *w, u64 routine, u32 queue, void *context)
{
    IoQueueWorkItem(w, routine, queue, context);
}
EXPORT void IoQueueWorkItemToNode(NT10_WORK_ITEM *w, u64 routine, u32 queue, u32 node, void *context)
{
    (void)node;
    IoQueueWorkItem(w, routine, queue, context);
}

/* ---- requestor / thread helpers ---- */
EXPORT u64 IoGetRequestorProcess(void *irp) { (void)irp; return PsGetCurrentProcess(); }
EXPORT u32 IoGetRequestorProcessId(void *irp) { (void)irp; return 4; }
EXPORT u32 IoGetRequestorSessionId(void *irp) { (void)irp; return 0; }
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
EXPORT u8 IoIs32bitProcess(void *irp) { (void)irp; return 0; }
EXPORT u8 IoIsSystemThread(u64 thread) { (void)thread; return 1; }
EXPORT u8 IoIsInitiator32bitProcess(void *irp) { (void)irp; return 0; }
EXPORT void *IoGetDeviceToVerify(void *thread) { (void)thread; return 0; }
EXPORT void IoSetDeviceToVerify(void *thread, void *dev) { (void)thread; (void)dev; }
EXPORT void *IoGetFileObjectGenericMapping(void) { return 0; }

/* ---- remove locks ---- */
EXPORT u32 IoInitializeRemoveLockEx(io_remove_lock_t *l, u32 tag, u32 max, u32 high, u32 size)
{
    (void)max; (void)high; (void)size;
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

/* ---- error log ---- */
EXPORT void *IoAllocateErrorLogEntry(void *dev, u8 size)
{
    (void)dev;
    return kmalloc(size < 64 ? 64 : size);
}
EXPORT void IoFreeErrorLogEntry(void *entry) { if (entry) kfree(entry); }
EXPORT void IoWriteErrorLogEntry(void *entry) { (void)entry; }

/* ---- directories / misc ---- */
EXPORT void *IoGetDriverDirectory(void *drv, u32 a2) { (void)drv; (void)a2; return g_io_driver_dir; }
EXPORT void *IoGetDeviceDirectory(void *dev, u32 a2) { (void)dev; (void)a2; return g_io_device_dir; }
EXPORT u32 IoSizeofGenericIrpExtension(void) { return 8; }

/* ---- share link / device property stubs ---- */
EXPORT u32 IoCheckLinkShareAccess(u32 a1, u32 a2, void *a3, void *a4, void *a5, u32 a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return 0;
}
EXPORT u32 IoGetDeviceProperty(u64 a1, u32 a2, u32 a3, void *buf, u64 a5, u32 *a6)
{
    (void)a1; (void)a2; (void)a3; (void)buf; (void)a5;
    if (a6) *a6 = 0;
    return STATUS_NOT_SUPPORTED;
}
EXPORT u32 IoGetDevicePropertyData(u64 a1, u64 a2, u32 a3, u32 a4, u32 a5, void *buf, u32 a7, u32 *a8)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)buf; (void)a7;
    if (a8) *a8 = 0;
    return STATUS_NOT_SUPPORTED;
}

#pragma code_seg()
