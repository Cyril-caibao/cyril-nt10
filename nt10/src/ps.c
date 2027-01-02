/* ps.c — minimal NT10 user execution environment: TEB, PEB, KUSER_SHARED_DATA.
 * These are the structures stock Windows x64 ntdll/CRT expect at fixed user
 * addresses (GS:[0x60] -> PEB, 0x7FFE0000 -> KUSER_SHARED_DATA). */
#include "nt10.h"
#include "apiset_tbl.h"

#define NT10_TEB_VA    0x7FFDE000ULL
#define NT10_PEB_VA    0x7FFC0000ULL
#define NT10_KUSER_VA  0x7FFE0000ULL
#define NT10_NLS_STUB_VA 0x7FF00000ULL
#define NT10_NLS_LOCALE_VA 0x6F000000ULL
u64 g_nls_locale_va = 0;
u64 g_nls_locale_size = 0;
static const u8 *g_cmdline_blob = 0;
static u64 g_cmdline_blob_size = 0;

void ps_set_cmdline_blob(u64 blob, u64 size) {
    g_cmdline_blob = (const u8 *)blob;
    g_cmdline_blob_size = size;
    if (blob && size) {
        char tmp[160]; u64 n = 0;
        while (n < size && n + 1 < sizeof(tmp) && g_cmdline_blob[n] &&
               g_cmdline_blob[n] != '\r' && g_cmdline_blob[n] != '\n') {
            tmp[n] = (char)g_cmdline_blob[n]; n++;
        }
        tmp[n] = 0;
        kprintf("[ps] cmdline.txt blob=0x%llx/%llu text=%s\n", blob, size, tmp);
    } else {
        kprintf("[ps] cmdline.txt absent -> built-in python command\n");
    }
}

static u64 g_teb_va;
static u64 g_peb_va = NT10_PEB_VA;
static u64 g_kuser_va = NT10_KUSER_VA;
static volatile int g_kuser_ready;

static void wr16(u64 addr, u16 v) { *(volatile u16 *)addr = v; }
static void wr8(u64 addr, u8 v) { *(volatile u8 *)addr = v; }
static void wr32(u64 addr, u32 v) { *(volatile u32 *)addr = v; }
static void wr64(u64 addr, u64 v) { *(volatile u64 *)addr = v; }


#define NT10_LDR_VA    0x7FFD0000ULL
#define NT10_LDR_PAGES 4ULL
#define NT10_DDAG_VA   0x7FFA0000ULL
#define NT10_APISET_VA 0x7FFB0000ULL
#define NT10_APISET_PAGES 16ULL

static u32 rd32p(u64 a) { return *(volatile u32 *)a; }
static u64 rd64p(u64 a) { return *(volatile u64 *)a; }

static int ps_starts_ci(const char *s, const char *prefix) {
    while (*prefix) {
        char a = *s++, b = *prefix++;
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (!a || a != b) return 0;
    }
    return 1;
}

static int ps_ieq_python(const char *name) {
    return ps_starts_ci(name, "python.exe") && name[10] == 0;
}

static u32 ps_hash_basename(const char *name) {
    u32 h = 0;
    while (*name) {
        u16 c = (u8)*name++;
        if (c >= 'a' && c <= 'z') c -= 0x20;
        h = h * 0x1003fU + c;
    }
    return h;
}

static u32 ascii_to_utf16(u64 dst, const char *s) {
    u32 n = 0;
    while (s[n]) {
        wr16(dst + (u64)n * 2, (u16)(u8)s[n]);
        n++;
    }
    wr16(dst + (u64)n * 2, 0);
    return n * 2;
}

static void list_head_init(u64 head) {
    wr64(head + 0, head);
    wr64(head + 8, head);
}

static void list_append(u64 head, u64 node) {
    u64 prev = rd64p(head + 8);
    wr64(prev + 0, node);    /* prev->Flink = node */
    wr64(node + 8, head);    /* node->Blink = head */
    wr64(head + 8, node);    /* head->Blink = node */
}

