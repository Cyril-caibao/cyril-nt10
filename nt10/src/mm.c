/* mm.c — NT10 physical page allocator, 4-level paging and kernel heap */
#include "nt10.h"

#define MAX_PHYS_BYTES (4ULL * 1024 * 1024 * 1024)
#define PAGE_SIZE 4096ULL
#define MAX_PAGES (MAX_PHYS_BYTES / PAGE_SIZE)
#define BITMAP_BYTES (MAX_PAGES / 8)

#define DIRECT_MAP_BASE 0xFFFF800000000000ULL

static u8 g_bitmap[BITMAP_BYTES] __attribute__((aligned(4096)));
static u64 g_free_pages;
static u64 g_next_scan;
static u64 g_pml4_pa;
static u64 g_pdpt_low_pa;
static u64 g_heap_base;
static u64 g_heap_size;
static u64 g_heap_used_blocks;

static inline u64 bm_bit(u64 idx) { return (g_bitmap[idx >> 3] >> (idx & 7)) & 1ULL; }
static inline void bm_set(u64 idx) { g_bitmap[idx >> 3] |= (u8)(1u << (idx & 7)); }
static inline void bm_clear(u64 idx) { g_bitmap[idx >> 3] &= (u8)~(1u << (idx & 7)); }

static int is_set(u64 idx) { return bm_bit(idx) != 0; }

static void mark_used_range(u64 start_page, u64 pages) {
    u64 i;
    u64 end = start_page + pages;
    if (end > MAX_PAGES) end = MAX_PAGES;
    for (i = start_page; i < end; i++) {
        if (!is_set(i)) {
            bm_set(i);
            if (g_free_pages) g_free_pages--;
        }
    }
}

static void mark_free_range(u64 start_page, u64 pages) {
    u64 i;
    u64 end = start_page + pages;
    if (end > MAX_PAGES) end = MAX_PAGES;
    for (i = start_page; i < end; i++) {
        if (is_set(i)) {
            bm_clear(i);
            g_free_pages++;
        }
    }
}

void pmm_init(NT10_BOOT_INFO *bi) {
    u64 p, end;
    u32 desc_size;
    u64 entries = 0, conv_ranges = 0;
    u64 conv_pages = 0;

    memset(g_bitmap, 0xFF, sizeof(g_bitmap));
    g_free_pages = 0;
    g_next_scan = 0;
    if (!bi || !bi->memmap || bi->memmap_desc_size < 40) {
        kprintf("[mm] PMM: invalid UEFI memory map (ptr=0x%llx desc=0x%llx)\n",
                bi ? bi->memmap : 0ULL, bi ? bi->memmap_desc_size : 0ULL);
        return;
    }
    desc_size = (u32)bi->memmap_desc_size;
    p = bi->memmap;
    end = bi->memmap + bi->memmap_size;
    while (p + desc_size <= end) {
        u32 type = *(volatile u32 *)p;
        u64 start = *(volatile u64 *)(p + 8);
        u64 pages = *(volatile u64 *)(p + 24);
        entries++;
        if (type == 7 && pages && start < MAX_PHYS_BYTES) { /* EfiConventionalMemory */
            u64 max_pages = (MAX_PHYS_BYTES - start) / PAGE_SIZE;
            if (pages > max_pages) pages = max_pages;
            if (pages) {
                mark_free_range(start / PAGE_SIZE, pages);
                conv_ranges++;
                conv_pages += pages;
            }
        }
        p += desc_size;
    }
    /* Reserve low 1 MiB (BIOS/IVT/legacy), kernel image, and the UEFI memory-map buffer. */
    mark_used_range(0, 0x100000 / PAGE_SIZE);
    if (bi->load_base && bi->image_size) {
        u64 a = bi->load_base / PAGE_SIZE;
        u64 n = (bi->image_size + PAGE_SIZE - 1) / PAGE_SIZE;
        mark_used_range(a, n);
    }
    if (bi->memmap && bi->memmap_size) {
        mark_used_range(bi->memmap / PAGE_SIZE, (bi->memmap_size + PAGE_SIZE - 1) / PAGE_SIZE);
    }
    kprintf("[mm] PMM: UEFI map entries=%llu, conventional ranges=%llu (%llu MiB)\n",
            entries, conv_ranges, (conv_pages * PAGE_SIZE) >> 20);
    kprintf("[mm] PMM: managed free=%llu pages (%llu MiB), kernel [0x%llx..0x%llx)\n",
            g_free_pages, (g_free_pages * PAGE_SIZE) >> 20,
            bi->load_base, bi->load_base + bi->image_size);
}

