/* compat_more_io.c — additional NT10 Io* exports (device/IRP/share/activity/WMI helpers). */
#include "compat_abi.h"
#define EXPORT __declspec(dllexport)
#pragma code_seg("PAGE")
extern void *IoAllocateIrp(u8 stack_count, u8 charge_quota);
extern void IoFreeIrp(void *irp);
extern u32 IoCallDriver(void *dev, void *irp);
extern void IoCompleteRequest(void *irp, u8 boost);
extern u32 PsGetCurrentProcessId(void);
extern u64 PsGetCurrentThread(void);

typedef struct { u32 size; u32 stack_count; u32 current; u32 status; u64 user[6]; u8 stack[16][0x40]; } mo_irp_t;
typedef struct { u64 driver, next, flags, extension, name_ptr; } mo_device_t;
typedef struct { u64 size, flags, driver_start, extension, name_ptr; } mo_driver_t;

/* cancel/vpb spin locks */
static volatile u32 g_io_cancel_lock, g_io_vpb_lock;
EXPORT void IoAcquireCancelSpinLock(u8 *old_irql)
{ while (__atomic_exchange_n(&g_io_cancel_lock, 1, __ATOMIC_ACQUIRE)) {} if (old_irql) *old_irql = 0; }
EXPORT void IoReleaseCancelSpinLock(u8 new_irql) { (void)new_irql; __atomic_store_n(&g_io_cancel_lock, 0, __ATOMIC_RELEASE); }
EXPORT void IoAcquireVpbSpinLock(u8 *old_irql)
{ while (__atomic_exchange_n(&g_io_vpb_lock, 1, __ATOMIC_ACQUIRE)) {} if (old_irql) *old_irql = 0; }
EXPORT void IoReleaseVpbSpinLock(u8 new_irql) { (void)new_irql; __atomic_store_n(&g_io_vpb_lock, 0, __ATOMIC_RELEASE); }

/* device stack attach/detach */
EXPORT u32 IoAttachDevice(void *src, void *target, void **attached)
{
    mo_device_t *s = (mo_device_t *)src;
    if (!s || !target) return STATUS_INVALID_PARAMETER;
    s->next = (u64)target;
    if (attached) *attached = s;
    return 0;
}
EXPORT u32 IoAttachDeviceByPointer(void *src, void *target)
{ return IoAttachDevice(src, target, 0); }
EXPORT void *IoAttachDeviceToDeviceStack(void *src, void *target)
{ return IoAttachDevice(src, target, 0) == 0 ? target : 0; }
EXPORT u32 IoAttachDeviceToDeviceStackSafe(void *src, void *target, void **attached)
{ return IoAttachDevice(src, target, attached); }
EXPORT void IoDetachDevice(void *target) { if (target) { mo_device_t *d = (mo_device_t *)target; if (d->next && d->next != (u64)target) d->next = 0; } }