/* Build PEB->Ldr (PEB_LDR_DATA + LDR_DATA_TABLE_ENTRY list for every mapped module). */
static void ps_build_loader_data(u64 peb) {
    u64 ldr, ent_base, str, i;
    u32 n = pe_module_count();
    if (n > 48) n = 48;
    if (!vmm_user_alloc_pages(NT10_LDR_VA, NT10_LDR_PAGES, 0x7ULL | (1ULL << 63))) {
        kprintf("[ps] PEB.Ldr mapping FAILED\n");
        return;
    }
    ldr = NT10_LDR_VA;
    memset((void *)ldr, 0, NT10_LDR_PAGES * 0x1000ULL);
    if (!vmm_user_alloc_pages(NT10_DDAG_VA, 1, 0x7ULL | (1ULL << 63))) {
        kprintf("[ps] Ddag node page mapping FAILED\n");
        return;
    }
    memset((void *)NT10_DDAG_VA, 0, 0x1000);
    for (i = 0; i < 48; i++) wr32(NT10_DDAG_VA + i * 0x40ULL + 0x18, 0xFFFFFFFFU);
    wr32(ldr + 0x00, 0x58);          /* Length */
    *(volatile u8 *)(ldr + 0x04) = 1;/* Initialized */
    list_head_init(ldr + 0x10);      /* InLoadOrderModuleList */
    list_head_init(ldr + 0x20);      /* InMemoryOrderModuleList */
    list_head_init(ldr + 0x30);      /* InInitializationOrderModuleList */
    ent_base = ldr + 0x100;
    str = ent_base + (u64)n * 0x140ULL;
    str = (str + 7ULL) & ~7ULL;
    for (i = 0; i < n; i++) {
        const char *name = 0;
        u64 base = 0, size = 0, entry = 0, e, buf;
        char full[128];
        u32 k = 0, bytes;
        if (!pe_module_get((u32)i, &name, &base, &size, &entry)) break;
        e = ent_base + i * 0x140ULL;
        wr64(e + 0x30, base);            /* DllBase */
        wr64(e + 0x38, entry);           /* EntryPoint */
        wr32(e + 0x40, (u32)size);       /* SizeOfImage */
        wr16(e + 0x6C, 0xFFFF);          /* LoadCount (static) */
        wr64(e + 0x98, NT10_DDAG_VA + i * 0x40ULL); /* DdagNode */
        wr32(e + 0x108, ps_hash_basename(name));    /* BaseNameHashValue */
        /* NodeModuleLink (+0xA0) <-> DdagNode.Modules list (DdagNode +0x00) */
        wr64(e + 0xA0, NT10_DDAG_VA + i * 0x40ULL);
        wr64(e + 0xA8, NT10_DDAG_VA + i * 0x40ULL);
        wr64(NT10_DDAG_VA + i * 0x40ULL + 0x00, e + 0xA0);
        wr64(NT10_DDAG_VA + i * 0x40ULL + 0x08, e + 0xA0);
        wr32(NT10_DDAG_VA + i * 0x40ULL + 0x38, 9); /* State = LdrDdagStateActive(9) */
        /* BaseDllName (+0x58): UTF-16 module name */
        buf = str;
        bytes = ascii_to_utf16(buf, name);
        str += (bytes + 2ULL + 7ULL) & ~7ULL;
        wr16(e + 0x58, (u16)bytes);
        wr16(e + 0x5A, (u16)(bytes + 2));
        wr64(e + 0x60, buf);
        if (ps_ieq_python(name)) {
            u64 ntd = pe_find_module("ntdll.dll");
            if (ntd) {
                wr64(ntd + 0x16c0c8ULL, e); /* LdrpImageEntry */
                kprintf("[ps] ntdll LdrpImageEntry=0x%llx (%s)\n", e, name);
            }
        }
        /* FullDllName (+0x48) */
        if (ps_starts_ci(name, "python") || ps_starts_ci(name, "vcruntime"))
            for (k = 0; "C:\\Python312\\"[k]; k++) full[k] = "C:\\Python312\\"[k];
        else
            for (k = 0; "C:\\Windows\\System32\\"[k]; k++) full[k] = "C:\\Windows\\System32\\"[k];
        {
            const char *nn = name;
            while (*nn) full[k++] = *nn++;
        }
        full[k] = 0;
        buf = str;
        bytes = ascii_to_utf16(buf, full);
        str += (bytes + 2ULL + 7ULL) & ~7ULL;
        wr16(e + 0x48, (u16)bytes);
        wr16(e + 0x4A, (u16)(bytes + 2));
        wr64(e + 0x50, buf);
        list_append(ldr + 0x10, e + 0x00); /* InLoadOrderLinks */
        list_append(ldr + 0x20, e + 0x10); /* InMemoryOrderLinks */
        if (!ps_ieq_python(name)) list_append(ldr + 0x30, e + 0x20);
    }
    /* ntdll internal LdrpHashTable (32 buckets) + minimal LDR_DDAG_NODE */
    {
        u64 ntdll = pe_find_module("ntdll.dll");

        if (ntdll) {
            u64 table = ntdll + 0x16c140ULL;
            u32 b;
            for (b = 0; b < 32; b++) {
                wr64(table + b * 0x10ULL + 0, table + b * 0x10ULL);
                wr64(table + b * 0x10ULL + 8, table + b * 0x10ULL);
            }
            for (i = 0; i < n; i++) {
                u64 e = ent_base + i * 0x140ULL;
                u32 h = rd32p(e + 0x108);
                u64 head = table + (u64)(h & 0x1FU) * 0x10ULL;
                u64 node = e + 0x70ULL;
                u64 first = rd64p(head);
                wr64(node + 0, first);
                wr64(node + 8, head);
                wr64(first + 8, node);
                wr64(head + 0, node);
            }
            /* Initialize ntdll loader work-queue globals normally set up by LdrpInitializeProcess. */
            {
                u64 cs = ntdll + 0x16c3c0ULL; /* LdrpWorkQueueLock */
                wr32(cs + 0x08, 0xFFFFFFFFU); /* LockCount = -1 (unowned, initialized) */
                wr32(cs + 0x0C, 0);
                wr64(cs + 0x10, 0);
                wr64(cs + 0x18, 0);
                wr32(cs + 0x20, 0);
                /* LdrpWorkQueue (0x16c3f0) and LdrpRetryQueue (0x16c3a0) empty list heads */
                wr64(ntdll + 0x16c3f0ULL, ntdll + 0x16c3f0ULL);
                wr64(ntdll + 0x16c3f8ULL, ntdll + 0x16c3f0ULL);
                wr64(ntdll + 0x16c3a0ULL, ntdll + 0x16c3a0ULL);
                wr64(ntdll + 0x16c3a8ULL, ntdll + 0x16c3a0ULL);
                wr32(ntdll + 0x16c3e8ULL, 0); /* LdrpWorkInProgress */
                /* LdrpEnclaveList (0x16cbd0) empty list head */
                wr64(ntdll + 0x16cbd0ULL, ntdll + 0x16cbd0ULL);
                wr64(ntdll + 0x16cbd8ULL, ntdll + 0x16cbd0ULL);
                /* RtlpFlsData sentinel list (0x16d338/0x16d340): normally set by
                 * ntdll LdrpInitializeProcess; RtlFlsSetValue dereferences the
                 * tail pointer on the first FLS use (CPython 3.12 lock/FLS init). */
                wr64(ntdll + 0x16d338ULL, ntdll + 0x16d338ULL);
                wr64(ntdll + 0x16d340ULL, ntdll + 0x16d338ULL);
                /* Thread-shutdown TLS/module callback lists (0x16c4d0/0x16c4e0/
                 * 0x16c4f0): LdrpInitializeProcess normally links these; the
                 * RtlExitUserThread -> LdrShutdownThread path walks 0x16c4f8
                 * as a LIST_ENTRY head and faults on NULL when a ring3 worker
                 * thread exits.  Initialize them as valid empty lists. */
                wr64(ntdll + 0x16c4d0ULL, ntdll + 0x16c4d0ULL);
                wr64(ntdll + 0x16c4d8ULL, ntdll + 0x16c4d0ULL);
                wr64(ntdll + 0x16c4e0ULL, ntdll + 0x16c4e0ULL);
                wr64(ntdll + 0x16c4e8ULL, ntdll + 0x16c4e0ULL);
                wr64(ntdll + 0x16c4f0ULL, ntdll + 0x16c4f0ULL);
                wr64(ntdll + 0x16c4f8ULL, ntdll + 0x16c4f0ULL);
                wr32(ntdll + 0x16c4c0ULL, 0x58);
                wr8(ntdll + 0x16c4c4ULL, 0);
                /* 0x16c508 is the loader "initial thread/process setup done"
                 * byte set by ntdll's own startup path.  Leaving it 0 makes
                 * every Rtlp heap validation call ntdll!0x108180, which
                 * compares the ProcessCookie returned by NtQueryInformationProcess
                 * against the cached transform at ntdll+0x16d204 that only
                 * LdrpInitializeProcess initializes; mismatch raises a false
                 * STATUS_HEAP_CORRUPTION (0xC0000374) on ring3 worker exit. */
                wr8(ntdll + 0x16c508ULL, 1);
                wr64(ntdll + 0x16c510ULL, 0x104); /* initial thread id */
                /* Cached ProcessCookie transform for syscall.c's cookie
                 * 0x5A17C0DE (same transform as ntdll!0x108108). */
                wr32(ntdll + 0x16d204ULL, 0x2A54701BU);
                /* RtlExitUserThread -> LdrShutdownThread ends with a direct
                 * call to RtlpFreeThreadTlsVector (ntdll+0x704b8).  NT10
                 * allocates per-thread TLS blocks/TEB from its ring3 bump
                 * pool rather than via ntdll RtlAllocateHeap, and that
                 * routine expects a 0x10-byte ntdll-heap header at
                 * vec-0x10 plus heap-freed blocks.  Skip the direct call
                 * (5-byte NOP at ntdll+0x17660) so ring3 worker thread exit
                 * reaches NtTerminateThread cleanly; the per-thread TLS
                 * pool is reclaimed with the thread slot in a later round. */
                {
                    u32 ni;
                    for (ni = 0; ni < 5; ni++) wr8(ntdll + 0x17660ULL + ni, 0x90);
                }
                /* Initialize other ntdll loader/process critical sections normally set by LdrpInitializeProcess. */
                {
                    static const u32 cs_offs[] = {
                        0x16c0e0U, /* FastPebLock (RTL_CRITICAL_SECTION) */
                        0x16cbe0U  /* LdrpEnclaveListLock (RTL_CRITICAL_SECTION) */
                        /* Note: LdrpMrdataLock/LdrpTlsLock/LdrpPathLock/LdrpForkActiveLock/
                         * RtlCriticalSectionLock are SRWLOCKs; zero is already unlocked. */
                    };
                    u32 ci;
                    for (ci = 0; ci < sizeof(cs_offs)/sizeof(cs_offs[0]); ci++) {
                        u64 pcs = ntdll + cs_offs[ci];
                        wr32(pcs + 0x08, 0xFFFFFFFFU);
                        wr32(pcs + 0x0C, 0);
                        wr64(pcs + 0x10, 0);
                        wr64(pcs + 0x18, 0);
                    }
                }
                wr64(ntdll + 0x16c380ULL, 0); /* LdrpLoadCompleteEvent */
                wr64(ntdll + 0x16c3b0ULL, 0); /* LdrpWorkCompleteEvent */
            }
            /* Populate ntdll's module address-range table used by RtlPcToFileHeader
             * (count at ntdll+0x181500, entries at ntdll+0x181510, 0x18 bytes each:
             * {u64 flags/aux, u64 base, u32 size, u32 pad}).  Entry 0 is probed
             * directly by RtlPcToFileHeader; the rest are binary searched. */
            {
                u64 bases[48], sizes[48];
                u32 mc = pe_module_count(), mi, mj;
                if (mc > 48) mc = 48;
                for (mi = 0; mi < mc; mi++) {
                    const char *mn = 0; u64 mb = 0, ms = 0, me = 0;
                    if (!pe_module_get(mi, &mn, &mb, &ms, &me)) { mc = mi; break; }
                    bases[mi] = mb; sizes[mi] = ms;
                }
                for (mi = 0; mi < mc; mi++) {
                    for (mj = mi + 1; mj < mc; mj++) {
                        if (bases[mj] < bases[mi]) {
                            u64 t = bases[mi]; bases[mi] = bases[mj]; bases[mj] = t;
                            t = sizes[mi]; sizes[mi] = sizes[mj]; sizes[mj] = t;
                        }
                    }
                }
                for (mi = 0; mi < mc; mi++) {
                    u64 ent = ntdll + 0x181510ULL + (u64)mi * 0x18ULL;
                    wr64(ent + 0x00, 0);
                    wr64(ent + 0x08, bases[mi]);
                    wr32(ent + 0x10, (u32)sizes[mi]);
                    wr32(ent + 0x14, 0);
                }
                wr32(ntdll + 0x181500ULL, mc);
                kprintf("[ps] RtlPcToFileHeader ranges: count=%u first=%llx size=%llx\n",
                        mc, mc ? bases[0] : 0ULL, mc ? sizes[0] : 0ULL);
            }
            kprintf("[ps] ntdll LdrpHashTable@0x%llx initialized (%llu entries inserted)\n", table, (u64)n);
        }
    }
    wr64(peb + 0x18, ldr);
    kprintf("[ps] PEB.Ldr=0x%llx (%llu modules, LDR_DATA_TABLE_ENTRY)\n", ldr, (u64)n);
}

