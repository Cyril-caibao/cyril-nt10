/* pe.c — NT10 in-kernel PE32+ image mapper (sections, .reloc, user pages).
 * This is part of the native NT kernel path: no Wine/emulation involved. */
#include "nt10.h"

typedef struct {
    u64 base;
    u64 entry;
    u64 image_size;
    u64 reloc_count;
    u64 preferred_base;
    u32 num_sections;
} pe_load_result_t;

static u32 rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static u64 rd64(const u8 *p) {
    return (u64)rd32(p) | ((u64)rd32(p + 4) << 32);
}
static u16 rd16(const u8 *p) {
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}
static void wr64(u8 *p, u64 v) {
    int i;
    for (i = 0; i < 8; i++) p[i] = (u8)(v >> (8 * i));
}

/* Map a PE32+ image into the current user address space at base_hint (if
 * non-zero) or a kernel-chosen free base, copy sections, apply DIR64
 * relocations, return base/entry. Returns 0 on success, -1 on failure. */
int pe_load_image(const u8 *raw, u64 raw_size, u64 base_hint, void *out_result) {
    pe_load_result_t *out = (pe_load_result_t *)out_result;
    u32 lfanew, sig, machine, nsec, opt_size, magic, size_of_image, size_of_headers;
    u32 entry_rva, reloc_rva, reloc_size, num_dirs;
    u64 preferred, base, delta, pages, i, copied;
    const u8 *nt, *opt, *sec, *dirs;
    if (!raw || raw_size < 0x100 || !out) return -1;
    if (raw[0] != 'M' || raw[1] != 'Z') return -1;
    lfanew = rd32(raw + 0x3C);
    if (lfanew > raw_size - 0x108) return -1;
    nt = raw + lfanew;
    sig = rd32(nt);
    if (sig != 0x00004550u) return -1;
    machine = rd16(nt + 4);
    nsec = rd16(nt + 6);
    opt_size = rd16(nt + 20);
    if (machine != 0x8664u || nsec == 0 || nsec > 96 || opt_size < 240) return -1;
    opt = nt + 24;
    if ((u64)(opt - raw) + opt_size > raw_size) return -1;
    magic = rd16(opt);
    if (magic != 0x20Bu) return -1;
    entry_rva = rd32(opt + 16);
    size_of_image = rd32(opt + 56);
    size_of_headers = rd32(opt + 60);
    preferred = rd64(opt + 24);
    num_dirs = rd32(opt + 108);
    dirs = opt + 112;
    if (size_of_image == 0 || size_of_image > 0x4000000u || size_of_headers > size_of_image)
        return -1;
    if (size_of_headers > raw_size) size_of_headers = (u32)raw_size;

    pages = ((u64)size_of_image + 0xFFFULL) >> 12;
    base = vmm_user_alloc_pages(base_hint, pages, 0x7ULL);
    if (!base) return -1;

    memcpy((void *)base, raw, size_of_headers);

    sec = opt + opt_size;
    if ((u64)(sec - raw) + (u64)nsec * 40ULL > raw_size) return -1;
    for (i = 0; i < nsec; i++) {
        const u8 *sh = sec + i * 40;
        u32 vsize = rd32(sh + 8);
        u32 va = rd32(sh + 12);
        u32 raw_sz = rd32(sh + 16);
        u32 raw_ptr = rd32(sh + 20);
        u64 n;
        if (va >= size_of_image) continue;
        if (raw_sz == 0) continue;
        if (raw_ptr > raw_size || raw_sz > raw_size - raw_ptr) return -1;
        n = raw_sz;
        if (n > (u64)size_of_image - va) n = (u64)size_of_image - va;
        if (vsize && n > vsize) n = vsize;
        memcpy((void *)(base + va), raw + raw_ptr, n);
        copied += n;
    }

    delta = base - preferred;
    out->reloc_count = 0;
    if (num_dirs > 5) {
        reloc_rva = rd32(dirs + 5 * 8);
        reloc_size = rd32(dirs + 5 * 8 + 4);
        if (reloc_rva && reloc_size && reloc_rva < size_of_image) {
            u64 end = (u64)reloc_rva + reloc_size;
            u64 rva = reloc_rva;
            if (end > size_of_image) end = size_of_image;
            while (rva + 8 <= end) {
                u32 page_rva = rd32((const u8 *)(base + rva));
                u32 block_size = rd32((const u8 *)(base + rva + 4));
                u32 j;
                if (block_size < 8 || rva + block_size > end) break;
                for (j = 0; j < (block_size - 8) / 2; j++) {
                    u16 ent = rd16((const u8 *)(base + rva + 8 + j * 2));
                    u32 type = ent >> 12;
                    u32 off = ent & 0xFFF;
                    u64 at = (u64)page_rva + off;
                    if (type == 0) continue; /* IMAGE_REL_AMD64_ABSOLUTE */
                    if (type == 10 && at + 8 <= size_of_image && delta) {
                        u8 *slot = (u8 *)(base + at);
                        u64 val = rd64(slot);
                        wr64(slot, val + delta);
                        out->reloc_count++;
                    } else if (type == 3 || type == 2) {
                        /* HIGHLOW (32-bit) or LOW: not expected in x64 images */
                        return -1;
                    }
                }
                rva += block_size;
            }
        }
    }

    out->base = base;
    out->entry = base + entry_rva;
    out->image_size = size_of_image;
    out->preferred_base = preferred;
    out->num_sections = nsec;
    (void)copied;
    return 0;
}

