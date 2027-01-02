/* nt10_ros_bridge.c — connect the full ReactOS win32ss tree to the NT10
 * private kernel.  NT10 keeps its own PE10 kernel, boot chain, scheduler, MM,
 * I/O manager and native syscall table; this file is the explicit, narrow
 * bridge that invokes real ReactOS Win32k/GDI engine entry points from NT10.
 *
 * Status bits returned by nt10_ros_win32ss_bridge_init():
 *   bit0 (0x01): bridge initialized
 *   bit1 (0x02): ReactOS NtGdiInit() succeeded
 *   bit2 (0x04): ReactOS EngMulDiv() engine math check passed
 *   bit3 (0x08): ReactOS InitFontSupport() (FreeType font engine) succeeded
 */
#include "nt10.h"

#pragma clang attribute push(__attribute__((minsize)), apply_to=function)

extern int NtGdiInit(void);
extern int InitFontSupport(void);
extern int EngMulDiv(int iMultiplicand, int iMultiplier, int iDivisor);

static volatile u32 g_ros_bridge_status;
static volatile u32 g_ros_bridge_calls;

u32 nt10_ros_win32ss_bridge_init(void)
{
    u32 st;
    if (g_ros_bridge_status) return g_ros_bridge_status;
    st = 1u;
    g_ros_bridge_calls++;
    if (NtGdiInit()) st |= 2u;
    /* ReactOS GDI engine math: 17*23/5 = 78.2 -> rounded 78 */
    if (EngMulDiv(17, 23, 5) == 78 && EngMulDiv(-17, 23, 5) == -78)
        st |= 4u;
    /* Initialize ReactOS FreeType font support on NT10 pool/registry/IO. */
    if (InitFontSupport()) st |= 8u;
    g_ros_bridge_status = st;
    return st;
}

u32 nt10_ros_win32ss_bridge_status(void)
{
    if (!g_ros_bridge_status) return nt10_ros_win32ss_bridge_init();
    return g_ros_bridge_status;
}

u32 nt10_ros_win32ss_bridge_calls(void)
{
    return g_ros_bridge_calls;
}

int nt10_ros_win32ss_eng_muldiv(int a, int b, int c)
{
    g_ros_bridge_calls++;
    return EngMulDiv(a, b, c);
}

#pragma clang attribute pop