/* Minimal static TLS support for mapped PE modules: allocate a TEB
 * ThreadLocalStoragePointer vector, assign _tls_index values, and copy each
 * module's TLS raw template into a per-module zero-padded block. */
static void ps_init_static_tls(u64 teb) {
    const u64 tls_vec_va = 0x7FF80000ULL;
    u64 cursor = 0x7E000000ULL;
    u32 index = 0, i, n = pe_module_count();
    if (!vmm_user_alloc_pages(tls_vec_va, 1, 0x7ULL | (1ULL << 63))) {
        kprintf("[ps] TLS vector mapping FAILED\n");
        return;
    }
    memset((void *)tls_vec_va, 0, 0x1000);
    for (i = 0; i < n && index < 64; i++) {
        const char *name = 0; u64 base = 0, size = 0, entry = 0;
        u64 lfanew, opt, tls, start, end, idxva;
        u32 tls_rva, zero, raw_size, total, pages;
        if (!pe_module_get(i, &name, &base, &size, &entry)) break;
        lfanew = rd32p(base + 0x3c);
        opt = base + lfanew + 0x18;
        if (rd32p(base + lfanew) != 0x00004550U || *(volatile u16 *)opt != 0x20b) continue;
        tls_rva = rd32p(opt + 0x70 + 9 * 8);
        if (!tls_rva) continue;
        tls = base + tls_rva;
        start = rd64p(tls + 0x00);
        end = rd64p(tls + 0x08);
        idxva = rd64p(tls + 0x10);
        zero = rd32p(tls + 0x20);
        raw_size = (end > start && end - start < 0x10000ULL) ? (u32)(end - start) : 0;
        total = raw_size + zero;
        if (total == 0) total = 8;
        pages = (total + 0xFFFU) / 0x1000U;
        if (!vmm_user_alloc_pages(cursor, pages, 0x7ULL | (1ULL << 63))) {
            kprintf("[ps] TLS block mapping FAILED for %s\n", name);
            continue;
        }
        memset((void *)cursor, 0, (u64)pages * 0x1000ULL);
        if (raw_size && start >= 0x10000ULL && start + raw_size < (1ULL << 39))
            memcpy((void *)cursor, (const void *)start, raw_size);
        if (idxva >= 0x10000ULL && idxva < (1ULL << 39)) *(volatile u32 *)idxva = index;
        wr64(tls_vec_va + (u64)index * 8ULL, cursor);
        kprintf("[ps] TLS[%u] %s idxva=0x%llx raw=%u zero=%u block=0x%llx\n",
                index, name, idxva, raw_size, zero, cursor);
        cursor += (u64)pages * 0x1000ULL;
        index++;
    }
    wr64(teb + 0x58, tls_vec_va);
    kprintf("[ps] TEB.ThreadLocalStoragePointer=0x%llx (%u static TLS modules)\n", tls_vec_va, index);
}

