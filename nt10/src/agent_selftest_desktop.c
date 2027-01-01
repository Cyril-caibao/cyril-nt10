/* agent_selftest_desktop.c — dedicated hook for Agent-DesktopUser.
 * Only this file is edited by Agent-DesktopUser to register new Win32k USER/GDI/
 * display/explorer/user-mode selftests.  Return number of failed selftests (0=all PASS).
 * Shared files (reactos_port_selftest.c, build_nt10.sh) are read-only.
 */
int nt10_agent_selftest_desktop(void)
{
    return 0;
}
