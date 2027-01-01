/* compat_more_fs2.c — remaining FsRtl / Io / Mm / Cc exports with lightweight real state. */
#include "compat_abi.h"
#define EXPORT __declspec(dllexport)
#pragma code_seg("PAGE")

/* ---------------- ECP ---------------- */
typedef struct ecp { u32 size; u32 flags; GUID type; void *ctx; void *list; struct ecp *next; } ecp_t;
typedef struct ecpl { u32 count; ecp_t *head; } ecpl_t;
EXPORT u32 FsRtlAllocateExtraCreateParameterList(u32 flags, ecpl_t **out)
{ (void)flags; if (!out) return STATUS_INVALID_PARAMETER; ecpl_t *l = (ecpl_t *)kmalloc(sizeof(ecpl_t)); if (!l) return STATUS_INSUFFICIENT_RESOURCES; memset(l, 0, sizeof(*l)); *out = l; return 0; }
EXPORT void FsRtlInitializeExtraCreateParameterList(ecpl_t *l) { if (l) memset(l, 0, sizeof(*l)); }
EXPORT void FsRtlFreeExtraCreateParameterList(ecpl_t *l) { ecp_t *e; if (!l) return; e = l->head; while (e) { ecp_t *n = e->next; kfree(e); e = n; } kfree(l); }
EXPORT u32 FsRtlAllocateExtraCreateParameter(void *type, u32 size, u32 flags, void *cb, u32 tag, ecp_t **out)
{ (void)cb; (void)tag; if (!out) return STATUS_INVALID_PARAMETER; ecp_t *e = (ecp_t *)kmalloc(sizeof(ecp_t)); if (!e) return STATUS_INSUFFICIENT_RESOURCES; memset(e, 0, sizeof(*e)); e->size = size; e->flags = flags; if (type) e->type = *(GUID *)type; *out = e; return 0; }
EXPORT void FsRtlInitializeExtraCreateParameter(ecp_t *e, u32 size, u32 flags, GUID *type, void *list, void *cb, void *ctx)
{ if (!e) return; memset(e, 0, sizeof(*e)); e->size = size; e->flags = flags; if (type) e->type = *type; e->list = list; e->ctx = ctx; (void)cb; }
EXPORT void FsRtlFreeExtraCreateParameter(ecp_t *e) { if (e) kfree(e); }
EXPORT u32 FsRtlInsertExtraCreateParameter(ecpl_t *l, ecp_t *e)
{ ecp_t **p; if (!l || !e) return STATUS_INVALID_PARAMETER; p = &l->head; while (*p) p = &(*p)->next; *p = e; l->count++; return 0; }
EXPORT u32 FsRtlRemoveExtraCreateParameter(ecpl_t *l, ecp_t **e, ecp_t ***out)
{ ecp_t **p; if (!l || !e) return STATUS_INVALID_PARAMETER; p = &l->head; while (*p && *p != *e) p = &(*p)->next; if (!*p) return STATUS_NOT_FOUND; if (out) *out = p; return 0; }
EXPORT u32 FsRtlFindExtraCreateParameter(ecpl_t *l, GUID *type, ecp_t **out, ecp_t ***link)
{ ecp_t **p; if (!l || !type) return STATUS_INVALID_PARAMETER; p = &l->head; while (*p) { if (memcmp(&(*p)->type, type, 16) == 0) { if (out) *out = *p; if (link) *link = p; return 0; } p = &(*p)->next; } return STATUS_NOT_FOUND; }
EXPORT ecp_t *FsRtlGetNextExtraCreateParameter(ecpl_t *l, ecp_t *cur)
{ ecp_t *e; if (!l) return 0; if (!cur) return l->head; for (e = l->head; e; e = e->next) if (e == cur) return e->next; return 0; }
EXPORT ecpl_t *FsRtlGetEcpListFromIrp(void *irp)
{ u8 *b = (u8 *)irp; (void)b; return 0; }
EXPORT u32 FsRtlSetEcpListIntoIrp(void *irp, ecpl_t *l) { (void)irp; (void)l; return 0; }
EXPORT u8 FsRtlIsEcpAcknowledged(ecp_t *e) { return e && (e->flags & 0x100) ? 1 : 0; }
EXPORT void FsRtlAcknowledgeEcp(ecp_t *e) { if (e) e->flags |= 0x100; }
EXPORT u8 FsRtlIsEcpFromUserMode(ecp_t *e) { return e && (e->flags & 1) ? 1 : 0; }
EXPORT void FsRtlPrepareToReuseEcp(ecp_t *e) { if (e) e->flags = 0; }
EXPORT void FsRtlInitExtraCreateParameterLookasideList(void *l, u32 flags, u32 size, u32 tag)
{ (void)flags; if (l) { memset(l, 0, 64); *(u32 *)((u8 *)l + 16) = size; *(u32 *)((u8 *)l + 20) = tag; } }
EXPORT ecp_t *FsRtlAllocateExtraCreateParameterFromLookasideList(void *l, u32 size, u32 flags, void *cb, u32 tag)
{ ecp_t *e; (void)l; if (size < sizeof(ecp_t)) size = sizeof(ecp_t); e = (ecp_t *)kmalloc(size); if (e) { memset(e, 0, sizeof(ecp_t)); e->size = size; e->flags = flags | 0x200; } (void)cb; (void)tag; return e; }
EXPORT void FsRtlDeleteExtraCreateParameterLookasideList(void *l, u32 flags) { (void)l; (void)flags; }

