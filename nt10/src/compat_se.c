/* compat_se.c — NT10 security (Se*) compatibility exports in PAGE. */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("PAGE")

extern u8 RtlValidSecurityDescriptor(const SECURITY_DESCRIPTOR *sd);

typedef struct {
    u32 type;
    LUID auth_id;
    u32 session_id;
    u8 admin;
    u8 restricted;
    u8 write_restricted;
    u8 pad;
    u32 imp_level;
    u64 sid;
    u32 priv_count;
    u32 pad2;
    u64 privs[16];
} se_token_t;

static se_token_t g_se_system_token = {
    1, {1, 0}, 0, 1, 0, 0, 0, 0, 0, 0, 0, {}
};
static se_token_t g_se_default_token = {
    1, {999, 0}, 0, 0, 0, 0, 0, 0, 0, 0, 0, {}
};
static u8 g_se_subject_context[64];

EXPORT u32 SeQueryAuthenticationIdToken(void *token, LUID *auth)
{
    if (!token || !auth) return STATUS_INVALID_PARAMETER;
    *auth = token == (void *)&g_se_default_token ? g_se_default_token.auth_id : g_se_system_token.auth_id;
    return 0;
}
EXPORT u32 SeQuerySessionIdToken(void *token, u32 *session)
{
    if (!token || !session) return STATUS_INVALID_PARAMETER;
    *session = token == (void *)&g_se_default_token ? g_se_default_token.session_id : g_se_system_token.session_id;
    return 0;
}
EXPORT u32 SeQuerySessionIdTokenEx(void *token, u32 *session)
{
    return SeQuerySessionIdToken(token, session);
}
EXPORT u8 SeTokenIsAdmin(void *token) { return token == (void *)&g_se_default_token ? 0 : 1; }
EXPORT u8 SeTokenIsRestricted(void *token) { return token == (void *)&g_se_default_token ? g_se_default_token.restricted : 0; }
EXPORT u8 SeTokenIsWriteRestricted(void *token) { return token == (void *)&g_se_default_token ? g_se_default_token.write_restricted : 0; }
EXPORT u32 SeTokenType(void *token) { (void)token; return 1; /* TokenPrimary */ }
EXPORT u32 SeTokenImpersonationLevel(void *token) { (void)token; return 0; /* SecurityAnonymous */ }
EXPORT u8 SeSinglePrivilegeCheck(LUID priv, u8 mode)
{
    (void)priv; (void)mode;
    return 0; /* NT10 kernel tokens carry no assigned privileges yet */
}
EXPORT u8 SePrivilegeCheck(u64 privs, void *context, u8 mode)
{
    (void)privs; (void)context; (void)mode;
    return 0;
}

EXPORT void SeCaptureSubjectContext(void *ctx)
{
    if (!ctx) return;
    memset(ctx, 0, sizeof(g_se_subject_context));
    *(u64 *)ctx = (u64)&g_se_system_token;
    *((u64 *)ctx + 1) = (u64)&g_se_system_token;
}
EXPORT void SeCaptureSubjectContextEx(void *thread, void *proc, void *ctx)
{
    (void)thread; (void)proc;
    SeCaptureSubjectContext(ctx);
}
EXPORT void SeReleaseSubjectContext(void *ctx) { (void)ctx; }
EXPORT void SeLockSubjectContext(void *ctx) { (void)ctx; }
EXPORT void SeUnlockSubjectContext(void *ctx) { (void)ctx; }

