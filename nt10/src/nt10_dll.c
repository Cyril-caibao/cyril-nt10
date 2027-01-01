/* nt10_dll.c — NT10 runtime DLL/extension loader bridge for preloaded modules.
 *
 * All modules of the NT10PK01 pack (system DLLs, CPython .pyd extensions and
 * their MSVC/OpenSSL/sqlite dependencies) are mapped into user VA at boot by
 * pe.c.  This file installs small user-mode syscall thunks into the IAT of
 * python.exe / python312.dll for LoadLibrary(Ex)W/A, GetProcAddress, FreeLibrary,
 * GetModuleHandle W/A and GetModuleFileNameW, so CPython dynload_win can import
 * extension modules that are already mapped.  No Wine/emulation involved. */
#include "nt10.h"

static inline u32 dll_rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static int dll_ieq(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}
static const char *dll_basename(const char *p) {
    const char *last = p;
    for (const char *s = p; *s; s++)
        if (*s == '\\' || *s == '/' || *s == ':') last = s + 1;
    return last;
}

static u64 g_dll_thunk_page;
static int g_dll_hooks_ready;

/* stub index -> syscall number 0x1f0 + index */
static const struct {
    const char *name;
    int stub;
} g_dll_hooks[] = {
    { "LoadLibraryExW", 0 },
    { "LoadLibraryW", 0 },
    { "GetProcAddress", 1 },
    { "FreeLibrary", 2 },
    { "LoadLibraryA", 3 },
    { "LoadLibraryExA", 3 },
    { "GetModuleHandleW", 4 },
    { "GetModuleFileNameW", 5 },
    { "GetModuleHandleA", 6 },
    { "AddDllDirectory", 7 },
    { "RemoveDllDirectory", 8 },
    { "GetModuleHandleExW", 9 },
};

static void dll_emit_stub(u8 *p, u32 nr) {
    p[0] = 0x4C; p[1] = 0x8B; p[2] = 0xD1;          /* mov r10, rcx */
    p[3] = 0xB8; p[4] = (u8)(nr); p[5] = (u8)(nr >> 8);
    p[6] = (u8)(nr >> 16); p[7] = (u8)(nr >> 24);    /* mov eax, nr */
    p[8] = 0x0F; p[9] = 0x05;                        /* syscall */
    p[10] = 0xC3;                                    /* ret */
    for (int i = 11; i < 16; i++) p[i] = 0xCC;
}

static int dll_patch_module(const char *tag) {
    u64 base = pe_find_module(tag);
    if (!base) return 0;
    u32 lfanew = dll_rd32((const u8 *)(base + 0x3C));
    const u8 *nt = (const u8 *)(base + lfanew);
    if (dll_rd32(nt) != 0x00004550u) return 0;
    const u8 *opt = nt + 24;
    u32 imp_rva = dll_rd32(opt + 112 + 8);
    u32 imp_size = dll_rd32(opt + 112 + 12);
    if (!imp_rva || !imp_size) return 0;
    u32 patched = 0;
    for (u32 off = 0; off + 20 <= imp_size; off += 20) {
        const u8 *d = (const u8 *)(base + imp_rva + off);
        u32 oft = dll_rd32(d), name_rva = dll_rd32(d + 12), ft = dll_rd32(d + 16);
        if (!oft && !name_rva && !ft) break;
        if (!name_rva || !ft) continue;
        const char *dll = (const char *)(base + name_rva);
        if (!dll_ieq(dll, "KERNEL32.dll") && !dll_ieq(dll, "KERNELBASE.dll") &&
            !dll_ieq(dll, "ntdll.dll"))
            continue;
        u32 thunk_rva = oft ? oft : ft;
        if (!oft) continue; /* bound IAT no longer carries names */
        for (u32 idx = 0; idx < 0x10000; idx++) {
            u64 t = *(volatile u64 *)(base + thunk_rva + (u64)idx * 8);
            if (!t) break;
            if (t & (1ULL << 63)) continue; /* ordinal import */
            const char *fn = (const char *)(base + (u32)t + 2);
            for (u32 h = 0; h < sizeof(g_dll_hooks) / sizeof(g_dll_hooks[0]); h++) {
                if (strcmp(fn, g_dll_hooks[h].name) == 0) {
                    *(volatile u64 *)(base + ft + (u64)idx * 8) =
                        g_dll_thunk_page + (u64)g_dll_hooks[h].stub * 16;
                    patched++;
                    break;
                }
            }
        }
    }
    kprintf("[dll] hook %s: patched=%llu\n", tag, (u64)patched);
    return (int)patched;
}


/* Patch every module's IAT entry that imports dllname!fname to newva.
 * Used to route BCryptGenRandom (entropy via KsecDD) to the kernel-provided
 * user-mode RNG stub.  Returns number of patched slots. */
int nt10_dll_patch_iat_function(const char *dllname, const char *fname, u64 newva) {
    int patched = 0;
    u32 n = pe_module_count();
    for (u32 m = 0; m < n; m++) {
        const char *tag = 0; u64 base = 0;
        if (!pe_module_get(m, &tag, &base, 0, 0) || !tag || !base) continue;
        if (dll_ieq(tag, "bcrypt.dll")) continue;
        u32 lfanew = dll_rd32((const u8 *)(base + 0x3C));
        const u8 *nt = (const u8 *)(base + lfanew);
        if (dll_rd32(nt) != 0x00004550u) continue;
        const u8 *opt = nt + 24;
        u32 imp_rva = dll_rd32(opt + 112 + 8);
        u32 imp_size = dll_rd32(opt + 112 + 12);
        if (!imp_rva || !imp_size) continue;
        for (u32 off = 0; off + 20 <= imp_size; off += 20) {
            const u8 *d = (const u8 *)(base + imp_rva + off);
            u32 oft = dll_rd32(d), name_rva = dll_rd32(d + 12), ft = dll_rd32(d + 16);
            if (!oft && !name_rva && !ft) break;
            if (!oft || !name_rva || !ft) continue;
            const char *dll = (const char *)(base + name_rva);
            if (!dll_ieq(dll, dllname)) continue;
            for (u32 idx = 0; idx < 0x4000; idx++) {
                u64 t = *(volatile u64 *)(base + oft + (u64)idx * 8);
                if (!t) break;
                if (t & (1ULL << 63)) continue;
                const char *fn = (const char *)(base + (u32)t + 2);
                if (strcmp(fn, fname) == 0) {
                    *(volatile u64 *)(base + ft + (u64)idx * 8) = newva;
                    patched++;
                    break;
                }
            }
        }
    }
    return patched;
}

