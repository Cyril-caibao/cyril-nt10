/* compat_more_sys.c — additional NT10 Ex/Ps/Se/Ob/Alpc/Cm exports. */
#include "compat_abi.h"
#define EXPORT __declspec(dllexport)
#pragma code_seg("PAGE")
extern long RtlConvertSidToUnicodeString(UNICODE_STRING *, const SID *, u8);

/* ---------------- Ex ---------------- */
static volatile u32 g_ex_spin[16];
static volatile u32 g_ex_push[16];
static u64 g_ex_quota_paged, g_ex_quota_nonpaged, g_ex_exit_sync;
static u64 g_ex_callback[8];
static u8 g_ex_current_silo_marker;

#define SPIN_ACQ(l) do { volatile u32 *p = &g_ex_spin[((u64)(l) >> 4) & 15]; while (__atomic_exchange_n(p, 1, __ATOMIC_ACQUIRE)) {} } while (0)
#define SPIN_REL(l) do { volatile u32 *p = &g_ex_spin[((u64)(l) >> 4) & 15]; __atomic_store_n(p, 0, __ATOMIC_RELEASE); } while (0)
EXPORT u8 ExAcquireSpinLockExclusive(u32 *lock) { SPIN_ACQ(lock); return 0; }
EXPORT u8 ExAcquireSpinLockExclusiveAtDpcLevel(u32 *lock) { SPIN_ACQ(lock); return 0; }
EXPORT u8 ExAcquireSpinLockShared(u32 *lock) { SPIN_ACQ(lock); return 0; }
EXPORT u8 ExAcquireSpinLockSharedAtDpcLevel(u32 *lock) { SPIN_ACQ(lock); return 0; }
EXPORT void ExReleaseSpinLockExclusive(u32 *lock, u8 old) { (void)old; SPIN_REL(lock); }
EXPORT void ExReleaseSpinLockExclusiveFromDpcLevel(u32 *lock) { SPIN_REL(lock); }
EXPORT void ExReleaseSpinLockShared(u32 *lock, u8 old) { (void)old; SPIN_REL(lock); }
EXPORT void ExReleaseSpinLockSharedFromDpcLevel(u32 *lock) { SPIN_REL(lock); }
EXPORT u8 ExTryAcquireSpinLockExclusiveAtDpcLevel(u32 *lock) { volatile u32 *p = &g_ex_spin[((u64)lock >> 4) & 15]; return __atomic_exchange_n(p, 1, __ATOMIC_ACQUIRE) ? 0 : 1; }
EXPORT u8 ExTryAcquireSpinLockSharedAtDpcLevel(u32 *lock) { return ExTryAcquireSpinLockExclusiveAtDpcLevel(lock); }
EXPORT u8 ExTryConvertSharedSpinLockExclusive(u32 *lock) { (void)lock; return 1; }

EXPORT void ExAcquireCacheAwarePushLockExclusive(void *lock) { volatile u32 *p = &g_ex_push[((u64)lock >> 4) & 15]; while (__atomic_exchange_n(p, 1, __ATOMIC_ACQUIRE)) {} }
EXPORT void ExAcquireCacheAwarePushLockExclusiveEx(void *lock, u32 flags) { (void)flags; ExAcquireCacheAwarePushLockExclusive(lock); }
EXPORT void ExAcquireCacheAwarePushLockSharedEx(void *lock, u32 flags) { (void)flags; ExAcquireCacheAwarePushLockExclusive(lock); }
EXPORT void ExReleaseCacheAwarePushLockExclusive(void *lock) { __atomic_store_n(&g_ex_push[((u64)lock >> 4) & 15], 0, __ATOMIC_RELEASE); }
EXPORT void ExReleaseCacheAwarePushLockExclusiveEx(void *lock, u32 flags) { (void)flags; ExReleaseCacheAwarePushLockExclusive(lock); }
EXPORT void ExReleaseCacheAwarePushLockSharedEx(void *lock, u32 flags) { (void)flags; ExReleaseCacheAwarePushLockExclusive(lock); }
EXPORT void ExAcquireSharedStarveExclusive(void *res, u8 wait) { (void)wait; ExAcquireCacheAwarePushLockExclusive(res); }
EXPORT void ExAcquireSharedWaitForExclusive(void *res, u8 wait) { (void)wait; ExAcquireCacheAwarePushLockExclusive(res); }
EXPORT void ExReleaseFastResource(void *res) { (void)res; }
EXPORT void ExReleasePushLockEx(void *lock, u32 flags) { (void)flags; ExReleaseCacheAwarePushLockExclusive(lock); }
EXPORT u8 ExTryToConvertFastResourceSharedToExclusive(void *res) { (void)res; return 1; }
EXPORT void ExBlockOnAddressPushLock(void *a, void *b, u64 c, u32 d) { (void)a; (void)b; (void)c; (void)d; }
EXPORT void ExBlockPushLock(void *a, void *b) { (void)a; (void)b; }
EXPORT u8 ExTimedWaitForUnblockPushLock(void *a, void *b, u64 *t) { (void)a; (void)b; (void)t; return 1; }
EXPORT void ExUnblockOnAddressPushLockEx(void *a, void *b, u64 c) { (void)a; (void)b; (void)c; }
EXPORT void ExUnblockPushLockEx(void *a, void *b) { (void)a; (void)b; }
EXPORT u8 ExWaitForUnblockPushLock(void *a, void *b) { (void)a; (void)b; return 1; }
EXPORT void *ExAllocateAutoExpandPushLock(void) { return kmalloc(64); }
EXPORT void ExFreeAutoExpandPushLock(void *p) { if (p) kfree(p); }
EXPORT void ExCleanupAutoExpandPushLock(void *p) { if (p) memset(p, 0, 64); }
EXPORT u32 ExSizeOfAutoExpandPushLock(void) { return 64; }
EXPORT void *ExAllocateCacheAwarePushLock(void) { void *p = kmalloc(64); if (p) memset(p, 0, 64); return p; }
EXPORT void ExFreeCacheAwarePushLock(void *p) { if (p) kfree(p); }
EXPORT void *ExAllocateCacheAwareRundownProtection(u32 flags) { u64 *p = (u64 *)kmalloc(32); (void)flags; if (p) memset(p, 0, 32); return p; }
EXPORT void ExFreeCacheAwareRundownProtection(void *p) { if (p) kfree(p); }
EXPORT void ExCleanupRundownProtectionCacheAware(void *p) { if (p) memset(p, 0, 32); }