/* Round 41: per-thread static TLS for NtCreateThreadEx user threads.
 * The main thread already assigned each module's _tls_index during
 * ps_init_static_tls(); new threads reuse those slot indices and get their own
 * vector + copied raw TLS templates. */
static u64 ps_init_new_thread_tls(u64 teb) {
    u64 vec = 0;
    u32 i, n = pe_module_count(), maxidx = 0;
    vec = vmm_user_alloc_pages(0, 1, 0x7ULL | (1ULL << 63));
    if (!vec) {
        kprintf("[ps] new-thread TLS vector mapping FAILED\n");
        return 0;
    }
    memset((void *)vec, 0, 0x1000);
    for (i = 0; i < n && i < 64; i++) {
        const char *name = 0; u64 base = 0, size = 0, entry = 0;
        u64 lfanew, opt, tls, start, end, idxva;
        u32 tls_rva, zero, raw_size, total, pages, index;
        if (!pe_module_get(i, &name, &base, &size, &entry)) break;
        lfanew = rd32p(base + 0x3c);
        opt = base + lfanew + 0x18;
        if (rd32p(base + lfanew) != 0x00004550U || *(volatile u16 *)opt != 0x20b) continue;
        tls_rva = rd32p(opt + 0x70 + 9 * 8);
        if (!tls_rva) continue;
        tls = base + tls_rva;
        start = rd64p(tls + 0x00);
        end = rd64p(tls + 0x08);
        idxva = rd64p(tls + 0x10);
        zero = rd32p(tls + 0x20);
        raw_size = (end > start && end - start < 0x10000ULL) ? (u32)(end - start) : 0;
        total = raw_size + zero;
        if (total == 0) total = 8;
        pages = (total + 0xFFFU) / 0x1000U;
        index = (idxva >= 0x10000ULL && idxva < (1ULL << 39)) ? *(volatile u32 *)idxva : i;
        if (index >= 64) continue;
        {
            u64 block = vmm_user_alloc_pages(0, pages, 0x7ULL | (1ULL << 63));
            if (!block) {
                kprintf("[ps] new-thread TLS block FAILED for %s\n", name);
                continue;
            }
            memset((void *)block, 0, (u64)pages * 0x1000ULL);
            if (raw_size && start >= 0x10000ULL && start + raw_size < (1ULL << 39))
                memcpy((void *)block, (const void *)start, raw_size);
            wr64(vec + (u64)index * 8ULL, block);
            if (index + 1 > maxidx) maxidx = index + 1;
        }
    }
    wr64(teb + 0x58, vec);
    kprintf("[ps] new-thread TLS teb=0x%llx vec=0x%llx slots=%u\n", teb, vec, maxidx);
    return vec;
}

/* Round 41: allocate/initialize the TEB (+static TLS) for a new user thread. */
u64 ps_init_new_thread_teb(u64 teb, u64 stack_base, u64 stack_limit, u32 user_tid) {
    u64 i;
    memset((void *)teb, 0, 0x2000);
    wr64(teb + 0x08, stack_base);
    wr64(teb + 0x10, stack_limit);
    wr64(teb + 0x30, teb);
    wr64(teb + 0x40, 0x100);           /* UniqueProcess */
    wr64(teb + 0x48, user_tid);        /* UniqueThread */
    wr64(teb + 0x60, ps_get_peb());
    wr32(teb + 0x68, 0);               /* LastErrorValue */
    for (i = 0; i < 0x28; i += 8) wr64(teb + 0x290 + i, 0);
    /* RtlFreeThreadActivationContextStack walks the embedded list at +8 as
     * a LIST_ENTRY and RtlFreeActivationContextStack faults on a NULL link. */
    wr64(teb + 0x298, teb + 0x298);
    wr64(teb + 0x2a0, teb + 0x298);
    wr64(teb + 0x2c8, teb + 0x290);
    wr64(teb + 0x1478, stack_limit);   /* DeallocationStack */
    for (i = 0; i < 64; i++) wr64(teb + 0x1480 + i * 8, 0);
    (void)ps_init_new_thread_tls(teb);
    return teb;
}

/* Synthesize a Windows 10 API_SET_NAMESPACE (v6) in user memory from the
 * api-ms-win-* contract names found in the original module import tables. */
typedef struct { u32 hash; u32 idx; } apiset_hash_ent_t;

static void ps_build_apiset_map(u64 peb) {
    u64 base;
    u32 n = (u32)G_API_SET_NAMES_COUNT;
    u32 i, j, h = 0;
    u32 entries_off = 0x20;
    u32 hash_off, val_off, str_off;
    apiset_hash_ent_t hs[512];
    if (n > 512) n = 512;
    if (!vmm_user_alloc_pages(NT10_APISET_VA, NT10_APISET_PAGES, 0x7ULL | (1ULL << 63))) {
        kprintf("[ps] ApiSetMap mapping FAILED\n");
        return;
    }
    base = NT10_APISET_VA;
    memset((void *)base, 0, NT10_APISET_PAGES * 0x1000ULL);
    hash_off = entries_off + n * 24;
    val_off = hash_off + n * 8;
    val_off = (val_off + 7) & ~7U;
    str_off = val_off + n * 20;
    str_off = (str_off + 7) & ~7U;
    for (i = 0; i < n; i++) {
        const char *name = g_api_set_names[i];
        u32 len = 0, last_hyphen = 0, prefix_chars, k;
        u32 hash = 0;
        u32 name_off, val_entry_off, host_off, host_len, val_off_str;
        const char *host = ps_starts_ci(name, "api-ms-win-crt-") ? "ucrtbase.dll" :
                           (ps_starts_ci(name, "api-ms-win-downlevel-shell32-") ? "shell32.dll" : "KernelBase.dll");
        while (name[len]) {
            if (name[len] == '-') last_hyphen = len;
            len++;
        }
        if (last_hyphen == 0) continue;
        prefix_chars = last_hyphen; /* chars before last hyphen */
        for (k = 0; k < prefix_chars; k++) {
            u32 c = (u8)name[k];
            if (c >= 'A' && c <= 'Z') c += 32;
            hash = hash * 65599U + c;
        }
        /* full UTF-16 name */
        name_off = str_off;
        str_off += ascii_to_utf16(base + name_off, name) + 2;
        str_off = (str_off + 7) & ~7U;
        /* host UTF-16 name */
        host_off = str_off;
        host_len = ascii_to_utf16(base + host_off, host);
        str_off += host_len + 2;
        str_off = (str_off + 7) & ~7U;
        val_off_str = host_off;
        val_entry_off = val_off + h * 20;
        /* API_SET_NAMESPACE_ENTRY (24 bytes) */
        wr32(base + entries_off + h * 24 + 0x00, 0);            /* Flags */
        wr32(base + entries_off + h * 24 + 0x04, name_off);     /* NameOffset */
        wr32(base + entries_off + h * 24 + 0x08, len * 2);      /* NameLength */
        wr32(base + entries_off + h * 24 + 0x0C, prefix_chars * 2); /* HashNameLength */
        wr32(base + entries_off + h * 24 + 0x10, val_entry_off); /* DataOffset */
        wr32(base + entries_off + h * 24 + 0x14, 1);            /* Count */
        /* API_SET_VALUE_ENTRY (20 bytes) */
        wr32(base + val_entry_off + 0x00, 0);
        wr32(base + val_entry_off + 0x04, 0);
        wr32(base + val_entry_off + 0x08, 0);
        wr32(base + val_entry_off + 0x0C, val_off_str);
        wr32(base + val_entry_off + 0x10, host_len);
        hs[h].hash = hash;
        hs[h].idx = h;
        h++;
    }
    n = h;
    /* sort hash entries ascending by hash */
    for (i = 1; i < n; i++) {
        apiset_hash_ent_t t = hs[i];
        j = i;
        while (j > 0 && hs[j - 1].hash > t.hash) { hs[j] = hs[j - 1]; j--; }
        hs[j] = t;
    }
    for (i = 0; i < n; i++) {
        wr32(base + hash_off + i * 8 + 0, hs[i].hash);
        wr32(base + hash_off + i * 8 + 4, hs[i].idx);
    }
    /* header API_SET_NAMESPACE */
    wr32(base + 0x00, 6);            /* Version */
    wr32(base + 0x04, str_off);      /* Size */
    wr32(base + 0x08, 0);            /* Flags */
    wr32(base + 0x0C, n);            /* Count */
    wr32(base + 0x10, entries_off);  /* EntryOffset */
    wr32(base + 0x14, hash_off);     /* HashOffset */
    wr32(base + 0x18, 65599);        /* HashFactor */
    wr64(peb + 0x68, base);
    kprintf("[ps] PEB.ApiSetMap=0x%llx (entries=%llu, hashFactor=65599, v6)\n", base, (u64)n);
}