/* Map one of the preloaded original Windows PE payloads for real (sections +
 * relocations) and print evidence. No imports are bound yet. */
void pe_map_probe(const char *tag, u64 raw_addr, u64 raw_size, u64 base_hint) {
    pe_load_result_t r;
    int ok;
    if (!raw_addr || raw_size < 0x100) {
        kprintf("[compat] %s : MAP SKIPPED (payload not loaded)\n", tag);
        return;
    }
    ok = pe_load_image((const u8 *)raw_addr, raw_size, base_hint, &r);
    if (ok != 0) {
        kprintf("[compat] %s : PE_MAP_FAIL (raw=%llu)\n", tag, raw_size);
        return;
    }
    kprintf("[compat] %s : PE_MAP_OK base=0x%llx entry=0x%llx image=0x%llx sections=%u relocs=%llu (preferred=0x%llx)\n",
            tag, r.base, r.entry, r.image_size, r.num_sections, r.reloc_count, r.preferred_base);
    if (pe_register_module(tag, r.base))
        kprintf("[compat] %s : registered in module table at 0x%llx\n", tag, r.base);
    else
        kprintf("[compat] %s : module registration FAILED\n", tag);
    kprintf("[compat] %s : STAGE=PE_MAPPED_IN_USER_VA, NEXT=ntdll/Win32 imports+run NOT_ATTEMPTED\n", tag);
}

/* ---- Export/import resolver over mapped user-mode PE images ---- */
#define PE_MAX_MODULES 48

typedef struct {
    char name[56];
    u64 base;
    u64 image_size;
    u32 used;
} pe_module_t;

static pe_module_t g_pe_modules[PE_MAX_MODULES];

static int pe_ieq(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}