/* ---------------- MCB ---------------- */
#define MCB_MAX 16
typedef struct { u32 n; struct { u64 vbo, lbo, len; } r[MCB_MAX]; } mcb_t;
static void mcb_reset(mcb_t *m) { if (m) memset(m, 0, sizeof(*m)); }
static void mcb_add(mcb_t *m, u64 vbo, u64 lbo, u64 len)
{
    u32 i; if (!m || !len) return;
    if (vbo != (u64)-1) for (i = 0; i < m->n; i++) if (m->r[i].vbo <= vbo && vbo <= m->r[i].vbo + m->r[i].len) { u64 e = vbo + len; if (e > m->r[i].vbo + m->r[i].len) m->r[i].len = e - m->r[i].vbo; return; }
    if (m->n < MCB_MAX) { m->r[m->n].vbo = vbo; m->r[m->n].lbo = lbo; m->r[m->n].len = len; m->n++; }
}
static u8 mcb_lookup(mcb_t *m, u64 vbo, u64 *lbo, u64 *len)
{ u32 i; if (!m) return 0; for (i = 0; i < m->n; i++) if (vbo >= m->r[i].vbo && vbo < m->r[i].vbo + m->r[i].len) { if (lbo) *lbo = m->r[i].lbo + (vbo - m->r[i].vbo); if (len) *len = m->r[i].len - (vbo - m->r[i].vbo); return 1; } return 0; }
static u8 mcb_lookup_last(mcb_t *m, u64 *vbo, u64 *lbo, u64 *len)
{ u32 i; u64 bestv = 0, bestl = 0, bestn = 0; u8 f = 0; if (!m) return 0; for (i = 0; i < m->n; i++) if (!f || m->r[i].vbo + m->r[i].len > bestv + bestn) { bestv = m->r[i].vbo; bestl = m->r[i].lbo; bestn = m->r[i].len; f = 1; } if (vbo) *vbo = bestv; if (lbo) *lbo = bestl; if (len) *len = bestn; return f; }
static void mcb_remove(mcb_t *m, u64 vbo, u64 len)
{
    u32 i; if (!m) return;
    for (i = 0; i < m->n; i++) if (m->r[i].vbo <= vbo && vbo < m->r[i].vbo + m->r[i].len) {
        u64 end = m->r[i].vbo + m->r[i].len, cut = vbo + len; if (cut > end) cut = end;
        if (vbo == m->r[i].vbo) { m->r[i].vbo = cut; m->r[i].lbo += cut - vbo; m->r[i].len = end - cut; }
        else if (cut == end) m->r[i].len = vbo - m->r[i].vbo;
        else { if (m->n < MCB_MAX) { m->r[m->n].vbo = cut; m->r[m->n].lbo = m->r[i].lbo + (cut - m->r[i].vbo); m->r[m->n].len = end - cut; m->n++; } m->r[i].len = vbo - m->r[i].vbo; }
        if (m->r[i].len == 0) { m->r[i] = m->r[m->n - 1]; m->n--; }
        return;
    }
}
EXPORT void FsRtlInitializeMcb(mcb_t *m, u32 pool) { (void)pool; mcb_reset(m); }
EXPORT void FsRtlInitializeLargeMcb(mcb_t *m, u32 pool) { (void)pool; mcb_reset(m); }
EXPORT void FsRtlInitializeBaseMcb(mcb_t *m, u32 pool) { (void)pool; mcb_reset(m); }
EXPORT void FsRtlInitializeBaseMcbEx(mcb_t *m, u32 pool, u32 a) { (void)pool; (void)a; mcb_reset(m); }
EXPORT void FsRtlUninitializeMcb(mcb_t *m) { mcb_reset(m); }
EXPORT void FsRtlUninitializeLargeMcb(mcb_t *m) { mcb_reset(m); }
EXPORT void FsRtlUninitializeBaseMcb(mcb_t *m) { mcb_reset(m); }
void FsRtlResetMcb(mcb_t *m) { mcb_reset(m); }
EXPORT void FsRtlResetLargeMcb(mcb_t *m, u16 a) { (void)a; mcb_reset(m); }
EXPORT void FsRtlResetBaseMcb(mcb_t *m) { mcb_reset(m); }
EXPORT void FsRtlAddMcbEntry(mcb_t *m, u64 vbo, u64 lbo, u64 len) { mcb_add(m, vbo, lbo, len); }
EXPORT void FsRtlAddLargeMcbEntry(mcb_t *m, u64 vbo, u64 lbo, u64 len) { mcb_add(m, vbo, lbo, len); }
EXPORT void FsRtlAddBaseMcbEntry(mcb_t *m, u64 vbo, u64 lbo, u64 len) { mcb_add(m, vbo, lbo, len); }
EXPORT void FsRtlAddBaseMcbEntryEx(mcb_t *m, u64 vbo, u64 lbo, u64 len) { mcb_add(m, vbo, lbo, len); }
EXPORT void FsRtlRemoveMcbEntry(mcb_t *m, u64 vbo, u64 len) { mcb_remove(m, vbo, len); }
EXPORT void FsRtlRemoveLargeMcbEntry(mcb_t *m, u64 vbo, u64 len) { mcb_remove(m, vbo, len); }
EXPORT void FsRtlRemoveBaseMcbEntry(mcb_t *m, u64 vbo, u64 len) { mcb_remove(m, vbo, len); }
EXPORT u8 FsRtlLookupMcbEntry(mcb_t *m, u64 vbo, u64 *lbo, u64 *len, u32 *idx) { if (idx) *idx = 0; return mcb_lookup(m, vbo, lbo, len); }
EXPORT u8 FsRtlLookupLargeMcbEntry(mcb_t *m, u64 vbo, u64 *lbo, u64 *len, u64 *a, u32 *idx) { (void)a; if (idx) *idx = 0; return mcb_lookup(m, vbo, lbo, len); }
EXPORT u8 FsRtlLookupBaseMcbEntry(mcb_t *m, u64 vbo, u64 *lbo, u64 *len, u32 *idx) { if (idx) *idx = 0; return mcb_lookup(m, vbo, lbo, len); }
EXPORT u8 FsRtlLookupLastMcbEntry(mcb_t *m, u64 *vbo, u64 *lbo) { return mcb_lookup_last(m, vbo, lbo, 0); }
EXPORT u8 FsRtlLookupLastLargeMcbEntry(mcb_t *m, u64 *vbo, u64 *lbo) { return mcb_lookup_last(m, vbo, lbo, 0); }
EXPORT u8 FsRtlLookupLastBaseMcbEntry(mcb_t *m, u64 *vbo, u64 *lbo) { return mcb_lookup_last(m, vbo, lbo, 0); }
EXPORT u8 FsRtlLookupLastLargeMcbEntryAndIndex(mcb_t *m, u64 *vbo, u64 *lbo, u32 *idx) { if (idx) *idx = m ? m->n : 0; return mcb_lookup_last(m, vbo, lbo, 0); }
EXPORT u8 FsRtlLookupLastBaseMcbEntryAndIndex(mcb_t *m, u64 *vbo, u64 *lbo, u32 *idx) { return FsRtlLookupLastLargeMcbEntryAndIndex(m, vbo, lbo, idx); }
EXPORT u32 FsRtlNumberOfRunsInMcb(mcb_t *m) { return m ? m->n : 0; }
EXPORT u32 FsRtlNumberOfRunsInLargeMcb(mcb_t *m) { return m ? m->n : 0; }
EXPORT u32 FsRtlNumberOfRunsInBaseMcb(mcb_t *m) { return m ? m->n : 0; }
EXPORT u8 FsRtlGetNextMcbEntry(mcb_t *m, u32 idx, u64 *vbo, u64 *lbo, u64 *len)
{ if (!m || idx >= m->n) return 0; if (vbo) *vbo = m->r[idx].vbo; if (lbo) *lbo = m->r[idx].lbo; if (len) *len = m->r[idx].len; return 1; }
EXPORT u8 FsRtlGetNextLargeMcbEntry(mcb_t *m, u32 idx, u64 *vbo, u64 *lbo, u64 *len) { return FsRtlGetNextMcbEntry(m, idx, vbo, lbo, len); }
EXPORT u8 FsRtlGetNextBaseMcbEntry(mcb_t *m, u32 idx, u64 *vbo, u64 *lbo, u64 *len) { return FsRtlGetNextMcbEntry(m, idx, vbo, lbo, len); }
EXPORT void FsRtlTruncateMcb(mcb_t *m, u64 vbo)
{ u32 i; if (!m) return; for (i = 0; i < m->n; i++) { if (m->r[i].vbo >= vbo) { m->r[i] = m->r[m->n - 1]; m->n--; i--; } else if (m->r[i].vbo + m->r[i].len > vbo) m->r[i].len = vbo - m->r[i].vbo; } }
EXPORT void FsRtlTruncateLargeMcb(mcb_t *m, u64 vbo) { FsRtlTruncateMcb(m, vbo); }
EXPORT void FsRtlTruncateBaseMcb(mcb_t *m, u64 vbo) { FsRtlTruncateMcb(m, vbo); }
u8 FsRtlSplitMcb(mcb_t *m, u64 vbo, u64 len)
{ u32 i; if (!m) return 0; for (i = 0; i < m->n; i++) if (vbo > m->r[i].vbo && vbo < m->r[i].vbo + m->r[i].len) { u64 e = m->r[i].vbo + m->r[i].len; if (m->n >= MCB_MAX) return 0; m->r[m->n].vbo = vbo; m->r[m->n].lbo = m->r[i].lbo + (vbo - m->r[i].vbo); m->r[m->n].len = e - vbo; m->n++; m->r[i].len = vbo - m->r[i].vbo; (void)len; return 1; } return 0; }
EXPORT u8 FsRtlSplitLargeMcb(mcb_t *m, u64 vbo, u64 len) { return FsRtlSplitMcb(m, vbo, len); }
EXPORT u8 FsRtlSplitBaseMcb(mcb_t *m, u64 vbo, u64 len) { return FsRtlSplitMcb(m, vbo, len); }