void ps_set_nls_blob(u64 blob, u64 size) {
    u64 pages, i;
    if (!blob || !size || size > 0x400000ULL) {
        kprintf("[ps] NLS locale blob invalid (blob=0x%llx size=%llu)\n", blob, (u64)size);
        return;
    }
    pages = (size + 0xFFFULL) >> 12;
    if (!vmm_user_alloc_pages(NT10_NLS_LOCALE_VA, pages, 0x7ULL | (1ULL << 63))) {
        kprintf("[ps] NLS locale mapping FAILED at 0x%llx\n", (u64)NT10_NLS_LOCALE_VA);
        return;
    }
    for (i = 0; i < size; i++) ((volatile u8 *)NT10_NLS_LOCALE_VA)[i] = ((const u8 *)blob)[i];
    g_nls_locale_va = NT10_NLS_LOCALE_VA;
    g_nls_locale_size = size;
    kprintf("[ps] mapped locale.nls blob @0x%llx (%llu bytes, %llu pages)\n",
            g_nls_locale_va, size, pages);
}

static char g_cmdline_override[1536];
static int g_has_cmdline_override = 0;

void ps_set_cmdline_override(const char *s, u64 len) {
    u64 i;
    if (!s || !len) { g_has_cmdline_override = 0; return; }
    if (len >= sizeof(g_cmdline_override)) len = sizeof(g_cmdline_override) - 1;
    for (i = 0; i < len && s[i]; i++) {
        char c = s[i];
        if (c == '\r' || c == '\n') break;
        g_cmdline_override[i] = c;
    }
    g_cmdline_override[i] = 0;
    g_has_cmdline_override = (i > 0);
    kprintf("[ps] custom cmdline override (%llu bytes): %s\n", i, g_cmdline_override);
}

