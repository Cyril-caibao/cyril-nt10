/* compat_vf.c — driver verifier ABI exports in PAGEVRFY.
 * NT10 has no driver-verifier rule engine; the query entry points report the
 * real state (disabled) and the failure entry points log and return status. */
#include "nt10.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("PAGEVRFY")

EXPORT u32 VfIsVerificationEnabled(u64 check_type, u64 rule_class)
{
    (void)check_type; (void)rule_class;
    return 0;
}

EXPORT u32 VfIsRuleClassEnabled(u64 rule_class)
{
    (void)rule_class;
    return 0;
}

EXPORT u32 VfCheckNxPagePriority(u64 a1) { (void)a1; return 0; }
EXPORT u32 VfCheckNxPageProtection(u64 a1) { (void)a1; return 0; }
EXPORT u32 VfCheckNxPoolType(u64 a1) { (void)a1; return 0; }

EXPORT u64 VfFailDeviceNode(u64 a1, u64 a2, u64 a3, u64 a4)
{
    (void)a1; (void)a2; (void)a3; (void)a4;
    kprintf("[VF] fail device node\n");
    return 0xC0000001ULL;
}

EXPORT u64 VfFailDriver(u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    kprintf("[VF] fail driver\n");
    return 0xC0000001ULL;
}

EXPORT u64 VfFailSystemBIOS(u64 a1, u64 a2, u64 a3, u64 a4)
{
    (void)a1; (void)a2; (void)a3; (void)a4;
    kprintf("[VF] fail system bios\n");
    return 0xC0000001ULL;
}

EXPORT u64 VfInsertContext(u64 a1, u64 a2) { (void)a1; (void)a2; return 0xC0000002ULL; }
EXPORT u64 VfQueryDeviceContext(u64 a1, u64 a2) { (void)a1; (void)a2; return 0; }
EXPORT u64 VfQueryDispatchTable(u64 a1, u64 a2) { (void)a1; (void)a2; return 0; }
EXPORT u64 VfQueryDriverContext(u64 a1, u64 a2) { (void)a1; (void)a2; return 0; }
EXPORT u64 VfQueryIrpContext(u64 a1, u64 a2) { (void)a1; (void)a2; return 0; }
EXPORT u64 VfQueryThreadContext(u64 a1, u64 a2) { (void)a1; (void)a2; return 0; }
EXPORT u64 VfRemoveContext(u64 a1, u64 a2) { (void)a1; (void)a2; return 0xC0000002ULL; }

#pragma code_seg()