/* ---------------- locks / EOF ---------------- */
EXPORT void FsRtlInitializeEofLock(void *l, u32 a) { (void)a; if (l) memset(l, 0, 16); }
EXPORT u32 FsRtlAcquireEofLock(void *l) { if (l) (*(u32 *)l)++; return 0; }
EXPORT void FsRtlReleaseEofLock(void *l) { if (l && *(u32 *)l) (*(u32 *)l)--; }
EXPORT u32 FsRtlAcquireFileExclusive(void *file) { (void)file; return 0; }
EXPORT void FsRtlReleaseFile(void *file) { (void)file; }
EXPORT u32 FsRtlAcquireHeaderMutex(void *h) { if (h) (*(u32 *)h)++; return 0; }
EXPORT void FsRtlReleaseHeaderMutex(void *h) { if (h && *(u32 *)h) (*(u32 *)h)--; }
EXPORT u32 FsRtlTryToAcquireHeaderMutex(void *h) { if (h) (*(u32 *)h)++; return 1; }
EXPORT void FsRtlBalanceReads(void *dev) { (void)dev; }
EXPORT u8 FsRtlAreVolumeStartupApplicationsComplete(void) { return 1; }
EXPORT void FsRtlUpdateDiskCounters(void *dev, u64 a, u64 b, u64 c, u64 d) { (void)dev; (void)a; (void)b; (void)c; (void)d; }
u32 FsRtlBlockInFileAllocation(void *a) { (void)a; return 0; }
EXPORT void *FsRtlGetCurrentProcessLoaderList(void) { return 0; }

