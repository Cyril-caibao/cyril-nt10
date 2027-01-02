#include "nt10.h"
#include "ros_win32ss/nt10_ros_bridge.h"
/* agent_selftest_desktop.c — dedicated hook for Agent-DesktopUser.
 * Only this file is edited by Agent-DesktopUser to register new Win32k USER/GDI/
 * display/explorer/user-mode selftests.  Return number of failed selftests (0=all PASS).
 * Shared files (reactos_port_selftest.c, build_nt10.sh) are read-only.
 * Round 23: archives Win10 19045 win32u syscall map (REA) -> win32k USER/GDI
 * kernel modules: per-thread queues/activation/paint, pen/brush/font + bitmap
 * text, 1280x720 software display compositor, input router, Explorer shell,
 * and syscall dispatcher hooked opt-in through reactos_desktop_syscall.
 */
extern int win32k_display_selftest(void);
extern int win32k_input_selftest(void);
extern int win32k_explorer_selftest(void);
extern int win32k_syscall_selftest(void);
extern int win32k_syscall_install(int enable);
extern int win32k_syscall_installed(void);
extern u64 win32k_syscall_dispatch(u32 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6);
extern u64 reactos_desktop_syscall(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6);

int nt10_agent_selftest_desktop(void)
{
    int fail = 0;

    /* Round 32: verify ReactOS full win32ss bridge is live on NT10 kernel. */
    {
        extern u32 reactos_desktop_reactos_bridge(void);
        extern int reactos_desktop_reactos_eng_muldiv(int, int, int);
        u32 rb = reactos_desktop_reactos_bridge();
        if ((rb & 0x07u) != 0x07u) fail++;
        if (reactos_desktop_reactos_eng_muldiv(100, 3, 7) != 43) fail++;
        /* NtGdiInit real win32u number 0x12e2 routes to ReactOS NtGdiInit. */
        if ((u32)win32k_syscall_dispatch(0x12e2, 0, 0, 0, 0, 0, 0) != 1u) fail++;
        /* Round 33: ReactOS FreeType rasterizes embedded font glyphs for GDI. */
        {
            nt10_ros_ft_glyph_t fg;
            int fok = nt10_ros_win32ss_ft_glyph((unsigned int)'A', 12, &fg);
            if (!fok || fg.width < 4 || fg.height < 6 || fg.advance < 4 || !fg.buffer)
                fail++;
            kprintf("[agent-desktop] ReactOS FreeType glyph: ok=%d A %dx%d adv=%d asc=%d\n",
                    fok, fg.width, fg.height, fg.advance, fg.ascender);
        }
        kprintf("[agent-desktop] ReactOS win32ss bridge: status=0x%x (gdiInit+engMath%s) eng(100*3/7)=%d\n",
                rb, (rb & 8u) ? "+freetype" : "", reactos_desktop_reactos_eng_muldiv(100, 3, 7));
    }
    /* win32k_display_selftest is invoked by shared reactos_port_selftest(). */
    fail += win32k_input_selftest();
    fail += win32k_explorer_selftest();
    fail += win32k_syscall_selftest();

    /* Opt-in online hook through the shared desktop syscall gate
     * (reactos_desktop.c).  Only after the legacy adapter selftest has run. */
    win32k_syscall_install(1);
    if (!win32k_syscall_installed()) { fail++; }
    /* NtUserGetThreadState -> 0; NtUserPeekMessage(empty) -> 0 */
    if ((u32)reactos_desktop_syscall(0x1000, 0, 0, 0, 0, 0, 0) != 0) fail++;
    if ((u32)reactos_desktop_syscall(0x1001, 0, 0, 0, 0, 0, 0) != 0) fail++;
    /* real win32u syscall number 0x10b0 NtGdiCreateSolidBrush creates a brush */
    {
        u64 br = reactos_desktop_syscall(0x10b0, 0x00abcdefu, 0, 0, 0, 0, 0);
        if (!br) fail++;
        if (!win32k_syscall_dispatch(0x1023, br, 0, 0, 0, 0, 0)) fail++; /* NtGdiDeleteObjectApp */
    }
    /* syscall->explorer path: 0x1F2D GetShellWindow returns Progman/explorer window */
    if (!reactos_desktop_syscall(0x1F2D, 0, 0, 0, 0, 0, 0)) fail++;
    kprintf("[agent-desktop] Win32k USER/GDI display/input/explorer/syscall selftests fail=%d, online syscall hook=%s\n",
            fail, win32k_syscall_installed() ? "installed" : "off");
    return fail;
}