static int run_free(u64 start, u64 n) {
    u64 i;
    if (start + n > MAX_PAGES) return 0;
    for (i = 0; i < n; i++) {
        if (is_set(start + i)) return 0;
    }
    return 1;
}

u64 pmm_alloc_pages(u64 n) {
    u64 start, i, pass;
    if (n == 0 || n > MAX_PAGES) return 0;
    for (pass = 0; pass < 2; pass++) {
        start = (pass == 0) ? g_next_scan : 0;
        for (i = start; i + n <= MAX_PAGES; ) {
            if (is_set(i)) { i++; continue; }
            if (run_free(i, n)) {
                u64 pa = i * PAGE_SIZE;
                u64 j;
                for (j = 0; j < n; j++) {
                    if (!is_set(i + j)) { bm_set(i + j); if (g_free_pages) g_free_pages--; }
                }
                g_next_scan = i + n;
                if (g_next_scan >= MAX_PAGES) g_next_scan = 0;
                if (pa >= 0x40000000ULL)
                    memset((void *)(DIRECT_MAP_BASE + pa), 0, n * PAGE_SIZE);
                else
                    memset((void *)pa, 0, n * PAGE_SIZE);
                return pa;
            }
            /* Skip the used page that broke the run. */
            while (i + n <= MAX_PAGES && is_set(i)) i++;
            i++;
        }
    }
    return 0;
}

u64 pmm_alloc_page(void) {
    return pmm_alloc_pages(1);
}

void pmm_free_pages(u64 pa, u64 n) {
    if ((pa & (PAGE_SIZE - 1)) || n == 0) return;
    mark_free_range(pa / PAGE_SIZE, n);
}

void pmm_free_page(u64 pa) {
    pmm_free_pages(pa, 1);
}

u64 pmm_total_pages(void) { return MAX_PAGES; }
u64 pmm_free_page_count(void) { return g_free_pages; }

static inline u64 read_cr3(void) {
    u64 v;
    __asm__ __volatile__("movq %%cr3, %0" : "=r"(v));
    return v;
}
static inline void write_cr3(u64 v) {
    __asm__ __volatile__("movq %0, %%cr3" : : "r"(v) : "memory");
}
static inline void invlpg(u64 addr) {
    __asm__ __volatile__("invlpg (%0)" : : "r"(addr) : "memory");
}
/* Runtime access to page-table pages: physical pages may live above the
 * 1 GiB low identity window, so always go through the high direct map. */
static inline u64 *kpt(u64 entry_or_pa) {
    return (u64 *)(DIRECT_MAP_BASE + (entry_or_pa & 0x000FFFFFFFFFF000ULL));
}