/* ---------------- tunnel cache ---------------- */
typedef struct { u32 used; u64 h; u8 data[128]; u32 len; } tun_t;
static tun_t g_tunnel[32];
EXPORT void FsRtlInitializeTunnelCache(tun_t *c) { (void)c; memset(g_tunnel, 0, sizeof(g_tunnel)); }
EXPORT void FsRtlDeleteTunnelCache(tun_t *c) { (void)c; memset(g_tunnel, 0, sizeof(g_tunnel)); }
EXPORT void FsRtlAddToTunnelCache(tun_t *c, u64 key, UNICODE_STRING *name, UNICODE_STRING *shortn, u8 a, u32 len, void *data)
{ u32 i; (void)c; (void)a; if (!data || len > 128) return; for (i = 0; i < 32; i++) if (g_tunnel[i].used && g_tunnel[i].h == key) { memcpy(g_tunnel[i].data, data, len); g_tunnel[i].len = len; return; } for (i = 0; i < 32; i++) if (!g_tunnel[i].used) { g_tunnel[i].used = 1; g_tunnel[i].h = key; memcpy(g_tunnel[i].data, data, len); g_tunnel[i].len = len; (void)name; (void)shortn; return; } }
EXPORT void FsRtlAddToTunnelCacheEx(tun_t *c, u64 key, UNICODE_STRING *name, UNICODE_STRING *shortn, u8 a, u32 len, void *data, u32 b)
{ (void)b; FsRtlAddToTunnelCache(c, key, name, shortn, a, len, data); }
EXPORT u8 FsRtlFindInTunnelCache(tun_t *c, u64 key, UNICODE_STRING *name, UNICODE_STRING *shortn, u32 *len, void *data)
{ u32 i; (void)c; (void)name; (void)shortn; for (i = 0; i < 32; i++) if (g_tunnel[i].used && g_tunnel[i].h == key) { memcpy(data, g_tunnel[i].data, g_tunnel[i].len); if (len) *len = g_tunnel[i].len; return 1; } return 0; }
EXPORT u8 FsRtlFindInTunnelCacheEx(tun_t *c, u64 key, UNICODE_STRING *name, UNICODE_STRING *shortn, u32 *len, void *data, u32 a, u32 *b)
{ (void)a; if (b) *b = 0; return FsRtlFindInTunnelCache(c, key, name, shortn, len, data); }
EXPORT u8 FsRtlDeleteKeyFromTunnelCache(tun_t *c, u64 key)
{ u32 i; (void)c; for (i = 0; i < 32; i++) if (g_tunnel[i].used && g_tunnel[i].h == key) { g_tunnel[i].used = 0; return 1; } return 0; }

/* ---------------- per-file / per-stream context ---------------- */
typedef struct ctx_node { void *obj; void *ctx; struct ctx_node *next; } ctx_node_t;
static ctx_node_t g_ctx_nodes[64];
static void *ctx_lookup(void *obj, void *outp, u8 remove)
{
    u32 i; for (i = 0; i < 64; i++) if (g_ctx_nodes[i].obj == obj && obj) { void *c = g_ctx_nodes[i].ctx; if (remove) { g_ctx_nodes[i].obj = 0; g_ctx_nodes[i].ctx = 0; } if (outp) *(void **)outp = c; return c; } if (outp) *(void **)outp = 0; return 0;
}
EXPORT u32 FsRtlInsertPerFileContext(void *obj, void *ctx, void *hint) { (void)hint; u32 i; if (!obj) return STATUS_INVALID_PARAMETER; for (i = 0; i < 64; i++) if (g_ctx_nodes[i].obj == obj) { g_ctx_nodes[i].ctx = ctx; return 0; } for (i = 0; i < 64; i++) if (!g_ctx_nodes[i].obj) { g_ctx_nodes[i].obj = obj; g_ctx_nodes[i].ctx = ctx; return 0; } return STATUS_INSUFFICIENT_RESOURCES; }
EXPORT u32 FsRtlInsertPerFileObjectContext(void *obj, void *ctx, void *hint) { return FsRtlInsertPerFileContext(obj, ctx, hint); }
EXPORT u32 FsRtlInsertPerStreamContext(void *obj, void *ctx, void *hint) { return FsRtlInsertPerFileContext(obj, ctx, hint); }
EXPORT void *FsRtlLookupPerFileContext(void *obj, void *hint) { void *c; (void)hint; ctx_lookup(obj, &c, 0); return c; }
EXPORT void *FsRtlLookupPerFileObjectContext(void *obj, void *hint) { return FsRtlLookupPerFileContext(obj, hint); }
EXPORT void *FsRtlLookupPerStreamContextInternal(void *obj, void *hint) { return FsRtlLookupPerFileContext(obj, hint); }
EXPORT void *FsRtlRemovePerFileContext(void *obj, void *hint) { void *c; (void)hint; ctx_lookup(obj, &c, 1); return c; }
EXPORT void *FsRtlRemovePerFileObjectContext(void *obj, void *hint) { return FsRtlRemovePerFileContext(obj, hint); }
EXPORT void *FsRtlRemovePerStreamContext(void *obj, void *hint) { return FsRtlRemovePerFileContext(obj, hint); }
EXPORT void FsRtlTeardownPerFileContexts(void *obj) { u32 i; for (i = 0; i < 64; i++) if (g_ctx_nodes[i].obj == obj) { g_ctx_nodes[i].obj = 0; g_ctx_nodes[i].ctx = 0; } }
EXPORT void FsRtlTeardownPerStreamContexts(void *obj) { FsRtlTeardownPerFileContexts(obj); }

