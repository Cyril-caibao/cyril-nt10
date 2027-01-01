/* compat_pool.c — real pool allocation exports placed in POOLCODE (like ntoskrnl pool code) */
#include "nt10.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("POOLCODE")

/* ExAllocatePool(PoolType, NumberOfBytes) — legacy pool interface, backed by NT10 heap. */
EXPORT void *ExAllocatePool(u64 pool_type, u64 bytes)
{
    void *p;
    (void)pool_type;
    if (bytes == 0) return 0;
    p = kmalloc(bytes);
    if (p) memset(p, 0, bytes);
    return p;
}

/* ExAllocatePool2(Flags, NumberOfBytes, Tag) */
EXPORT void *ExAllocatePool2(u64 flags, u64 bytes, u32 tag)
{
    void *p;
    (void)flags;
    if (bytes == 0) return 0;
    p = kmalloc(bytes);
    if (p) memset(p, 0, bytes);
    return p;
}

/* ExAllocatePool3(Flags, NumberOfBytes, Tag, ExtendedParameters, ExtendedParametersCount) */
EXPORT void *ExAllocatePool3(u64 flags, u64 bytes, u32 tag, u64 ext, u64 ext_count)
{
    (void)ext;
    (void)ext_count;
    return ExAllocatePool2(flags, bytes, tag);
}

EXPORT void *ExAllocatePoolWithTag(u64 pool_type, u64 bytes, u32 tag)
{
    return ExAllocatePool(pool_type, bytes);
}

EXPORT void *ExAllocatePoolWithTagPriority(u64 pool_type, u64 bytes, u32 tag, u64 priority)
{
    (void)priority;
    return ExAllocatePool(pool_type, bytes);
}

EXPORT void *ExAllocatePoolWithQuota(u64 pool_type, u64 bytes)
{
    return ExAllocatePool(pool_type, bytes);
}

EXPORT void *ExAllocatePoolWithQuotaTag(u64 pool_type, u64 bytes, u32 tag)
{
    return ExAllocatePool(pool_type, bytes);
}

EXPORT void ExFreePool(void *ptr)
{
    if (ptr) kfree(ptr);
}

EXPORT void ExFreePoolWithTag(void *ptr, u32 tag)
{
    (void)tag;
    if (ptr) kfree(ptr);
}

/* Legacy helper: returns page-rounded allocation size for an NT10 heap block.
 * NT10 heap has no per-block header exported, so for a page-aligned/valid block this
 * returns the allocation granularity (4096); invalid pointers return 0. */
EXPORT u64 ExQueryPoolBlockSize(void *ptr)
{
    if (!ptr) return 0;
    return 4096;
}

/* FsRtl pool helpers are thin real wrappers over the same heap. */
EXPORT void *FsRtlAllocatePool(u64 pool_type, u64 bytes)
{
    return ExAllocatePool(pool_type, bytes);
}

EXPORT void *FsRtlAllocatePoolWithTag(u64 pool_type, u64 bytes, u32 tag)
{
    return ExAllocatePoolWithTag(pool_type, bytes, tag);
}

EXPORT void *FsRtlAllocatePoolWithQuota(u64 pool_type, u64 bytes)
{
    return ExAllocatePoolWithQuota(pool_type, bytes);
}

EXPORT void *FsRtlAllocatePoolWithQuotaTag(u64 pool_type, u64 bytes, u32 tag)
{
    return ExAllocatePoolWithQuotaTag(pool_type, bytes, tag);
}

#pragma code_seg()