void vmm_init(NT10_BOOT_INFO *bi) {
    u64 pml4, pdpt_low, pd_low, pdpt_high, pd_high, pd_high2, pd_high3, pd_high4;
    u64 *p4, *pl, *pd, *ph, *pdh, *pdh2, *pdh3, *pdh4;
    u64 i;
    u64 probe = bi && bi->load_base ? bi->load_base : 0x100000;

    pml4 = pmm_alloc_page();
    pdpt_low = pmm_alloc_page();
    pd_low = pmm_alloc_page();
    pdpt_high = pmm_alloc_page();
    pd_high = pmm_alloc_page();
    pd_high2 = pmm_alloc_page();
    pd_high3 = pmm_alloc_page();
    pd_high4 = pmm_alloc_page();
    if (!pml4 || !pdpt_low || !pd_low || !pdpt_high || !pd_high ||
        !pd_high2 || !pd_high3 || !pd_high4) {
        kprintf("[mm] VMM: page-table allocation FAILED\n");
        return;
    }
    p4 = (u64 *)pml4;
    pl = (u64 *)pdpt_low;
    pd = (u64 *)pd_low;
    ph = (u64 *)pdpt_high;
    pdh = (u64 *)pd_high;
    pdh2 = (u64 *)pd_high2;
    pdh3 = (u64 *)pd_high3;
    pdh4 = (u64 *)pd_high4;

    /* Low identity map stays 1 GiB (addresses 1..2 GiB are reserved for
     * user-space regions such as the stack at 0x70000000).  The high
     * direct map covers 4 GiB so the physical page allocator can use RAM
     * above 1 GiB on 2-4 GiB QEMU guests. */
    for (i = 0; i < 512; i++) {
        u64 flags = 0x83ULL; /* Present | Writable | PageSize(2 MiB) */
        pd[i] = (i * 0x200000ULL) | flags;
        pdh[i] = (i * 0x200000ULL) | flags;
        pdh2[i] = (0x40000000ULL + i * 0x200000ULL) | flags;
        pdh3[i] = (0x80000000ULL + i * 0x200000ULL) | flags;
        pdh4[i] = (0xC0000000ULL + i * 0x200000ULL) | flags;
    }
    pl[0] = pd_low | 0x3ULL;
    ph[0] = pd_high | 0x3ULL;
    ph[1] = pd_high2 | 0x3ULL;
    ph[2] = pd_high3 | 0x3ULL;
    ph[3] = pd_high4 | 0x3ULL;
    p4[0] = pdpt_low | 0x7ULL; /* U/S allowed at PML4; lower levels gate user pages */
    p4[256] = pdpt_high | 0x3ULL; /* 0xFFFF800000000000 direct map */

    g_pml4_pa = pml4;
    g_pdpt_low_pa = pdpt_low;
    write_cr3(pml4);
    invlpg(0);
    kprintf("[mm] VMM: own 4-level page tables active, CR3=0x%llx\n", read_cr3());
    kprintf("[mm] VMM: low 1 GiB identity map + 4 GiB direct map @ 0x%llx\n", DIRECT_MAP_BASE);
    {
        u64 low_val = *(volatile u64 *)probe;
        u64 high_val = *(volatile u64 *)(DIRECT_MAP_BASE + probe);
        kprintf("[mm] VMM: direct-map alias check @0x%llx: low=0x%llx high=0x%llx -> %s\n",
                probe, low_val, high_val, (low_val == high_val) ? "PASS" : "FAIL");
    }
}


/* Map a 4 KiB user-accessible page at va in the low canonical 128 TiB user
 * space (PML4 entries 0..255).  PML4[0] shares the boot PDPT; higher PML4
 * entries get a PDPT on demand.  flags e.g. 0x7 = Present|Writable|User. */
int vmm_map_user_page(u64 va, u64 pa, u64 flags) {
    u64 pml4i, pdpti, pdi, pti;
    u64 *p4, *pdpt, *pd, *pt;
    u64 e;
    if (!g_pml4_pa || !g_pdpt_low_pa || (va & 0xFFF) || (pa & 0xFFF)) return 0;
    if (va >= (1ULL << 47)) return 0;
    pml4i = (va >> 39) & 0x1FF;
    pdpti = (va >> 30) & 0x1FF;
    pdi = (va >> 21) & 0x1FF;
    pti = (va >> 12) & 0x1FF;
    p4 = (u64 *)g_pml4_pa;
    e = p4[pml4i];
    if (!(e & 1ULL)) {
        u64 pdptpa = pmm_alloc_page();
        if (!pdptpa) return 0;
        p4[pml4i] = pdptpa | 0x7ULL;
        e = p4[pml4i];
    }
    pdpt = kpt(e);
    if ((pdpt[pdpti] & 0x80ULL) != 0) return 0; /* 1 GiB huge page */
    if (!(pdpt[pdpti] & 1ULL)) {
        u64 pdpa = pmm_alloc_page();
        if (!pdpa) return 0;
        pdpt[pdpti] = pdpa | 0x7ULL;
    }
    pd = kpt(pdpt[pdpti]);
    if ((pd[pdi] & 0x80ULL) != 0) return 0; /* 2 MiB huge page (low identity map) */
    if (!(pd[pdi] & 1ULL)) {
        u64 ptpa = pmm_alloc_page();
        if (!ptpa) return 0;
        pd[pdi] = ptpa | 0x7ULL;
    }
    pt = kpt(pd[pdi]);
    pt[pti] = (pa & ~0xFFFULL) | flags | 1ULL;
    invlpg(va);
    return 1;
}