EXPORT u8 ExEnterCriticalRegionAndAcquireResourceExclusive(void *res) { ExAcquireCacheAwarePushLockExclusive(res); return 0; }
EXPORT u8 ExEnterCriticalRegionAndAcquireResourceShared(void *res) { ExAcquireCacheAwarePushLockExclusive(res); return 0; }
EXPORT u8 ExEnterCriticalRegionAndAcquireSharedWaitForExclusive(void *res) { ExAcquireCacheAwarePushLockExclusive(res); return 0; }
EXPORT u8 ExEnterPriorityRegionAndAcquireResourceExclusive(void *res) { ExAcquireCacheAwarePushLockExclusive(res); return 0; }
EXPORT u8 ExEnterPriorityRegionAndAcquireResourceShared(void *res) { ExAcquireCacheAwarePushLockExclusive(res); return 0; }
EXPORT void ExReleaseResourceAndLeaveCriticalRegion(void *res) { ExReleaseCacheAwarePushLockExclusive(res); }
EXPORT void ExReleaseResourceAndLeavePriorityRegion(void *res) { ExReleaseCacheAwarePushLockExclusive(res); }

EXPORT u8 ExGetPreviousMode(void) { return 0; }
EXPORT void ExSystemTimeToLocalTime(const i64 *sys, i64 *loc) { if (sys && loc) *loc = *sys; }
EXPORT void ExLocalTimeToSystemTime(const i64 *loc, i64 *sys) { if (sys && loc) *sys = *loc; }
EXPORT u8 ExIsManufacturingModeEnabled(void) { return 0; }
EXPORT u8 ExIsSoftBoot(void) { return 0; }
EXPORT void ExInitializeFastOwnerEntry(void *e) { if (e) memset(e, 0, 8); }
EXPORT void ExInitializeZone(void *zone, u32 block_size, void *base, u32 size)
{ u8 *z = (u8 *)zone; if (!z) return; memset(z, 0, 0x30); *(u32 *)(z + 0x10) = block_size; *(u64 *)(z + 0x18) = (u64)base; *(u32 *)(z + 0x20) = size; }
EXPORT void *ExExtendZone(void *zone, u32 size)
{
    u8 *z = (u8 *)zone; u64 base, end, used; u32 bs; (void)size;
    if (!z) return 0;
    base = *(u64 *)(z + 0x18); end = *(u64 *)(z + 0x20); used = *(u64 *)(z + 0x28); bs = *(u32 *)(z + 0x10);
    if (bs < 8) bs = 8;
    if (used + bs <= end - base) { void *p = (void *)(base + used); *(u64 *)(z + 0x28) = used + bs; return p; }
    return 0;
}
EXPORT void *ExInterlockedExtendZone(void *zone, u32 size, u32 *lock) { (void)lock; return ExExtendZone(zone, size); }
EXPORT void ExNotifyCallback(void *cb, void *a1, void *a2)
{ u32 i; (void)a1; (void)a2; for (i = 0; i < 8; i++) if (!g_ex_callback[i]) { g_ex_callback[i] = (u64)cb; break; } }
EXPORT u32 ExRegisterExtension(void **ext, u32 a, u32 b) { (void)ext; (void)a; (void)b; return STATUS_NOT_SUPPORTED; }
EXPORT void ExUnregisterExtension(void *ext) { (void)ext; }
EXPORT void ExQueueWorkItem(void *wi, u32 queue)
{ void (**p)(void *) = (void (**)(void *))wi; (void)queue; if (p && *p) (*p)(wi); }
EXPORT u8 ExTryQueueWorkItem(void *wi, u32 queue) { ExQueueWorkItem(wi, queue); return 1; }
EXPORT u32 ExEnumHandleTable(void *table, void *cb, void *ctx, void **h) { (void)table; (void)cb; (void)ctx; if (h) *h = 0; return 0; }
EXPORT u32 ExFetchLicenseData(void *buf, u32 *len) { (void)buf; if (len) *len = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u32 ExUpdateLicenseData(void *buf, u32 len) { (void)buf; (void)len; return STATUS_NOT_SUPPORTED; }
EXPORT u32 ExGetLicenseTamperState(void) { return 0; }
EXPORT u32 ExSetLicenseTamperState(u32 s) { (void)s; return 0; }
EXPORT u32 ExQueryFastCacheDevLicense(void) { return 0; }
EXPORT void ExNotifyBootDeviceRemoval(void) { }
EXPORT u32 ExRegisterBootDevice(void *a) { (void)a; return 0; }
EXPORT void ExShareAddressSpaceWithDevice(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT u32 ExSvmBeginDeviceReset(void *a, u64 b, u64 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 ExSvmFinalizeDeviceReset(void *a) { (void)a; return 0; }
EXPORT u32 ExRaiseHardError(u32 status, u32 nparam, u32 mask, u64 *params, u32 response, u32 *out)
{ (void)status; (void)nparam; (void)mask; (void)params; (void)response; if (out) *out = 0; return STATUS_NOT_SUPPORTED; }
EXPORT void ExRaiseException(void *rec) { (void)rec; }
EXPORT void ExRaiseStatus(long status) { (void)status; }
EXPORT void ExRaiseAccessViolation(void) { }
EXPORT void ExRaiseDatatypeMisalignment(void) { }
EXPORT u32 ExSystemExceptionFilter(void) { return 0; }

/* ---------------- Ps ---------------- */
static volatile u64 g_ps_quota_charge;
static void *g_ps_current_silo;
static void *g_ps_impersonation_token;
EXPORT u32 PsAcquireProcessExitSynchronization(void *proc) { (void)proc; __atomic_add_fetch(&g_ex_exit_sync, 1, __ATOMIC_ACQ_REL); return 0; }
EXPORT void PsReleaseProcessExitSynchronization(void *proc) { (void)proc; __atomic_sub_fetch(&g_ex_exit_sync, 1, __ATOMIC_ACQ_REL); }
EXPORT u32 PsAcquireSiloHardReference(void *silo) { (void)silo; return 0; }
EXPORT void PsReleaseSiloHardReference(void *silo) { (void)silo; }
EXPORT u32 PsAllocSiloContextSlot(u32 flags) { return flags & 0xffff; }
EXPORT void PsFreeSiloContextSlot(u32 slot) { (void)slot; }
EXPORT u32 PsCreateSiloContext(void *silo, u32 size, u32 flags, void **out)
{ (void)silo; (void)flags; if (!out) return STATUS_INVALID_PARAMETER; *out = kmalloc(size ? size : 8); return *out ? 0 : STATUS_INSUFFICIENT_RESOURCES; }
EXPORT u32 PsMakeSiloContextPermanent(void *silo, void *ctx) { (void)silo; (void)ctx; return 0; }
EXPORT void *PsGetSiloContext(void *silo, u32 slot) { (void)silo; (void)slot; return 0; }
EXPORT u32 PsGetPermanentSiloContext(void *silo, u32 slot, void **out) { (void)silo; (void)slot; if (out) *out = 0; return STATUS_NOT_FOUND; }
EXPORT u32 PsInsertSiloContext(void *silo, u32 slot, void *ctx) { (void)silo; (void)slot; (void)ctx; return 0; }
EXPORT u32 PsInsertPermanentSiloContext(void *silo, u32 slot, void *ctx) { return PsInsertSiloContext(silo, slot, ctx); }
EXPORT u32 PsReplaceSiloContext(void *silo, u32 slot, void *ctx, void **old) { (void)silo; (void)slot; (void)ctx; if (old) *old = 0; return 0; }
EXPORT u32 PsRemoveSiloContext(void *silo, u32 slot, void **old) { (void)silo; (void)slot; if (old) *old = 0; return 0; }
EXPORT u32 PsReferenceSiloContext(void *ctx) { (void)ctx; return 0; }
EXPORT void PsDereferenceSiloContext(void *ctx) { (void)ctx; }
EXPORT void *PsAttachSiloToCurrentThread(void *silo) { void *old = g_ps_current_silo; g_ps_current_silo = silo; return old; }
EXPORT void PsDetachSiloFromCurrentThread(void *old) { g_ps_current_silo = old; }
EXPORT u8 PsIsCurrentThreadInServerSilo(void) { return 0; }
EXPORT u8 PsIsHostSilo(void *silo) { return g_ps_current_silo == 0 || silo == 0; }
EXPORT u32 PsGetSiloIdentifier(void *silo) { return (u32)(u64)silo; }
EXPORT u32 PsGetSiloContainerId(void *silo) { (void)silo; return 0; }
EXPORT u32 PsGetServerSiloServiceSessionId(void *silo) { (void)silo; return 0; }
EXPORT u32 PsGetSiloMonitorContextSlot(void *mon) { (void)mon; return 0; }
EXPORT void *PsGetProcessSilo(void *proc) { (void)proc; return 0; }
EXPORT void *PsGetProcessServerSilo(void *proc) { (void)proc; return 0; }
EXPORT void *PsGetJobSilo(void *job) { (void)job; return 0; }
EXPORT void *PsGetJobServerSilo(void *job) { (void)job; return 0; }
EXPORT void *PsGetEffectiveServerSilo(void *a) { (void)a; return 0; }
EXPORT void *PsGetParentSilo(void *a) { (void)a; return 0; }
EXPORT u32 PsGetJobSessionId(void *job) { (void)job; return 0; }
EXPORT u32 PsGetThreadSessionId(void *th) { (void)th; return 0; }
EXPORT u32 PsGetThreadServerSilo(void *th) { (void)th; return 0; }
EXPORT u8 PsIsProcessInAppSilo(void *proc) { (void)proc; return 0; }
EXPORT u32 PsGetEffectiveContainerId(void) { return 0; }
EXPORT u32 PsGetWin32KFilterSet(void *th) { (void)th; return 0; }
EXPORT u8 PsIsWin32KFilterEnabled(void) { return 0; }
EXPORT u8 PsIsWin32KFilterEnabledForProcess(void *p) { (void)p; return 0; }
EXPORT u8 PsIsWin32KFilterAuditEnabled(void) { return 0; }
EXPORT u8 PsIsWin32KFilterAuditEnabledForProcess(void *p) { (void)p; return 0; }
EXPORT u32 PsUILanguageComitted(void) { return 0; }
EXPORT u32 PsUpdateComponentPower(u32 a, u32 b) { (void)a; (void)b; return 0; }
EXPORT void PsUpdateDiskCounters(void *a, u64 b, u64 c, u64 d, u64 e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
EXPORT u32 PsWow64GetProcessMachine(void *proc, u16 *machine) { (void)proc; if (machine) *machine = 0x8664; return 0; }
EXPORT u8 PsWow64IsMachineSupported(u16 m) { return m == 0x8664 ? 1 : 0; }
EXPORT void PsWrapApcWow64Thread(void **a, void **b) { (void)a; (void)b; }

EXPORT u32 PsAssignImpersonationToken(void *th, void *token) { (void)th; g_ps_impersonation_token = token; return 0; }
EXPORT u32 PsImpersonateClient(void *th, void *token, u8 copy, u8 effective) { (void)th; (void)copy; (void)effective; g_ps_impersonation_token = token; return 0; }
EXPORT u32 PsDisableImpersonation(void *th, u8 *was) { (void)th; if (was) *was = g_ps_impersonation_token ? 1 : 0; return 0; }
EXPORT u32 PsRestoreImpersonation(void *th, u8 was) { (void)th; (void)was; return 0; }
EXPORT void PsRevertToSelf(void) { g_ps_impersonation_token = 0; }
EXPORT void PsRevertThreadToSelf(void *th) { (void)th; g_ps_impersonation_token = 0; }
EXPORT u32 PsDereferenceImpersonationToken(void *token) { (void)token; return 0; }
EXPORT u32 PsDereferencePrimaryToken(void *token) { (void)token; return 0; }
EXPORT u32 PsReferenceImpersonationToken(void *th, void **token, u8 *copy, u8 *effective, u32 *level)
{ (void)th; if (token) *token = g_ps_impersonation_token; if (copy) *copy = 0; if (effective) *effective = 0; if (level) *level = 0; return 0; }
EXPORT u32 PsReferencePrimaryToken(void *proc, void **token) { (void)proc; if (token) *token = g_ps_impersonation_token; return 0; }
EXPORT u32 PsReferenceProcessFilePointer(void *proc, void **file) { (void)proc; if (file) *file = 0; return 0; }
EXPORT void PsReferenceKernelStack(void) { }
EXPORT void PsDereferenceKernelStack(void) { }
EXPORT u32 PsQueryProcessAttributesByToken(void *proc, u32 *out) { (void)proc; if (out) *out = 0; return 0; }
EXPORT u32 PsAssignProcessToJobObject(void *job, void *proc) { (void)job; (void)proc; return 0; }
EXPORT u32 PsChargePoolQuota(void *proc, u32 type, u64 amount)
{ (void)proc; if (type == 0) g_ex_quota_paged += amount; else g_ex_quota_nonpaged += amount; return 0; }
EXPORT u32 PsChargeProcessNonPagedPoolQuota(void *proc, u64 amount) { return PsChargePoolQuota(proc, 1, amount); }
EXPORT u32 PsChargeProcessPagedPoolQuota(void *proc, u64 amount) { return PsChargePoolQuota(proc, 0, amount); }
EXPORT u32 PsChargeProcessPoolQuota(void *proc, u32 type, u64 amount) { return PsChargePoolQuota(proc, type, amount); }
EXPORT void PsReturnPoolQuota(void *proc, u32 type, u64 amount)
{ (void)proc; if (type == 0) g_ex_quota_paged = g_ex_quota_paged > amount ? g_ex_quota_paged - amount : 0; else g_ex_quota_nonpaged = g_ex_quota_nonpaged > amount ? g_ex_quota_nonpaged - amount : 0; }
EXPORT void PsReturnProcessNonPagedPoolQuota(void *proc, u64 amount) { PsReturnPoolQuota(proc, 1, amount); }
EXPORT void PsReturnProcessPagedPoolQuota(void *proc, u64 amount) { PsReturnPoolQuota(proc, 0, amount); }
EXPORT void PsChargeProcessWakeCounter(void *proc, u64 c) { (void)proc; (void)c; }
EXPORT void PsReleaseProcessWakeCounter(void *proc, u64 c) { (void)proc; (void)c; }
EXPORT u32 PsEnterPriorityRegion(void) { return 0; }
EXPORT void PsLeavePriorityRegion(void) { }
EXPORT u32 PsRegisterSiloMonitor(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void PsUnregisterSiloMonitor(void *a) { (void)a; }
EXPORT void PsStartSiloMonitor(void *m) { (void)m; }
EXPORT void PsTerminateServerSilo(void *s, u32 st) { (void)s; (void)st; }
EXPORT u32 PsRegisterPicoProvider(void *a, void *b) { (void)a; (void)b; return STATUS_NOT_SUPPORTED; }
EXPORT u32 PsRegisterAltSystemCallHandler(void *a) { (void)a; return STATUS_NOT_SUPPORTED; }
EXPORT void PsSetLegoNotifyRoutine(void *r) { (void)r; }
EXPORT void PsEstablishWin32Callouts(void *p) { (void)p; }
EXPORT void *PsGetJobLock(void *job) { (void)job; return 0; }
EXPORT u32 PsGetJobProperty(void *job, u32 cls, void *out, u32 len)
{ (void)job; (void)cls; if (out && len) memset(out, 0, len); return 0; }
EXPORT u32 PsSetJobProperty(void *job, u32 cls, void *in, u32 len) { (void)job; (void)cls; (void)in; (void)len; return 0; }
EXPORT u32 PsGetJobUIRestrictionsClass(void *job) { (void)job; return 0; }
EXPORT void *PsGetCurrentThreadWin32ThreadAndEnterCriticalRegion(void *th) { (void)th; return 0; }
EXPORT u32 PsGetProcessDxgProcess(void *proc) { (void)proc; return 0; }
EXPORT u32 PsGetProcessSecurityPort(void *proc) { (void)proc; return 0; }

/* ---------------- Se ---------------- */
static u8 g_se_sd_buffer[256];
static u64 g_se_signing_policy;
EXPORT u8 SeAccessCheck(const void *sd, void *token, void *generic, u32 access, u32 want, void *privs, void *mode, u32 *granted, u8 *status)
{ (void)sd; (void)token; (void)generic; (void)privs; (void)mode; if (granted) *granted = want & (access ? access : want); if (status) *status = 1; return 1; }
EXPORT u8 SeAccessCheckEx(const void *sd, void *token, u32 a, u32 b, u32 c, void *d, u8 e, u32 *f, u8 *g)
{ return SeAccessCheck(sd, token, 0, a, b, d, 0, f, g); }
EXPORT u8 SeAccessCheckFromState(const void *sd, void *a, void *b, u32 c, u32 d, void *e, void *f, u32 *g, u8 *h)
{ (void)a; (void)b; (void)e; (void)f; if (g) *g = d & (c ? c : d); if (h) *h = 1; return 1; }
EXPORT u8 SeAccessCheckFromStateEx(const void *sd, void *a, void *b, u32 c, u32 d, void *e, void *f, u32 *g, u8 *h)
{ return SeAccessCheckFromState(sd, a, b, c, d, e, f, g, h); }
EXPORT u8 SeAccessCheckWithHint(const void *sd, void *token, void *a, u32 b, u32 c, void *d, void *e, u32 *f, u8 *g)
{ return SeAccessCheck(sd, token, a, b, c, d, e, f, g); }
EXPORT void SeAdjustAccessStateForAccessConstraints(void *a, void *b) { (void)a; (void)b; }
EXPORT void SeAdjustAccessStateForTrustLabel(void *a, void *b) { (void)a; (void)b; }
EXPORT u32 SeAdjustObjectSecurity(void *a, void *b) { (void)a; (void)b; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 SeAppendPrivileges(void *privs, void *set)
{
    u8 *p = (u8 *)privs; u32 *cur = (u32 *)p, i; LUID_AND_ATTRIBUTES *la = (LUID_AND_ATTRIBUTES *)(p + 8); LUID_AND_ATTRIBUTES *src = (LUID_AND_ATTRIBUTES *)set; u32 n;
    if (!p || !src) return STATUS_INVALID_PARAMETER;
    n = src[0].LowPart.LowPart; /* first entry count convention */
    for (i = 0; i < n && i < 8; i++) la[i] = src[i + 1];
    *cur = n; return 0;
}
EXPORT u32 SeFreePrivileges(void *privs) { if (privs) kfree(privs); return 0; }
EXPORT u32 SeAssignSecurityEx(void *a, void *b, void **out, void *c, void *d, u32 e, void *f, void *g)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; if (out) *out = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u8 SeAuditFipsCryptoSelftests(void) { return 1; }
EXPORT u32 SeAuditHardLinkCreation(void *a) { (void)a; return 0; }
EXPORT u32 SeAuditHardLinkCreationWithTransaction(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void SeAuditTransactionStateChange(void *a) { (void)a; }
EXPORT u8 SeAuditingAnyFileEventsWithContextEx(void *a) { (void)a; return 0; }
EXPORT u8 SeAuditingFileEventsWithContextEx(void *a) { (void)a; return 0; }
EXPORT u8 SeAuditingHardLinkEvents(void *a) { (void)a; return 0; }
EXPORT u8 SeAuditingHardLinkEventsWithContext(void *a) { (void)a; return 0; }
EXPORT u8 SeAuditingWithTokenForSubcategory(void *t, u32 s) { (void)t; (void)s; return 0; }
EXPORT u32 SeCaptureSecurityDescriptor(void *in, u8 mode, void **out, u32 *len, u8 a)
{
    u32 n = len ? *len : 0; (void)a;
    if (n == 0) n = 20; if (n > 256) n = 256;
    if (out) *out = kmalloc(n); if (out && *out) { memset(*out, 0, n); if (in) memcpy(*out, in, n < 20 ? n : 20); }
    (void)mode; return 0;
}
EXPORT u32 SeCheckForCriticalAceRemoval(void *sd) { (void)sd; return 0; }
EXPORT void SeCloseObjectAuditAlarm(void *a, void *b, u8 c) { (void)a; (void)b; (void)c; }
EXPORT void SeCloseObjectAuditAlarmForNonObObject(void *a, void *b, u8 c) { (void)a; (void)b; (void)c; }
EXPORT u32 SeCompareSigningLevels(u32 a, u32 b) { return (a > b) - (a < b); }
EXPORT u32 SeComputeAutoInheritByObjectType(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 SeConvertSecurityDescriptorToStringSecurityDescriptor(void *sd, u32 fmt, u32 info, char **out, u32 *len)
{ (void)sd; (void)fmt; (void)info; if (out) *out = 0; if (len) *len = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 SeConvertSidToStringSid(void *sid, void **out)
{
    UNICODE_STRING us;
    if (!out) return STATUS_INVALID_PARAMETER;
    us.Buffer = (WCHAR *)kmalloc(256); us.Length = 0; us.MaximumLength = 256;
    if (!us.Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    RtlConvertSidToUnicodeString(&us, (const SID *)sid, 0);
    *out = us.Buffer; return 0;
}
EXPORT u32 SeConvertStringSecurityDescriptorToSecurityDescriptor(void *s, u32 v, void **out, u32 *len)
{ (void)s; (void)v; if (out) *out = 0; if (len) *len = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 SeConvertStringSidToSid(void *s, void **out) { (void)s; if (out) *out = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 SeCreateClientSecurity(void *th, void *info, u8 imp, void *sec)
{ (void)th; (void)info; (void)imp; if (sec) memset(sec, 0, 32); return 0; }
EXPORT u32 SeCreateClientSecurityEx(void *th, void *info, u8 imp, void *sec) { return SeCreateClientSecurity(th, info, imp, sec); }
EXPORT u32 SeCreateClientSecurityFromSubjectContext(void *ctx, void *info, u8 imp, void *sec) { (void)ctx; return SeCreateClientSecurity(0, info, imp, sec); }
EXPORT u32 SeCreateClientSecurityFromSubjectContextEx(void *ctx, void *info, u8 imp, void *sec) { return SeCreateClientSecurityFromSubjectContext(ctx, info, imp, sec); }
EXPORT void SeDeleteObjectAuditAlarm(void *a, void *b) { (void)a; (void)b; }
EXPORT void SeDeleteObjectAuditAlarmWithTransaction(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT void SeEtwWriteKMCveEvent(GUID *g, u32 a, void *b) { (void)g; (void)a; (void)b; }
EXPORT u8 SeExamineSacl(void *sd, void *token, u32 a, void *b, u32 *c) { (void)sd; (void)token; (void)a; (void)b; if (c) *c = 0; return 1; }
EXPORT u32 SeGetCachedSigningLevel(void *f, u32 *lvl, u32 *flags, void *a, u32 *b) { (void)f; (void)a; if (lvl) *lvl = 0; if (flags) *flags = 0; if (b) *b = 0; return 0; }
EXPORT u32 SeGetLogonSessionToken(void *sid, u32 a, void **tok) { (void)sid; (void)a; if (tok) *tok = 0; return STATUS_NOT_FOUND; }
EXPORT u32 SeImpersonateClient(void *ctx) { (void)ctx; return 0; }
EXPORT u32 SeImpersonateClientEx(void *ctx, void *a) { (void)ctx; (void)a; return 0; }
EXPORT u8 SeIsParentOfChildAppContainer(void *p, void *c) { (void)p; (void)c; return 0; }
EXPORT u32 SeLocateProcessImageName(void *proc, UNICODE_STRING **name)
{ (void)proc; if (name) *name = 0; return STATUS_NOT_FOUND; }
EXPORT u32 SeMarkLogonSessionForTerminationNotification(void *sid) { (void)sid; return 0; }
EXPORT u32 SeMarkLogonSessionForTerminationNotificationEx(void *sid, u8 a) { (void)sid; (void)a; return 0; }
EXPORT void SeOpenObjectAuditAlarm(void *a, void *b, void *c, void *d, u8 e, u8 f, u8 g, void *h, void *i)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; }
EXPORT void SeOpenObjectAuditAlarmForNonObObject(void *a, void *b, void *c, void *d, u8 e, u8 f, u8 g, void *h, void *i)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; }
EXPORT void SeOpenObjectAuditAlarmWithTransaction(void *a, void *b, void *c, void *d, u8 e, u8 f, u8 g, void *h, void *i, void *j)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; }
EXPORT void SeOpenObjectForDeleteAuditAlarm(void *a, void *b, void *c, void *d, u8 e, u8 f, u8 g, void *h, void *i)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; }
EXPORT void SeOpenObjectForDeleteAuditAlarmWithTransaction(void *a, void *b, void *c, void *d, u8 e, u8 f, u8 g, void *h, void *i, void *j)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; }
EXPORT void SePrivilegeObjectAuditAlarm(void *a, void *b, void *c, u32 d, u8 e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
EXPORT u32 SeQuerySecureBootPlatformManifest(void *a, u32 *b, void *c) { (void)a; (void)c; if (b) *b = 0; return STATUS_NOT_FOUND; }
EXPORT u32 SeQuerySecureBootPolicyValue(void *name, void *val, u32 len)
{ (void)name; if (val && len) memset(val, 0, len); return STATUS_NOT_FOUND; }
EXPORT u32 SeQuerySecurityAttributesTokenAccessInformation(void *a, void *b, u32 c, void *d, u32 *e)
{ (void)a; (void)b; (void)c; (void)d; if (e) *e = 0; return 0; }
EXPORT u32 SeRegisterImageVerificationCallback(u32 a, u32 b, void *cb, void *ctx, void **h)
{ (void)a; (void)b; (void)cb; (void)ctx; if (h) *h = 0; return 0; }
EXPORT void SeUnregisterImageVerificationCallback(void *h) { (void)h; }
EXPORT u32 SeReleaseSecurityDescriptor(void *sd, u8 mode, u8 a) { (void)mode; (void)a; if (sd && sd != (void *)g_se_sd_buffer) kfree(sd); return 0; }
EXPORT void SeReportSecurityEvent(u32 a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT void SeReportSecurityEventWithSubCategory(u32 a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT u8 SeSecurityAttributePresent(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 SeSetAuditParameter(void *a, u32 b, u32 c, void *d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 SeSetSecurityAttributesToken(void *t, void *a, u32 b) { (void)t; (void)a; (void)b; return 0; }
EXPORT u32 SeSetSecurityAttributesTokenEx(void *t, void *a, u32 b, void *c) { (void)t; (void)a; (void)b; (void)c; return 0; }
EXPORT u32 SeSetSessionIdTokenWithLinked(void *t, u32 s) { (void)t; (void)s; return 0; }
EXPORT u8 SeShouldCheckForAccessRightsFromParent(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u8 SeSrpAccessCheck(void *a, u32 b, u32 c, void *d, u32 *e, u8 *f) { (void)a; (void)b; (void)c; (void)d; if (e) *e = 0; if (f) *f = 1; return 1; }
EXPORT u32 SeTokenFromAccessInformation(void *a, void *b, void *c)
{ (void)a; (void)b; if (c) memset(c, 0, 32); return 0; }

/* ---------------- Ob / Alpc / Cm ---------------- */
static u64 g_ob_type_seq = 0x4f425431ull;
EXPORT u32 ObCreateObjectType(UNICODE_STRING *name, void *attr, void *ctx, void **out)
{ (void)name; (void)attr; (void)ctx; if (!out) return STATUS_INVALID_PARAMETER; *out = (void *)(g_ob_type_seq++); return 0; }
EXPORT u32 ObCreateObjectTypeEx(UNICODE_STRING *name, void *attr, u32 flags, void *ctx, void **out)
{ (void)flags; return ObCreateObjectType(name, attr, ctx, out); }
EXPORT u32 ObInsertObject(void *obj, void *ref, u32 access, u32 flags, void **out)
{ (void)ref; (void)access; (void)flags; if (out) *out = obj; return 0; }
EXPORT u32 ObDuplicateObject(void *src, void *src_handle, void *tgt, void *tgt_handle, u32 access, u32 attrs, u32 opts, void *out)
{ (void)src; (void)src_handle; (void)tgt; (void)attrs; (void)opts; (void)out; return 0; }
EXPORT u8 ObIsDosDeviceLocallyMapped(u32 a) { (void)a; return 0; }
EXPORT u32 ObLogSecurityDescriptor(void *sd, void **out, u32 a) { (void)sd; (void)a; if (out) *out = 0; return 0; }
EXPORT u32 ObOpenObjectByPointerWithTag(void *obj, u32 attrs, void *ctx, u32 access, void *type, u8 mode, void **out, u32 tag)
{ (void)attrs; (void)ctx; (void)access; (void)type; (void)mode; (void)tag; if (out) *out = obj; return 0; }
EXPORT u32 ObQueryObjectAuditingByHandle(void *h, u32 *flags) { (void)h; if (flags) *flags = 0; return 0; }
EXPORT u32 ObReferenceObjectByName(UNICODE_STRING *name, u32 attrs, void *pa, u32 access, void *type, u8 mode, void *ctx, void **out)
{ (void)name; (void)attrs; (void)pa; (void)access; (void)type; (void)mode; (void)ctx; if (out) *out = 0; return STATUS_NOT_FOUND; }
EXPORT u32 ObSetSecurityDescriptorInfo(void *a, void *b, void *c, void **d, u32 e, void *f) { (void)a; (void)b; (void)c; (void)e; (void)f; if (d) *d = 0; return 0; }
EXPORT u32 ObSetSecurityObjectByPointer(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 AlpcCreateSecurityContext(u32 a, u32 b, void *c, void *d) { (void)a; (void)b; (void)c; if (d) memset(d, 0, 32); return 0; }
EXPORT u32 AlpcGetHeaderSize(u16 type, u16 flags) { (void)flags; return (type < 16 ? 0x20u + type * 8u : 0x80u); }
EXPORT void *AlpcGetMessageAttribute(void *msg, u32 type) { (void)msg; (void)type; return 0; }
EXPORT long AlpcInitializeMessageAttribute(u32 type, void *attr, u32 size, u32 *req)
{ (void)type; (void)attr; if (req) *req = size; return 0; }
EXPORT u32 CmSetCallbackObjectContext(void *a, u32 b, void *c) { (void)a; (void)b; (void)c; return 0; }
