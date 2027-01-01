/* compat_mm.c — NT10 memory manager (Mm*) compatibility exports in PAGE. */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("PAGE")

static u64 mm_walk_pa(u64 va)
{
    u64 cr3 = vmm_get_cr3() & ~0xfffULL;
    u64 *pml4 = (u64 *)(vmm_direct_base() + (cr3 & 0x000ffffffffff000ULL));
    u64 *pdpt, *pd, *pt;
    u64 e;
    u32 i4 = (u32)((va >> 39) & 0x1ff), i3 = (u32)((va >> 30) & 0x1ff);
    u32 i2 = (u32)((va >> 21) & 0x1ff), i1 = (u32)((va >> 12) & 0x1ff);
    if (!pml4) return 0;
    e = pml4[i4];
    if (!(e & 1)) return 0;
    pdpt = (u64 *)(vmm_direct_base() + ((e & 0x000ffffffffff000ULL)));
    e = pdpt[i3];
    if (!(e & 1)) return 0;
    if (e & 0x80) return (e & 0x000fffffc0000000ULL) + (va & 0x3fffffffULL);
    pd = (u64 *)(vmm_direct_base() + (e & 0x000ffffffffff000ULL));
    e = pd[i2];
    if (!(e & 1)) return 0;
    if (e & 0x80) return (e & 0x000fffffffe00000ULL) + (va & 0x1fffffULL);
    pt = (u64 *)(vmm_direct_base() + (e & 0x000ffffffffff000ULL));
    e = pt[i1];
    if (!(e & 1)) return 0;
    return (e & 0x000ffffffffff000ULL) + (va & 0xfffULL);
}

EXPORT u64 MmGetPhysicalAddress(u64 va)
{
    if (!va) return 0;
    return mm_walk_pa(va);
}
EXPORT u64 MmGetVirtualForPhysical(u64 pa)
{
    if (pa < 0x100000000ULL) return vmm_direct_base() + pa;
    return 0;
}
EXPORT u8 MmIsAddressValid(u64 va)
{
    u64 cr3, e; u64 *pml4, *pdpt, *pd, *pt;
    if (!va) return 0;
    cr3 = vmm_get_cr3() & ~0xfffULL;
    pml4 = (u64 *)(vmm_direct_base() + (cr3 & 0x000ffffffffff000ULL));
    e = pml4[(va >> 39) & 0x1ff]; if (!(e & 1)) return 0;
    pdpt = (u64 *)(vmm_direct_base() + (e & 0x000ffffffffff000ULL));
    e = pdpt[(va >> 30) & 0x1ff]; if (!(e & 1)) return 0;
    if (e & 0x80) return 1;
    pd = (u64 *)(vmm_direct_base() + (e & 0x000ffffffffff000ULL));
    e = pd[(va >> 21) & 0x1ff]; if (!(e & 1)) return 0;
    if (e & 0x80) return 1;
    pt = (u64 *)(vmm_direct_base() + (e & 0x000ffffffffff000ULL));
    e = pt[(va >> 12) & 0x1ff];
    return (e & 1) ? 1 : 0;
}
EXPORT u8 MmIsNonPagedSystemAddressValid(u64 va) { return MmIsAddressValid(va); }

static u64 mm_alloc_contig(u64 bytes, u64 align)
{
    u64 pages = (bytes + 4095) >> 12;
    u64 pa;
    (void)align;
    if (pages == 0) pages = 1;
    pa = pmm_alloc_pages(pages);
    if (!pa) return 0;
    return vmm_direct_base() + pa;
}
EXPORT u64 MmAllocateContiguousMemory(u64 bytes, u64 highest)
{
    (void)highest;
    return mm_alloc_contig(bytes, 4096);
}
EXPORT u64 MmAllocateContiguousMemorySpecifyCache(u64 bytes, u64 low, u64 high, u64 boundary, u32 cache)
{
    (void)low; (void)high; (void)boundary; (void)cache;
    return mm_alloc_contig(bytes, 4096);
}
EXPORT u64 MmAllocateContiguousMemorySpecifyCacheNode(u64 bytes, u64 low, u64 high, u64 boundary, u32 cache, u32 node)
{
    (void)node;
    return MmAllocateContiguousMemorySpecifyCache(bytes, low, high, boundary, cache);
}
EXPORT void MmFreeContiguousMemory(void *va)
{
    u64 pa;
    if (!va) return;
    pa = (u64)va - vmm_direct_base();
    if (pa < pmm_total_pages() * 4096ULL) pmm_free_page(pa);
}
EXPORT void MmFreeContiguousMemorySpecifyCache(void *va, u64 bytes, u32 cache)
{
    (void)bytes; (void)cache;
    MmFreeContiguousMemory(va);
}
EXPORT u64 MmAllocateNonCachedMemory(u64 bytes) { return mm_alloc_contig(bytes, 4096); }
EXPORT void MmFreeNonCachedMemory(void *va, u64 bytes) { (void)bytes; MmFreeContiguousMemory(va); }