u64 vmm_get_cr3(void) { return g_pml4_pa; }
u64 vmm_direct_base(void) { return DIRECT_MAP_BASE; }


/* Walk the 4 KiB user page-table chain for va in the low canonical user half
 * (0..128 TiB, PML4 entries 0..255).  Returns NULL if any level is absent, the
 * mapping is a supervisor huge page, or va is outside the user half. */
static u64 *vmm_user_pte(u64 va) {
    u64 pml4i, pdpti, pdi, pti;
    u64 *p4, *pdpt, *pd, *pt;
    u64 e;
    if (!g_pml4_pa || va >= (1ULL << 47)) return 0;
    pml4i = (va >> 39) & 0x1FF;
    pdpti = (va >> 30) & 0x1FF;
    pdi = (va >> 21) & 0x1FF;
    pti = (va >> 12) & 0x1FF;
    p4 = (u64 *)g_pml4_pa;
    e = p4[pml4i];
    if (!(e & 1ULL) || (e & 0x80ULL)) return 0;
    pdpt = kpt(e);
    e = pdpt[pdpti];
    if (!(e & 1ULL) || (e & 0x80ULL)) return 0;
    pd = kpt(e);
    e = pd[pdi];
    if (!(e & 1ULL) || (e & 0x80ULL)) return 0;
    pt = kpt(e);
    return &pt[pti];
}

int vmm_user_is_mapped(u64 va) {
    u64 *pte = vmm_user_pte(va & ~0xFFFULL);
    return pte && ((*pte & 1ULL) != 0);
}

u64 vmm_user_get_pte(u64 va) {
    u64 *pte = vmm_user_pte(va & ~0xFFFULL);
    return pte ? *pte : 0;
}

int vmm_user_set_flags(u64 va, u64 flags) {
    u64 *pte = vmm_user_pte(va & ~0xFFFULL);
    u64 keep;
    if (!pte || !(*pte & 1ULL)) return 0;
    keep = *pte & ~(0xFFFULL | (1ULL << 63));
    *pte = keep | (flags & (0xFFFULL | (1ULL << 63))) | 1ULL;
    invlpg(va & ~0xFFFULL);
    return 1;
}

int vmm_user_unmap_page(u64 va) {
    u64 *pte = vmm_user_pte(va & ~0xFFFULL);
    u64 pa;
    if (!pte || !(*pte & 1ULL)) return 0;
    /* Round 12 fix: strip the NX bit (bit 63) and all PTE flags before
     * returning the frame to the PMM.  Previously pa included 0x8000000000000000
     * for NX pages, so pmm_free_pages() computed an out-of-range page index
     * and leaked every decommitted page until physical memory ran out. */
    pa = *pte & 0x000FFFFFFFFFF000ULL;
    *pte = 0;
    invlpg(va & ~0xFFFULL);
    if (pa) pmm_free_page(pa);
    return 1;
}

/* ---- User VA reservation table (MEM_RESERVE / MEM_COMMIT / MEM_RELEASE) ---- */
#define MAX_USER_RESV 128
typedef struct { u64 base, size; } user_resv_t;
static user_resv_t g_user_resv[MAX_USER_RESV];

static int resv_overlap(u64 a, u64 asz, u64 b, u64 bsz) {
    return (a < b + bsz) && (b < a + asz);
}

/* Walk present page-table levels only; skips absent 1 GiB/2 MiB regions so a
 * 32 GiB VirtualAlloc(MEM_RESERVE) probe does not iterate 8 million pages. */
static int range_has_mapped_user(u64 base, u64 size) {
    u64 va = base & ~0xFFFULL;
    u64 end = base + size;
    if (end < base) return 1;
    while (va < end) {
        u64 pml4i = (va >> 39) & 0x1FF;
        u64 pdpti = (va >> 30) & 0x1FF;
        u64 pdi = (va >> 21) & 0x1FF;
        u64 e;
        u64 *p4, *pdpt, *pd, *pt;
        if (!g_pml4_pa) return 0;
        p4 = (u64 *)g_pml4_pa;
        e = p4[pml4i];
        if (!(e & 1ULL) || (e & 0x80ULL)) {
            va = ((va >> 39) + 1) << 39;
            continue;
        }
        pdpt = kpt(e);
        e = pdpt[pdpti];
        if (!(e & 1ULL)) {
            va = ((va >> 30) + 1) << 30;
            continue;
        }
        if (e & 0x80ULL) return 1;  /* present 1 GiB supervisor mapping */
        pd = kpt(e);
        e = pd[pdi];
        if (!(e & 1ULL)) {
            va = ((va >> 21) + 1) << 21;
            continue;
        }
        if (e & 0x80ULL) return 1;  /* present 2 MiB supervisor mapping */
        pt = kpt(e);
        {
            u64 chunk_end = ((va >> 21) + 1) << 21;
            if (chunk_end > end) chunk_end = end;
            while (va < chunk_end) {
                if (pt[(va >> 12) & 0x1FF] & 1ULL) return 1;
                va += 0x1000ULL;
            }
        }
    }
    return 0;
}

