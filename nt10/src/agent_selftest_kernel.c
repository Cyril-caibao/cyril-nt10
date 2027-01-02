/* agent_selftest_kernel.c — dedicated hook for Agent-KernelNetFS.
 * Only this file is edited by Agent-KernelNetFS to register new kernel/network/
 * file-system/WoW64/MSI selftests.  Return number of failed selftests (0=all PASS).
 * Shared files (reactos_port_selftest.c, build_nt10.sh) are read-only.
 */
extern int reactos_afd_selftest(void);
extern int reactos_com_selftest(void);
extern int afd_native_selftest(void);
extern int reactos_vfat_selftest(void);
extern int reactos_vfat_vfs_selftest(void);
extern int kernel_net_events_selftest(void);
extern int reactos_cmlib_export_selftest(void);
extern int reactos_cmlib_full_selftest(void);
extern int reactos_dnslib_full_selftest(void);
extern int reactos_inflib_full_selftest(void);
extern int reactos_tzlib_full_selftest(void);
extern int reactos_ioevent_full_selftest(void);
extern int reactos_cdfslib_full_selftest(void);
extern int reactos_vfatxlib_full_selftest(void);
extern int reactos_ext2lib_full_selftest(void);
extern int reactos_vfatlib_full_selftest(void);
extern int reactos_ntfslib_full_selftest(void);
extern int reactos_btrfslib_full_selftest(void);

int nt10_agent_selftest_kernel(void)
{
    int fail = 0;
    fail += reactos_afd_selftest();
    fail += afd_native_selftest();
    fail += reactos_com_selftest();
    fail += reactos_vfat_selftest();
    fail += reactos_vfat_vfs_selftest();
    fail += kernel_net_events_selftest();
    fail += reactos_cmlib_export_selftest();
    fail += reactos_cmlib_full_selftest();
    fail += reactos_dnslib_full_selftest();
    fail += reactos_inflib_full_selftest();
    fail += reactos_tzlib_full_selftest();
    fail += reactos_ioevent_full_selftest();
    fail += reactos_cdfslib_full_selftest();
    fail += reactos_vfatxlib_full_selftest();
    fail += reactos_ext2lib_full_selftest();
    fail += reactos_vfatlib_full_selftest();
    fail += reactos_ntfslib_full_selftest();
    fail += reactos_btrfslib_full_selftest();
    return fail;
}