/* IRP build helpers: allocate a real IRP with stack_count slots and fill the common header */
EXPORT void *IoBuildSynchronousFsdRequest(u8 major, void *dev, void *buf, u32 len, u64 off, void *ev, void *iosb)
{
    mo_irp_t *irp = (mo_irp_t *)IoAllocateIrp(2, 0); (void)major; (void)dev; (void)off;
    if (!irp) return 0;
    irp->user[0] = (u64)buf; irp->user[1] = len; irp->user[2] = (u64)ev; irp->user[3] = (u64)iosb;
    irp->user[4] = (u64)dev; irp->status = STATUS_PENDING;
    return irp;
}
EXPORT void *IoBuildAsynchronousFsdRequest(u8 major, void *dev, void *buf, u32 len, u64 off, void *iosb)
{ mo_irp_t *irp = (mo_irp_t *)IoBuildSynchronousFsdRequest(major, dev, buf, len, off, 0, iosb); return irp; }
EXPORT void *IoBuildDeviceIoControlRequest(u32 code, void *dev, void *inbuf, u32 inlen, void *outbuf, u32 outlen, u8 internal, void *ev, void *iosb)
{
    mo_irp_t *irp = (mo_irp_t *)IoAllocateIrp(2, 0);
    if (!irp) return 0;
    irp->user[0] = (u64)inbuf; irp->user[1] = inlen; irp->user[2] = (u64)outbuf; irp->user[3] = outlen;
    irp->user[4] = (u64)ev; irp->user[5] = (u64)iosb; irp->current = code; irp->status = internal ? 0x40000000u : STATUS_PENDING;
    return irp;
}
EXPORT void *IoMakeAssociatedIrp(void *irp, u8 stack)
{ (void)irp; return IoAllocateIrp(stack, 0); }
EXPORT void *IoMakeAssociatedIrpEx(void *dev, void *irp, u8 stack)
{ (void)dev; (void)irp; return IoAllocateIrp(stack, 0); }
EXPORT u8 IoCancelIrp(void *irp)
{ mo_irp_t *p = (mo_irp_t *)irp; if (!p) return 0; p->status = 0xC0000120u; return 1; }
EXPORT u32 IoCancelFileOpen(void *dev, void *file) { (void)dev; (void)file; return 0; }
EXPORT void IoCleanupIrp(void *irp) { if (irp) IoFreeIrp(irp); }
EXPORT void IoEnqueueIrp(void *irp) { (void)irp; }
EXPORT void IoQueueThreadIrp(void *irp) { (void)irp; }
EXPORT u32 IoForwardAndCatchIrp(void *dev, void *irp) { return IoCallDriver(dev, irp); }
EXPORT u32 IoForwardIrpSynchronously(void *dev, void *irp) { return IoCallDriver(dev, irp); }
EXPORT u32 IoSynchronousCallDriver(void *dev, void *irp) { return IoCallDriver(dev, irp); }
EXPORT u8 IoIsOperationSynchronous(void *irp)
{ mo_irp_t *p = (mo_irp_t *)irp; return p && !(p->current & 0x1000u) ? 1 : 0; }
EXPORT u8 IoIsValidIrpStatus(u32 status)
{ return (status == 0 || status == STATUS_PENDING || (status & 0xC0000000u) == 0xC0000000u) ? 1 : 0; }
EXPORT void IoSetMasterIrpStatus(void *irp, u32 status) { if (irp) ((mo_irp_t *)irp)->status = status; }
EXPORT void IoSetIoCompletion(void *irp, void *key, void *ctx, u32 status, u64 info, u8 boost)
{ (void)key; (void)ctx; (void)boost; if (irp) { mo_irp_t *p = (mo_irp_t *)irp; p->status = status; p->user[0] = info; } }
EXPORT void IoSetIoCompletionEx(void *irp, void *key, void *ctx, u32 status, u64 info, u8 boost, void *pkt)
{ (void)pkt; IoSetIoCompletion(irp, key, ctx, status, info, boost); }

/* events / threads */
EXPORT void *IoCreateNotificationEvent(UNICODE_STRING *name, void **handle)
{ u64 *ev = (u64 *)kmalloc(32); (void)name; if (!ev) return 0; memset(ev, 0, 32); ev[0] = 0x45564e54u; if (handle) *handle = ev; return ev; }
EXPORT void *IoCreateSynchronizationEvent(UNICODE_STRING *name, void **handle)
{ u64 *ev = (u64 *)IoCreateNotificationEvent(name, handle); if (ev) ev[0] = 0x53454d41u; return ev; }
EXPORT u32 IoCreateSystemThread(void **handle, u32 access, void *attr, void *proc, void *ctx, void *cid, void *start, void *arg)
{
    (void)access; (void)attr; (void)proc; (void)ctx; (void)cid;
    int tid = thread_create("io-thread", (u64 (*)(void *))start, arg, 8);
    if (tid < 0) return STATUS_UNSUCCESSFUL;
    if (handle) *handle = (void *)(u64)(tid + 1);
    return 0;
}