int vmm_user_range_reserved(u64 base, u64 size) {
    int i, j;
    u64 end = base + size;
    for (i = 0; i < MAX_USER_RESV; i++) {
        if (g_user_resv[i].size &&
            g_user_resv[i].base <= base && end <= g_user_resv[i].base + g_user_resv[i].size)
            return 1;
    }
    /* Or covered by multiple adjacent reservations */
    for (j = 0; j < 2; j++) {
        u64 cur = base;
        while (cur < end) {
            int found = 0;
            for (i = 0; i < MAX_USER_RESV; i++) {
                u64 rb = g_user_resv[i].base, re = rb + g_user_resv[i].size;
                if (g_user_resv[i].size && rb <= cur && cur < re) { cur = re; found = 1; break; }
            }
            if (!found) return 0;
        }
        return cur >= end;
    }
    return 0;
}

u64 vmm_user_reserve(u64 hint, u64 size) {
    u64 base, start, limit;
    int i, slot = -1;
    if (size > (1ULL << 47)) return 0;
    size = (size + 0xFFFULL) & ~0xFFFULL;
    if (!size) return 0;
    for (i = 0; i < MAX_USER_RESV; i++) if (!g_user_resv[i].size) { slot = i; break; }
    if (slot < 0) return 0;
    if (hint) {
        base = hint & ~0xFFFULL;
        if (base < 0x10000ULL || base + size < base || base + size > (1ULL << 47)) return 0;
        if (range_has_mapped_user(base, size)) return 0;
        for (i = 0; i < MAX_USER_RESV; i++)
            if (g_user_resv[i].size && resv_overlap(base, size, g_user_resv[i].base, g_user_resv[i].size))
                return 0;
    } else {
        /* Small allocations keep the legacy 0x50000000..0x5F000000 bump
         * window.  Large reservations (Edge PartitionAlloc asks for 32 GiB
         * with a random 32 GiB-aligned hint) search the 4 GiB..512 GiB arena
         * so they cannot exhaust the small-request window. */
        if (size <= 0x0F000000ULL) {
            start = 0x50000000ULL;
            limit = 0x5F000000ULL;
        } else {
            start = 0x100000000ULL;
            limit = 0x8000000000ULL;
        }
        base = start;
        for (;;) {
            int clash = 0;
            if (base + size < base || base + size > limit) { g_user_resv[slot].size = 0; return 0; }
            if (range_has_mapped_user(base, size)) clash = 1;
            for (i = 0; !clash && i < MAX_USER_RESV; i++)
                if (g_user_resv[i].size && resv_overlap(base, size, g_user_resv[i].base, g_user_resv[i].size))
                    clash = 1;
            if (!clash) break;
            base = (base + 0x100000ULL) & ~0xFFFFFULL;
        }
    }
    g_user_resv[slot].base = base;
    g_user_resv[slot].size = size;
    return base;
}

u64 vmm_user_commit(u64 base, u64 size, u64 flags) {
    u64 va, end = base + size;
    u64 mapped_start = 0;
    if ((base & 0xFFFULL) || size == 0) return 0;
    for (va = base; va < end; va += 0x1000ULL) {
        u64 *pte;
        if (vmm_user_is_mapped(va)) continue;
        (void)pte;
        {
            u64 pa = pmm_alloc_page();
            if (!pa || !vmm_map_user_page(va, pa, flags)) {
                u64 rollback;
                kprintf("[mm] COMMIT FAIL base=0x%llx size=0x%llx at va=0x%llx pa=0x%llx\n",
                        base, size, va, pa);
                if (pa) pmm_free_page(pa);
                /* Only roll back pages mapped by this call.  When the very
                 * first page fails, mapped_start is 0; the old unconditional
                 * loop then unmapped [0, va) including the process heap. */
                if (mapped_start) {
                    for (rollback = mapped_start; rollback < va; rollback += 0x1000ULL)
                        vmm_user_unmap_page(rollback);
                }
                return 0;
            }
            if (!mapped_start) mapped_start = va;
        }
    }
    return base;
}