/* ---------------- misc FsRtl ---------------- */
EXPORT u8 FsRtlIsFatDbcsLegal(UNICODE_STRING *name, u8 a, u8 b, u8 c)
{ u32 i; (void)a; (void)b; (void)c; if (!name) return 0; for (i = 0; i < name->Length / 2; i++) if (name->Buffer[i] < 0x20) return 0; return 1; }
EXPORT u8 FsRtlIsHpfsDbcsLegal(UNICODE_STRING *name, u8 a, u8 b, u8 c) { return FsRtlIsFatDbcsLegal(name, a, b, c); }
EXPORT u8 FsRtlDoesDbcsContainWildCards(UNICODE_STRING *name)
{ u32 i; if (!name) return 0; for (i = 0; i < name->Length / 2; i++) if (name->Buffer[i] == '*' || name->Buffer[i] == '?') return 1; return 0; }
EXPORT void FsRtlDissectDbcs(UNICODE_STRING *name, UNICODE_STRING *first, UNICODE_STRING *rest)
{ if (first) memset(first, 0, sizeof(*first)); if (rest) memset(rest, 0, sizeof(*rest)); (void)name; }
EXPORT u8 FsRtlIsNonEmptyDirectoryReparsePointAllowed(u32 tag) { return tag == 0xa0000003 ? 1 : 0; }
EXPORT void FsRtlIncrementCcFastMdlReadWait(void) { }
EXPORT void FsRtlIncrementCcFastReadNoWait(void) { }
EXPORT void FsRtlIncrementCcFastReadNotPossible(void) { }
EXPORT void FsRtlIncrementCcFastReadResourceMiss(void) { }
EXPORT void FsRtlIncrementCcFastReadWait(void) { }
EXPORT void FsRtlHeatInit(void) { }
EXPORT void FsRtlHeatUninit(void) { }
EXPORT void FsRtlHeatLogIo(void) { }
EXPORT void FsRtlHeatLogTierMove(void) { }
EXPORT u32 FsRtlCheckLockForReadAccess(void *lock, void *irp) { (void)lock; (void)irp; return 1; }
EXPORT u32 FsRtlCheckLockForWriteAccess(void *lock, void *irp) { (void)lock; (void)irp; return 1; }
EXPORT u32 FsRtlCheckLockForOplockRequest(void *lock, void *irp) { (void)lock; (void)irp; return 1; }
EXPORT u32 FsRtlCheckUpperOplock(void *a, u32 b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 FsRtlOplockBreakH(void *a, u32 b, u32 c, void *d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 FsRtlOplockFsctrl(void *a, void *b, u32 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 FsRtlOplockFsctrlEx(void *a, void *b, u32 c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 FsRtlOplockGetAnyBreakOwnerProcess(void *a) { (void)a; return 0; }
EXPORT u32 FsRtlUpperOplockFsctrl(void *a, void *b, u32 c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 FsRtlCopyRead(void *a, u64 off, u32 len, u8 w, u8 p, void *b, void *c, u32 *d) { (void)a; (void)off; (void)len; (void)w; (void)p; (void)b; (void)c; if (d) *d = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 FsRtlCopyWrite(void *a, u64 off, u32 len, u8 w, u8 p, void *b, void *c, u32 *d) { (void)a; (void)off; (void)len; (void)w; (void)p; (void)b; (void)c; if (d) *d = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 FsRtlMdlRead(void *a, u64 off, u32 len, void *b, void *c) { (void)a; (void)off; (void)len; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 FsRtlMdlReadDev(void *a, u64 off, u32 len, void *b, void *c, void *d) { (void)a; (void)off; (void)len; (void)b; (void)c; (void)d; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 FsRtlMdlReadEx(void *a, u64 off, u32 len, void *b, void *c) { (void)a; (void)off; (void)len; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT void FsRtlMdlReadComplete(void *a, void *b) { (void)a; (void)b; }
EXPORT void FsRtlMdlReadCompleteDev(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT u32 FsRtlPrepareMdlWrite(void *a, u64 off, u32 len, void *b, void *c) { (void)a; (void)off; (void)len; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 FsRtlPrepareMdlWriteDev(void *a, u64 off, u32 len, void *b, void *c, void *d) { (void)a; (void)off; (void)len; (void)b; (void)c; (void)d; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 FsRtlPrepareMdlWriteEx(void *a, u64 off, u32 len, void *b, void *c) { (void)a; (void)off; (void)len; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT void FsRtlMdlWriteComplete(void *a, u64 off, void *b) { (void)a; (void)off; (void)b; }
EXPORT void FsRtlMdlWriteCompleteDev(void *a, u64 off, void *b, void *c) { (void)a; (void)off; (void)b; (void)c; }
EXPORT void FsRtlNotifyChangeDirectory(void *a, void *b, UNICODE_STRING *c, u8 d, u32 e, void *f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; }
EXPORT void FsRtlNotifyFullChangeDirectory(void *a, void *b, void *c, UNICODE_STRING *d, u8 e, u8 f, u32 g, void *h, void *i, void *j) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; }
EXPORT void FsRtlNotifyFilterChangeDirectory(void *a, void *b, void *c, UNICODE_STRING *d, u8 e, u8 f, u32 g, void *h, void *i, void *j) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; }
EXPORT void FsRtlNotifyFilterChangeDirectoryLite(void *a, void *b, void *c, UNICODE_STRING *d, u8 e, u8 f, u32 g, void *h, void *i, void *j) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; }
EXPORT void FsRtlNotifyFilterReportChange(void *a, void *b, UNICODE_STRING *c, u16 d, u32 e, void *f, void *g) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; }
EXPORT void FsRtlNotifyFilterReportChangeLite(void *a, void *b, UNICODE_STRING *c, u16 d, u32 e, void *f, void *g) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; }
EXPORT void FsRtlNotifyFilterReportChangeLiteEx(void *a, void *b, UNICODE_STRING *c, u16 d, u32 e, void *f, void *g, void *h) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; }
EXPORT void FsRtlNotifyFullReportChange(void *a, void *b, UNICODE_STRING *c, u16 d, u8 e, u32 f, void *g, void *h) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; }
EXPORT void FsRtlNotifyInitializeSync(void *a) { if (a) memset(a, 0, 16); }
EXPORT void FsRtlNotifyUninitializeSync(void *a) { (void)a; }
EXPORT void FsRtlNotifyReportChange(void *a, void *b, UNICODE_STRING *c, u16 d, u32 e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
EXPORT void FsRtlNotifyCleanup(void *a, void *b) { (void)a; (void)b; }
EXPORT void FsRtlNotifyCleanupAll(void *a, void *b) { (void)a; (void)b; }
EXPORT void FsRtlNotifyVolumeEvent(void *a, u32 b) { (void)a; (void)b; }
EXPORT void FsRtlNotifyVolumeEventEx(void *a, u32 b, void *c) { (void)a; (void)b; (void)c; }
EXPORT u32 FsRtlRegisterFileSystemFilterCallbacks(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 FsRtlRegisterFltMgrCalls(void *a) { (void)a; return 0; }
EXPORT u32 FsRtlRegisterMupCalls(void *a) { (void)a; return 0; }
EXPORT u32 FsRtlRegisterUncProvider(void *a, UNICODE_STRING *b, u8 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 FsRtlRegisterUncProviderEx(void *a, UNICODE_STRING *b, void *c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 FsRtlRegisterUncProviderEx2(void *a, UNICODE_STRING *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void FsRtlDeregisterUncProvider(void *a) { (void)a; }
EXPORT u32 FsRtlMupGetProviderIdFromName(UNICODE_STRING *name, u32 *id) { (void)name; if (id) *id = 0; return 0; }
EXPORT u32 FsRtlMupGetProviderInfoFromFileObject(void *fo, u32 a, void *buf, u32 *len) { (void)fo; (void)a; (void)buf; if (len) *len = 0; return 0; }
EXPORT u32 FsRtlGetFileNameInformation(void *a, void **out, void *b) { (void)a; (void)b; if (out) *out = 0; return STATUS_NOT_FOUND; }
EXPORT void FsRtlReleaseFileNameInformation(void *a) { (void)a; }
EXPORT u32 FsRtlQueryInformationFile(void *a, void *b, u32 c, void *d, u32 e, u32 *f) { (void)a; (void)b; (void)c; (void)d; (void)e; if (f) *f = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 FsRtlQueryKernelEaFile(void *a, void *b, u32 c, u32 d, u8 e, void *f, u32 g) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 FsRtlSetKernelEaFile(void *a, void *b, u32 c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 FsRtlCancellableWaitForSingleObject(void *obj, void *timeout, void *irp)
{ (void)obj; (void)timeout; (void)irp; return 0; }
EXPORT u32 FsRtlCancellableWaitForMultipleObjects(u32 n, void **objs, u32 wait, void *timeout, void *irp)
{ (void)n; (void)objs; (void)wait; (void)timeout; (void)irp; return 0; }
EXPORT void FsRtlSyncVolumes(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT u32 FsRtlVolumeDeviceToCorrelationId(void *dev, u32 *out, u32 *len) { (void)dev; if (out) *out = 0; if (len) *len = 0; return 0; }
EXPORT u32 FsRtlChangeBackingFileObject(void **fo, void *a, void *b, u32 c) { (void)fo; (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 FsRtlCreateSectionForDataScan(void **section, void *a, u32 b, void *c, void *d, void *e, u32 f, u32 g)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; if (section) *section = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 FsRtlIssueDeviceIoControl(void *dev, void *irp, u32 a, void *b, u32 c, void *d, u32 e, u32 *f)
{ (void)dev; (void)irp; (void)a; (void)b; (void)c; (void)d; (void)e; if (f) *f = 0; return 0; }
EXPORT u32 FsRtlKernelFsControlFile(void *file, void *a, u32 b, void *c, u32 d, void *e, u32 f, u32 *g)
{ (void)file; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; if (g) *g = 0; return 0; }
EXPORT void FsRtlPostPagingFileStackOverflow(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT void FsRtlPostStackOverflow(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT void FsRtlProcessFileLock(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT u32 FsRtlPrivateLock(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void FsRtlLogCcFlushError(void *a, void *b, u32 c, u64 d, u32 e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
EXPORT void FsRtlSendModernAppTermination(void *a, u32 b, void *c) { (void)a; (void)b; (void)c; }
EXPORT u32 FsRtlSetDriverBacking(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void FsRtlDismountComplete(void *a, u32 b) { (void)a; (void)b; }

/* ---------------- Cc ---------------- */
EXPORT u32 CcAddDirtyPagesToExternalCache(void *a, u64 b) { (void)a; (void)b; return 0; }
EXPORT void CcDeductDirtyPagesFromExternalCache(void *a, u64 b) { (void)a; (void)b; }
EXPORT u32 CcAsyncCopyRead(void *a, void *b, u64 c, u32 d, void *e, u32 f, void *g) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 CcCoherencyFlushAndPurgeCache(void *a, u32 b, void *c, void *d, u32 e)
{ (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
EXPORT void CcDeferWrite(void *a, void *b, void *c, u32 d, u32 e, u8 f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; }
EXPORT u32 CcErrorCallbackRoutine(void *a) { (void)a; return 0; }
EXPORT u64 CcGetCachedDirtyPageCountForFile(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 CcGetDirtyPages(void *a, void *b, u64 c, void *d, u32 e) { (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
EXPORT void *CcGetFileObjectFromSectionPtrs(void *a) { (void)a; return 0; }
EXPORT void *CcGetFileObjectFromSectionPtrsRef(void *a) { (void)a; return 0; }
EXPORT u8 CcGetFlushedValidData(void *a, u64 b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 CcGetLsnForFileObject(void *a, u64 *b, void *c) { (void)a; if (b) *b = 0; (void)c; return 0; }
EXPORT u32 CcGetNumberOfMappedPages(void *a, u64 b, u64 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT u32 CcMapData(void *file, void *off, u32 len, u32 flags, void *b, void **c) { (void)file; (void)off; (void)len; (void)flags; (void)b; if (c) *c = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 CcMdlRead(void *file, void *off, u32 len, void *mdl, void *b) { (void)file; (void)off; (void)len; (void)mdl; (void)b; return STATUS_NOT_IMPLEMENTED; }
EXPORT void CcMdlReadComplete(void *file, void *mdl) { (void)file; (void)mdl; }
EXPORT void CcMdlWriteAbort(void *file, void *mdl) { (void)file; (void)mdl; }
EXPORT void CcMdlWriteComplete(void *file, void *off, void *mdl) { (void)file; (void)off; (void)mdl; }
EXPORT u32 CcPrepareMdlWrite(void *file, void *off, u32 len, void *mdl, void *b) { (void)file; (void)off; (void)len; (void)mdl; (void)b; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 CcPinMappedData(void *file, u64 off, u32 len, u32 flags, void *b) { (void)file; (void)off; (void)len; (void)flags; (void)b; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 CcPinRead(void *file, u64 off, u32 len, u32 flags, void *b, void **c) { (void)file; (void)off; (void)len; (void)flags; (void)b; if (c) *c = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 CcPreparePinWrite(void *file, u64 off, u32 len, u32 flags, u8 zero, void *b, void **c) { (void)file; (void)off; (void)len; (void)flags; (void)zero; (void)b; if (c) *c = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 CcRegisterExternalCache(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 CcRemapBcb(void *a) { (void)a; return 0; }
EXPORT void CcScheduleReadAhead(void *a, void *b, u32 c) { (void)a; (void)b; (void)c; }
EXPORT void CcScheduleReadAheadEx(void *a, void *b, u32 c, void *d) { (void)a; (void)b; (void)c; (void)d; }
EXPORT void CcSetBcbOwnerPointer(void *a, void *b) { (void)a; (void)b; }
EXPORT void CcSetDirtyPageThreshold(void *a, u32 b) { (void)a; (void)b; }
EXPORT void CcSetDirtyPinnedData(void *a, void *b) { (void)a; (void)b; }
EXPORT void CcSetFileSizes(void *a, void *b) { (void)a; (void)b; }
EXPORT void CcSetFileSizesEx(void *a, void *b) { (void)a; (void)b; }
EXPORT void CcSetLogHandleForFile(void *a, void *b, void *c, void *d) { (void)a; (void)b; (void)c; (void)d; }
EXPORT void CcSetLogHandleForFileEx(void *a, void *b, void *c, void *d) { (void)a; (void)b; (void)c; (void)d; }
EXPORT void CcSetLoggedDataThreshold(void *a, void *b) { (void)a; (void)b; }
EXPORT void CcSetParallelFlushFile(void *a, void *b) { (void)a; (void)b; }
EXPORT u32 CcTestControl(u32 ctrl, void *a, void *b, void *c) { (void)ctrl; (void)a; (void)b; (void)c; return 0; }
EXPORT void CcUnmapFileOffsetFromSystemCache(void *a, u64 b) { (void)a; (void)b; }
EXPORT void CcUnpinData(void *a) { (void)a; }
EXPORT void CcUnpinDataForThread(void *a, void *b) { (void)a; (void)b; }
EXPORT void CcUnpinRepinnedBcb(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT void CcUnregisterExternalCache(void *a) { (void)a; }
EXPORT void CcZeroDataOnDisk(void *a, u64 b, u64 c, u8 d) { (void)a; (void)b; (void)c; (void)d; }

/* ---------------- Mm (additional) ---------------- */
EXPORT u32 MmAddPhysicalMemory(void *a, u64 *b) { (void)a; if (b) *b = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u32 MmRemovePhysicalMemory(void *a, u64 *b) { (void)a; if (b) *b = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u32 MmAdjustWorkingSetSize(u64 a, u64 b, u32 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void *MmAllocateContiguousNodeMemory(u32 a, u64 b, u64 c, u64 d, u32 e, u32 f)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return kmalloc(4096); }
EXPORT u32 MmAllocateMdlForIoSpace(void *a, u32 b, void **c) { (void)a; (void)b; if (c) *c = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u32 MmAllocateMemoryRanges(void *a, void *b) { (void)a; (void)b; return STATUS_NOT_SUPPORTED; }
EXPORT void MmFreeMemoryRanges(void *a, void *b) { (void)a; (void)b; }
EXPORT u32 MmAllocateNodePagesForMdlEx(u64 a, u64 b, u64 c, void *d, u32 e, u32 f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return STATUS_NOT_SUPPORTED; }
EXPORT u32 MmAllocatePartitionNodePagesForMdlEx(u64 a, u64 b, u64 c, void *d, u32 e, u32 f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return STATUS_NOT_SUPPORTED; }
EXPORT u8 MmCanFileBeTruncated(void *a, u64 b) { (void)a; (void)b; return 1; }
EXPORT u32 MmChangeImageProtection(void *a, u32 b) { (void)a; (void)b; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 MmCommitSessionMappedView(void *a, u64 b, u64 c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 MmConfigureGraphicsPtes(void *a, u32 b, u64 c) { (void)a; (void)b; (void)c; return STATUS_NOT_SUPPORTED; }
EXPORT u32 MmCreateMirror(void) { return STATUS_NOT_SUPPORTED; }
EXPORT u32 MmCreateSection(void **section, u32 access, void *attr, u64 size, u32 prot, u32 alloc, void *file, void *a)
{ (void)access; (void)attr; (void)size; (void)prot; (void)alloc; (void)file; (void)a; if (section) *section = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u8 MmDoesFileHaveUserWritableReferences(void *a) { (void)a; return 0; }
EXPORT u32 MmGetSectionInformation(void *a, u32 b, void *c, u32 d) { (void)a; (void)b; (void)c; (void)d; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 MmGrowKernelStack(u64 a) { (void)a; return STATUS_SUCCESS; }
EXPORT u32 MmLoadSystemImage(UNICODE_STRING *dir, UNICODE_STRING *name, void *prefix, u32 flags, void **mod, void **base, u64 *size)
{ (void)dir; (void)name; (void)prefix; (void)flags; if (mod) *mod = 0; if (base) *base = 0; if (size) *size = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT void MmUnloadSystemImage(void *mod) { (void)mod; }
EXPORT void *MmLockPreChargedPagedPool(u64 a, u64 b) { (void)a; (void)b; return 0; }
EXPORT void MmUnlockPreChargedPagedPool(void *a, u64 b) { (void)a; (void)b; }
EXPORT u32 MmMapLockedPagesWithReservedMapping(void *a, u32 b, void *c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT void MmUnmapReservedMapping(void *a, void *b) { (void)a; (void)b; }
EXPORT u32 MmMapMdl(void *a, u32 b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void *MmMapMemoryDumpMdl(u64 a) { (void)a; return 0; }
EXPORT void *MmMapMemoryDumpMdlEx(u64 a, u64 b) { (void)a; (void)b; return 0; }
EXPORT u32 MmMapUserAddressesToPage(void *a, u64 b, u64 c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT void *MmMapVideoDisplay(u64 a, u64 b) { (void)a; (void)b; return 0; }
EXPORT void MmUnmapVideoDisplay(void *a, u64 b) { (void)a; (void)b; }
EXPORT void *MmMapViewInSessionSpace(void *a, void *b, u64 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT void *MmMapViewInSessionSpaceEx(void *a, void *b, u64 *c, u32 d) { (void)d; return MmMapViewInSessionSpace(a, b, c); }
EXPORT void *MmMapViewInSystemSpace(void *a) { (void)a; return 0; }
EXPORT void *MmMapViewInSystemSpaceEx(void *a, u64 *b) { (void)a; if (b) *b = 0; return 0; }
EXPORT void MmUnmapViewInSessionSpace(void *a) { (void)a; }
EXPORT void MmUnmapViewInSystemSpace(void *a) { (void)a; }
EXPORT u32 MmMapViewOfSection(void *section, void *proc, void **base, u64 a, u64 b, void *c, u64 *d, u32 e, u32 f, u32 g)
{ (void)section; (void)proc; (void)a; (void)b; (void)c; if (base) *base = 0; if (d) *d = 0; (void)e; (void)f; (void)g; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 MmUnmapViewOfSection(void *proc, void *base) { (void)proc; (void)base; return 0; }
EXPORT u32 MmObtainChargesToLockPagedPool(u64 a, u64 b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void MmReturnChargesToLockPagedPool(u64 a, u64 b) { (void)a; (void)b; }
EXPORT u32 MmPrefetchPages(u32 n, void **objs) { (void)n; (void)objs; return 0; }
EXPORT u32 MmPrefetchVirtualAddresses(u32 n, void **addrs) { (void)n; (void)addrs; return 0; }
EXPORT u32 MmProbeAndLockProcessPages(void *a, void *b, u32 c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 MmProbeAndLockSelectedPages(void *a, void *b, u32 c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 MmRotatePhysicalView(void *a, void *b) { (void)a; (void)b; return STATUS_NOT_SUPPORTED; }
EXPORT void *MmSecureVirtualMemory(void *a, u64 b, u32 c) { (void)a; (void)b; (void)c; return a; }
EXPORT void *MmSecureVirtualMemoryEx(void *a, u64 b, u32 c, u32 d) { (void)d; return MmSecureVirtualMemory(a, b, c); }
EXPORT void MmUnsecureVirtualMemory(void *a) { (void)a; }
EXPORT u32 MmSetBankedSection(void *a, u32 b, u32 c) { (void)a; (void)b; (void)c; return STATUS_NOT_SUPPORTED; }
EXPORT u32 MmSetGraphicsPtes(void *a, u32 b, u64 c) { (void)a; (void)b; (void)c; return STATUS_NOT_SUPPORTED; }
EXPORT u32 MmSetPermanentCacheAttribute(u64 a, u64 b, u32 c) { (void)a; (void)b; (void)c; return STATUS_NOT_SUPPORTED; }
EXPORT void MmTrimAllSystemPagableMemory(u8 a) { (void)a; }