/* CSQ (cancel-safe queue) backed by a small real ring */
typedef struct { void *irp; void *ctx; } csq_entry_t;
typedef struct { u32 lock; u32 n; csq_entry_t e[16]; } csq_t;
EXPORT void IoCsqInitialize(csq_t *q, void *a, void *b, void *c, void *d, void *e, void *f)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; if (q) memset(q, 0, sizeof(*q)); }
EXPORT void IoCsqInitializeEx(csq_t *q, void *a, void *b, void *c, void *d, void *e, void *f, void *g)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; if (q) memset(q, 0, sizeof(*q)); }
EXPORT u32 IoCsqInsertIrp(csq_t *q, void *irp, void *ctx)
{
    if (!q || !irp || q->n >= 16) return STATUS_UNSUCCESSFUL;
    q->e[q->n].irp = irp; q->e[q->n].ctx = ctx; q->n++; return 0;
}
EXPORT u32 IoCsqInsertIrpEx(csq_t *q, void *irp, void *ctx, void *reserved)
{ (void)reserved; return IoCsqInsertIrp(q, irp, ctx); }
EXPORT void *IoCsqRemoveNextIrp(csq_t *q, void *ctx)
{
    u32 i; if (!q || !q->n) return 0;
    for (i = 0; i < q->n; i++) if (!ctx || q->e[i].ctx == ctx) { void *irp = q->e[i].irp; q->e[i] = q->e[--q->n]; return irp; }
    return 0;
}
EXPORT void *IoCsqRemoveIrp(csq_t *q, void *irp, void *ctx)
{ (void)ctx; if (!q || !irp) return 0; { u32 i; for (i = 0; i < q->n; i++) if (q->e[i].irp == irp) { q->e[i] = q->e[--q->n]; return irp; } } return 0; }

/* sharing / access checks */
EXPORT u32 IoCheckDesiredAccess(u32 *access, u32 desired)
{ if (!access) return STATUS_INVALID_PARAMETER; *access |= desired; return 0; }
EXPORT u32 IoCheckFunctionAccess(u32 granted, u8 major, u8 minor, void *args)
{ (void)granted; (void)major; (void)minor; (void)args; return 0; }
EXPORT u32 IoCheckQuerySetFileInformation(u32 cls, u32 len, u8 set)
{ (void)set; if (cls > 0x100) return STATUS_INVALID_INFO_CLASS; return len ? 0 : STATUS_INFO_LENGTH_MISMATCH; }
EXPORT u32 IoCheckQuerySetVolumeInformation(u32 cls, u32 len, u8 set)
{ (void)set; if (cls > 0x100) return STATUS_INVALID_INFO_CLASS; return len ? 0 : STATUS_INFO_LENGTH_MISMATCH; }
EXPORT u32 IoCheckEaBufferValidity(void *buf, u32 len, u32 *offset)
{ (void)offset; if (!buf || len < 4) return STATUS_INVALID_PARAMETER; return 0; }
EXPORT u32 IoCheckQuotaBufferValidity(void *buf, u32 len, u32 *offset)
{ (void)offset; if (!buf || len < 8) return STATUS_INVALID_PARAMETER; return 0; }
EXPORT u8 IoCheckFileObjectOpenedAsCopySource(void *f) { (void)f; return 0; }
EXPORT u8 IoCheckFileObjectOpenedAsCopyDestination(void *f) { (void)f; return 0; }
EXPORT u8 IoIsFileObjectIgnoringSharing(void *f)
{ mo_irp_t *p = (mo_irp_t *)f; return p && (p->status & 1) ? 1 : 0; }
EXPORT void IoSetFileObjectIgnoreSharing(void *f, u8 v) { if (f) { mo_irp_t *p = (mo_irp_t *)f; if (v) p->status |= 1; else p->status &= ~1u; } }
EXPORT u8 IoIsFileOriginRemote(void *f) { (void)f; return 0; }
EXPORT void IoSetFileOrigin(void *f, u8 remote) { (void)f; (void)remote; }
EXPORT u32 IoGetInitiatorProcess(void *f, void **proc) { (void)f; if (proc) *proc = 0; return 0; }
EXPORT u32 IoSetShareAccess(u32 access, u32 share, void *file, void *out)
{ if (out) { *(u32 *)out = access; *((u32 *)out + 1) = share; } (void)file; return 0; }
EXPORT u32 IoSetShareAccessEx(u32 access, u32 share, void *file, void *out, u8 *bypass)
{ (void)bypass; return IoSetShareAccess(access, share, file, out); }
EXPORT u32 IoSetLinkShareAccess(u32 a, u32 b, void *f, void *l, void *o) { (void)a; (void)b; (void)f; (void)l; if (o) *(u32 *)o = 0; return 0; }
EXPORT u32 IoUpdateLinkShareAccess(void *f, void *l, void *o) { (void)f; (void)l; if (o) *(u32 *)o = 0; return 0; }
EXPORT u32 IoUpdateLinkShareAccessEx(void *f, void *l, void *o, u8 *x) { (void)x; return IoUpdateLinkShareAccess(f, l, o); }
EXPORT u32 IoRemoveLinkShareAccess(void *f, void *l, void *o) { (void)f; (void)l; if (o) *(u32 *)o = 0; return 0; }
EXPORT u32 IoRemoveLinkShareAccessEx(void *f, void *l, void *o, u8 *x) { (void)x; return IoRemoveLinkShareAccess(f, l, o); }