/* MDL: NT10 private layout with enough fields for memory-manager callers. */
typedef struct {
    u16 size; u16 flags; u16 alloc; u16 pad;
    u64 start_va;
    u32 byte_count;
    u32 byte_offset;
    u64 pages[1];
} mm_mdl_t;

EXPORT u32 MmSizeOfMdl(u64 base, u64 length)
{
    (void)base;
    return (u32)(sizeof(mm_mdl_t) + ((length + 4095) / 4096) * 8);
}
void MmInitializeMdl(mm_mdl_t *mdl, u64 base, u64 length)
{
    if (!mdl) return;
    memset(mdl, 0, sizeof(*mdl));
    mdl->size = (u16)sizeof(mm_mdl_t);
    mdl->start_va = base;
    mdl->byte_count = (u32)length;
}
EXPORT mm_mdl_t *MmCreateMdl(mm_mdl_t *mdl, u64 base, u64 length)
{
    u32 sz = MmSizeOfMdl(base, length);
    if (!mdl) mdl = (mm_mdl_t *)kmalloc(sz);
    if (!mdl) return 0;
    MmInitializeMdl(mdl, base, length);
    return mdl;
}
EXPORT void MmBuildMdlForNonPagedPool(mm_mdl_t *mdl)
{
    u32 i, pages;
    if (!mdl) return;
    pages = (mdl->byte_count + 4095) / 4096;
    for (i = 0; i < pages; i++) mdl->pages[i] = MmGetPhysicalAddress(mdl->start_va + (u64)i * 4096);
}
EXPORT mm_mdl_t *MmAllocatePagesForMdl(u64 low, u64 high, u64 skip, u64 bytes)
{
    mm_mdl_t *mdl;
    (void)low; (void)high; (void)skip;
    mdl = (mm_mdl_t *)kmalloc(MmSizeOfMdl(0, bytes));
    if (!mdl) return 0;
    MmInitializeMdl(mdl, 0, bytes);
    u32 pages = (u32)((bytes + 4095) / 4096);
    u64 va = mm_alloc_contig(bytes, 4096);
    if (!va) { kfree(mdl); return 0; }
    mdl->start_va = va;
    for (u32 i = 0; i < pages; i++) mdl->pages[i] = MmGetPhysicalAddress(va + (u64)i * 4096);
    return mdl;
}
EXPORT mm_mdl_t *MmAllocatePagesForMdlEx(u64 low, u64 high, u64 skip, u64 bytes, u32 cache, u32 flags)
{
    (void)cache; (void)flags;
    return MmAllocatePagesForMdl(low, high, skip, bytes);
}
EXPORT void MmFreePagesFromMdl(mm_mdl_t *mdl)
{
    if (!mdl) return;
    for (u32 i = 0; i < (mdl->byte_count + 4095) / 4096; i++)
        if (mdl->pages[i]) pmm_free_page(mdl->pages[i] & ~0xfffULL);
    kfree(mdl);
}
EXPORT void MmFreePagesFromMdlEx(mm_mdl_t *mdl, u32 flags) { (void)flags; MmFreePagesFromMdl(mdl); }
EXPORT void MmAdvanceMdl(mm_mdl_t *mdl, u32 advance)
{
    if (!mdl || advance > mdl->byte_count) return;
    mdl->start_va += advance; mdl->byte_count -= advance;
    u32 pages = (mdl->byte_count + 4095) / 4096;
    for (u32 i = 0; i < pages; i++) mdl->pages[i] = MmGetPhysicalAddress(mdl->start_va + (u64)i * 4096);
}
EXPORT u32 MmProtectMdlSystemAddress(mm_mdl_t *mdl, u32 protect) { (void)mdl; (void)protect; return 0; }
EXPORT u64 MmMapLockedPages(mm_mdl_t *mdl, u8 mode) { (void)mode; return mdl ? mdl->start_va : 0; }
EXPORT u64 MmMapLockedPagesSpecifyCache(mm_mdl_t *mdl, u8 mode, u32 cache, void *base, u32 bugcheck, u32 priority, u32 flags)
{
    (void)mode; (void)cache; (void)base; (void)bugcheck; (void)priority; (void)flags;
    return mdl ? mdl->start_va : 0;
}
EXPORT void MmUnmapLockedPages(u64 base, mm_mdl_t *mdl) { (void)base; (void)mdl; }
EXPORT void MmProbeAndLockPages(mm_mdl_t *mdl, u8 mode, u32 op) { (void)mode; (void)op; MmBuildMdlForNonPagedPool(mdl); }
EXPORT void MmUnlockPages(mm_mdl_t *mdl) { (void)mdl; }
EXPORT u8 MmAreMdlPagesCached(mm_mdl_t *mdl) { (void)mdl; return 0; }
EXPORT u8 MmMdlPagesAreZero(mm_mdl_t *mdl) { (void)mdl; return 0; }
EXPORT u32 MmMdlPageContentsState(mm_mdl_t *mdl, u32 flags) { (void)mdl; (void)flags; return 0; }

