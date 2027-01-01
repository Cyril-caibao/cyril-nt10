/* compat_fsrtl.c — NT10 file-system runtime (FsRtl*) and cache manager (Cc*) exports. */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)
extern u32 RtlCompareUnicodeString(const UNICODE_STRING *, const UNICODE_STRING *, u8);

#pragma code_seg("PAGE")

/* ---------------- FsRtl name helpers ---------------- */
EXPORT u8 FsRtlAreNamesEqual(const UNICODE_STRING *a, const UNICODE_STRING *b, u8 ci, const void *upcase)
{
    (void)upcase;
    if (!a || !b) return 0;
    return RtlCompareUnicodeString(a, b, ci) == 0;
}
EXPORT u8 FsRtlDoesNameContainWildCards(const UNICODE_STRING *name)
{
    u32 i;
    if (!name) return 0;
    for (i = 0; i < name->Length / 2; i++)
        if (name->Buffer[i] == '*' || name->Buffer[i] == '?' || name->Buffer[i] == '<' ||
            name->Buffer[i] == '>' || name->Buffer[i] == '"') return 1;
    return 0;
}
static u8 fs_name_match(const WCHAR *e, u32 ne, const WCHAR *n, u32 nn, u8 ci)
{
    u32 ei = 0, ni = 0, star_e = 0xffffffffu, star_n = 0;
    while (ni < nn) {
        if (ei < ne && (e[ei] == '?' || (ci ? t_unicode_lower(e[ei]) == t_unicode_lower(n[ni]) : e[ei] == n[ni]))) {
            ei++; ni++;
        } else if (ei < ne && e[ei] == '*') {
            star_e = ei++; star_n = ni;
        } else if (star_e != 0xffffffffu) {
            ei = star_e + 1; ni = ++star_n;
        } else return 0;
    }
    while (ei < ne && e[ei] == '*') ei++;
    return ei == ne;
}
EXPORT u8 FsRtlIsNameInExpression(const UNICODE_STRING *expr, const UNICODE_STRING *name, u8 ci, const void *upcase)
{
    (void)upcase;
    if (!expr || !name) return 0;
    return fs_name_match(expr->Buffer, expr->Length / 2, name->Buffer, name->Length / 2, ci);
}
EXPORT u8 FsRtlIsDbcsInExpression(const UNICODE_STRING *expr, const UNICODE_STRING *name)
{
    return FsRtlIsNameInExpression(expr, name, 1, 0);
}
EXPORT u8 FsRtlIsNameInUnUpcasedExpression(const UNICODE_STRING *expr, const UNICODE_STRING *name, u8 ci, const void *upcase)
{
    return FsRtlIsNameInExpression(expr, name, ci, upcase);
}
EXPORT u32 FsRtlDissectName(const UNICODE_STRING *name, UNICODE_STRING *first, UNICODE_STRING *rest)
{
    u32 i = 0, n;
    if (!name || !first || !rest) return STATUS_INVALID_PARAMETER;
    n = name->Length / 2;
    while (i < n && name->Buffer[i] == '\\') i++;
    u32 start = i;
    while (i < n && name->Buffer[i] != '\\') i++;
    first->Buffer = name->Buffer + start;
    first->Length = (USHORT)((i - start) * 2);
    first->MaximumLength = first->Length;
    first->_pad = 0;
    while (i < n && name->Buffer[i] == '\\') i++;
    rest->Buffer = name->Buffer + i;
    rest->Length = (USHORT)((n - i) * 2);
    rest->MaximumLength = rest->Length;
    rest->_pad = 0;
    return 0;
}
EXPORT u32 FsRtlRemoveDotsFromPath(WCHAR *path, u32 length, u32 *out_len)
{
    u32 i = 0, o = 0;
    if (!path) return STATUS_INVALID_PARAMETER;
    while (i < length) {
        if (path[i] == '.' && (i + 1 == length || path[i + 1] == '\\')) { i += (i + 1 < length) ? 2 : 1; continue; }
        if (path[i] == '\\' && i + 2 < length && path[i + 1] == '.' && path[i + 2] == '\\') { i += 3; continue; }
        path[o++] = path[i++];
    }
    if (out_len) *out_len = o;
    return 0;
}