void nt10_dll_init_hooks(void) {
    if (g_dll_hooks_ready) return;
    u64 page = vmm_user_alloc_pages(0, 1, 0x7);
    if (!page) {
        kprintf("[dll] thunk page allocation FAILED\n");
        return;
    }
    g_dll_thunk_page = page;
    for (u32 i = 0; i < 10; i++) dll_emit_stub((u8 *)(page + (u64)i * 16), 0x1F0 + i);
    {
        u32 p1 = 0, p2 = 0, p3 = 0;
        u32 n = pe_module_count();
        p1 = (u32)dll_patch_module("python.exe");
        p2 = (u32)dll_patch_module("python312.dll");
        /* Also hook IATs of runtime DLLs / extension modules (OpenSSL, sqlite,
         * CPython .pyd).  System DLLs keep their real implementations. */
        for (u32 i = 0; i < n; i++) {
            const char *nm = 0; u64 mb = 0;
            if (!pe_module_get(i, &nm, &mb, 0, 0) || !nm) continue;
            if (dll_ieq(nm, "python.exe") || dll_ieq(nm, "python312.dll")) continue;
            if (dll_ieq(nm, "ntdll.dll") || dll_ieq(nm, "kernel32.dll") ||
                dll_ieq(nm, "kernelbase.dll") || dll_ieq(nm, "ucrtbase.dll") ||
                dll_ieq(nm, "advapi32.dll") || dll_ieq(nm, "user32.dll") ||
                dll_ieq(nm, "rpcrt4.dll") || dll_ieq(nm, "sechost.dll") ||
                dll_ieq(nm, "msvcrt.dll") || dll_ieq(nm, "bcrypt.dll") ||
                dll_ieq(nm, "vcruntime140.dll") || dll_ieq(nm, "vcruntime140_1.dll") ||
                dll_ieq(nm, "nt10probe.dll"))
                continue;
            p3 += (u32)dll_patch_module(nm);
        }
        g_dll_hooks_ready = 1;
        kprintf("[dll] loader hooks ready: thunks=0x%llx modules=%llu patched=%llu+%llu+%llu\n",
                page, (u64)pe_module_count(), (u64)p1, (u64)p2, (u64)p3);
    }
}

static int dll_base_registered(u64 base) {
    u32 n = pe_module_count();
    for (u32 i = 0; i < n; i++) {
        u64 mb = 0;
        if (pe_module_get(i, 0, &mb, 0, 0) && mb == base) return 1;
    }
    return 0;
}

u64 nt10_dll_load_name(const char *path) {
    if (!path || !path[0]) return 0;
    const char *bn = dll_basename(path);
    u64 base = pe_find_module(bn);
    if (!base) base = pe_find_module(path);
    if (!base) {
        kprintf("[dll] LoadLibrary \"%s\" -> NOT PRELOADED\n", path);
        return 0;
    }
    kprintf("[dll] LoadLibrary \"%s\" -> 0x%llx\n", path, base);
    return base;
}

u64 nt10_dll_get_handle(const char *path) {
    if (!path || !path[0]) return pe_find_module("python.exe");
    const char *bn = dll_basename(path);
    u64 base = pe_find_module(bn);
    if (!base) base = pe_find_module(path);
    return base;
}

u64 nt10_dll_lookup(u64 base, const char *name, int by_ordinal, u32 ordinal) {
    if (!base || !dll_base_registered(base)) return 0;
    u64 va = 0;
    int ok;
    if (by_ordinal) ok = pe_lookup_export_ordinal(base, ordinal, &va);
    else ok = pe_lookup_export(base, name, &va);
    if (!ok) {
        if (by_ordinal) kprintf("[dll] GetProcAddress 0x%llx #%u -> NOT FOUND\n", base, (u64)ordinal);
        else kprintf("[dll] GetProcAddress 0x%llx %s -> NOT FOUND\n", base, name ? name : "(null)");
        return 0;
    }
    return va;
}

int nt10_dll_name_for_base(u64 base, char *out, u64 cap) {
    u32 n = pe_module_count();
    for (u32 i = 0; i < n; i++) {
        const char *nm = 0;
        u64 mb = 0;
        if (pe_module_get(i, &nm, &mb, 0, 0) && mb == base && nm) {
            u64 j = 0;
            while (nm[j] && j + 1 < cap) { out[j] = nm[j]; j++; }
            out[j] = 0;
            return 1;
        }
    }
    return 0;
}

/* Exported kernel-side Ldr subset (for in-kernel callers and export parity). */
__declspec(dllexport) u32 LdrLoadDll(u64 path, u64 flags, void *unicode_name, void **out_handle) {
    (void)path; (void)flags;
    if (!out_handle) return 0xC0000005u;
    *out_handle = 0;
    if (!unicode_name) return 0xC000000Du;
    return 0xC00000BBu; /* user-mode thunk path is used inside NT10 ring3 */
}
