/*
 * reactos_desktop.c — Win32k / explorer desktop adaptation layer.
 *
 * The user asked to adapt the desktop environment without implementing it.
 * This module registers the Session/Desktop object types that a future
 * Win32 subsystem would attach to, exposes one console session adapter,
 * and gates every NtUser/NtGdi (0x1000..0x1fff) syscall with a truthful
 * STATUS_NOT_IMPLEMENTED instead of pretending a window manager exists.
 */
#include "nt10.h"
#include "compat_abi.h"
#include "reactos_desktop.h"
#include "reactos_port.h"

#define EXPORT __declspec(dllexport)
#define STATUS_NOT_IMPLEMENTED_ 0xC0000002u

static u32 g_desktop_inited;
static u32 g_desktop_mode = NT10_DESKTOP_ADAPTED_NOT_INSTALLED;
static void *g_session_type;
static void *g_desktop_type;
static volatile u32 g_desktop_syscalls;
static volatile u32 g_desktop_last_nr;
static NT10_DESKTOP_ADAPTER_INFO g_adapter;

static void ds_ascii_copy(char *dst, const char *src, u32 cap)
{
    u32 i = 0;
    if (!cap) return;
    while (src[i] && i + 1 < cap) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

extern u32 nt10_ros_win32ss_bridge_init(void);
extern u32 nt10_ros_win32ss_bridge_status(void);
extern u32 nt10_ros_win32ss_bridge_calls(void);
extern int nt10_ros_win32ss_eng_muldiv(int a, int b, int c);

void reactos_desktop_init(void)
{
    UNICODE_STRING sn, dn;
    static WCHAR sname[] = {'S','e','s','s','i','o','n'};
    static WCHAR dname[] = {'D','e','s','k','t','o','p'};
    if (g_desktop_inited) return;
    g_desktop_inited = 1;
    sn.Length = sizeof(sname); sn.MaximumLength = sizeof(sname); sn.Buffer = sname;
    dn.Length = sizeof(dname); dn.MaximumLength = sizeof(dname); dn.Buffer = dname;
    ObCreateObjectType(&sn, NULL, NULL, &g_session_type);
    ObCreateObjectType(&dn, NULL, NULL, &g_desktop_type);
    memset(&g_adapter, 0, sizeof(g_adapter));
    g_adapter.version = 1;
    g_adapter.mode = NT10_DESKTOP_ADAPTED_NOT_INSTALLED;
    g_adapter.session_count = 1;
    g_adapter.desktop_count = 0;
    g_adapter.present_mask = NT10_DESKTOP_PRESENT_SESSION_ADAPTER |
                             NT10_DESKTOP_PRESENT_DESKTOP_OBTYPE |
                             NT10_DESKTOP_PRESENT_SYSCALL_GATE;
    g_adapter.missing_mask = NT10_DESKTOP_MISSING_WIN32K |
                             NT10_DESKTOP_MISSING_GDI |
                             NT10_DESKTOP_MISSING_USER |
                             NT10_DESKTOP_MISSING_EXPLORER;
    ds_ascii_copy(g_adapter.state, "adapted-not-installed", sizeof(g_adapter.state));
    /* Round 32: the complete ReactOS win32ss tree is linked into NT10 and
     * connected through a narrow bridge (NtGdiInit, EngMulDiv, FreeType).
     * Existing adapter semantics stay unchanged for the legacy selftest. */
    nt10_ros_win32ss_bridge_init();
}
EXPORT u32 reactos_desktop_state(void)
{
    if (!g_desktop_inited) reactos_desktop_init();
    return g_desktop_mode;
}
EXPORT u32 reactos_desktop_get_adapter_info(NT10_DESKTOP_ADAPTER_INFO *out)
{
    if (!g_desktop_inited) reactos_desktop_init();
    if (!out) return 0xC000000Du;
    *out = g_adapter;
    return 0;
}
EXPORT u32 reactos_desktop_attach(u32 session_id, u32 flags, u64 *out_cookie)
{
    (void)session_id; (void)flags;
    if (!g_desktop_inited) reactos_desktop_init();
    if (out_cookie) *out_cookie = 0;
    /* Console session adapter exists, but win32k/explorer attachment is not
     * implemented: report NOT_IMPLEMENTED instead of faking success. */
    return STATUS_NOT_IMPLEMENTED_;
}
extern int win32k_syscall_installed(void);
extern u64 win32k_syscall_dispatch(u32 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6);
EXPORT u64 reactos_desktop_syscall(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6)
{
    if (!g_desktop_inited) reactos_desktop_init();
    g_desktop_syscalls++;
    g_desktop_last_nr = (u32)nr;
    /* Opt-in online hook (round 23): when the real Win32k USER/GDI module is
     * installed, dispatch the Win10 win32u syscall numbers 0x1000..0x1fff;
     * default stays off so the legacy adapt-not-installed selftest holds. */
    if (win32k_syscall_installed())
        return win32k_syscall_dispatch((u32)nr, a1, a2, a3, a4, a5, a6);
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return STATUS_NOT_IMPLEMENTED_;
}
EXPORT void reactos_desktop_stats(u32 *total, u32 *last_nr)
{
    if (total) *total = g_desktop_syscalls;
    if (last_nr) *last_nr = g_desktop_last_nr;
}

EXPORT u32 reactos_desktop_reactos_bridge(void)
{
    if (!g_desktop_inited) reactos_desktop_init();
    return nt10_ros_win32ss_bridge_status();
}
EXPORT u32 reactos_desktop_reactos_bridge_calls(void)
{
    return nt10_ros_win32ss_bridge_calls();
}
EXPORT int reactos_desktop_reactos_eng_muldiv(int a, int b, int c)
{
    return nt10_ros_win32ss_eng_muldiv(a, b, c);
}
EXPORT void *MmSessionGetWin32Callouts(void) { return NULL; }
EXPORT u32 MmGetSessionId(void *proc) { (void)proc; return 0; }
EXPORT u32 MmGetSessionIdEx(void *proc) { (void)proc; return 0; }
EXPORT u8 MmIsSessionAddress(u64 addr) { (void)addr; return 0; }
EXPORT u32 MmSessionCreate(void *session) { (void)session; return STATUS_NOT_IMPLEMENTED_; }
EXPORT u32 MmSessionDelete(u32 session_id) { (void)session_id; return STATUS_NOT_IMPLEMENTED_; }