EXPORT u8 SeValidSecurityDescriptor(u32 len, SECURITY_DESCRIPTOR *sd)
{
    (void)len;
    return RtlValidSecurityDescriptor(sd);
}
EXPORT u32 SeQuerySecurityDescriptorInfo(u32 *len, SECURITY_DESCRIPTOR *sd, u32 *need, void **obj)
{
    (void)len; (void)sd; (void)obj;
    if (need) *need = 0;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT u32 SeSetSecurityDescriptorInfo(void *obj, void *attrib, SECURITY_DESCRIPTOR *sd,
                                       SECURITY_DESCRIPTOR **out, u32 pool, u32 *len)
{
    (void)obj; (void)attrib; (void)sd; (void)out; (void)pool;
    if (len) *len = 0;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT u32 SeSetSecurityDescriptorInfoEx(void *obj, void *attrib, SECURITY_DESCRIPTOR *sd,
                                         SECURITY_DESCRIPTOR **out, u32 pool, u32 auto_inherit, u32 *len)
{
    (void)auto_inherit;
    return SeSetSecurityDescriptorInfo(obj, attrib, sd, out, pool, len);
}
EXPORT u32 SeAssignSecurity(SECURITY_DESCRIPTOR *parent, SECURITY_DESCRIPTOR *explicit_sd,
                            SECURITY_DESCRIPTOR **out, void *attrib, u8 is_dir, u32 pool)
{
    (void)parent; (void)explicit_sd; (void)attrib; (void)is_dir; (void)pool;
    if (out) *out = 0;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT void SeDeassignSecurity(SECURITY_DESCRIPTOR **sd) { if (sd && *sd) *sd = 0; }
EXPORT u32 SeCreateAccessState(void *state, void *aux, u32 access, void *generic)
{
    (void)state; (void)aux; (void)access; (void)generic;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT u32 SeCreateAccessStateEx(void *a1, void *a2, void *a3, u32 access, void *generic)
{
    (void)a1; (void)a2; (void)a3; (void)access; (void)generic;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT void SeDeleteAccessState(void *state) { (void)state; }
EXPORT void SeSetAccessStateGenericMapping(void *state, void *mapping) { (void)state; (void)mapping; }

EXPORT u32 SeQueryInformationToken(void *token, u32 info_class, void **out)
{
    se_token_t *t = token == (void *)&g_se_default_token ? &g_se_default_token : &g_se_system_token;
    if (!out) return STATUS_INVALID_PARAMETER;
    if (info_class == 1) { /* TokenUser */
        u64 p = (u64)kmalloc(16); if (!p) return STATUS_INSUFFICIENT_RESOURCES;
        *(u64 *)p = t->sid; *(u32 *)(p + 8) = 0; *out = (void *)p; return 0;
    }
    if (info_class == 5) { /* TokenSessionId */
        u64 p = (u64)kmalloc(8); if (!p) return STATUS_INSUFFICIENT_RESOURCES;
        *(u32 *)p = t->session_id; *out = (void *)p; return 0;
    }
    if (info_class == 25) { /* TokenElevation? */
        u64 p = (u64)kmalloc(8); if (!p) return STATUS_INSUFFICIENT_RESOURCES;
        *out = (void *)p; return 0;
    }
    *out = 0;
    return STATUS_INVALID_INFO_CLASS;
}
EXPORT u32 SeQuerySecurityAttributesToken(void *token, void *attrs, u32 count, void *out, u32 len, u32 *ret)
{
    (void)token; (void)attrs; (void)count; (void)out; (void)len;
    if (ret) *ret = 0;
    return STATUS_NOT_IMPLEMENTED;
}
u32 SeGetTokenControlInformation(void *token, void *out)
{
    (void)token;
    if (out) memset(out, 0, 16);
    return 0;
}
EXPORT u32 SeQueryServerSiloToken(void *token, void *out) { (void)token; (void)out; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 SeGetLinkedToken(void *token, void **out) { (void)token; if (out) *out = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 SeFilterToken(void *token, u32 flags, u32 disable_count, void *disable,
                         u32 restrict_count, void *restrict_ptr, void **out)
{
    (void)flags; (void)disable_count; (void)disable; (void)restrict_count; (void)restrict_ptr;
    if (out) *out = 0;
    (void)token;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT u8 SeAuditingFileEvents(u8 type, void *sd) { (void)type; (void)sd; return 0; }
EXPORT u8 SeAuditingFileEventsWithContext(u8 type, void *sd, void *ctx) { (void)type; (void)sd; (void)ctx; return 0; }
EXPORT u8 SeAuditingAnyFileEventsWithContext(void *ctx, void *sd) { (void)ctx; (void)sd; return 0; }
EXPORT u8 SeAuditingFileOrGlobalEvents(u8 success, u8 fail, void *sd) { (void)success; (void)fail; (void)sd; return 0; }
EXPORT u32 SeRegisterLogonSessionTerminatedRoutine(u64 routine) { (void)routine; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 SeRegisterLogonSessionTerminatedRoutineEx(u64 routine) { (void)routine; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 SeUnregisterLogonSessionTerminatedRoutine(u64 routine) { (void)routine; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 SeUnregisterLogonSessionTerminatedRoutineEx(u64 routine) { (void)routine; return STATUS_NOT_IMPLEMENTED; }

#pragma code_seg()
