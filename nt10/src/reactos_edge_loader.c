/* reactos_edge_loader.c — Edge private DLL load probe + API-set IAT bridge.
 * Uses the real Edge 159 msedge_elf.dll if present in the NT10RF01 rootfs
 * archive; verifies PE map/reloc/import binding and export lookup.
 * Round 35: when the Edge probe pack is present (msedge_elf.dll mapped and the
 * primary image imports it), redirect the primary image's and msedge_elf's
 * KERNEL32 LoadLibrary* IAT slots to NT10's native user32 API-set resolver
 * (Nt10EdgeLoadLibrary*, exported by nt10_user32.dll).  This stays entirely in
 * the desktop-owned sources; shared pe.c/syscall.c are untouched.
 */
#include "nt10.h"

extern int nt10_rootfs_lookup(const char *name, const u8 **data, u64 *size);
extern int pe_load_dynamic_module(const char *name, u64 *out_base);
extern u64 pe_find_module(const char *name);
extern int pe_lookup_export(u64 base, const char *name, u64 *out_va);
extern u32 pe_module_count(void);
extern int pe_module_get(u32 index, const char **name, u64 *base, u64 *image_size, u64 *entry);

static u32 edge_rd32(const u8 *p) { return *(const u32 *)p; }
static u16 edge_rd16(const u8 *p) { return *(const u16 *)p; }

static int edge_ascii_eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}

static int edge_ascii_starts_ci(const char *a, const char *p)
{
    while (*p) {
        char ca = *a++, cb = *p++;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
    }
    return 1;
}

static int edge_module_imports_dll(u64 base, const char *want)
{
    const u8 *m = (const u8 *)base;
    u32 lfanew, imp_rva, imp_size, i;
    if (!base || edge_rd16(m) != 0x5A4D) return 0;
    lfanew = edge_rd32(m + 0x3C);
    if (edge_rd32(m + lfanew) != 0x00004550u) return 0;
    imp_rva = edge_rd32(m + lfanew + 24 + 112 + 8);
    imp_size = edge_rd32(m + lfanew + 24 + 112 + 12);
    if (!imp_rva || !imp_size) return 0;
    for (i = 0; i < 512; i++) {
        const u8 *d = m + imp_rva + i * 20;
        u32 name_rva = edge_rd32(d + 12), oft = edge_rd32(d + 0), ft = edge_rd32(d + 16);
        if (!name_rva && !oft && !ft) break;
        if (name_rva && edge_ascii_eq_ci((const char *)(m + name_rva), want)) return 1;
    }
    return 0;
}

