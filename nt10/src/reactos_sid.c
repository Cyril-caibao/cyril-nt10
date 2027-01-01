/* reactos_sid.c — selective ReactOS RTL SID/ACL ports (round 13).
 * Adapted from ReactOS sdk/lib/rtl/sid.c and sdk/lib/rtl/acl.c:
 *   RtlIdentifierAuthoritySid, RtlEqualPrefixSid,
 *   RtlAllocateAndInitializeSid, RtlAddAccessDeniedAce,
 *   RtlAddAuditAccessAce/Ex.
 * Memory comes from NT10's kernel pool (kmalloc/kfree).
 */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)
#define STATUS_INVALID_SID 0xC0000078u
#define STATUS_NO_MEMORY   0xC0000017u

extern u16 RtlLengthSid(const SID *sid);
extern u16 RtlLengthSid(const SID *sid);
extern u8 RtlValidSid(const SID *sid);
extern u8 RtlEqualSid(const SID *a, const SID *b);
extern u32 *RtlSubAuthoritySid(SID *sid, u32 idx);
extern u16 RtlLengthRequiredSid(u32 count);
extern u32 RtlCreateAcl(ACL *acl, u32 acl_len, u32 revision);
extern u8 RtlValidAcl(ACL *acl);
extern u32 RtlGetAce(ACL *acl, u32 index, void **ace);
extern void *RtlFreeSid(SID *sid);

EXPORT u8 *RtlIdentifierAuthoritySid(SID *sid)
{
    return sid ? &sid->IdentifierAuthority[0] : 0;
}

EXPORT u8 RtlEqualPrefixSid(const SID *a, const SID *b)
{
    u32 i;
    if (!a || !b) return 0;
    if (a->Revision != b->Revision) return 0;
    for (i = 0; i < 6; i++)
        if (a->IdentifierAuthority[i] != b->IdentifierAuthority[i]) return 0;
    if (a->SubAuthorityCount != b->SubAuthorityCount) return 0;
    if (a->SubAuthorityCount == 0) return 1;
    for (i = 0; i + 1 < a->SubAuthorityCount; i++)
        if (a->SubAuthority[i] != b->SubAuthority[i]) return 0;
    return 1;
}

EXPORT u32 RtlAllocateAndInitializeSid(u8 *IdentifierAuthority, u8 SubAuthorityCount,
                                       u32 s0, u32 s1, u32 s2, u32 s3,
                                       u32 s4, u32 s5, u32 s6, u32 s7,
                                       SID **Sid)
{
    SID *p;
    u32 subs[8];
    u32 i;
    if (!Sid) return STATUS_INVALID_PARAMETER;
    *Sid = 0;
    if (!IdentifierAuthority || SubAuthorityCount > 8) return STATUS_INVALID_SID;
    p = (SID *)kmalloc((u64)RtlLengthRequiredSid(SubAuthorityCount));
    if (!p) return STATUS_NO_MEMORY;
    memset(p, 0, (u64)RtlLengthRequiredSid(SubAuthorityCount));
    p->Revision = 1;
    p->SubAuthorityCount = SubAuthorityCount;
    for (i = 0; i < 6; i++) p->IdentifierAuthority[i] = IdentifierAuthority[i];
    subs[0] = s0; subs[1] = s1; subs[2] = s2; subs[3] = s3;
    subs[4] = s4; subs[5] = s5; subs[6] = s6; subs[7] = s7;
    for (i = 0; i < SubAuthorityCount; i++) p->SubAuthority[i] = subs[i];
    *Sid = p;
    return 0;
}

EXPORT u32 RtlAddAccessDeniedAce(ACL *acl, u32 revision, u32 mask, const SID *sid)
{
    return RtlAddAccessDeniedAceEx(acl, revision, 0, mask, sid);
}

extern u32 RtlAddAuditAccessAceEx(ACL *acl, u32 revision, u32 flags, u32 mask,
                                  const SID *sid, u8 success, u8 failure);

EXPORT u32 RtlAddAuditAccessAce(ACL *acl, u32 revision, u32 mask,
                                const SID *sid, u8 success, u8 failure)
{
    return RtlAddAuditAccessAceEx(acl, revision, 0, mask, sid, success, failure);
}

int reactos_sid_selftest(void)
{
    u8 auth[6] = {0, 0, 0, 0, 0, 5}; /* NT AUTHORITY */
    SID *sid = 0, *sid2 = 0;
    u8 acl_buf[256];
    ACL *acl = (ACL *)acl_buf;
    void *ace = 0;
    u8 ok = 1;
    u32 st;

    st = RtlAllocateAndInitializeSid(auth, 2, 21, 100, 0, 0, 0, 0, 0, 0, &sid);
    if (st != 0 || !sid) ok = 0;
    if (ok) {
        if (!RtlValidSid(sid)) ok = 0;
        if (RtlLengthSid(sid) != 16) ok = 0;
        if (*RtlSubAuthoritySid(sid, 0) != 21 || *RtlSubAuthoritySid(sid, 1) != 100) ok = 0;
        if (RtlIdentifierAuthoritySid(sid)[5] != 5) ok = 0;
        st = RtlAllocateAndInitializeSid(auth, 2, 21, 101, 0, 0, 0, 0, 0, 0, &sid2);
        if (st != 0 || !sid2) ok = 0;
        if (ok && !RtlEqualPrefixSid(sid, sid2)) ok = 0; /* same except last */
        if (ok && RtlEqualSid(sid, sid2)) ok = 0;
        if (ok && sid->SubAuthority[0] != 21) ok = 0;
    }
    if (RtlCreateAcl(acl, sizeof(acl_buf), 2) != 0) ok = 0;
    if (sid) {
        if (RtlAddAccessDeniedAce(acl, 2, 0x10000000, sid) != 0) ok = 0;
        if (RtlAddAuditAccessAce(acl, 2, 0x20000, sid, 1, 1) != 0) ok = 0;
        if (!RtlValidAcl(acl)) ok = 0;
        if (acl->AceCount != 2) ok = 0;
        if (RtlGetAce(acl, 0, &ace) == 0 && ace) {
            ACE_HEADER *h = (ACE_HEADER *)ace;
            if (h->AceType != 1) ok = 0; /* ACCESS_DENIED_ACE_TYPE */
        } else ok = 0;
        if (RtlGetAce(acl, 1, &ace) == 0 && ace) {
            ACE_HEADER *h = (ACE_HEADER *)ace;
            if (h->AceType != 2 || (h->AceFlags & 0xC0) != 0xC0) ok = 0;
        } else ok = 0;
    }
    if (sid) RtlFreeSid(sid);
    if (sid2) RtlFreeSid(sid2);
    kprintf("[reactos-port] RTL SID/ACL (allocate SID, prefix compare, deny/audit ACE) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