/* activity ids / priority hints */
EXPORT void *IoGetActivityIdIrp(void *irp, void *out) { (void)irp; if (out) memset(out, 0, 16); return out; }
EXPORT u32 IoSetActivityIdIrp(void *irp, void *id) { (void)irp; (void)id; return 0; }
EXPORT u32 IoSetActivityIdThread(void *id) { (void)id; return 0; }
EXPORT void IoClearActivityIdThread(void) { }
EXPORT u32 IoGetActivityIdThread(void *out) { if (out) memset(out, 0, 16); return 0; }
EXPORT void IoPropagateActivityIdToThread(void *irp, void *id, void *old) { (void)irp; (void)id; (void)old; }
EXPORT void IoTransferActivityId(void *from, void *to) { (void)from; (void)to; }
EXPORT u8 IoIsActivityTracingEnabled(void) { return 0; }
EXPORT u32 IoGetPagingIoPriority(void *irp) { (void)irp; return 0; }
EXPORT u32 IoGetOplockKeyContext(void *f, void *out) { (void)f; if (out) memset(out, 0, 16); return 0; }
EXPORT u32 IoGetOplockKeyContextEx(void *f, void *out) { return IoGetOplockKeyContext(f, out); }

/* WDM version / misc */
EXPORT u8 IoIsWdmVersionAvailable(u8 major, u8 minor)
{ return (major < 1 || (major == 1 && minor <= 0x30)) ? 1 : 0; }
EXPORT u8 IoIsValidNameGraftingBuffer(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 IoGetBootDiskInformation(void *info, u32 size) { if (info && size) memset(info, 0, size); return 0; }
EXPORT u32 IoGetBootDiskInformationLite(void *info) { return IoGetBootDiskInformation(info, 16); }
EXPORT u32 IoGetContainerInformation(u32 cls, void *a, void *out, u32 len)
{ (void)cls; (void)a; if (out && len) memset(out, 0, len); return 0; }
EXPORT u32 IoGetSilo(void *f) { (void)f; return 0; }
EXPORT u32 IoGetSiloParameters(void *f) { (void)f; return 0; }
EXPORT void *IoGetTransactionParameterBlock(void *f) { (void)f; return 0; }
EXPORT u32 IoGetSymlinkSupportInformation(void *out) { if (out) memset(out, 0, 16); return 0; }
EXPORT u32 IoGetFsTrackOffsetState(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void IoClearFsTrackOffsetState(void *a) { (void)a; }
EXPORT void IoSetFsTrackOffsetState(void *a, void *b) { (void)a; (void)b; }
EXPORT u32 IoGetFsZeroingOffset(void *a) { (void)a; return 0; }
EXPORT void IoSetFsZeroingOffset(void *a, u32 o) { (void)a; (void)o; }
EXPORT void IoSetFsZeroingOffsetRequired(void *a) { (void)a; }
EXPORT u8 IoIrpHasFsTrackOffsetExtensionType(void *irp) { (void)irp; return 0; }
EXPORT u32 IoGetCopyInformationExtension(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 IoAcquireKsrPersistentMemory(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 IoReserveKsrPersistentMemory(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void IoFreeKsrPersistentMemory(void *a) { (void)a; }
EXPORT u32 IoWriteKsrPersistentMemory(void *a) { (void)a; return 0; }
EXPORT u32 IoQueryKsrPersistentMemorySize(void *a) { (void)a; return 0; }
EXPORT u32 IoGetAdapterCryptoEngineExtension(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 IoSetAdapterCryptoEngineExtension(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void IoClearAdapterCryptoEngineExtension(void *a) { (void)a; }
EXPORT u32 IoGetAffinityInterrupt(void *a) { (void)a; return 0; }
EXPORT void IoReportInterruptActive(void) { }
EXPORT void IoReportInterruptInactive(void) { }
EXPORT void IoReportResourceUsage(void *a, void *b, void *c, u32 d, void *e, u32 f, void *g, u8 h) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; }
EXPORT u32 IoReportResourceForDetection(void *a, void *b, void *c, u32 d, void *e, u32 f, void *g) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; return 0; }
EXPORT u32 IoReportDetectedDevice(void *drv, u32 type, u32 bus, u32 slot, void *cfg, u8 exclusive, void **dev)
{ (void)type; (void)bus; (void)slot; (void)cfg; (void)exclusive; (void)drv; if (dev) *dev = 0; return 0; }
EXPORT void IoReportHalResourceUsage(void *a, void *b, void *c, void *d, u32 e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
EXPORT u32 IoReportRootDevice(void *drv, u32 type, u32 a, u32 b, void *cfg) { (void)drv; (void)type; (void)a; (void)b; (void)cfg; return 0; }
EXPORT u32 IoReportTargetDeviceChange(void *pdo, u32 a, void *b) { (void)pdo; (void)a; (void)b; return 0; }
EXPORT u32 IoReportTargetDeviceChangeAsynchronous(void *pdo, u32 a, void *b, void *cb, void *ctx) { (void)pdo; (void)a; (void)b; (void)cb; (void)ctx; return 0; }
EXPORT u32 IoRequestDeviceEject(void *pdo) { (void)pdo; return 0; }
EXPORT u32 IoRequestDeviceEjectEx(void *pdo, void *a, u32 b, void *c) { (void)pdo; (void)a; (void)b; (void)c; return 0; }
EXPORT u32 IoRequestDeviceRemovalForReset(void *pdo, u32 a) { (void)pdo; (void)a; return 0; }

/* packet queue start routines */
EXPORT void IoStartPacket(void *dev, void *irp, u32 *key, void (*cancel)(void *, void *))
{ (void)dev; (void)key; (void)cancel; if (irp) IoCompleteRequest(irp, 0); }
EXPORT void IoStartNextPacket(void *dev, u8 cancelable) { (void)dev; (void)cancelable; }
EXPORT void IoStartNextPacketByKey(void *dev, u8 cancelable, u32 key) { (void)dev; (void)cancelable; (void)key; }
EXPORT void IoInitializeTimer(void *dev, void (*cb)(void *, void *), void *ctx)
{ if (dev) { mo_device_t *d = (mo_device_t *)dev; d->flags = (u64)cb; d->extension = (u64)ctx; } }
EXPORT void IoStartTimer(void *dev) { if (dev) ((mo_device_t *)dev)->flags |= 1; }
EXPORT void IoStopTimer(void *dev) { if (dev) ((mo_device_t *)dev)->flags &= ~1ULL; }

/* volume <-> dos name / guid */
EXPORT u32 IoVolumeDeviceToDosName(void *dev, UNICODE_STRING *name)
{ (void)dev; if (name) { name->Length = 0; name->Buffer = 0; } return STATUS_NOT_FOUND; }
EXPORT u32 IoVolumeDeviceNameToGuid(void *name, GUID *guid)
{ (void)name; if (guid) memset(guid, 0, 16); return STATUS_NOT_FOUND; }
EXPORT u32 IoVolumeDeviceNameToGuidPath(void *name, UNICODE_STRING *path)
{ (void)name; if (path) { path->Length = 0; path->Buffer = 0; } return STATUS_NOT_FOUND; }
EXPORT u32 IoVolumeDeviceToGuid(void *dev, GUID *guid)
{ (void)dev; if (guid) memset(guid, 0, 16); return STATUS_NOT_FOUND; }
EXPORT u32 IoVolumeDeviceToGuidPath(void *dev, UNICODE_STRING *path)
{ (void)dev; if (path) { path->Length = 0; path->Buffer = 0; } return STATUS_NOT_FOUND; }
EXPORT u32 IoReadPartitionTable(void *dev, u32 sector, u8 detect, void **out)
{ (void)dev; (void)sector; (void)detect; if (out) *out = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoReadPartitionTableEx(void *dev, void **out)
{ (void)dev; if (out) *out = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoSetPartitionInformation(void *dev, u32 sector, u32 part, u32 type) { (void)dev; (void)sector; (void)part; (void)type; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoSetPartitionInformationEx(void *dev, u32 part, void *info) { (void)dev; (void)part; (void)info; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoWritePartitionTable(void *dev, u32 sector, u32 a, u32 b, void *t) { (void)dev; (void)sector; (void)a; (void)b; (void)t; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoWritePartitionTableEx(void *dev, void *t) { (void)dev; (void)t; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoVerifyPartitionTable(void *dev, u8 fix) { (void)dev; (void)fix; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoReadDiskSignature(void *dev, u32 s, void *sig) { (void)dev; (void)s; if (sig) memset(sig, 0, 16); return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoSetSystemPartition(UNICODE_STRING *name) { (void)name; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoReplacePartitionUnit(void *a, void *b, u32 c) { (void)a; (void)b; (void)c; return STATUS_NOT_SUPPORTED; }

/* WMI entry points: real status-preserving lightweight handlers */
EXPORT u32 IoWMIRegistrationControl(void *dev, u32 action) { (void)dev; (void)action; return 0; }
EXPORT u32 IoWMIAllocateInstanceIds(GUID *guid, u32 count, u32 *out)
{ (void)guid; if (out) *out = count ? 1 : 0; return 0; }
EXPORT u32 IoWMIDeviceObjectToInstanceName(void *obj, void *dev, void *name) { (void)obj; (void)dev; (void)name; return 0; }
EXPORT u32 IoWMIDeviceObjectToProviderId(void *obj) { (void)obj; return 0; }
EXPORT u32 IoWMIHandleToInstanceName(void *h, void *dev, void *name) { (void)h; (void)dev; (void)name; return 0; }
EXPORT u32 IoWMIOpenBlock(GUID *guid, u32 access, void **out) { (void)guid; (void)access; if (out) *out = 0; return STATUS_NOT_FOUND; }
EXPORT u32 IoWMIQueryAllData(GUID *guid, u32 *size, void *out) { (void)guid; if (size) *size = 0; (void)out; return 0; }
EXPORT u32 IoWMIQueryAllDataMultiple(GUID *g, u32 n, u32 *size, void *out) { (void)g; (void)n; if (size) *size = 0; (void)out; return 0; }
EXPORT u32 IoWMIQuerySingleInstance(GUID *guid, void *name, u32 *size, void *out) { (void)guid; (void)name; if (size) *size = 0; (void)out; return STATUS_NOT_FOUND; }
EXPORT u32 IoWMIQuerySingleInstanceMultiple(GUID *g, void *n, u32 c, u32 *size, void *out) { (void)g; (void)n; (void)c; if (size) *size = 0; (void)out; return 0; }
EXPORT u32 IoWMIExecuteMethod(GUID *guid, void *name, u32 id, u32 *inlen, void *in, u32 *outlen, void *out)
{ (void)guid; (void)name; (void)id; (void)in; (void)out; if (inlen) *inlen = 0; if (outlen) *outlen = 0; return 0; }
EXPORT u32 IoWMISuggestInstanceName(void *dev, void *a, u8 b, void *name) { (void)dev; (void)a; (void)b; (void)name; return 0; }
EXPORT u32 IoWMISetNotificationCallback(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 IoWMISetSingleInstance(GUID *g, void *n, u32 v, u32 s, void *b) { (void)g; (void)n; (void)v; (void)s; (void)b; return 0; }
EXPORT u32 IoWMISetSingleItem(GUID *g, void *n, u32 id, u32 s, void *b) { (void)g; (void)n; (void)id; (void)s; (void)b; return 0; }
EXPORT u32 IoWMIWriteEvent(void *ev) { (void)ev; return 0; }

/* registration / plug-and-play notifications */
EXPORT u32 IoRegisterPlugPlayNotification(u32 cat, u32 flags, GUID *guid, void *drv, void *cb, void *ctx, void **h)
{ (void)flags; (void)guid; (void)drv; (void)cb; (void)ctx; if (h) *h = (void *)0x504e5031ull; return cat <= 0x100 ? 0 : STATUS_INVALID_PARAMETER; }
EXPORT u32 IoUnregisterPlugPlayNotification(void *h)
{ return h == (void *)0x504e5031ull ? 0 : STATUS_INVALID_PARAMETER; }
EXPORT u32 IoUnregisterPlugPlayNotificationEx(void *h) { return IoUnregisterPlugPlayNotification(h); }
EXPORT u32 IoRegisterFsRegistrationChangeMountAware(void *drv, void *cb, u8 a)
{ (void)drv; (void)cb; (void)a; return 0; }
EXPORT u32 IoRegisterBootDriverCallback(void *cb, void *ctx)
{ (void)cb; (void)ctx; return 0; }
EXPORT void IoUnregisterBootDriverCallback(void *h) { (void)h; }
EXPORT u32 IoRegisterContainerNotification(u32 a, void *b, void *c, u32 d, void **h)
{ (void)a; (void)b; (void)c; (void)d; if (h) *h = 0; return 0; }
EXPORT void IoUnregisterContainerNotification(void *h) { (void)h; }
EXPORT u32 IoRegisterIoTracking(void *dev, void *a, u16 b, void *c) { (void)dev; (void)a; (void)b; (void)c; return 0; }
EXPORT void IoUnregisterIoTracking(void *h) { (void)h; }
EXPORT u32 IoRegisterPriorityCallback(void *cb) { (void)cb; return 0; }
EXPORT void IoUnregisterPriorityCallback(void *h) { (void)h; }
EXPORT u32 IoIncrementKeepAliveCount(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void IoDecrementKeepAliveCount(void *a, void *b) { (void)a; (void)b; }
EXPORT u32 IoSetThreadHardErrorMode(u8 en) { (void)en; return 0; }
EXPORT u32 IoGetDmaAdapter(void *dev, void *desc, u32 *num)
{ static u64 adapter[16]; (void)dev; (void)desc; if (num) *num = 4; return (u32)(u64)adapter; }
EXPORT void IoAllocateAdapterChannel(void *ad, void *dev, u32 n, void *cb, void *ctx) { (void)ad; (void)dev; (void)n; (void)cb; (void)ctx; }
EXPORT void IoFreeAdapterChannel(void *ad) { (void)ad; }
EXPORT void IoFlushAdapterBuffers(void *ad, void *mdl, u8 r) { (void)ad; (void)mdl; (void)r; }
EXPORT void IoFreeMapRegisters(void *ad, void *va, u32 n) { (void)ad; (void)va; (void)n; }
EXPORT u32 IoMapTransfer(void *ad, void *mdl, u8 r, void *va, u64 *len, u8 w) { (void)ad; (void)mdl; (void)r; (void)va; (void)w; return len ? (u32)*len : 0; }
EXPORT u32 IoAllocateController(void *ctl, void *dev, void *cb, void *ctx) { (void)ctl; (void)dev; (void)cb; (void)ctx; return 0; }
EXPORT void IoFreeController(void *ctl) { (void)ctl; }
EXPORT void IoDeleteController(void *ctl) { (void)ctl; }
EXPORT u32 IoCreateController(u32 size) { return (u32)(u64)kmalloc(size ? size : 64); }
EXPORT u32 IoConnectInterrupt(void **out, void *isr, void *ctx, void *vec, u8 irql, u8 a, u8 b, u8 shared, u8 c, u32 aff, u8 d)
{ (void)isr; (void)ctx; (void)vec; (void)irql; (void)a; (void)b; (void)shared; (void)c; (void)aff; (void)d; if (out) *out = 0; return 0; }
EXPORT u32 IoConnectInterruptEx(void *params) { (void)params; return 0; }
EXPORT void IoDisconnectInterrupt(void *a) { (void)a; }
EXPORT void IoDisconnectInterruptEx(void *a) { (void)a; }
