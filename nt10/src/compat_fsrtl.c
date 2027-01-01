/* compat_fsrtl.c — NT10 file-system runtime (FsRtl*) and cache manager (Cc*) exports. */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)
#ifndef NULL
#define NULL ((void *)0)
#endif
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

/* ---------------- file locks ----------------
 * Real byte-range lock list with overlap/conflict checks, per-owner
 * unlock, unlock-all and NextFileLock enumeration.  Adapted from the
 * FsRtl lock semantics in ReactOS ntoskrnl/fsrtl/lock.c.
 */
#define FSRTL_LOCK_MAGIC 0x464C4B31u
#define STATUS_FILE_LOCK_CONFLICT 0xC0000054u
#define STATUS_RANGE_NOT_LOCKED   0xC000007Eu

typedef struct fsrtl_lock_range {
    i64 offset;
    u64 length;
    u64 file_object;
    u64 process;
    u32 key;
    u32 exclusive;
    u64 context;
    struct fsrtl_lock_range *next;
} fsrtl_lock_range_t;

typedef struct {
    u32 magic;
    u32 count;
    u64 complete_routine;
    u64 unlock_routine;
    fsrtl_lock_range_t *ranges;
    fsrtl_lock_range_t *cursor;
    u32 allocated;
    u32 pad;
} fsrtl_file_lock_t;

