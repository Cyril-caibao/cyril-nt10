/* compat_init.c — real init-time export hooks in INITKDBG / MINIEX sections. */
#include "nt10.h"

extern u64 nt10_compat_sections_probe(void);
extern const u64 g_nt10_dispatch_table[];
extern u64 g_nt10_dispatch_count;

static volatile u32 g_kd_initialized;
static volatile u64 g_miniex_state;

__declspec(code_seg("INITKDBG")) __attribute__((noinline))
static void nt10_kd_init(void)
{
    g_kd_initialized = 0x4b443130u; /* "KD10" */
    console_puts("[kd] INITKDBG debugger hooks ready\n");
}

__declspec(code_seg("MINIEX")) __attribute__((noinline))
static u64 nt10_miniex_init(void)
{
    g_miniex_state = (u64)&g_nt10_dispatch_table[0] ^ g_nt10_dispatch_count;
    return nt10_compat_sections_probe();
}

void nt10_boot_hooks(void)
{
    nt10_kd_init();
    u64 p = nt10_miniex_init();
    kprintf("[compat10] INITKDBG=0x%x MINIEX-probe=0x%llx dispatch=%llu\n",
            g_kd_initialized, p, g_nt10_dispatch_count);
}