/* Patch KERNEL32 LoadLibrary* + GetModuleFileNameW IAT slots to desktop hooks. */
static int edge_patch_module_iat(u64 base, const char *tag,
                                 const u64 *hook_vas, int extra)
{
    const u8 *m = (const u8 *)base;
    u32 lfanew, imp_rva, imp_size, i;
    int patched = 0;
    if (!base || edge_rd16(m) != 0x5A4D) return 0;
    lfanew = edge_rd32(m + 0x3C);
    if (edge_rd32(m + lfanew) != 0x00004550u) return 0;
    imp_rva = edge_rd32(m + lfanew + 24 + 112 + 8);
    imp_size = edge_rd32(m + lfanew + 24 + 112 + 12);
    if (!imp_rva || !imp_size) return 0;
    for (i = 0; i < 512; i++) {
        const u8 *d = m + imp_rva + i * 20;
        u32 name_rva = edge_rd32(d + 12), oft = edge_rd32(d + 0), ft = edge_rd32(d + 16);
        u32 j;
        if (!name_rva && !oft && !ft) break;
        if (!name_rva || !ft || !oft) continue;
        {
            const char *dllname = (const char *)(m + name_rva);
            if (!edge_ascii_eq_ci(dllname, "KERNEL32.dll") &&
                !edge_ascii_starts_ci(dllname, "api-ms-win-core-libraryloader-"))
                continue;
        }
        for (j = 0; j < 4096; j++) {
            u64 t = *(const u64 *)(m + oft + j * 8);
            const char *fn;
            int k;
            if (!t) break;
            if (t & (1ULL << 63)) continue;
            fn = (const char *)(m + (u32)t + 2);
            for (k = 0; k < 16; k++) {
                const char *want = k == 0 ? "LoadLibraryW" :
                                   k == 1 ? "LoadLibraryExW" :
                                   k == 2 ? "LoadLibraryA" :
                                   k == 3 ? "LoadLibraryExA" :
                                   k == 4 ? "GetModuleFileNameW" :
                                   k == 5 ? "GetFullPathNameW" :
                                   k == 6 ? "GetFileAttributesExW" :
                                   k == 7 ? "GetModuleHandleExW" :
                                   k == 8 ? "GetModuleHandleW" :
                                   k == 9 ? "GetProcAddress" :
                                   k == 10 ? "TlsAlloc" :
                                   k == 11 ? "TlsGetValue" :
                                   k == 12 ? "TlsSetValue" :
                                   k == 13 ? "TlsFree" :
                                   k == 14 ? "VirtualAlloc" : "HeapAlloc";
                if (k >= 10 && !extra) continue;
                if (edge_ascii_eq_ci(fn, want) && hook_vas[k]) {
                    *(volatile u64 *)(m + ft + j * 8) = hook_vas[k];
                    patched++;
                }
            }
        }
    }
    if (patched)
        kprintf("[edge-iat] %s: redirected %d KERNEL32 loader IAT slot(s) to native API-set resolver\n",
                tag, (u64)patched);
    return patched;
}