static int fs_lock_overlap(i64 o1, u64 l1, i64 o2, u64 l2)
{
    u64 s1, s2, e1, e2;
    if (o1 < 0 || o2 < 0) return 1;
    s1 = (u64)o1; s2 = (u64)o2;
    if (!l1) l1 = ~0ULL;
    if (!l2) l2 = ~0ULL;
    e1 = (s1 > ~0ULL - l1) ? ~0ULL : s1 + l1;
    e2 = (s2 > ~0ULL - l2) ? ~0ULL : s2 + l2;
    return s1 < e2 && s2 < e1;
}
static fsrtl_lock_range_t *fs_lock_find_conflict(fsrtl_file_lock_t *l, i64 offset, u64 len,
                                                 u64 file, u64 process, int for_write)
{
    fsrtl_lock_range_t *r;
    for (r = l->ranges; r; r = r->next) {
        if (!fs_lock_overlap(offset, len, r->offset, r->length)) continue;
        if (r->process == process && r->file_object == file) continue;
        if (!for_write && !r->exclusive) continue;
        return r;
    }
    return NULL;
}
EXPORT void FsRtlInitializeFileLock(fsrtl_file_lock_t *l, u64 complete, u64 unlock)
{
    if (!l) return;
    memset(l, 0, sizeof(*l));
    l->magic = FSRTL_LOCK_MAGIC;
    l->complete_routine = complete;
    l->unlock_routine = unlock;
}
EXPORT void FsRtlUninitializeFileLock(fsrtl_file_lock_t *l)
{
    fsrtl_lock_range_t *r, *n;
    if (!l) return;
    for (r = l->ranges; r; r = n) { n = r->next; kfree(r); }
    l->ranges = NULL;
    l->cursor = NULL;
    l->count = 0;
    l->magic = 0;
}
EXPORT fsrtl_file_lock_t *FsRtlAllocateFileLock(u64 complete, u64 unlock)
{
    fsrtl_file_lock_t *l = (fsrtl_file_lock_t *)kmalloc(sizeof(fsrtl_file_lock_t));
    if (!l) return NULL;
    FsRtlInitializeFileLock(l, complete, unlock);
    l->allocated = 1;
    return l;
}
EXPORT void FsRtlFreeFileLock(fsrtl_file_lock_t *l)
{
    if (!l) return;
    FsRtlUninitializeFileLock(l);
    kfree(l);
}
EXPORT fsrtl_file_lock_t *FsRtlGetNextFileLock(fsrtl_file_lock_t *l, u8 restart)
{
    if (!l || l->magic != FSRTL_LOCK_MAGIC) return NULL;
    if (restart) l->cursor = l->ranges;
    else if (l->cursor) l->cursor = l->cursor->next;
    if (!l->cursor) return NULL;
    /* FILE_LOCK_INFO-compatible leading fields: StartingByte, Length, Key */
    return (fsrtl_file_lock_t *)l->cursor;
}
EXPORT u8 FsRtlFastCheckLockForRead(fsrtl_file_lock_t *l, i64 *file_offset, i64 *length,
                                    u32 key, u64 file_object, void *process)
{
    (void)key;
    if (!l || l->magic != FSRTL_LOCK_MAGIC) return 1;
    if (!file_offset || !length) return 0;
    return fs_lock_find_conflict(l, *file_offset, (u64)*length, file_object,
                                 (u64)process, 0) ? 0 : 1;
}
EXPORT u8 FsRtlFastCheckLockForWrite(fsrtl_file_lock_t *l, i64 *file_offset, i64 *length,
                                     u32 key, u64 file_object, void *process)
{
    (void)key;
    if (!l || l->magic != FSRTL_LOCK_MAGIC) return 1;
    if (!file_offset || !length) return 0;
    return fs_lock_find_conflict(l, *file_offset, (u64)*length, file_object,
                                 (u64)process, 1) ? 0 : 1;
}
EXPORT u32 FsRtlFastUnlockAll(fsrtl_file_lock_t *l, u64 file_object, void *process, void *context)
{
    fsrtl_lock_range_t **pp, *r;
    (void)context;
    if (!l || l->magic != FSRTL_LOCK_MAGIC) return STATUS_INVALID_PARAMETER;
    pp = &l->ranges;
    while (*pp) {
        r = *pp;
        if (r->process == (u64)process && r->file_object == file_object) {
            *pp = r->next;
            kfree(r);
            l->count--;
        } else pp = &r->next;
    }
    l->cursor = NULL;
    return 0;
}
EXPORT u32 FsRtlFastUnlockAllByKey(fsrtl_file_lock_t *l, u64 file_object, void *process,
                                   u32 key, void *context)
{
    fsrtl_lock_range_t **pp, *r;
    (void)context;
    if (!l || l->magic != FSRTL_LOCK_MAGIC) return STATUS_INVALID_PARAMETER;
    pp = &l->ranges;
    while (*pp) {
        r = *pp;
        if (r->process == (u64)process && r->file_object == file_object && r->key == key) {
            *pp = r->next;
            kfree(r);
            l->count--;
        } else pp = &r->next;
    }
    l->cursor = NULL;
    return 0;
}
EXPORT u32 FsRtlFastUnlockSingle(fsrtl_file_lock_t *l, u64 file_object, i64 *file_offset,
                                 i64 *length, void *process, u32 key, void *context,
                                 u8 already_synchronized)
{
    fsrtl_lock_range_t **pp, *r;
    (void)context; (void)already_synchronized;
    if (!l || l->magic != FSRTL_LOCK_MAGIC || !file_offset || !length)
        return STATUS_INVALID_PARAMETER;
    for (pp = &l->ranges; (r = *pp) != NULL; pp = &r->next) {
        if (r->process == (u64)process && r->file_object == file_object &&
            r->offset == *file_offset && r->length == (u64)*length && r->key == key) {
            *pp = r->next;
            kfree(r);
            l->count--;
            l->cursor = NULL;
            return 0;
        }
    }
    return STATUS_RANGE_NOT_LOCKED;
}
EXPORT u8 FsRtlPrivateLock(fsrtl_file_lock_t *l, u64 file_object, i64 *file_offset,
                           i64 *length, void *process, u32 key, u8 fail_immediately,
                           u8 exclusive, void *io_status, void *irp, void *context,
                           u8 already_synchronized)
{
    fsrtl_lock_range_t *r;
    (void)irp; (void)already_synchronized;
    if (io_status) { *(volatile u64 *)io_status = 0; *((volatile u64 *)io_status + 1) = 0; }
    if (!l || l->magic != FSRTL_LOCK_MAGIC || !file_offset || !length) {
        if (io_status) *(volatile u64 *)io_status = STATUS_INVALID_PARAMETER;
        return 0;
    }
    if (fs_lock_find_conflict(l, *file_offset, (u64)*length, file_object,
                              (u64)process, 1)) {
        if (io_status) *(volatile u64 *)io_status = STATUS_FILE_LOCK_CONFLICT;
        return 0;
    }
    if (!fail_immediately) {
        /* No IRP wait queue in the NT10 mini-FSD: caller gets an explicit
         * conflict instead of a false success. */
    }
    r = (fsrtl_lock_range_t *)kmalloc(sizeof(fsrtl_lock_range_t));
    if (!r) {
        if (io_status) *(volatile u64 *)io_status = STATUS_INSUFFICIENT_RESOURCES;
        return 0;
    }
    r->offset = *file_offset;
    r->length = (u64)*length;
    r->file_object = file_object;
    r->process = (u64)process;
    r->key = key;
    r->exclusive = exclusive ? 1 : 0;
    r->context = (u64)context;
    r->next = l->ranges;
    l->ranges = r;
    l->count++;
    l->cursor = NULL;
    if (io_status) *((volatile u64 *)io_status + 1) = 1; /* Information */
    return 1;
}
EXPORT u8 FsRtlAreThereCurrentOrInProgressFileLocks(void *file)
{
    fsrtl_file_lock_t *l = (fsrtl_file_lock_t *)file;
    if (!l || l->magic != FSRTL_LOCK_MAGIC) return 0;
    return l->count ? 1 : 0;
}
EXPORT u8 FsRtlAreThereWaitingFileLocks(void *file)
{
    (void)file;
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