EXPORT u64 MmAllocateMappingAddress(u64 count, u32 tag) { (void)tag; return (u64)kmalloc(count); }
EXPORT u64 MmAllocateMappingAddressEx(u64 count, u32 tag, u32 flags) { (void)flags; return MmAllocateMappingAddress(count, tag); }
EXPORT void MmFreeMappingAddress(u64 addr, u32 tag) { (void)tag; if (addr) kfree((void *)addr); }

EXPORT u64 MmGetSystemRoutineAddress(UNICODE_STRING *name)
{
    u8 *base = (u8 *)g_nt10_image_base;
    u32 e_lfanew, exp_rva, exp_size, nnames, funcs_rva, names_rva, ords_rva;
    u32 i, j; char aname[128];
    if (!name || !name->Buffer) return 0;
    for (i = 0; i < 127 && i < name->Length / 2; i++) aname[i] = (char)(name->Buffer[i] & 0xff);
    aname[i] = 0;
    if (!base || base[0] != 'M' || base[1] != 'Z') return 0;
    e_lfanew = *(u32 *)(base + 0x3c);
    if (*(u32 *)(base + e_lfanew) != 0x00004550u) return 0;
    exp_rva = *(u32 *)(base + e_lfanew + 0x88);
    exp_size = *(u32 *)(base + e_lfanew + 0x8c);
    if (!exp_rva || !exp_size) return 0;
    if (exp_rva >= 0x1000000) return 0;
    nnames = *(u32 *)(base + exp_rva + 24);
    funcs_rva = *(u32 *)(base + exp_rva + 28);
    names_rva = *(u32 *)(base + exp_rva + 32);
    ords_rva = *(u32 *)(base + exp_rva + 36);
    for (i = 0; i < nnames; i++) {
        u32 name_rva = *(u32 *)(base + names_rva + i * 4);
        const char *pn = (const char *)(base + name_rva);
        for (j = 0; aname[j] && pn[j]; j++) if (aname[j] != pn[j]) break;
        if (!aname[j] && !pn[j]) {
            u16 ord = *(u16 *)(base + ords_rva + i * 2);
            u32 frva = *(u32 *)(base + funcs_rva + ord * 4);
            if (frva >= exp_rva && frva < exp_rva + exp_size) return 0; /* forwarder */
            return (u64)(base + frva);
        }
    }
    return 0;
}

EXPORT u32 MmCopyVirtualMemory(void *src_proc, u64 src_va, void *dst_proc, u64 dst_va, u64 len, u8 prev_mode, u64 *result)
{
    (void)src_proc; (void)dst_proc; (void)prev_mode;
    if (!src_va || !dst_va) return STATUS_INVALID_PARAMETER;
    if (src_va < 0x10000 || dst_va < 0x10000) return STATUS_ACCESS_DENIED;
    memcpy((void *)dst_va, (const void *)src_va, len);
    if (result) *result = len;
    return 0;
}
EXPORT u32 MmCopyMemory(u64 target, u64 source, u64 length, u32 flags, u64 *transferred)
{
    (void)flags;
    if (!target || !source) return STATUS_INVALID_PARAMETER;
    memcpy((void *)target, (const void *)source, length);
    if (transferred) *transferred = length;
    return 0;
}