static void pe_copy_name(char *dst, u64 cap, const char *src) {
    u64 i = 0;
    if (!cap) return;
    while (src[i] && i + 1 < cap) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

static int pe_starts_ci(const char *s, const char *prefix) {
    while (*prefix) {
        char a = *s++, b = *prefix++;
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (!a || a != b) return 0;
    }
    return 1;
}

static int pe_alias_dll(const char *name, char *out, u64 cap) {
    if (pe_starts_ci(name, "api-ms-win-crt-")) {
        pe_copy_name(out, cap, "ucrtbase.dll");
        return 1;
    }
    if (pe_starts_ci(name, "api-ms-win-core-")) {
        pe_copy_name(out, cap, "KernelBase.dll");
        return 1;
    }
    /* All remaining API set contracts (eventing/security/service/...) live in
     * KernelBase or one of the Win32 host DLLs; route to KernelBase first and
     * let the per-symbol fallback scan below find another host if needed. */
    if (pe_starts_ci(name, "api-ms-win-") || pe_starts_ci(name, "ext-ms-")) {
        pe_copy_name(out, cap, "KernelBase.dll");
        return 1;
    }
    pe_copy_name(out, cap, name);
    return 0;
}

int pe_register_module(const char *name, u64 base) {
    u64 nt, opt, image_size;
    u32 i;
    if (!name || !base) return 0;
    for (i = 0; i < PE_MAX_MODULES; i++) {
        if (g_pe_modules[i].used && pe_ieq(g_pe_modules[i].name, name))
            return (g_pe_modules[i].base == base) ? 1 : 0;
    }
    nt = base + rd32((const u8 *)(base + 0x3C));
    if (rd32((const u8 *)nt) != 0x00004550u) return 0;
    opt = nt + 24;
    if (rd16((const u8 *)opt) != 0x20Bu) return 0;
    image_size = rd32((const u8 *)(opt + 56));
    for (i = 0; i < PE_MAX_MODULES; i++) {
        if (!g_pe_modules[i].used) {
            pe_copy_name(g_pe_modules[i].name, sizeof(g_pe_modules[i].name), name);
            g_pe_modules[i].base = base;
            g_pe_modules[i].image_size = image_size;
            g_pe_modules[i].used = 1;
            return 1;
        }
    }
    return 0;
}

u64 pe_find_module(const char *name) {
    char alias[64];
    u32 i;
    if (!name) return 0;
    pe_alias_dll(name, alias, sizeof(alias));
    for (i = 0; i < PE_MAX_MODULES; i++) {
        if (g_pe_modules[i].used &&
            (pe_ieq(g_pe_modules[i].name, name) || pe_ieq(g_pe_modules[i].name, alias)))
            return g_pe_modules[i].base;
    }
    return 0;
}

static int pe_lookup_export_internal(u64 base, const char *name, u32 ordinal,
                                     int by_ordinal, u64 *out_va, int depth) {
    u64 nt, opt, exp, exp_rva, exp_size, funcs, names, ords;
    u32 nfuncs, nnames, base_ord, i;
    u32 func_rva = 0;
    int found = 0;
    if (!base || depth > 8) return 0;
    nt = base + rd32((const u8 *)(base + 0x3C));
    if (rd32((const u8 *)nt) != 0x00004550u) return 0;
    opt = nt + 24;
    if (rd16((const u8 *)opt) != 0x20Bu) return 0;
    exp_rva = rd32((const u8 *)(opt + 112));
    exp_size = rd32((const u8 *)(opt + 116));
    if (!exp_rva || !exp_size) return 0;
    exp = base + exp_rva;
    base_ord = rd32((const u8 *)(exp + 0x10));
    nfuncs = rd32((const u8 *)(exp + 0x14));
    nnames = rd32((const u8 *)(exp + 0x18));
    funcs = base + rd32((const u8 *)(exp + 0x1C));
    names = base + rd32((const u8 *)(exp + 0x20));
    ords = base + rd32((const u8 *)(exp + 0x24));
    if (by_ordinal) {
        u32 idx = ordinal - base_ord;
        if (ordinal < base_ord || idx >= nfuncs) return 0;
        func_rva = rd32((const u8 *)(funcs + idx * 4));
        found = 1;
    } else if (name) {
        for (i = 0; i < nnames; i++) {
            u64 nrva = rd32((const u8 *)(names + i * 4));
            const char *n = (const char *)(base + nrva);
            if (strcmp(n, name) == 0) {
                u32 oi = rd16((const u8 *)(ords + i * 2));
                if (oi < nfuncs) { func_rva = rd32((const u8 *)(funcs + oi * 4)); found = 1; }
                break;
            }
        }
    }
    if (!found || func_rva == 0) return 0;
    if (func_rva >= exp_rva && func_rva < exp_rva + exp_size) {
        /* Forwarder string "DLL.Function" (possibly module.func). */
        const char *fw = (const char *)(base + func_rva);
        char dll[64], fn[128];
        u64 j = 0, k = 0;
        while (fw[j] && fw[j] != '.' && j + 1 < sizeof(dll)) { dll[j] = fw[j]; j++; }
        dll[j] = 0;
        if (fw[j] != '.') return 0;
        j++;
        while (fw[j] && k + 1 < sizeof(fn)) { fn[k++] = fw[j++]; }
        fn[k] = 0;
        /* Forwarder module names omit the .dll suffix ("NTDLL.Rtl..."). */
        {
            char lookup[80];
            u64 dl = strlen(dll);
            int has_dot = 0;
            for (k = 0; k < dl; k++) if (dll[k] == '.') has_dot = 1;
            pe_copy_name(lookup, sizeof(lookup), dll);
            if (!has_dot) {
                u64 pos = dl;
                if (pos + 4 < sizeof(lookup)) {
                    lookup[pos++] = '.'; lookup[pos++] = 'd'; lookup[pos++] = 'l'; lookup[pos++] = 'l';
                    lookup[pos] = 0;
                }
            }
            if (fn[0] == '#') {
                u32 ord = 0;
                for (k = 1; fn[k]; k++) ord = ord * 10 + (fn[k] - '0');
                return pe_lookup_export_internal(pe_find_module(lookup), 0, ord, 1, out_va, depth + 1);
            }
            return pe_lookup_export_internal(pe_find_module(lookup), fn, 0, 0, out_va, depth + 1);
        }
    }
    *out_va = base + func_rva;
    return 1;
}

static int pe_lookup_export_any(const char *name, u64 *out_va) {
    static const char *cands[] = {
        "KernelBase.dll", "ADVAPI32.dll", "sechost.dll", "rpcrt4.dll",
        "ucrtbase.dll", "msvcrt.dll", "ntdll.dll", "USER32.dll", "bcrypt.dll"
    };
    u32 i;
    for (i = 0; i < sizeof(cands) / sizeof(cands[0]); i++) {
        u64 b = pe_find_module(cands[i]);
        if (b && pe_lookup_export_internal(b, name, 0, 0, out_va, 0)) return 1;
    }
    return 0;
}

int pe_lookup_export(u64 base, const char *name, u64 *out_va) {
    return pe_lookup_export_internal(base, name, 0, 0, out_va, 0);
}

int pe_lookup_export_ordinal(u64 base, u32 ordinal, u64 *out_va) {
    return pe_lookup_export_internal(base, 0, ordinal, 1, out_va, 0);
}

/* Map every PE in a simple NT10PK01 module pack:
 *   offset 0: char magic[8]="NT10PK01"; u32 count; u32 reserved;
 *   then count entries { char name[64]; u64 offset; u64 size; } (80 bytes each).
 * Payload offsets are from the start of the pack. */
int pe_load_package(const u8 *pak, u64 size) {
    static u64 cursor = 0x200000000ULL;
    u32 count, i;
    if (!pak || size < 16) return 0;
    if (pak[0] != 'N' || pak[1] != 'T' || pak[2] != '1' || pak[3] != '0' ||
        pak[4] != 'P' || pak[5] != 'K' || pak[6] != '0' || pak[7] != '1') {
        kprintf("[pack] bad magic\n");
        return 0;
    }
    count = rd32(pak + 8);
    if (count == 0 || count > 32 || 16 + (u64)count * 80ULL > size) {
        kprintf("[pack] invalid count=%u size=%llu\n", (u64)count, size);
        return 0;
    }
    for (i = 0; i < count; i++) {
        const u8 *ent = pak + 16 + i * 80;
        char name[65];
        u64 off = rd64(ent + 64);
        u64 sz = rd64(ent + 72);
        pe_load_result_t r;
        u64 j;
        for (j = 0; j < 64 && ent[j]; j++) name[j] = (char)ent[j];
        name[j] = 0;
        if (!name[0] || off < 16 + (u64)count * 80ULL || off > size || sz == 0 || sz > size - off) {
            kprintf("[pack] bad entry %u (%s)\n", (u64)i, name);
            continue;
        }
        cursor = (cursor + 0xFFFFFULL) & ~0xFFFFFULL;
        if (pe_load_image(pak + off, sz, cursor, &r) != 0) {
            kprintf("[pack] PE_MAP_FAIL %s (size=%llu)\n", name, sz);
            continue;
        }
        pe_register_module(name, r.base);
        kprintf("[pack] mapped %s @0x%llx image=0x%llx relocs=%llu\n",
                name, r.base, r.image_size, r.reloc_count);
        cursor = (r.base + r.image_size + 0xFFFFFULL) & ~0xFFFFFULL;
    }
    return 1;
}

/* Bind the import table of a registered module against the module registry.
 * Writes resolved VA into IAT (FirstThunk) and prints coverage. */

/* ---- Delay-import binding with safe fallback stubs ----
 * Some KernelBase/ntdll paths lazily call ext-ms-win-* contract functions
 * (e.g. TermsrvOpenRegEntry in ext-ms-win-kernel32-registry-l1-1-0.dll).
 * In the NT10 compat module pack those contract hosts are absent; leaving
 * the delay IAT untouched makes the delay-load helper resolve to NULL and
 * jump to RIP=0. Bind delay imports eagerly at boot: resolve exported
 * symbols normally and point unresolved ones at a tiny user-mode
 * "xor eax,eax; ret" stub so optional-extension calls fail safely. */
static u64 g_pe_delay_stub_va;
static u64 pe_delay_stub_va(void) {
    u64 va;
    if (g_pe_delay_stub_va) return g_pe_delay_stub_va;
    va = 0x7FF60000ULL;
    if (vmm_user_alloc_pages(va, 1, 0x7ULL)) {
        volatile u8 *p = (volatile u8 *)va;
        p[0] = 0x31; /* xor eax,eax */
        p[1] = 0xC0;
        p[2] = 0xC3; /* ret */
        g_pe_delay_stub_va = va;
        kprintf("[imports] delay-fallback stub @0x%llx\n", va);
    }
    return g_pe_delay_stub_va;
}

static u64 pe_delay_field_va(u64 base, u64 image_size, u32 field, int rva_based) {
    u64 v = (u64)field;
    if (rva_based) return base + v;
    if (v >= base && v < base + image_size) return v;
    return base + v;
}

static void pe_bind_delay_imports(u64 base, const char *tag, int verbose) {
    u64 nt, opt, image_size;
    u32 ndirs, dir_rva, dir_size, d, total = 0, resolved = 0, stubbed = 0;
    u64 stub;
    if (!base) return;
    nt = base + rd32((const u8 *)(base + 0x3C));
    opt = nt + 24;
    image_size = rd32((const u8 *)(opt + 56));
    ndirs = rd32((const u8 *)(opt + 108));
    if (ndirs <= 13) return;
    dir_rva = rd32((const u8 *)(opt + 112 + 13 * 8));
    dir_size = rd32((const u8 *)(opt + 112 + 13 * 8 + 4));
    if (!dir_rva || !dir_size) return;
    stub = pe_delay_stub_va();
    for (d = 0; d < dir_size / 32; d++) {
        const u8 *de = (const u8 *)(base + (u64)dir_rva + (u64)d * 32);
        u32 attr = rd32(de);
        u32 name_f = rd32(de + 4);
        u32 iat_f = rd32(de + 12);
        u32 int_f = rd32(de + 16);
        int rva_based = (attr & 1) != 0;
        const char *dll_name;
        char alias[64];
        u64 target, iat_va, int_va;
        u32 idx;
        if (!name_f && !iat_f && !int_f) break;
        if (!name_f || !iat_f || !int_f) continue;
        dll_name = (const char *)(base + name_f); /* PE32+ descriptors are RVA based in practice */
        if (!rva_based) {
            u64 nv = pe_delay_field_va(base, image_size, name_f, 0);
            dll_name = (const char *)nv;
        }
        pe_alias_dll(dll_name, alias, sizeof(alias));
        target = pe_find_module(dll_name);
        iat_va = pe_delay_field_va(base, image_size, iat_f, rva_based);
        int_va = pe_delay_field_va(base, image_size, int_f, rva_based);
        for (idx = 0; idx < 4096; idx++) {
            u64 t = *(volatile u64 *)(int_va + (u64)idx * 8);
            u64 va = 0;
            int ok = 0;
            if (!t) break;
            total++;
            if (t & (1ULL << 63)) {
                if (target) ok = pe_lookup_export_ordinal(target, (u32)(t & 0xFFFF), &va);
            } else {
                const char *fn = (const char *)(base + (u32)t + 2);
                if (target) ok = pe_lookup_export(target, fn, &va);
                if (!ok && (pe_starts_ci(dll_name, "api-ms-win-") || pe_starts_ci(dll_name, "ext-ms-")))
                    ok = pe_lookup_export_any(fn, &va);
            }
            if (ok) {
                *(volatile u64 *)(iat_va + (u64)idx * 8) = va;
                resolved++;
            } else if (stub) {
                *(volatile u64 *)(iat_va + (u64)idx * 8) = stub;
                stubbed++;
            }
        }
        if (verbose)
            kprintf("[imports]   delay %s -> %s : target=%s\n", dll_name, alias, target ? "found" : "missing");
    }
    if (total || verbose)
        kprintf("[imports] %s DELAY_IMPORTS: total=%llu resolved=%llu stub=%llu\n",
                tag, (u64)total, (u64)resolved, (u64)stubbed);
}

static void pe_bind_imports_impl(const char *tag, int verbose) {
    u64 base = pe_find_module(tag);
    u64 nt, opt, imp_rva, imp_size, imp;
    u32 dll_count = 0, dll_present = 0, dll_missing = 0;
    u32 funcs_total = 0, funcs_resolved = 0, funcs_missing = 0;
    if (!base) {
        kprintf("[imports] %s : NOT_REGISTERED\n", tag);
        return;
    }
    nt = base + rd32((const u8 *)(base + 0x3C));
    opt = nt + 24;
    imp_rva = rd32((const u8 *)(opt + 112 + 8));
    imp_size = rd32((const u8 *)(opt + 112 + 12));
    if (!imp_rva || !imp_size) {
        kprintf("[imports] %s : no import directory\n", tag);
        pe_bind_delay_imports(base, tag, verbose);
        return;
    }
    imp = base + imp_rva;
    for (;;) {
        const u8 *d = (const u8 *)imp;
        u64 oft_rva = rd32(d + 0), name_rva = rd32(d + 12), ft_rva = rd32(d + 16);
        const char *dll_name;
        char alias[64];
        u64 target, thunk_va, iat_va;
        u32 idx, dll_total = 0, dll_ok = 0, dll_bad = 0;
        int printed_missing = 0;
        if (rd32(d + 0) == 0 && name_rva == 0 && rd32(d + 16) == 0) break;
        if (rd32(d) == 0 && rd32(d + 4) == 0 && rd32(d + 8) == 0 &&
            rd32(d + 12) == 0 && rd32(d + 16) == 0) break;
        dll_name = (const char *)(base + name_rva);
        pe_alias_dll(dll_name, alias, sizeof(alias));
        target = pe_find_module(dll_name);
        dll_count++;
        if (!target) {
            dll_missing++;
            /* Count entries to keep missing-function totals honest. */
            thunk_va = base + (oft_rva ? oft_rva : ft_rva);
            for (idx = 0; idx < 0x10000; idx++) {
                u64 t = *(volatile u64 *)(thunk_va + idx * 8);
                if (!t) break;
                dll_total++;
            }
            funcs_total += dll_total;
            funcs_missing += dll_total;
            if (verbose)
                kprintf("[imports]   %s MISSING_MODULE (alias=%s, funcs=%llu)\n",
                        dll_name, alias, (u64)dll_total);
            imp += 20;
            continue;
        }
        dll_present++;
        thunk_va = base + (oft_rva ? oft_rva : ft_rva);
        iat_va = base + ft_rva;
        for (idx = 0; idx < 0x10000; idx++) {
            u64 t = *(volatile u64 *)(thunk_va + idx * 8);
            u64 va = 0;
            int ok = 0;
            if (!t) break;
            dll_total++;
            if (t & (1ULL << 63)) {
                u32 ord = (u32)(t & 0xFFFF);
                ok = pe_lookup_export_ordinal(target, ord, &va);
            } else {
                const char *fn = (const char *)(base + (u32)t + 2);
                ok = pe_lookup_export(target, fn, &va);
                if (!ok && (pe_starts_ci(dll_name, "api-ms-win-") || pe_starts_ci(dll_name, "ext-ms-")))
                    ok = pe_lookup_export_any(fn, &va);
                if (!ok) {
                    if (verbose && printed_missing < 3) {
                        kprintf("[imports]     missing %s!%s\n", dll_name, fn);
                        printed_missing++;
                    }
                }
            }
            if (ok) {
                *(volatile u64 *)(iat_va + idx * 8) = va;
                dll_ok++;
                funcs_resolved++;
            } else {
                dll_bad++;
                funcs_missing++;
            }
            funcs_total++;
        }
        if (verbose)
            kprintf("[imports]   %s [%s -> %s] : %llu/%llu resolved\n",
                    dll_name, target ? "loaded" : "missing", alias, (u64)dll_ok, (u64)dll_total);
        imp += 20;
    }
    kprintf("[imports] %s SUMMARY: dlls=%llu present=%llu missing=%llu | funcs=%llu resolved=%llu missing=%llu\n",
            tag, (u64)dll_count, (u64)dll_present, (u64)dll_missing,
            (u64)funcs_total, (u64)funcs_resolved, (u64)funcs_missing);
    kprintf("[imports] %s STAGE=IAT_BIND_ATTEMPTED (IMPORT_CONTRACT only; no DLL entry executed)\n", tag);
    pe_bind_delay_imports(base, tag, verbose);
}

void pe_bind_imports(const char *tag) {
    pe_bind_imports_impl(tag, 1);
}

void pe_bind_all_imports(void) {
    u32 i, count = 0;
    for (i = 0; i < PE_MAX_MODULES; i++) {
        if (!g_pe_modules[i].used) continue;
        if (pe_ieq(g_pe_modules[i].name, "python.exe") ||
            pe_ieq(g_pe_modules[i].name, "python312.dll")) continue;
        pe_bind_imports_impl(g_pe_modules[i].name, 0);
        count++;
    }
    kprintf("[imports] BIND_ALL: attempted %llu additional modules (quiet mode)\n", (u64)count);
}

u64 pe_entry_point(u64 base) {
    u64 nt, opt;
    if (!base) return 0;
    nt = base + rd32((const u8 *)(base + 0x3C));
    if (rd32((const u8 *)nt) != 0x00004550u) return 0;
    opt = nt + 24;
    if (rd16((const u8 *)opt) != 0x20Bu) return 0;
    return base + rd32((const u8 *)(opt + 16));
}

u32 pe_module_count(void) {
    u32 i, n = 0;
    for (i = 0; i < PE_MAX_MODULES; i++) if (g_pe_modules[i].used) n++;
    return n;
}

int pe_module_get(u32 index, const char **name, u64 *base, u64 *image_size, u64 *entry) {
    u32 i, n = 0;
    for (i = 0; i < PE_MAX_MODULES; i++) {
        if (!g_pe_modules[i].used) continue;
        if (n == index) {
            if (name) *name = g_pe_modules[i].name;
            if (base) *base = g_pe_modules[i].base;
            if (image_size) *image_size = g_pe_modules[i].image_size;
            if (entry) *entry = pe_entry_point(g_pe_modules[i].base);
            return 1;
        }
        n++;
    }
    return 0;
}