static int reactos_edge_iat_bridge(void)
{
    u64 user32, primary, edge_elf, hostfxr, hostpolicy, coreclr, clrjit, ucrt;
    u64 hooks[16];
    int total = 0;
    int is_edge = 0, is_ps = 0;
    primary = pe_find_module("python.exe");
    if (!primary) return 0;
    edge_elf = pe_find_module("msedge_elf.dll");
    if (edge_elf && edge_module_imports_dll(primary, "msedge_elf.dll"))
        is_edge = 1;
    hostfxr = pe_find_module("hostfxr.dll");
    hostpolicy = pe_find_module("hostpolicy.dll");
    coreclr = pe_find_module("coreclr.dll");
    clrjit = pe_find_module("clrjit.dll");
    if (hostfxr || hostpolicy || coreclr)
        is_ps = 1;
    if (!is_edge && !is_ps)
        return 0; /* not an Edge or PowerShell probe pack */
    user32 = pe_find_module("USER32.dll");
    if (!user32) {
        kprintf("[edge-iat] probe pack detected but USER32 missing -> skip\n");
        return 0;
    }
    hooks[0] = hooks[1] = hooks[2] = hooks[3] = hooks[4] = 0;
    hooks[5] = hooks[6] = hooks[7] = hooks[8] = hooks[9] = 0;
    hooks[10] = hooks[11] = hooks[12] = hooks[13] = hooks[14] = hooks[15] = 0;
    if (!pe_lookup_export(user32, "Nt10EdgeLoadLibraryW", &hooks[0]) ||
        !pe_lookup_export(user32, "Nt10EdgeLoadLibraryExW", &hooks[1]) ||
        !pe_lookup_export(user32, "Nt10EdgeLoadLibraryA", &hooks[2]) ||
        !pe_lookup_export(user32, "Nt10EdgeLoadLibraryExA", &hooks[3]) ||
        !pe_lookup_export(user32, "Nt10EdgeGetModuleFileNameW", &hooks[4]) ||
        !pe_lookup_export(user32, "Nt10EdgeGetFullPathNameW", &hooks[5]) ||
        !pe_lookup_export(user32, "Nt10EdgeGetFileAttributesExW", &hooks[6]) ||
        !pe_lookup_export(user32, "Nt10EdgeGetModuleHandleExW", &hooks[7]) ||
        !pe_lookup_export(user32, "Nt10EdgeGetModuleHandleW", &hooks[8]) ||
        !pe_lookup_export(user32, "Nt10EdgeGetProcAddress", &hooks[9]) ||
        !pe_lookup_export(user32, "Nt10EdgeTlsAlloc", &hooks[10]) ||
        !pe_lookup_export(user32, "Nt10EdgeTlsGetValue", &hooks[11]) ||
        !pe_lookup_export(user32, "Nt10EdgeTlsSetValue", &hooks[12]) ||
        !pe_lookup_export(user32, "Nt10EdgeTlsFree", &hooks[13]) ||
        !pe_lookup_export(user32, "Nt10EdgeVirtualAlloc", &hooks[14]) ||
        !pe_lookup_export(user32, "Nt10EdgeHeapAlloc", &hooks[15]) ||
        !hooks[0] || !hooks[1] || !hooks[2] || !hooks[3] || !hooks[4] || !hooks[5] || !hooks[6] || !hooks[7] || !hooks[8] || !hooks[9] || !hooks[10] || !hooks[11] || !hooks[12] || !hooks[13] || !hooks[14] || !hooks[15]) {
        kprintf("[edge-iat] native API-set resolver exports missing (h0=%llx) -> skip\n", hooks[0]);
        return 0;
    }
    if (is_edge) {
        total += edge_patch_module_iat(primary, "python.exe(msedge.exe)", hooks, 0);
        total += edge_patch_module_iat(edge_elf, "msedge_elf.dll", hooks, 0);
    } else {
        total += edge_patch_module_iat(primary, "python.exe(pwsh.exe)", hooks, 1);
        if (hostfxr) total += edge_patch_module_iat(hostfxr, "hostfxr.dll", hooks, 1);
        if (hostpolicy) total += edge_patch_module_iat(hostpolicy, "hostpolicy.dll", hooks, 1);
        if (coreclr) total += edge_patch_module_iat(coreclr, "coreclr.dll", hooks, 1);
        if (clrjit) total += edge_patch_module_iat(clrjit, "clrjit.dll", hooks, 1);
    }
    /* ucrtbase.dll resolves locale/string/appmodel APIs through the
     * api-ms-win-core-libraryloader-l1-1-0 contract at runtime (downlevel
     * API-set shims); redirect those import slots too so api-ms contract
     * names reach our native resolver instead of failing in the shared PE
     * loader. */
    ucrt = pe_find_module("ucrtbase.dll");
    if (ucrt) total += edge_patch_module_iat(ucrt, "ucrtbase.dll", hooks, is_ps);
    kprintf("[edge-iat] API-set bridge %s (%s pack, slots=%d, resolver=0x%llx)\n",
            total > 0 ? "PASS" : "NO_SLOTS", is_edge ? "Edge" : "PowerShell",
            total, hooks[0]);
    return 0;
}

int reactos_edge_loader_selftest(void)
{
    const u8 *raw = 0;
    u64 sz = 0, base = 0, va = 0;
    int ok = 1;
    int bridge_rc = reactos_edge_iat_bridge();
    (void)bridge_rc;
    if (!nt10_rootfs_lookup("msedge_elf.dll", &raw, &sz)) {
        kprintf("[edge-dll] msedge_elf.dll not in rootfs -> SKIP\n");
        return 0;
    }
    if (pe_load_dynamic_module("msedge_elf.dll", &base) != 0 || !base) {
        kprintf("[edge-dll] real msedge_elf.dll (%llu bytes) map/bind : FAIL\n", sz);
        return 1;
    }
    if (pe_find_module("msedge_elf.dll") != base) ok = 0;
    if (*(const u16 *)(base) != 0x5A4D) ok = 0;
    if (pe_lookup_export(base, "??0PwaHelperImpl@edge_pwahelper@@QEAA@XZ", &va) || !va) {
        if (!va) ok = 0;
    }
    kprintf("[edge-dll] real msedge_elf.dll (%llu B) mapped @0x%llx, PE exports bound%s\n",
            sz, base, ok ? " : PASS" : " : FAIL");
    return ok ? 0 : 1;
}