EXPORT u32 FsRtlGetFileSize(void *file, i64 *size)
{
    (void)file;
    if (size) *size = 0;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT u8 FsRtlGetIoAtEof(void *file, void *irp) { (void)file; (void)irp; return 0; }
EXPORT u8 FsRtlIs32BitProcess(void *proc) { (void)proc; return 0; }
EXPORT u8 FsRtlIsMobileOS(void) { return 0; }
EXPORT u8 FsRtlIsTotalDeviceFailure(u32 status) { (void)status; return 0; }
EXPORT u32 FsRtlNormalizeNtstatus(u32 status, u32 exception) { (void)exception; return status; }
EXPORT u32 FsRtlQueryCachedVdl(void *file, i64 *vdl)
{
    (void)file;
    if (vdl) *vdl = 0x7fffffffffffffffLL;
    return 0;
}
EXPORT u32 FsRtlQueryMaximumVirtualDiskNestingLevel(void) { return 0; }
EXPORT u8 FsRtlValidateReparsePointBuffer(u32 length, void *buf)
{
    if (!buf || length < 8) return 0;
    /* Reparse tag is 4 bytes; data length must fit in buffer. */
    u16 dlen = *(u16 *)((u8 *)buf + 4);
    return (length >= (u32)dlen + 8) ? 1 : 0;
}
EXPORT u8 FsRtlIsPagingFile(void *file) { (void)file; return 0; }
EXPORT u8 FsRtlIsSystemPagingFile(void *file) { (void)file; return 0; }
EXPORT u8 FsRtlIsDaxVolume(void *file) { (void)file; return 0; }
EXPORT u8 FsRtlIsExtentDangling(void *extent) { (void)extent; return 0; }
EXPORT u8 FsRtlIsNtstatusExpected(u32 status) { return status != 0; }
EXPORT u32 FsRtlGetSectorSizeInformation(void *file, void *out)
{
    (void)file;
    if (out) memset(out, 0, 32);
    return 0;
}
EXPORT u32 FsRtlGetSupportedFeatures(void *file, u32 *features)
{
    (void)file;
    if (features) *features = 0;
    return 0;
}
EXPORT u32 FsRtlGetVirtualDiskNestingLevel(void *file, u32 *level, u32 *max_level)
{
    (void)file;
    if (level) *level = 0;
    if (max_level) *max_level = 0;
    return 0;
}
EXPORT u8 FsRtlAreThereCurrentOrInProgressFileLocks(void *file) { (void)file; return 0; }
EXPORT u8 FsRtlAreThereWaitingFileLocks(void *file) { (void)file; return 0; }

/* ---------------- file locks ---------------- */
typedef struct { u32 allocated; u32 count; u64 file; u64 links[4]; } fsrtl_file_lock_t;
EXPORT void FsRtlInitializeFileLock(fsrtl_file_lock_t *l, u64 a1, u64 a2)
{
    (void)a1; (void)a2;
    if (l) { memset(l, 0, sizeof(*l)); l->file = (u64)l; }
}
EXPORT void FsRtlUninitializeFileLock(fsrtl_file_lock_t *l) { (void)l; }
EXPORT fsrtl_file_lock_t *FsRtlAllocateFileLock(u64 a1, u64 a2)
{
    (void)a1; (void)a2;
    fsrtl_file_lock_t *l = (fsrtl_file_lock_t *)kmalloc(sizeof(fsrtl_file_lock_t));
    if (l) { memset(l, 0, sizeof(*l)); l->allocated = 1; }
    return l;
}
EXPORT void FsRtlFreeFileLock(fsrtl_file_lock_t *l) { if (l) kfree(l); }
EXPORT fsrtl_file_lock_t *FsRtlGetNextFileLock(fsrtl_file_lock_t *l, u8 restart)
{
    (void)restart;
    return 0;
}
EXPORT u8 FsRtlFastCheckLockForRead(fsrtl_file_lock_t *l, i64 offset, u64 len, u32 pid, u64 file, void *context)
{
    (void)l; (void)offset; (void)len; (void)pid; (void)file; (void)context;
    return 1;
}
EXPORT u8 FsRtlFastCheckLockForWrite(fsrtl_file_lock_t *l, i64 offset, u64 len, u32 pid, u64 file, void *context)
{
    (void)l; (void)offset; (void)len; (void)pid; (void)file; (void)context;
    return 1;
}
EXPORT u32 FsRtlFastUnlockAll(fsrtl_file_lock_t *l, u64 file, u32 pid, void *context)
{
    (void)l; (void)file; (void)pid; (void)context;
    return 0;
}
EXPORT u32 FsRtlFastUnlockAllByKey(fsrtl_file_lock_t *l, u64 file, u32 pid, u32 key, void *context)
{
    (void)l; (void)file; (void)pid; (void)key; (void)context;
    return 0;
}
EXPORT u32 FsRtlFastUnlockSingle(fsrtl_file_lock_t *l, u64 file, i64 offset, u64 len, u32 pid, void *context, u8 flags)
{
    (void)l; (void)file; (void)offset; (void)len; (void)pid; (void)context; (void)flags;
    return 0;
}

/* ---------------- oplocks ---------------- */
EXPORT void FsRtlInitializeOplock(void *oplock) { if (oplock) memset(oplock, 0, 64); }
EXPORT void FsRtlUninitializeOplock(void *oplock) { (void)oplock; }
EXPORT u32 FsRtlCheckOplock(void *oplock, void *irp, void *ctx, u64 routine, void *routine_ctx)
{
    (void)oplock; (void)irp; (void)ctx; (void)routine; (void)routine_ctx;
    return 0;
}
EXPORT u32 FsRtlCheckOplockEx(void *oplock, void *irp, u32 flags, void *ctx, u64 routine, void *routine_ctx)
{
    (void)flags;
    return FsRtlCheckOplock(oplock, irp, ctx, routine, routine_ctx);
}
EXPORT u32 FsRtlCheckOplockEx2(void *oplock, void *irp, u32 flags, void *ctx, u64 routine, void *routine_ctx, void *a7)
{
    (void)a7;
    return FsRtlCheckOplockEx(oplock, irp, flags, ctx, routine, routine_ctx);
}
EXPORT u8 FsRtlCurrentOplock(void *oplock) { (void)oplock; return 0; }
EXPORT u8 FsRtlCurrentBatchOplock(void *oplock) { (void)oplock; return 0; }
EXPORT u8 FsRtlCurrentOplockH(void *oplock) { (void)oplock; return 0; }
EXPORT u8 FsRtlOplockIsFastIoPossible(void *oplock) { (void)oplock; return 1; }
EXPORT u8 FsRtlOplockIsSharedRequest(void *oplock) { (void)oplock; return 0; }
EXPORT u8 FsRtlOplockKeysEqual(void *a, void *b) { (void)a; (void)b; return 1; }
EXPORT u32 FsRtlOplockBreakToNone(void *oplock, void *irp, void *ctx, u64 routine, void *routine_ctx, u8 flags)
{
    (void)oplock; (void)irp; (void)ctx; (void)routine; (void)routine_ctx; (void)flags;
    return 0;
}
EXPORT u32 FsRtlOplockBreakToNoneEx(void *oplock, void *irp, void *ctx, u64 routine, void *routine_ctx, u32 flags, void *a7)
{
    (void)a7;
    return FsRtlOplockBreakToNone(oplock, irp, ctx, routine, routine_ctx, (u8)flags);
}

/* ---------------- cache manager (Cc*) ---------------- */
EXPORT u8 CcCanIWrite(void *file, u32 bytes, u8 wait, u8 retry)
{
    (void)file; (void)bytes; (void)wait; (void)retry;
    return 1;
}
EXPORT u32 CcCopyRead(void *file, i64 *offset, u32 len, u8 wait, void *buf, void *iosb, u64 callback)
{
    (void)file; (void)offset; (void)len; (void)wait; (void)buf; (void)iosb; (void)callback;
    return 0;
}
EXPORT u32 CcCopyReadEx(void *file, i64 *offset, u32 len, u8 wait, void *buf, void *iosb, void *issb)
{
    (void)issb;
    return CcCopyRead(file, offset, len, wait, buf, iosb, 0);
}
EXPORT u32 CcCopyWrite(void *file, i64 *offset, u32 len, u8 wait, const void *buf)
{
    (void)file; (void)offset; (void)len; (void)wait; (void)buf;
    return 0;
}
EXPORT u32 CcCopyWriteEx(void *file, i64 *offset, u32 len, u8 wait, const void *buf, void *issb)
{
    (void)issb;
    return CcCopyWrite(file, offset, len, wait, buf);
}
EXPORT u8 CcCopyWriteWontFlush(void *file, i64 *offset, u32 len) { (void)file; (void)offset; (void)len; return 1; }
EXPORT u32 CcFastCopyRead(void *file, u32 offset, u32 len, u32 page_count, void *buf, u32 *bytes_read)
{
    (void)file; (void)offset; (void)len; (void)page_count; (void)buf;
    if (bytes_read) *bytes_read = 0;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT u32 CcFastCopyWrite(void *file, u32 offset, u32 len, const void *buf)
{
    (void)file; (void)offset; (void)len; (void)buf;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT u32 CcZeroData(void *file, i64 start, i64 end, u8 wait)
{
    (void)file; (void)start; (void)end; (void)wait;
    return 0;
}
EXPORT void *CcGetFileObjectFromBcb(void *bcb) { (void)bcb; return 0; }
EXPORT u8 CcIsThereDirtyData(void *vpb) { (void)vpb; return 0; }
EXPORT u8 CcIsThereDirtyDataEx(void *vpb, void *lsn) { (void)vpb; (void)lsn; return 0; }
EXPORT u8 CcIsCacheManagerCallbackNeeded(void *file) { (void)file; return 0; }
EXPORT u32 CcIsThereDirtyLoggedPages(void *vpb, void *lsn) { (void)vpb; (void)lsn; return 0; }
EXPORT void CcSetReadAheadGranularity(void *file, u32 gran) { (void)file; (void)gran; }
EXPORT void CcSetReadAheadGranularityEx(void *file, u32 gran, u32 flags) { (void)file; (void)gran; (void)flags; }
EXPORT void CcSetAdditionalCacheAttributes(void *file, u8 a, u8 b) { (void)file; (void)a; (void)b; }
EXPORT void CcSetAdditionalCacheAttributesEx(void *file, u32 flags) { (void)file; (void)flags; }
EXPORT void CcWaitForCurrentLazyWriterActivity(void) { }
EXPORT u32 CcFlushCache(void *section, i64 *offset, u32 len, void *iosb)
{
    (void)section; (void)offset; (void)len;
    if (iosb) memset(iosb, 0, 16);
    return 0;
}
EXPORT u32 CcFlushCacheToLsn(void *section, void *lsn, i64 *offset, u32 len, void *iosb)
{
    (void)lsn;
    return CcFlushCache(section, offset, len, iosb);
}
EXPORT u8 CcPurgeCacheSection(void *section, i64 *offset, u32 len, u8 uninitialize)
{
    (void)section; (void)offset; (void)len; (void)uninitialize;
    return 1;
}
EXPORT void CcUninitializeCacheMap(void *file, i64 *truncate, void *uninit)
{
    (void)file; (void)truncate; (void)uninit;
}
EXPORT u8 CcInitializeCacheMap(void *file, void *file_sizes, u8 pin_access, void *callbacks, void *lazy)
{
    (void)file; (void)file_sizes; (void)pin_access; (void)callbacks; (void)lazy;
    return 1;
}
EXPORT u8 CcInitializeCacheMapEx(void *file, void *file_sizes, u8 pin_access, void *callbacks, void *lazy, u32 flags)
{
    (void)flags;
    return CcInitializeCacheMap(file, file_sizes, pin_access, callbacks, lazy);
}

#pragma code_seg()
