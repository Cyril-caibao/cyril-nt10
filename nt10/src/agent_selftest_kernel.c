/* agent_selftest_kernel.c — dedicated hook for Agent-KernelNetFS.
 * Only this file is edited by Agent-KernelNetFS to register new kernel/network/
 * file-system/WoW64/MSI selftests.  Return number of failed selftests (0=all PASS).
 * Shared files (reactos_port_selftest.c, build_nt10.sh) are read-only.
 */
int nt10_agent_selftest_kernel(void)
{
    return 0;
}