EXPORT u64 MmMapIoSpace(u64 pa, u64 length, u32 cache)
{
    (void)length; (void)cache;
    if (pa < 0x100000000ULL) return vmm_direct_base() + pa;
    return pa;
}
EXPORT u64 MmMapIoSpaceEx(u64 pa, u64 length, u32 protect)
{
    (void)protect;
    return MmMapIoSpace(pa, length, 0);
}
EXPORT void MmUnmapIoSpace(u64 va, u64 length) { (void)va; (void)length; }
EXPORT u8 MmIsIoSpaceActive(u64 pa, u64 length) { (void)pa; (void)length; return 0; }

EXPORT u64 MmGetMaximumFileSectionSize(void) { return 0x1000000000ULL; }
EXPORT u64 MmQuerySystemSize(void)
{
    u64 pages = pmm_total_pages();
    return pages > 262144 ? 2 : (pages > 65536 ? 1 : 0);
}
EXPORT u64 MmGetPhysicalMemoryRanges(void) { return 0; }
EXPORT u64 MmGetPhysicalMemoryRangesEx(void) { return 0; }
EXPORT u64 MmGetPhysicalMemoryRangesEx2(void *out, u32 flags) { (void)out; (void)flags; return 0; }
EXPORT u32 MmGetCacheAttribute(u64 pa, u32 *attr) { (void)pa; if (attr) *attr = 0; return 0; }
EXPORT u32 MmGetCacheAttributeEx(u64 pa, u32 *attr) { return MmGetCacheAttribute(pa, attr); }
EXPORT void MmSetAddressRangeModified(u64 start, u64 len) { (void)start; (void)len; }
EXPORT u32 MmQueryMemoryRanges(u64 a1, u64 a2) { (void)a1; (void)a2; return STATUS_NOT_SUPPORTED; }

EXPORT u64 MmLockPagableDataSection(u64 addr) { return addr ? 1 : 0; }
EXPORT u64 MmLockPagableImageSection(u64 addr) { return addr ? 1 : 0; }
EXPORT u64 MmLockPagableSectionByHandle(u64 handle) { (void)handle; return 0; }
EXPORT void MmUnlockPagableImageSection(u64 handle) { (void)handle; }
EXPORT void MmPageEntireDriver(u64 addr) { (void)addr; }
EXPORT void MmResetDriverPaging(u64 addr) { (void)addr; }
EXPORT u32 MmIsVerifierEnabled(u32 *flags) { if (flags) *flags = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u64 MmAddVerifierThunks(u64 thunks) { (void)thunks; return 0; }
EXPORT u64 MmAddVerifierSpecialThunks(u64 a1, u64 a2) { (void)a1; (void)a2; return 0; }
EXPORT u8 MmIsDriverVerifying(void *driver) { (void)driver; return 0; }
EXPORT u8 MmIsDriverVerifyingByAddress(u64 addr) { (void)addr; return 0; }
EXPORT u8 MmIsDriverSuspectForVerifier(void *driver) { (void)driver; return 0; }
EXPORT u8 MmIsThisAnNtAsSystem(void) { return 0; }
EXPORT u8 MmIsRecursiveIoFault(void) { return 0; }
EXPORT u32 MmGetPageBadStatus(u64 pa) { (void)pa; return 0; }
EXPORT void MmMarkPhysicalMemoryAsBad(u64 pa, u64 len) { (void)pa; (void)len; }
EXPORT void MmMarkPhysicalMemoryAsGood(u64 pa, u64 len) { (void)pa; (void)len; }
EXPORT u32 MmDisableModifiedWriteOfSection(void *section) { (void)section; return 0; }
EXPORT u32 MmFlushImageSection(void *section, u32 flags) { (void)section; (void)flags; return 0; }
EXPORT u32 MmForceSectionClosed(void *section, u8 a2) { (void)section; (void)a2; return 0; }
EXPORT u32 MmForceSectionClosedEx(void *section, u32 flags) { (void)section; (void)flags; return 0; }
EXPORT u32 MmProtectDriverSection(u64 addr, u64 len, u32 prot) { (void)addr; (void)len; (void)prot; return 0; }

#pragma code_seg()