/* Unmap present PTEs in [base, base+size) by walking page-table levels;
 * absent 1 GiB/2 MiB regions are skipped, so releasing a 32 GiB reservation
 * does not walk 8 million absent pages. */
static void vmm_user_unmap_range(u64 base, u64 size) {
    u64 va = base & ~0xFFFULL;
    u64 end = base + size;
    if (!g_pml4_pa || end < va) return;
    while (va < end) {
        u64 pml4i = (va >> 39) & 0x1FF;
        u64 pdpti = (va >> 30) & 0x1FF;
        u64 pdi = (va >> 21) & 0x1FF;
        u64 e;
        u64 *p4, *pdpt, *pd, *pt;
        if (pml4i >= 256) { va = ((va >> 39) + 1) << 39; continue; }
        p4 = (u64 *)g_pml4_pa;
        e = p4[pml4i];
        if (!(e & 1ULL)) { va = ((va >> 39) + 1) << 39; continue; }
        pdpt = kpt(e);
        e = pdpt[pdpti];
        if (!(e & 1ULL) || (e & 0x80ULL)) { va = ((va >> 30) + 1) << 30; continue; }
        pd = kpt(e);
        e = pd[pdi];
        if (!(e & 1ULL) || (e & 0x80ULL)) { va = ((va >> 21) + 1) << 21; continue; }
        pt = kpt(e);
        {
            u64 chunk_end = ((va >> 21) + 1) << 21;
            if (chunk_end > end) chunk_end = end;
            while (va < chunk_end) {
                u64 idx = (va >> 12) & 0x1FF;
                u64 p = pt[idx];
                if (p & 1ULL) {
                    u64 pa = p & 0x000FFFFFFFFFF000ULL;
                    pt[idx] = 0;
                    invlpg(va);
                    if (pa) pmm_free_page(pa);
                }
                va += 0x1000ULL;
            }
        }
    }
}

void vmm_user_release(u64 base, u64 size) {
    u64 end = base + size;
    int i;
    vmm_user_unmap_range(base, size);
    for (i = 0; i < MAX_USER_RESV; i++) {
        u64 rb, re;
        if (!g_user_resv[i].size) continue;
        rb = g_user_resv[i].base; re = rb + g_user_resv[i].size;
        if (!resv_overlap(base, size, rb, re)) continue;
        if (base <= rb && re <= end) { g_user_resv[i].size = 0; }
        else if (base <= rb && end < re) { g_user_resv[i].base = end; g_user_resv[i].size = re - end; }
        else if (rb < base && end >= re) { g_user_resv[i].size = base - rb; }
        else {
            /* free hole in the middle: keep prefix, add suffix in a free slot */
            int j, slot = -1;
            for (j = 0; j < MAX_USER_RESV; j++) if (!g_user_resv[j].size) { slot = j; break; }
            g_user_resv[i].size = base - rb;
            if (slot >= 0) { g_user_resv[slot].base = end; g_user_resv[slot].size = re - end; }
        }
    }
}

/* Allocate and map `pages` fresh 4 KiB user pages. If hint != 0 it must be
 * page-aligned and completely unmapped; otherwise search from a bump cursor
 * inside 0x50000000..0x5F000000. Returns VA or 0 on failure. */
