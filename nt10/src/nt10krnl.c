/*
 * nt10krnl.c — NT10 自研内核（M1：GDT/IDT/TSS、异常、PIC/PIT、PMM、4 级页表、内核堆）
 *
 * 自研代码，不含 Microsoft 二进制代码。PE10 头由 env/pe10ify.py 对齐
 * Win10 22H2 ntoskrnl.exe 基线。命令行版：串口 COM1 为控制台。
 */
#include "nt10.h"

__declspec(dllexport) const u32 Nt10AbiMajor = 10;
__declspec(dllexport) const u32 Nt10AbiBuild = 19045;

__declspec(dllexport) __declspec(code_seg("PAGELK")) u64 KiSystemStartup(NT10_BOOT_INFO *bi);
__declspec(dllexport) u64 g_ki_entry_pointer = (u64)&KiSystemStartup;

static inline void outl(u16 port, u32 v) {
    __asm__ __volatile__("outl %0, %1" : : "a"(v), "Nd"(port));
}

void qemu_exit(u32 code) {
    outl(0x501, code); /* isa-debug-exit: qemu exit status = (code << 1) | 1 */
    for (;;) __asm__ __volatile__("cli; hlt");
}

static inline u64 read_cr0(void) {
    u64 v; __asm__ __volatile__("movq %%cr0, %0" : "=r"(v)); return v;
}
static inline u64 read_cr4(void) {
    u64 v; __asm__ __volatile__("movq %%cr4, %0" : "=r"(v)); return v;
}
static inline u64 read_efer(void) {
    u32 lo, hi; __asm__ __volatile__("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080u));
    return ((u64)hi << 32) | lo;
}

static int g_failures;

static void test_result(const char *name, int ok, const char *detail) {
    kprintf("[test] %s : %s%s%s\n", name, ok ? "PASS" : "FAIL",
            detail && *detail ? " - " : "", detail ? detail : "");
    if (!ok) g_failures++;
}

/* ---- CPU state and exception self-tests ---- */
static int test_cpu_state(void) {
    u16 cs, ds, ss, tr;
    struct __attribute__((packed)) { u16 limit; u64 base; } idtr, gdtr;
    __asm__ __volatile__("movw %%cs, %0" : "=r"(cs));
    __asm__ __volatile__("movw %%ds, %0" : "=r"(ds));
    __asm__ __volatile__("movw %%ss, %0" : "=r"(ss));
    __asm__ __volatile__("str %0" : "=r"(tr));
    __asm__ __volatile__("sidt %0" : "=m"(idtr));
    __asm__ __volatile__("sgdt %0" : "=m"(gdtr));
    kprintf("[cpu] CS=0x%llx DS=0x%llx SS=0x%llx TR=0x%llx IDT.limit=0x%llx GDT.limit=0x%llx\n",
            (u64)cs, (u64)ds, (u64)ss, (u64)tr, (u64)idtr.limit, (u64)gdtr.limit);
    kprintf("[cpu] CR0=0x%llx CR4=0x%llx EFER=0x%llx\n", read_cr0(), read_cr4(), read_efer());
    return cs == 0x08 && ds == 0x10 && ss == 0x10 && tr == 0x28 &&
           idtr.limit == 4095 && gdtr.limit == 55;
}

static __attribute__((noinline)) int test_exc_div0(void) {
    g_last_fault_vec = 0; g_last_fault_err = 0; g_last_fault_rip = 0;
    g_test_recover_rip = (u64)nt10_probe_div0_recover;
    g_expect_fault = 1;
    nt10_probe_div0();
    g_expect_fault = 0;
    return g_last_fault_vec == 0 && g_last_fault_rip != 0;
}

static __attribute__((noinline)) int test_exc_ud(void) {
    g_last_fault_vec = 0; g_last_fault_err = 0; g_last_fault_rip = 0;
    g_test_recover_rip = (u64)nt10_probe_ud2_recover;
    g_expect_fault = 1;
    nt10_probe_ud2();
    g_expect_fault = 0;
    return g_last_fault_vec == 6 && g_last_fault_rip != 0;
}

static __attribute__((noinline)) int test_exc_gp(void) {
    g_last_fault_vec = 0; g_last_fault_err = 0; g_last_fault_rip = 0;
    g_test_recover_rip = (u64)nt10_probe_gp_recover;
    g_expect_fault = 1;
    nt10_probe_gp();
    g_expect_fault = 0;
    return g_last_fault_vec == 13 && g_last_fault_rip != 0;
}

static __attribute__((noinline)) int test_exc_pf(void) {
    const u64 bad = 0x0000700000000000ULL;
    g_last_fault_vec = 0; g_last_fault_err = 0; g_last_fault_rip = 0; g_last_fault_cr2 = 0;
    g_test_recover_rip = (u64)nt10_probe_pf_recover;
    g_expect_fault = 1;
    nt10_probe_pf();
    g_expect_fault = 0;
    return g_last_fault_vec == 14 && g_last_fault_cr2 == bad && g_last_fault_rip != 0;
}

static __attribute__((noinline)) int test_exc_bp(void) {
    u64 before = g_bp_count;
    g_expect_bp = 1;
    nt10_probe_int3();
    return g_bp_count == before + 1 && g_expect_bp == 0;
}

/* ---- PMM / VMM / heap self-tests ---- */
static int test_pmm(void) {
    u64 before = pmm_free_page_count();
    u64 p1 = pmm_alloc_page();
    u64 p4 = 0;
    int ok = 1;
    if (!p1 || (p1 & 0xFFF)) ok = 0;
    if (p1) {
        *(volatile u64 *)p1 = 0x1122334455667788ULL;
        if (*(volatile u64 *)p1 != 0x1122334455667788ULL) ok = 0;
        pmm_free_page(p1);
    }
    if (pmm_free_page_count() != before) ok = 0;
    p4 = pmm_alloc_pages(4);
    if (!p4 || (p4 & 0xFFF)) ok = 0;
    if (p4) pmm_free_pages(p4, 4);
    if (pmm_free_page_count() != before) ok = 0;
    {
        char d[128];
        ksnprintf(d, sizeof(d), "free=%llu pages, alloc4=0x%llx, count-restored=%s",
                  before, p4, ok ? "yes" : "no");
        test_result("PMM alloc/free/contiguous-4", ok, d);
    }
    return ok;
}

static int test_user_large_reserve(void) {
    u64 hint = 0x7db800000000ULL, sz = 0x800000000ULL; /* 32 GiB PartitionAlloc cage */
    u64 hint2 = 0xd2f8c8d0000ULL, sz2 = 0x400000000ULL; /* 16 GiB secondary cage */
    u64 va = vmm_user_reserve(hint, sz);
    int ok = (va == hint);
    if (ok) {
        ok = (vmm_user_commit(va, 0x2000ULL, 0x7ULL) != 0) &&
             vmm_user_is_mapped(va) && vmm_user_is_mapped(va + 0x1000ULL) &&
             !vmm_user_is_mapped(va + 0x2000ULL);
    }
    if (va) vmm_user_release(va, sz);
    ok = ok && !vmm_user_is_mapped(hint);
    {
        u64 va2 = ok ? vmm_user_reserve(hint2, sz2) : 0;
        ok = ok && (va2 == hint2);
        if (va2) vmm_user_release(va2, sz2);
    }
    {
        char d[160];
        ksnprintf(d, sizeof(d), "reserve 32GiB=%s commit2pages=%s release-unmaps=%s reserve16GiB=%s",
                  (va == hint) ? "yes" : "no", ok ? "yes" : "no",
                  !vmm_user_is_mapped(hint) ? "yes" : "no", ok ? "yes" : "no");
        test_result("VMM 47-bit user cage reserve/commit/release", ok, d);
    }
    return ok;
}

static int test_heap(void) {
    u64 before = heap_used_blocks();
    u8 *a = (u8 *)kmalloc(256);
    u8 *b = (u8 *)kmalloc(1024);
    u8 *c = (u8 *)kmalloc(4096);
    u8 *b2;
    int ok = a && b && c;
    if (ok) {
        memset(a, 0xA1, 256);
        memset(b, 0xB2, 1024);
        memset(c, 0xC3, 4096);
        kfree(b);
        b2 = (u8 *)kmalloc(1024);
        ok = (b2 == b) && (a[0] == 0xA1) && (a[255] == 0xA1) && (c[4095] == 0xC3);
        if (b2) kfree(b2);
        kfree(a);
        kfree(c);
    }
    ok = ok && (heap_used_blocks() == before);
    {
        char d[96];
        ksnprintf(d, sizeof(d), "256/1024/4096 blocks, reuse=%s, used=%llu",
                  (ok ? "yes" : "no"), heap_used_blocks());
        test_result("HEAP alloc/free/reuse", ok, d);
    }
    return ok;
}

static int test_timer(void) {
    u64 t0 = g_ticks;
    u64 target = t0 + 10;
    u64 spins = 0;
    arch_enable_interrupts();
    while (g_ticks < target && spins < 1000000ULL) {
        __asm__ __volatile__("hlt");
        spins++;
    }
    {
        char d[128];
        int ok = (g_ticks >= target);
        ksnprintf(d, sizeof(d), "ticks %llu -> %llu (hz=%llu, hlt loops=%llu)",
                  t0, g_ticks, g_timer_hz, spins);
        test_result("PIC/PIT timer IRQ0 (10 ticks)", ok, d);
        return ok;
    }
}

/* ---- Kernel threads + preemptive scheduler selftest ---- */
static volatile u64 g_sched_stop_flag;
static volatile u64 g_sched_worker_count[2];
static volatile u64 g_sched_worker_stack[2];
static volatile u64 g_sched_worker_corrupt[2];
static volatile u64 g_sched_yield_count;

static u64 sched_test_worker(void *arg) {
    u64 idx = (u64)arg;
    volatile u64 local_cookie = 0x11110000ULL + idx;
    volatile u64 expect_cookie = 0x11110000ULL + idx;
    volatile char local_buf[128];
    u64 n = 0;
    int i;
    for (i = 0; i < 128; i++) local_buf[i] = (char)(0x40 + idx * 17 + (u64)i);
    g_sched_worker_stack[idx] = (u64)&local_buf[0];
    while (!g_sched_stop_flag) {
        n++;
        local_cookie = local_cookie * 6364136223846793005ULL + 1442695040888963407ULL;
        expect_cookie = expect_cookie * 6364136223846793005ULL + 1442695040888963407ULL;
        if ((n & 0x3FF) == 0) {
            if (local_buf[0] != (char)(0x40 + idx * 17) ||
                local_buf[127] != (char)(0x40 + idx * 17 + 127) ||
                local_cookie != expect_cookie) {
                g_sched_worker_corrupt[idx] = 1;
                break;
            }
            g_sched_worker_count[idx] = n;
        }
    }
    g_sched_worker_count[idx] = n;
    return 0; /* exit code */
}

static u64 sched_test_yield_worker(void *arg) {
    u64 idx = (u64)arg;
    volatile u64 local = 0x12340000ULL + idx;
    volatile char canary[64];
    int i;
    for (i = 0; i < 64; i++) canary[i] = (char)(0x30 + i);
    for (i = 0; i < 8; i++) {
        u64 want = 0x12340000ULL + idx + (u64)i * 0x11;
        local = want;
        g_sched_yield_count++;
        sched_yield();
        if (local != want || canary[0] != (char)0x30 || canary[63] != (char)0x6F)
            return 0xBAD00000ULL | (u64)i;
    }
    return 0xC0FFEE; /* exit code checked by thread_join */
}

static int test_threads(void) {
    char d[256];
    int ok, tid0, tid1, tid2, j0, j1, j2;
    u64 code0 = 0, code1 = 0, code2 = 0;
    u64 t0, main_iters = 0, main_local = (u64)&main_iters;
    u64 sa, sb, preempt, switches;
    u64 da, db, dm;

    g_sched_stop_flag = 0;
    g_sched_worker_count[0] = g_sched_worker_count[1] = 0;
    g_sched_worker_stack[0] = g_sched_worker_stack[1] = 0;
    g_sched_worker_corrupt[0] = g_sched_worker_corrupt[1] = 0;

    tid0 = thread_create("worker-a", sched_test_worker, (void *)0, 16);
    tid1 = thread_create("worker-b", sched_test_worker, (void *)1, 16);
    if (tid0 < 0 || tid1 < 0) {
        test_result("threads: preemptive switch + stack isolation", 0, "thread_create failed");
        return 0;
    }
    /* Busy loop with interrupts enabled: only the PIT preemption path lets
     * the two workers run while main is also making progress. */
    t0 = g_ticks;
    while ((g_ticks - t0) < 400) {
        main_iters++;
        if ((main_iters & 0xFF) == 0) {
            if (g_sched_worker_count[0] >= 5000 && g_sched_worker_count[1] >= 5000)
                break;
        }
    }
    g_sched_stop_flag = 1;
    j0 = thread_join(tid0, &code0);
    j1 = thread_join(tid1, &code1);
    preempt = sched_preemptions();
    switches = sched_context_switches();

    sa = g_sched_worker_stack[0]; sb = g_sched_worker_stack[1];
    da = (sa > sb) ? (sa - sb) : (sb - sa);
    db = (sa > main_local) ? (sa - main_local) : (main_local - sa);
    dm = (sb > main_local) ? (sb - main_local) : (main_local - sb);
    ok = (j0 == 0 && j1 == 0 && code0 == 0 && code1 == 0 &&
          g_sched_worker_count[0] >= 5000 && g_sched_worker_count[1] >= 5000 &&
          !g_sched_worker_corrupt[0] && !g_sched_worker_corrupt[1] &&
          sa && sb && da > 1024 && db > 1024 && dm > 1024 &&
          main_iters > 0 && preempt >= 2 && switches >= 3);
    ksnprintf(d, sizeof(d), "switches=%llu preempts=%llu counts=%llu/%llu main=%llu stacks=%llx/%llx",
              switches, preempt, g_sched_worker_count[0], g_sched_worker_count[1],
              main_iters, sa, sb);
    test_result("threads: preemptive switch + stack isolation", ok, d);

    g_sched_yield_count = 0;
    tid2 = thread_create("yield-c", sched_test_yield_worker, (void *)3, 16);
    j2 = (tid2 >= 0) ? thread_join(tid2, &code2) : -1;
    ok = (tid2 >= 0 && j2 == 0 && code2 == 0xC0FFEE && g_sched_yield_count == 8);
    ksnprintf(d, sizeof(d), "tid=%d join=%d exit=0x%llx yields=%llu (expect 0xC0FFEE, 8)",
              tid2, j2, code2, g_sched_yield_count);
    test_result("threads: blocking join + exit code + yield", ok, d);

    /* Sleep with no other runnable thread: scheduler must enter idle thread,
     * idle's hlt wakes on PIT, tick wakes the sleeper, then main resumes. */
    {
        u64 t0 = g_ticks;
        u64 after;
        thread_sleep(5);
        after = g_ticks;
        ok = (after - t0) >= 5 && after - t0 < 100;
        ksnprintf(d, sizeof(d), "sleep(5): ticks %llu -> %llu (delta=%llu, idle fallback exercised)",
                  t0, after, after - t0);
        test_result("threads: blocking sleep + idle fallback", ok, d);
    }
    return ok;
}

/* ---- PE10 alignment selftests: real CFG check/dispatch + real Nt / Zw exports ---- */
extern u64 NtQueryDebugFilterState(u64, u64, u64, u64, u64, u64);
extern u64 ZwQueryLicenseValue(u64, u64, u64, u64, u64, u64);
extern u64 NtIsUILanguageComitted(u64, u64, u64, u64, u64, u64);

static int test_pe10_exports_and_cfg(void) {
    char d[256];
    int ok;
    int v_valid, v_plus1, v_bad, v_zero;
    u64 disp_res;
    u64 dbg, lic, lang;

    v_valid = nt10_cfg_is_valid_target((u64)&nt10_cfg_callee);
    v_plus1 = nt10_cfg_is_valid_target((u64)&nt10_cfg_callee + 1);
    v_bad = nt10_cfg_is_valid_target(0xDEADBEEFULL);
    v_zero = nt10_cfg_is_valid_target(0);
    disp_res = nt10_cfg_dispatch_call_test((void *)&nt10_cfg_callee, 0x12345678ULL);
    ok = (v_valid == 1 && v_plus1 == 0 && v_bad == 0 && v_zero == 0 &&
          disp_res == (0x12345678ULL ^ 0x5A5AULL) &&
          g_nt10_image_base != 0 && g_nt10_gfids_table != 0 && g_nt10_gfids_count > 100);
    ksnprintf(d, sizeof(d), "valid=%d +1=%d bad=%d zero=%d dispatch=0x%llx gfids=%llu base=0x%llx",
              v_valid, v_plus1, v_bad, v_zero, disp_res,
              g_nt10_gfids_count, g_nt10_image_base);
    test_result("PE10 CFG: GFIDS validator + dispatch icall endpoint", ok, d);

    dbg = NtQueryDebugFilterState(0, 0, 0, 0, 0, 0);
    lic = ZwQueryLicenseValue(0, 0, 0, 0, 0, 0);
    lang = NtIsUILanguageComitted(0, 0, 0, 0, 0, 0);
    ok = (dbg == 0 && lic == 0xC0000034ULL && lang == 0);
    ksnprintf(d, sizeof(d), "NtQueryDebugFilterState=%llu ZwQueryLicenseValue=0x%llx NtIsUILanguageComitted=%llu",
              dbg, lic, lang);
    test_result("PE10 exports: Nt / Zw wrappers dispatch implemented syscalls", ok, d);
    return ok;
}

/* ---- Original Windows PE compatibility probe (parse-only stage) ---- */
static u16 rd16(const u8 *p) { return (u16)(p[0] | ((u16)p[1] << 8)); }
static u32 rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static u64 rd64(const u8 *p) {
    return (u64)rd32(p) | ((u64)rd32(p + 4) << 32);
}

static int rva_to_off(const u8 *pe, u32 size, u32 lfanew, u32 rva, u32 *off_out) {
    u16 nsec = rd16(pe + lfanew + 6);
    u16 opt_size = rd16(pe + lfanew + 20);
    u32 sec = lfanew + 24 + opt_size;
    u32 i;
    for (i = 0; i < nsec; i++) {
        const u8 *sh = pe + sec + i * 40;
        u32 vs = rd32(sh + 8), va = rd32(sh + 12), rs = rd32(sh + 16), rp = rd32(sh + 20);
        u32 span = (vs > rs) ? vs : rs;
        if (rva >= va && (u64)rva < (u64)va + span) {
            u32 off = rp + (rva - va);
            if ((u64)off < (u64)size) { *off_out = off; return 1; }
        }
    }
    if (rva < 0x1000 && rva < size) { *off_out = rva; return 1; }
    return 0;
}

static void probe_pe(const char *tag, u64 addr, u64 size) {
    const u8 *pe = (const u8 *)addr;
    u32 lfanew, opt, import_rva = 0, import_size = 0;
    u16 machine, nsec, opt_size, magic, subsys;
    u32 entry, image_size;
    u64 dlls = 0, funcs = 0;
    if (!pe || !size) {
        kprintf("[compat] %s : NOT LOADED (payload=0)\n", tag);
        return;
    }
    if (size < 0x100 || pe[0] != 'M' || pe[1] != 'Z') {
        kprintf("[compat] %s : INVALID (not MZ, size=%llu)\n", tag, size);
        return;
    }
    lfanew = rd32(pe + 0x3C);
    if ((u64)lfanew + 0x100 >= size || rd32(pe + lfanew) != 0x00004550) {
        kprintf("[compat] %s : INVALID PE header\n", tag);
        return;
    }
    machine = rd16(pe + lfanew + 4);
    nsec = rd16(pe + lfanew + 6);
    opt_size = rd16(pe + lfanew + 20);
    opt = lfanew + 24;
    /* PE32 (0x10b) has a 0xE0-byte optional header, PE32+ (0x20b) 0xF0.
     * Parse both headers so a 32-bit payload is reported as unsupported
     * machine/PE32 rather than mislabeled INVALID optional header. */
    if (opt_size < 0xE0 || (u64)opt + opt_size >= size) {
        kprintf("[compat] %s : INVALID optional header\n", tag);
        return;
    }
    magic = rd16(pe + opt);
    entry = rd32(pe + opt + 16);
    image_size = rd32(pe + opt + 56);
    subsys = rd16(pe + opt + 68);
    import_rva = rd32(pe + opt + 112 + 8);
    import_size = rd32(pe + opt + 112 + 8 + 4);

    kprintf("[compat] %s : size=%llu machine=0x%llx magic=0x%llx sections=%u subsystem=%u entry=0x%llx image=0x%llx\n",
            tag, size, (u64)machine, (u64)magic, (u64)nsec, (u64)subsys,
            (u64)entry, (u64)image_size);
    if (magic != 0x20B || machine != 0x8664) {
        kprintf("[compat] %s : UNSUPPORTED PE format\n", tag);
        return;
    }
    if (import_rva && import_size) {
        u32 off;
        if (rva_to_off(pe, (u32)size, lfanew, import_rva, &off)) {
            u32 pos = off;
            while ((u64)pos + 20 <= size) {
                u32 name_rva = rd32(pe + pos + 12);
                u32 ft = rd32(pe + pos + 16);
                u32 noff;
                const char *dll = "?";
                u32 tpos = 0;
                u64 fcount = 0;
                if (!name_rva && !rd32(pe + pos) && !ft) break;
                if (name_rva && rva_to_off(pe, (u32)size, lfanew, name_rva, &noff)) {
                    u32 lim = (u32)size;
                    u32 k = noff;
                    while (k < lim && pe[k] && k - noff < 127) k++;
                    dll = (const char *)(pe + noff);
                }
                if (ft && rva_to_off(pe, (u32)size, lfanew, ft, &tpos)) {
                    while ((u64)tpos + 8 <= size && fcount < 4096) {
                        u64 th = rd64(pe + tpos);
                        if (!th) break;
                        fcount++;
                        tpos += 8;
                    }
                }
                kprintf("[compat]   import[%llu]: %s (%llu entries)\n", dlls, dll, fcount);
                dlls++; funcs += fcount;
                if (dlls >= 12) { kprintf("[compat]   ... more import descriptors omitted\n"); break; }
                pos += 20;
            }
        }
    }
    kprintf("[compat] %s : IMPORT_SUMMARY dlls=%llu functions=%llu; STAGE=PE_PARSE_OK, RUN=NOT_ATTEMPTED(no ntdll/Win32 yet)\n",
            tag, dlls, funcs);
}

__declspec(code_seg("INIT")) __attribute__((noinline)) static void compat_probe(NT10_BOOT_INFO *bi) {
    kprintf("\n[compat] === original Windows Python/Java PE probe (parse stage) ===\n");
    probe_pe("python.exe", bi->compat_python_exe, bi->compat_python_exe_size);
    probe_pe("python312.dll", bi->compat_python_dll, bi->compat_python_dll_size);
    probe_pe("java.exe", bi->compat_java_exe, bi->compat_java_exe_size);
    probe_pe("jvm.dll", bi->compat_jvm_dll, bi->compat_jvm_dll_size);
    kprintf("[compat] --- kernel PE64 mapper (sections + DIR64 relocations -> user VA) ---\n");
    pe_map_probe("python.exe", bi->compat_python_exe, bi->compat_python_exe_size, 0x180000000ULL);
    pe_map_probe("python312.dll", bi->compat_python_dll, bi->compat_python_dll_size, 0x190000000ULL);
    kprintf("[compat] --- kernel PE module pack (system/Python DLLs) ---\n");
    if (bi->compat_pack && bi->compat_pack_size)
        pe_load_package((const u8 *)bi->compat_pack, bi->compat_pack_size);
    else
        kprintf("[pack] no module pack payload\n");
    kprintf("[compat] --- kernel PE export lookup + import binding probe ---\n");
    pe_bind_all_imports();
    pe_bind_imports("python.exe");
    pe_bind_imports("python312.dll");
    nt10_dll_init_hooks();
}

/* Round-3: probe a user-supplied tool PE (\compat\tool.exe) inside the NT10 VM.
 * NT10 ring3 currently runs x64 user-mode images only; report the real PE machine
 * class and stop the run with the NT10_TOOL_PROBE_DONE marker. */
__declspec(code_seg("INIT")) static void nt10_tool_probe(const u8 *d, u64 sz) {
    u32 lfanew;
    u16 machine = 0, magic = 0, nsec = 0;
    kprintf("\n[tool] === NT10 tool PE probe (\\compat\\tool.exe, %llu bytes) ===\n", sz);
    if (!d || sz < 0x40 || d[0] != 'M' || d[1] != 'Z') {
        kprintf("[tool] RESULT=BAD_DOS_HEADER\nNT10_TOOL_PROBE_DONE\n");
        qemu_exit(0x61);
    }
    lfanew = *(const u32 *)(d + 0x3c);
    if ((u64)lfanew + 0x40 > sz || *(const u32 *)(d + lfanew) != 0x4550U) {
        kprintf("[tool] RESULT=BAD_PE_HEADER lfanew=0x%x\nNT10_TOOL_PROBE_DONE\n", lfanew);
        qemu_exit(0x62);
    }
    machine = *(const u16 *)(d + lfanew + 4);
    nsec = *(const u16 *)(d + lfanew + 6);
    magic = *(const u16 *)(d + lfanew + 24);
    kprintf("[tool] PE machine=0x%x (%s) sections=%u optional_magic=0x%x\n",
            (u64)machine, machine == 0x8664 ? "AMD64" : (machine == 0x14c ? "I386" : "OTHER"),
            (u64)nsec, (u64)magic);
    if (machine == 0x8664) {
        kprintf("[tool] RESULT=X64_IMAGE_RECOGNIZED (needs its imported DLLs/APIs in modules.pak; not run)\n");
    } else {
        kprintf("[tool] RESULT=UNSUPPORTED_MACHINE (not x86_64; NT10 ring3 supports x64 only, no WoW64/32-bit subsystem; DLL imports cannot be satisfied either)\n");
    }
    kprintf("NT10_TOOL_PROBE_DONE\n");
    qemu_exit(0x60);
}

static NT10_BOOT_INFO g_boot_info_copy;

__declspec(dllexport) __declspec(code_seg("PAGELK")) u64 KiSystemStartup(NT10_BOOT_INFO *bi) {
    u32 eax, ebx, ecx, edx;
    char vendor[13];
    console_init();
    kprintf("\n============================================================\n");
    kprintf(" NT10 KERNEL M1 selftest : KiSystemStartup reached\n");
    kprintf("============================================================\n");
    if (!bi || bi->magic != NT10_BOOT_MAGIC) {
        kprintf("[boot] bad boot_info magic (bi=0x%llx)\n", (u64)bi);
        qemu_exit(1);
    }
    /* The loader's boot_info lives on the UEFI stack, which may sit above the
     * kernel's 1 GiB low identity window on 2 GiB guests.  Snapshot it into
     * kernel .data before vmm_init() switches to the smaller low mapping. */
    g_boot_info_copy = *bi;
    bi = &g_boot_info_copy;
    eax = 0; ecx = 0;
    __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(eax), "c"(ecx));
    vendor[0] = (char)(ebx & 0xFF); vendor[1] = (char)((ebx >> 8) & 0xFF);
    vendor[2] = (char)((ebx >> 16) & 0xFF); vendor[3] = (char)((ebx >> 24) & 0xFF);
    vendor[4] = (char)(edx & 0xFF); vendor[5] = (char)((edx >> 8) & 0xFF);
    vendor[6] = (char)((edx >> 16) & 0xFF); vendor[7] = (char)((edx >> 24) & 0xFF);
    vendor[8] = (char)(ecx & 0xFF); vendor[9] = (char)((ecx >> 8) & 0xFF);
    vendor[10] = (char)((ecx >> 16) & 0xFF); vendor[11] = (char)((ecx >> 24) & 0xFF);
    vendor[12] = 0;
    kprintf("[boot] base=0x%llx pe_base=0x%llx delta=0x%llx image=0x%llx\n",
            bi->load_base, bi->image_base_pe, bi->reloc_delta, bi->image_size);
    kprintf("[boot] CPU=%s ABI=%llu.0 (build %llu)\n", vendor,
            (u64)Nt10AbiMajor, (u64)Nt10AbiBuild);
    kprintf("[boot] relocation self-test=%s\n",
            g_ki_entry_pointer == (u64)&KiSystemStartup ? "PASS" : "FAIL");
    if (g_ki_entry_pointer != (u64)&KiSystemStartup) g_failures++;

    kprintf("\n[arch] initializing GDT/TSS/IDT/PIC/PIT...\n");
    arch_init_gdt_tss();
    arch_init_idt();
    arch_init_pic_pit();
    arch_init_syscall();
    kprintf("\n[sched] initializing kernel threads (main/idle + per-thread stacks)...\n");
    sched_init();
    test_result("GDT/TSS/IDT loaded", test_cpu_state(), "");

    test_result("exception #DE (div-by-zero)", test_exc_div0(), "");
    test_result("exception #UD (ud2)", test_exc_ud(), "");
    test_result("exception #GP (bad segment)", test_exc_gp(), "");
    test_result("exception #PF (unmapped read)", test_exc_pf(), "");
    test_result("exception #BP (int3)", test_exc_bp(), "");

    kprintf("\n[mm] initializing PMM/VMM/heap...\n");
    pmm_init(bi);
    test_pmm();
    vmm_init(bi);
    test_user_large_reserve();
    kprintf("\n[heap] initializing kernel heap...\n");
    heap_init();
    test_heap();
    {
        extern void nt10_boot_hooks(void);
        nt10_boot_hooks();
    }

    kprintf("\n[irq] enabling interrupts and testing PIT...\n");
    test_timer();

    kprintf("\n[threads] testing real kernel threads, per-thread stacks and PIT preemption...\n");
    test_threads();

    {
        extern int reactos_port_selftest(void);
        g_failures += reactos_port_selftest();
    }

    kprintf("\n[pe10] testing real CFG dispatch/GFIDS validation and exported Nt / Zw entries...\n");
    test_pe10_exports_and_cfg();

    compat_probe(bi);
    if (bi->compat_flags & 2) {
        nt10_tool_probe((const u8 *)bi->compat_tool_exe, bi->compat_tool_exe_size);
    }
    if (bi->compat_cmdline && bi->compat_cmdline_size) {
        extern void ps_set_cmdline_override(const char *s, u64 len);
        ps_set_cmdline_override((const char *)bi->compat_cmdline, bi->compat_cmdline_size);
    }
    nt10_set_rootfs_blob(bi->compat_rootfs, bi->compat_rootfs_size);
    {
        extern int reactos_edge_loader_selftest(void);
        g_failures += reactos_edge_loader_selftest();
    }
    nt10_set_py_files(bi->compat_pyzip, bi->compat_pyzip_size, bi->compat_pypth, bi->compat_pypth_size, bi->compat_tree, bi->compat_tree_size);
    if (bi->compat_nls_locale && bi->compat_nls_locale_size)
        ps_set_nls_blob(bi->compat_nls_locale, bi->compat_nls_locale_size);
    ps_set_cmdline_blob(bi->compat_cmdline, bi->compat_cmdline_size);

    kprintf("\n[result] kernel selftest failures=%d total_ticks=%llu\n", g_failures, g_ticks);
    if (g_failures == 0 && (bi->compat_flags & 1)) {
        kprintf("\n[python] boot flag set: attempting original python.exe entry\n");
        python_attempt();
    }
    if (g_failures == 0) {
        kprintf("\n[r3] launching native ring3 syscall test (Windows 19045 syscall numbers)...\n");
        if (!ring3_selftest()) {
            kprintf("NT10_R3_SYSCALL_FAIL\n");
            kprintf("NT10_SELFTEST_FAIL\n");
            qemu_exit(4);
        }
        for (;;) __asm__ __volatile__("cli; hlt");
    } else {
        kprintf("NT10_SELFTEST_FAIL\n");
        qemu_exit(2);
    }
    return NT10_RETURN_MAGIC;
}
