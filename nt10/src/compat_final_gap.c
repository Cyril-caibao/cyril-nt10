/* compat_final_gap.c — last handful of non-CRT exports missing from NT10 baseline. */
#include "compat_abi.h"
#define EXPORT __declspec(dllexport)
#pragma code_seg("PAGE")
EXPORT void CcRepinBcb(void *bcb) { (void)bcb; }
EXPORT void ExAcquireFastResourceSharedStarveExclusive(void *res, u8 wait) { (void)res; (void)wait; }
EXPORT u8 ExTryAcquireCacheAwarePushLockExclusiveEx(void *lock, u32 flags) { (void)lock; (void)flags; return 1; }
EXPORT u8 ExTryAcquireCacheAwarePushLockSharedEx(void *lock, u32 flags) { (void)lock; (void)flags; return 1; }
EXPORT void *FsRtlAllocateResource(void)
{ u8 *p = (u8 *)kmalloc(64); if (p) memset(p, 0, 64); return p; }
EXPORT u32 RtlAddResourceAttributeAce(ACL *acl, u32 rev, u32 flags, u32 mask, SID *sid, u32 a, u32 b)
{ (void)acl; (void)rev; (void)flags; (void)mask; (void)sid; (void)a; (void)b; return 0; }
EXPORT u32 RtlFindUnicodeSubstring(const UNICODE_STRING *str, const UNICODE_STRING *sub, u32 flags)
{ (void)str; (void)sub; (void)flags; return 0xffffffffu; }
EXPORT u32 RtlFormatMessage(UNICODE_STRING *fmt, u32 a, u8 b, u8 c, u8 d, void *args, WCHAR *buf, u32 len, u32 *out, u32 opts)
{ (void)a; (void)b; (void)c; (void)d; (void)args; (void)opts; if (buf && len) buf[0] = 0; if (out) *out = 0; return 0; }
EXPORT u32 RtlGetSessionProperties(u32 session, u32 a, void *out, u32 len)
{ (void)session; (void)a; if (out && len) memset(out, 0, len); return 0; }
EXPORT u32 RtlLoadString(void *mod, u32 id, UNICODE_STRING *out, u32 a, void *b, void *c)
{ (void)mod; (void)id; (void)a; (void)b; (void)c; if (out) { out->Buffer = 0; out->Length = 0; out->MaximumLength = 0; } return STATUS_NOT_FOUND; }
