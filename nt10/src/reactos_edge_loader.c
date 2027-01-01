/* reactos_edge_loader.c — Edge private DLL load probe for NT10's dynamic loader.
 * Uses the real Edge 159 msedge_elf.dll if present in the NT10RF01 rootfs
 * archive; verifies PE map/reloc/import binding and export lookup.  This is
 * only a loader proof (no Win32k/Chromium execution).
 */
#include "nt10.h"

extern int nt10_rootfs_lookup(const char *name, const u8 **data, u64 *size);
extern int pe_load_dynamic_module(const char *name, u64 *out_base);
extern u64 pe_find_module(const char *name);
extern int pe_lookup_export(u64 base, const char *name, u64 *out_va);

int reactos_edge_loader_selftest(void)
{
    const u8 *raw = 0;
    u64 sz = 0, base = 0, va = 0;
    int ok = 1;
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
        /* Some exports may not be present if Edge version changes; 69 exports
         * are built into this 159.0.4402.78 payload. */
        if (!va) ok = 0;
    }
    kprintf("[edge-dll] real msedge_elf.dll (%llu B) mapped @0x%llx, PE exports bound%s\n",
            sz, base, ok ? " : PASS" : " : FAIL");
    return ok ? 0 : 1;
}