void ps_init_user_environment(u64 image_base, u64 stack_base, u64 stack_limit) {
    u64 teb = NT10_TEB_VA, peb = NT10_PEB_VA, kuser = NT10_KUSER_VA;
    u64 i;
    /* TEB needs two pages (DeallocationStack/TlsSlots live around +0x1478). */
    if (!vmm_user_alloc_pages(teb, 2, 0x7ULL | (1ULL << 63))) {
        kprintf("[ps] TEB mapping FAILED at 0x%llx\n", teb);
        g_teb_va = 0;
        return;
    }
    if (!vmm_user_alloc_pages(peb, 2, 0x7ULL | (1ULL << 63))) {
        kprintf("[ps] PEB mapping FAILED at 0x%llx\n", peb);
        g_teb_va = 0;
        return;
    }
    if (!vmm_user_alloc_pages(kuser, 1, 0x7ULL | (1ULL << 63))) {
        kprintf("[ps] KUSER_SHARED_DATA mapping FAILED at 0x%llx\n", kuser);
        g_teb_va = 0;
        return;
    }

    if (!vmm_user_alloc_pages(NT10_NLS_STUB_VA, 1, 0x7ULL | (1ULL << 63))) {
        kprintf("[ps] NLS stub mapping FAILED at 0x%llx\n", (u64)NT10_NLS_STUB_VA);
        g_teb_va = 0;
        return;
    }
    /* Synthetic unicode case table header: word0=0, word1=count=0. */
    wr16(NT10_NLS_STUB_VA + 0, 0);
    wr16(NT10_NLS_STUB_VA + 2, 0);

    /* --- TEB (x64 offsets) --- */
    wr64(teb + 0x08, stack_base);      /* NT_TIB.StackBase */
    wr64(teb + 0x10, stack_limit);     /* NT_TIB.StackLimit */
    wr64(teb + 0x30, teb);             /* NT_TIB.Self */
    wr64(teb + 0x40, 0x100);           /* ClientId.UniqueProcess */
    wr64(teb + 0x48, 0x104);           /* ClientId.UniqueThread */
    wr64(teb + 0x60, peb);             /* ProcessEnvironmentBlock */
    wr32(teb + 0x68, 0);               /* LastErrorValue */
    for (i = 0; i < 0x28; i += 8) wr64(teb + 0x290 + i, 0); /* embedded ActivationStack (ActiveFrame=NULL) */
    wr64(teb + 0x298, teb + 0x298);    /* empty ActivationStack list head */
    wr64(teb + 0x2a0, teb + 0x298);
    wr64(teb + 0x2c8, teb + 0x290);    /* TEB.ActivationContextStackPointer */
    wr64(teb + 0x1478, stack_limit);   /* DeallocationStack */
    for (i = 0; i < 64; i++) wr64(teb + 0x1480 + i * 8, 0); /* TlsSlots */
    sched_bind_main_user(teb, 0x104);

    /* --- PEB (x64 offsets) --- */
    *(volatile u8 *)(peb + 0x02) = 0;  /* BeingDebugged */
    wr64(peb + 0x10, image_base);      /* ImageBaseAddress */
    wr64(peb + 0x18, 0);               /* Ldr (not built yet) */
    wr64(peb + 0x20, 0);               /* ProcessParameters (not built yet) */
    wr64(peb + 0x30, 0);               /* ProcessHeap (not built yet) */
    wr64(peb + 0x68, 0);               /* ApiSetMap */
    wr64(peb + 0xA0, 0);               /* AnsiCodePageData (NULL -> UTF-8 fallback 65001) */
    wr64(peb + 0xA8, 0);               /* OemCodePageData (NULL -> UTF-8 fallback 65001) */
    wr64(peb + 0xB0, NT10_NLS_STUB_VA);/* UnicodeCaseTableData (synthetic header) */
    wr32(peb + 0xB8, 1);               /* NumberOfProcessors */
    wr32(peb + 0xBC, 0);               /* NtGlobalFlag */
    wr32(peb + 0x118, 10);             /* OSMajorVersion */
    wr32(peb + 0x11C, 0);              /* OSMinorVersion */
    wr16(peb + 0x120, 19045);          /* OSBuildNumber */
    wr16(peb + 0x122, 0);              /* OSCSDVersion */
    wr32(peb + 0x124, 2);              /* OSPlatformId = VER_PLATFORM_WIN32_NT */
    wr32(peb + 0x128, 3);              /* ImageSubsystem = CONSOLE */
    wr32(peb + 0x12C, 6);              /* ImageSubsystemMajorVersion */
    wr32(peb + 0x130, 0);              /* ImageSubsystemMinorVersion */
    wr64(peb + 0x138, 1);              /* ActiveProcessAffinityMask */

    /* --- KUSER_SHARED_DATA (0x7FFE0000) --- */
    wr32(kuser + 0x004, 0x0FA00000u);  /* TickCountMultiplier */
    {
        /* Round 40: absolute Windows FILETIME time base (2027-01-02 00:00:00 UTC),
         * QPC calibration (0x340..0x369) and TickCountQuad (0x320).  Windows
         * user-mode time APIs (GetSystemTimeAsFileTime, RtlGetSystemTimePrecise,
         * GetTickCount64) read these fields directly; they must contain real
         * FILETIME and QPC scaling data, not a boot-relative counter. */
        u64 qpc0 = g_ticks * 100000ULL; /* 100 Hz PIT -> 100ns units */
        u64 sys0 = 0x01DD9A4C35B18000ULL + qpc0;
        wr32(kuser + 0x008, (u32)qpc0);              /* InterruptTime.LowPart */
        wr32(kuser + 0x00C, (u32)(qpc0 >> 32));      /* InterruptTime.High1Time */
        wr32(kuser + 0x010, (u32)(qpc0 >> 32));      /* InterruptTime.High2Time */
        wr32(kuser + 0x014, (u32)sys0);              /* SystemTime.LowPart */
        wr32(kuser + 0x018, (u32)(sys0 >> 32));      /* SystemTime.High1Time */
        wr32(kuser + 0x01C, (u32)(sys0 >> 32));      /* SystemTime.High2Time */
        wr64(kuser + 0x320, (g_ticks * 64ULL) / 100ULL); /* TickCountQuad */
        wr32(kuser + 0x340, 0);                      /* QPC/SystemTime seqlock */
        wr32(kuser + 0x344, 0);
        wr64(kuser + 0x348, qpc0);                   /* SystemTime QPC snapshot */
        wr64(kuser + 0x350, qpc0);                   /* InterruptTime QPC snapshot */
        wr64(kuser + 0x358, 0xFFFFFFFFFFFFFFFFULL);  /* QPC->100ns scale (10MHz) */
        wr64(kuser + 0x360, 0xFFFFFFFFFFFFFFFFULL);
        *(volatile u8 *)(kuser + 0x368) = 0;         /* shift */
        *(volatile u8 *)(kuser + 0x369) = 0;
    }
    {
        static const char root[] = "C:\\Windows";
        u64 n = sizeof(root); /* includes NUL */
        for (i = 0; i < n; i++) wr16(kuser + 0x30 + i * 2, (u16)(u8)root[i]);
    }
    wr32(kuser + 0x260, 19045);        /* NtBuildNumber */
    wr32(kuser + 0x264, 1);            /* NtProductType = WinNt */
    *(volatile u8 *)(kuser + 0x268) = 1; /* ProductTypeIsValid */
    wr16(kuser + 0x26A, 9);            /* NativeProcessorArchitecture = AMD64 */
    wr32(kuser + 0x26C, 10);           /* NtMajorVersion */
    wr32(kuser + 0x270, 0);            /* NtMinorVersion */
    wr32(kuser + 0x3A8, (u32)pmm_total_pages()); /* NumberOfPhysicalPages */
    wr32(kuser + 0x04, 0x0FA00000);    /* TickCountMultiplier */
    wr64(kuser + 0x300, 10000000ULL);  /* QpcFrequency (10 MHz) */
    {   /* NtSystemRoot = L"C:\\Windows" */
        static const u16 root[] = {'C',':','\\','W','i','n','d','o','w','s',0};
        u32 ri;
        for (ri = 0; ri < sizeof(root)/2; ri++) wr16(kuser + 0x30 + ri * 2, root[ri]);
    }
    wr16(kuser + 0x2C, 0x8664);        /* ImageNumberLow */
    wr16(kuser + 0x2E, 0x8664);        /* ImageNumberHigh */
    ps_build_loader_data(peb);
    ps_build_apiset_map(peb);
    /* KernelBase expects BaseStaticServerData from CSRSS; give it a zeroed page
     * so locale/timezone startup does not dereference NULL. */
    {
        u64 kb = pe_find_module("KernelBase.dll");
        if (kb && vmm_user_alloc_pages(0x7FF70000ULL, 2, 0x7ULL | (1ULL << 63))) {
            memset((void *)0x7FF70000ULL, 0, 0x2000);
            wr64(kb + 0x2b7e50ULL, 0x7FF70000ULL);
            {   /* ConsoleStateLock was never initialized because KernelBase DllMain
                 * aborted before ConsoleInitialize; an uninitialized RTL_CRITICAL_SECTION
                 * (LockCount=0) sends the first enter down the contention path. */
                u64 cs = kb + 0x2b8020ULL;
                wr64(cs + 0x00, 0xFFFFFFFFFFFFFFFFULL); /* DebugInfo = -1 */
                wr32(cs + 0x08, 0xFFFFFFFFU);           /* LockCount = -1 */
                wr32(cs + 0x0C, 0);                     /* RecursionCount = 0 */
                wr64(cs + 0x10, 0);                     /* OwningThread = 0 */
                wr64(cs + 0x18, 0);                     /* LockSemaphore = 0 */
                wr32(cs + 0x20, 0);                     /* SpinCount = 0 */
            }
            kprintf("[ps] KernelBase seStaticServerData -> 0x7ff70000 (zeroed)\n");
        }
    }
    ps_init_static_tls(teb);

    /* --- TLS bitmaps (ntdll RTL_BITMAP + PEB inline bits) --- */
    {
        u64 ntdll = pe_find_module("ntdll.dll");
        if (ntdll) {
            /* PEB->FastPebLock must point at ntdll's FastPebLock CRITICAL_SECTION. */
            wr64(peb + 0x38, ntdll + 0x16c0e0);
            /* TlsBitMap: 64 bits, buffer = PEB+0x80 (TlsBitmapBits[2]) */
            wr32(ntdll + 0x16c440, 0x40);
            wr64(ntdll + 0x16c448, peb + 0x80);
            wr64(peb + 0x78, ntdll + 0x16c440);
            /* TlsExpansionBitMap: 1024 bits, buffer = PEB+0x330 */
            wr32(ntdll + 0x16c420, 0x400);
            wr64(ntdll + 0x16c428, peb + 0x330);
            wr64(peb + 0x328, ntdll + 0x16c420);
            kprintf("[ps] TLS bitmaps: ntdll=0x%llx PEB.TlsBitmap=0x%llx PEB.TlsExp=0x%llx\n",
                    ntdll, *(volatile u64 *)(peb + 0x78), *(volatile u64 *)(peb + 0x328));
            /* Heap manager globals normally initialized by ntdll's
             * RtlInitializeHeapManager: ProcessHeaps array + list lock. */
            {
                u64 hlock = ntdll + 0x16ace0ULL; /* RtlpProcessHeapsListLock */
                wr64(hlock + 0x00, 0xFFFFFFFFFFFFFFFFULL); /* DebugInfo = -1 */
                wr32(hlock + 0x08, 0xFFFFFFFFU); /* LockCount = -1 (unowned) */
                wr32(hlock + 0x0C, 0);
                wr64(hlock + 0x10, 0);
                wr64(hlock + 0x18, 0);
                wr32(hlock + 0x20, 0x20007D0U); /* SpinCount */
                wr32(peb + 0xE8, 0);            /* NumberOfHeaps */
                wr32(peb + 0xEC, 0x10);         /* MaximumNumberOfHeaps */
                wr64(peb + 0xF0, ntdll + 0x16ad40ULL); /* ProcessHeaps */
                kprintf("[ps] heap manager globals: lock=0x%llx processHeaps=0x%llx\n",
                        hlock, *(volatile u64 *)(peb + 0xF0));
            }
        } else {
            kprintf("[ps] TLS bitmap init: ntdll base not found\n");
        }
    }

    /* --- RTL_USER_PROCESS_PARAMETERS (PEB+0x20) --- */
    {
        u64 pp = 0x7FF90000ULL;
        if (vmm_user_alloc_pages(pp, 3, 0x7ULL | (1ULL << 63))) {
            u64 str = pp + 0x800;
            u64 image_path = str, curdir = str + 0x100, cmdline = str + 0x400;
            u64 title = str + 0x200, desktop = str + 0x240;
            /* Round 12: place the environment block in its own region after the
             * cmdline/ANSI buffers; the previous str+0x200 had only 0x20 bytes,
             * leaving Python's os.environ empty (ctypes.util.find_library then
             * raised KeyError: 'PATH' inside sqlmap's thirdparty/magic). */
            u64 env = str + 0x1C00;
            u32 n;
            memset((void *)pp, 0, 0x2000);
            static const char default_cmdstr[] = "\"C:\\Python312\\python.exe\" -c \"import re, collections, functools; print('stdlib-ok', re.sub('NT10','kernel','hello NT10'), collections.Counter('abracadabra').most_common(2), functools.reduce(lambda a,b:a+b, range(1,11)))\"";
            char cmdstr[2048];
            const char *cmduse = cmdstr;
            u32 clen = 0;
            if (g_has_cmdline_override) {
                while (g_cmdline_override[clen] && clen < sizeof(cmdstr) - 1) {
                    cmdstr[clen] = g_cmdline_override[clen]; clen++;
                }
                cmdstr[clen] = 0;
            } else if (g_cmdline_blob && g_cmdline_blob_size) {
                u64 bi;
                for (bi = 0; bi < g_cmdline_blob_size && clen < sizeof(cmdstr) - 1; bi++) {
                    u8 c = g_cmdline_blob[bi];
                    if (c == '\r' || c == '\n' || c == 0) break;
                    if (c < 0x20 && c != '\t') continue;
                    cmdstr[clen++] = (char)c;
                }
                while (clen > 0 && (cmdstr[clen - 1] == ' ' || cmdstr[clen - 1] == '\t')) clen--;
                cmdstr[clen] = 0;
            }
            if (clen == 0) {
                while (default_cmdstr[clen]) { cmdstr[clen] = default_cmdstr[clen]; clen++; }
                cmdstr[clen] = 0;
            }
            n = ascii_to_utf16(image_path, "C:\\Python312\\python.exe");
            n = ascii_to_utf16(cmdline, cmduse);
            n = ascii_to_utf16(curdir, "C:\\Python312");
            {
                /* Populate a minimal Windows environment block (UTF-16, double NUL). */
                static const char *const env_vars[] = {
                    "PATH=C:\\Windows\\System32;C:\\Windows;C:\\Python312;C:\\Python312\\Scripts;C:\\Program Files\\Common Files\\SSL",
                    "SystemRoot=C:\\Windows",
                    "windir=C:\\Windows",
                    "ComSpec=C:\\Windows\\System32\\cmd.exe",
                    "PATHEXT=.COM;.EXE;.BAT;.CMD",
                    "TEMP=C:\\Temp",
                    "TMP=C:\\Temp",
                    "USERPROFILE=C:\\Users\\User",
                    "HOMEDRIVE=C:",
                    "HOMEPATH=\\Users\\User",
                    "USERNAME=User",
                    "COMPUTERNAME=NT10",
                    "APPDATA=C:\\Users\\User\\AppData\\Roaming",
                    "LOCALAPPDATA=C:\\Users\\User\\AppData\\Local",
                    "OS=Windows_NT",
                    "NUMBER_OF_PROCESSORS=4",
                    "PROCESSOR_ARCHITECTURE=AMD64",
                    "PYTHONIOENCODING=utf-8",
                    "PYTHONUTF8=1",
                    0
                };
                u64 ep = env;
                int ev;
                for (ev = 0; env_vars[ev]; ev++) ep += ascii_to_utf16(ep, env_vars[ev]) + 2ULL;
                wr16(ep, 0); /* final terminator -> double NUL */
                wr32(pp + 0x3F0, (u32)(ep - env + 2ULL)); /* EnvironmentSize */
                kprintf("[ps] environment block @0x%llx (%llu bytes)\n", env, ep - env + 2ULL);
            }
            n = ascii_to_utf16(title, "python.exe");
            n = ascii_to_utf16(desktop, "WinSta0\\Default");
            (void)n;
            wr32(pp + 0x00, 0x3000); /* MaximumLength */
            wr32(pp + 0x04, 0x3000); /* Length */
            wr32(pp + 0x08, 1);      /* Flags = NORMALIZED */
            wr64(pp + 0x10, 0);      /* ConsoleHandle = NULL: no ConDrv console attached;
                                      * GetConsoleMode fails -> CPython uses plain FileIO on
                                      * our std handles (ucrt _read/_write -> NtReadFile/NtWriteFile). */

            wr32(pp + 0x18, 0);      /* ConsoleFlags */
            wr64(pp + 0x20, 0x100);  /* StandardInput */
            wr64(pp + 0x28, 0x104);  /* StandardOutput */
            wr64(pp + 0x30, 0x108);  /* StandardError */
            {
                u16 len_cur = (u16)(12 * 2); /* "C:\\Python312" */
                u16 len_img = (u16)(23 * 2); /* "C:\\Python312\\python.exe" */
                u16 len_cmd = (u16)(clen * 2); /* quoted exe + -c script */
                u16 len_tit = (u16)(10 * 2);
                u16 len_dsk = (u16)(15 * 2);
                wr16(pp + 0x38, len_cur); wr16(pp + 0x3A, len_cur + 2); wr64(pp + 0x40, curdir);
                wr16(pp + 0x50, 0); wr16(pp + 0x52, 0); wr64(pp + 0x58, 0);
                wr16(pp + 0x60, len_img); wr16(pp + 0x62, len_img + 2); wr64(pp + 0x68, image_path);
                wr16(pp + 0x70, len_cmd); wr16(pp + 0x72, len_cmd + 2); wr64(pp + 0x78, cmdline);
                kprintf("[ps] CommandLine len=%u text=%s\n", (u64)len_cmd, cmduse);
                {
                    /* KernelBase's DllMain bailed at CsrClientConnectToServer before
                     * caching GetCommandLineW/A; those exports return these globals. */
                    u64 kb = pe_find_module("KernelBase.dll");
                    u64 ansi = str + 0xC00; /* after 0x400..0xC00 UTF-16 cmdline, avoid overlap for long -c */
                    u32 ci;
                    for (ci = 0; ci <= clen; ci++) *(volatile char *)(ansi + ci) = cmduse[ci];
                    if (kb) {
                        wr64(kb + 0x2b7f58ULL, cmdline); /* GetCommandLineW result */
                        wr64(kb + 0x2b7f68ULL, ansi);    /* GetCommandLineA result */
                        kprintf("[ps] KernelBase GetCommandLineW=0x%llx A=0x%llx\n", cmdline, ansi);
                    }
                }
                wr64(pp + 0x80, env);
                wr32(pp + 0x88, 0); wr32(pp + 0x8C, 0);
                wr32(pp + 0x90, 80); wr32(pp + 0x94, 25);
                wr32(pp + 0x98, 0); wr32(pp + 0x9C, 0);
                wr32(pp + 0xA0, 7); /* FillAttribute */
                wr32(pp + 0xA4, 0); /* WindowFlags */
                wr16(pp + 0xA8, 10); /* ShowWindowFlags = SW_SHOWDEFAULT */
                wr16(pp + 0xB0, len_tit); wr16(pp + 0xB2, len_tit + 2); wr64(pp + 0xB8, title);
                wr16(pp + 0xC0, len_dsk); wr16(pp + 0xC2, len_dsk + 2); wr64(pp + 0xC8, desktop);
                wr16(pp + 0xD0, 0); wr16(pp + 0xD2, 0); wr64(pp + 0xD8, 0);
                wr16(pp + 0xE0, 0); wr16(pp + 0xE2, 0); wr64(pp + 0xE8, 0);
            }
            wr64(peb + 0x20, pp);
            kprintf("[ps] ProcessParameters=0x%llx (image=%llu cmd=%llu curdir=%llu)\n", pp, (u64)23*2, (u64)25*2, (u64)12*2);
        } else {
            kprintf("[ps] ProcessParameters mapping FAILED\n");
        }
    }

    /* Round 40: KUSER_SHARED_DATA time fields are refreshed from IRQ0 via the
     * kernel mapping, so keep the page writable; NX still applies to user. */
    vmm_user_set_flags(kuser, 0x7ULL | (1ULL << 63));
    g_kuser_ready = 1;

    g_teb_va = teb;
    kprintf("[ps] user env ready: TEB=0x%llx PEB=0x%llx KUSER=0x%llx image_base=0x%llx stack=0x%llx..0x%llx\n",
            teb, peb, kuser, image_base, stack_limit, stack_base);
    kprintf("[ps] TEB.Self=0x%llx TEB.PEB=0x%llx PEB.OS=10.0.%llu KUSER.NtBuildNumber=%llu\n",
            *(volatile u64 *)(teb + 0x30), *(volatile u64 *)(teb + 0x60),
            19045ULL, (u64)*(volatile u32 *)(kuser + 0x260));
}