u64 vmm_user_alloc_pages(u64 hint, u64 pages, u64 flags) {
    static u64 cursor = 0x50000000ULL;
    u64 base, i, j;
    if (pages == 0 || pages > 0x40000ULL) return 0;
    if (hint) {
        if (hint & 0xFFFULL) return 0;
        if (hint + pages * 0x1000ULL > (1ULL << 39)) return 0;
        for (i = 0; i < pages; i++) {
            if (vmm_user_is_mapped(hint + i * 0x1000ULL)) return 0;
        }
        base = hint;
    } else {
        if (cursor < 0x50000000ULL || cursor >= 0x5F000000ULL) cursor = 0x50000000ULL;
        base = (cursor + 0xFFFULL) & ~0xFFFULL;
        for (;;) {
            int free_run = 1;
            if (base + pages * 0x1000ULL > 0x5F000000ULL) {
                base = 0x50000000ULL;
            }
            for (j = 0; j < pages; j++) {
                if (vmm_user_is_mapped(base + j * 0x1000ULL)) { free_run = 0; break; }
            }
            if (free_run) {
                int ri;
                for (ri = 0; ri < MAX_USER_RESV; ri++)
                    if (g_user_resv[ri].size && resv_overlap(base, pages * 0x1000ULL, g_user_resv[ri].base, g_user_resv[ri].size)) { free_run = 0; break; }
            }
            if (free_run) break;
            base += pages * 0x1000ULL;
            if (base >= 0x5F000000ULL) base = 0x50000000ULL;
            if (base == ((cursor + 0xFFFULL) & ~0xFFFULL)) return 0;
        }
        cursor = base + pages * 0x1000ULL;
    }
    for (i = 0; i < pages; i++) {
        u64 pa = pmm_alloc_page();
        if (!pa || !vmm_map_user_page(base + i * 0x1000ULL, pa, flags)) {
            /* rollback */
            for (j = 0; j < i; j++) vmm_user_unmap_page(base + j * 0x1000ULL);
            return 0;
        }
    }
    return base;
}

/* ---- Kernel heap: first-fit free-list allocator over a contiguous PMM arena ---- */
typedef struct heap_block {
    u64 size;              /* payload bytes */
    struct heap_block *next;
    u64 free;
    u64 magic;
} heap_block_t;

#define HEAP_MAGIC 0x4E54313048454150ULL /* "NT10HEAP" */
#define HEAP_PAGES 1024ULL               /* 4 MiB */

void heap_init(void) {
    u64 pa = pmm_alloc_pages(HEAP_PAGES);
    heap_block_t *b;
    if (!pa) {
        kprintf("[mm] HEAP: contiguous %llu-page allocation FAILED\n", HEAP_PAGES);
        return;
    }
    g_heap_base = pa;
    g_heap_size = HEAP_PAGES * PAGE_SIZE;
    g_heap_used_blocks = 0;
    b = (heap_block_t *)pa;
    b->size = g_heap_size - sizeof(heap_block_t);
    b->next = 0;
    b->free = 1;
    b->magic = HEAP_MAGIC;
    kprintf("[mm] HEAP: arena 0x%llx size=%llu KiB\n", pa, g_heap_size >> 10);
}

void *kmalloc(u64 size) {
    heap_block_t *b;
    if (!g_heap_base || size == 0) return 0;
    size = (size + 15) & ~15ULL;
    for (b = (heap_block_t *)g_heap_base; b; b = b->next) {
        if (b->magic != HEAP_MAGIC) break;
        if (b->free && b->size >= size) {
            if (b->size >= size + sizeof(heap_block_t) + 32) {
                heap_block_t *nb = (heap_block_t *)((u8 *)b + sizeof(heap_block_t) + size);
                nb->size = b->size - size - sizeof(heap_block_t);
                nb->next = b->next;
                nb->free = 1;
                nb->magic = HEAP_MAGIC;
                b->size = size;
                b->next = nb;
            }
            b->free = 0;
            g_heap_used_blocks++;
            return (u8 *)b + sizeof(heap_block_t);
        }
    }
    return 0;
}

void kfree(void *ptr) {
    heap_block_t *b;
    if (!ptr) return;
    b = (heap_block_t *)((u8 *)ptr - sizeof(heap_block_t));
    if (b->magic != HEAP_MAGIC || b->free) return;
    b->free = 1;
    if (g_heap_used_blocks) g_heap_used_blocks--;
    while (b->next && b->next->free) {
        heap_block_t *n = b->next;
        b->size += sizeof(heap_block_t) + n->size;
        b->next = n->next;
    }
}

u64 heap_used_blocks(void) { return g_heap_used_blocks; }

u64 heap_free_bytes(void) {
    heap_block_t *b;
    u64 total = 0;
    for (b = (heap_block_t *)g_heap_base; b; b = b->next) {
        if (b->free) total += b->size;
    }
    return total;
}