u64 ps_get_teb(void) { return g_teb_va; }
u64 ps_get_peb(void) { return g_peb_va; }
/* Round 40: keep KUSER_SHARED_DATA time fields current on every PIT tick.
 * RtlGetSystemTimePrecise/RtlGetInterruptTimePrecise use the 0x340 seqlock and
 * QPC snapshots 0x348/0x350 to interpolate; GetSystemTimeAsFileTime reads
 * 0x14/0x18 directly.  Called from IRQ0 context with interrupts disabled. */
void ps_kuser_tick_update(void)
{
    static const u64 base_ft = 0x01DD9A4C35B18000ULL;
    u64 kuser = NT10_KUSER_VA;
    u64 qpc;
    if (!g_kuser_ready) return;
    qpc = g_ticks * 100000ULL;
    u64 sys = base_ft + qpc;
    volatile u32 *seq = (volatile u32 *)(kuser + 0x340);
    u32 s = *seq;
    *seq = s + 1;
    *(volatile u32 *)(kuser + 0x008) = (u32)qpc;
    *(volatile u32 *)(kuser + 0x00C) = (u32)(qpc >> 32);
    *(volatile u32 *)(kuser + 0x010) = (u32)(qpc >> 32);
    *(volatile u32 *)(kuser + 0x014) = (u32)sys;
    *(volatile u32 *)(kuser + 0x018) = (u32)(sys >> 32);
    *(volatile u32 *)(kuser + 0x01C) = (u32)(sys >> 32);
    *(volatile u64 *)(kuser + 0x320) = (g_ticks * 64ULL) / 100ULL;
    *(volatile u64 *)(kuser + 0x348) = qpc;
    *(volatile u64 *)(kuser + 0x350) = qpc;
    *seq = s + 2;
}

u64 ps_get_kuser_shared_data(void) { return g_kuser_va; }
