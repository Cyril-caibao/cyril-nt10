/* reactos_port_selftest.c — kernel selftests for the selective ReactOS ports:
 * 1) RTL AVL / splay generic tables; 2) AMD64 unwind core; 3) DPC/timer queue. */
#include "reactos_port.h"
#include "reactos_unwind.h"
#include "reactos_ke.h"
#include "reactos_lookas.h"
#include "reactos_registry.h"
#include "reactos_desktop.h"

/* ---------------- table tests ---------------- */
typedef struct { u32 key; u32 value; } rp_item_t;
static RTL_GENERIC_COMPARE_RESULTS rp_avl_cmp(PRTL_AVL_TABLE t, void *a, void *b)
{
    u32 ka = ((rp_item_t *)a)->key, kb = ((rp_item_t *)b)->key;
    (void)t;
    if (ka < kb) return GenericLessThan;
    if (ka > kb) return GenericGreaterThan;
    return GenericEqual;
}
static void *rp_avl_alloc(PRTL_AVL_TABLE t, u32 size) { (void)t; return kmalloc(size); }
static void rp_avl_free(PRTL_AVL_TABLE t, void *p) { (void)t; kfree(p); }
static RTL_GENERIC_COMPARE_RESULTS rp_gen_cmp(PRTL_GENERIC_TABLE t, void *a, void *b)
{
    u32 ka = ((rp_item_t *)a)->key, kb = ((rp_item_t *)b)->key;
    (void)t;
    if (ka < kb) return GenericLessThan;
    if (ka > kb) return GenericGreaterThan;
    return GenericEqual;
}
static void *rp_gen_alloc(PRTL_GENERIC_TABLE t, LONG size) { (void)t; return kmalloc((u64)size); }
static void rp_gen_free(PRTL_GENERIC_TABLE t, void *p) { (void)t; kfree(p); }

typedef struct { rp_item_t it; RTL_BALANCED_NODE node; } rp_rb_item_t;
static inline rp_rb_item_t *rp_rb_item_from_node(RTL_BALANCED_NODE *n)
{
    return (rp_rb_item_t *)((u8 *)n - __builtin_offsetof(rp_rb_item_t, node));
}

static int rp_test_avl(void)
{
    RTL_AVL_TABLE tab;
    u32 i, n, last = 0, cnt = 0;
    int ok = 1;
    void *restart = 0;
    RtlInitializeGenericTableAvl(&tab, rp_avl_cmp, rp_avl_alloc, rp_avl_free, 0);
    if (!RtlIsGenericTableEmptyAvl(&tab)) ok = 0;
    for (i = 0; i < 96; i++) {
        rp_item_t it;
        u8 is_new = 0;
        void *p;
        it.key = (i * 37 + 11) % 97;
        it.value = it.key ^ 0x5a5a;
        p = RtlInsertElementGenericTableAvl(&tab, &it, sizeof(it), &is_new);
        if (!p || !is_new) { ok = 0; break; }
        p = RtlInsertElementGenericTableAvl(&tab, &it, sizeof(it), &is_new);
        if (is_new) { ok = 0; break; }
    }
    n = RtlNumberGenericTableElementsAvl(&tab);
    if (n != 96) ok = 0;
    for (i = 0; i < 96; i++) {
        rp_item_t key, *p;
        key.key = (i * 37 + 11) % 97;
        p = (rp_item_t *)RtlLookupElementGenericTableAvl(&tab, &key);
        if (!p || p->value != (key.key ^ 0x5a5a)) { ok = 0; break; }
    }
    while ((restart = RtlEnumerateGenericTableAvl(&tab, restart == 0)) != 0) {
        rp_item_t *p = (rp_item_t *)restart;
        if (cnt && p->key <= last) { ok = 0; break; }
        last = p->key; cnt++;
    }
    if (cnt != 96) ok = 0;
    for (i = 0; i < 96; i += 2) {
        rp_item_t key; key.key = (i * 37 + 11) % 97;
        if (!RtlDeleteElementGenericTableAvl(&tab, &key)) { ok = 0; break; }
    }
    if (RtlNumberGenericTableElementsAvl(&tab) != 48) ok = 0;
    /* drain remaining entries */
    for (i = 1; i < 96; i += 2) {
        rp_item_t key; key.key = (i * 37 + 11) % 97;
        if (!RtlDeleteElementGenericTableAvl(&tab, &key)) { ok = 0; break; }
    }
    if (!RtlIsGenericTableEmptyAvl(&tab)) ok = 0;
    kprintf("[reactos-port] RTL AVL generic table (insert/lookup/sorted-enum/delete) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

static int rp_test_generic(void)
{
    RTL_GENERIC_TABLE tab;
    u32 i, cnt = 0, last = 0;
    int ok = 1;
    const char *stage = "init";
    RtlInitializeGenericTable(&tab, rp_gen_cmp, rp_gen_alloc, rp_gen_free, 0);
    if (!RtlIsGenericTableEmpty(&tab)) { ok = 0; stage = "empty0"; }
    stage = "insert";
    for (i = 0; i < 48 && ok; i++) {
        rp_item_t it; u8 is_new = 0; void *p;
        it.key = (i * 13 + 7) % 53; it.value = it.key + 0x100;
        p = RtlInsertElementGenericTable(&tab, &it, sizeof(it), &is_new);
        if (!p || !is_new) { ok = 0; break; }
    }
    if (ok && RtlNumberGenericTableElements(&tab) != 48) { ok = 0; stage = "count"; }
    stage = "lookup";
    for (i = 0; i < 48 && ok; i++) {
        rp_item_t key, *p; key.key = (i * 13 + 7) % 53;
        p = (rp_item_t *)RtlLookupElementGenericTable(&tab, &key);
        if (!p || p->value != key.key + 0x100) { ok = 0; break; }
    }
    stage = "enum";
    {
        void *restart_key = 0;
        rp_item_t *p;
        while (ok && (p = (rp_item_t *)RtlEnumerateGenericTableWithoutSplaying(&tab, &restart_key)) != 0) {
            if (cnt && p->key <= last) { ok = 0; break; }
            last = p->key; cnt++;
        }
    }
    if (ok && cnt != 48) { ok = 0; stage = "enum-count"; }
    stage = "delete";
    for (i = 0; i < 48 && ok; i++) {
        rp_item_t key; key.key = (i * 13 + 7) % 53;
        if (!RtlDeleteElementGenericTable(&tab, &key)) { ok = 0; break; }
    }
    if (ok && !RtlIsGenericTableEmpty(&tab)) { ok = 0; stage = "empty1"; }
    if (!ok)
        kprintf("[reactos-port] splay generic table failed at stage=%s cnt=%u\n", stage, cnt);
    kprintf("[reactos-port] RTL splay generic table (insert/lookup/sorted-enum/delete) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

/* ---------------- unwind test ---------------- */
static volatile u32 g_rp_unwind_frames;
static volatile int g_rp_unwind_ok;

/* Runs while rp_unwind_inner/mid/outer are still live on the stack: the
 * captured frames must stay intact while RtlVirtualUnwind walks them. */
__attribute__((noinline)) static void rp_unwind_probe(CONTEXT *ctx)
{
    PRUNTIME_FUNCTION entry;
    u64 base = 0, prev_rsp = ctx->Rsp, est = 0;
    void *hdata = 0;
    u32 frames = 0;
    int ok = 1;
    entry = RtlLookupFunctionEntry(ctx->Rip, &base, 0);
    if (!entry || base != g_nt10_image_base) ok = 0;
    while (entry && frames < 6) {
        (void)RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx->Rip, entry,
                               ctx, &hdata, &est, 0);
        if (!ctx->Rip || ctx->Rsp <= prev_rsp) { ok = 0; break; }
        prev_rsp = ctx->Rsp;
        frames++;
        entry = RtlLookupFunctionEntry(ctx->Rip, &base, 0);
    }
    if (frames < 3) ok = 0;
    g_rp_unwind_frames = frames;
    g_rp_unwind_ok = ok;
}

__attribute__((noinline)) static u64 rp_unwind_inner(CONTEXT *ctx)
{
    RtlCaptureContext(ctx);
    rp_unwind_probe(ctx);
    return 0x1111;
}
__attribute__((noinline)) static u64 rp_unwind_mid(CONTEXT *ctx)
{
    volatile u64 v = rp_unwind_inner(ctx);
    return v + 0x2222;
}
__attribute__((noinline)) static u64 rp_unwind_outer(CONTEXT *ctx)
{
    volatile u64 v = rp_unwind_mid(ctx);
    return v + 0x3333;
}

static int rp_test_unwind(void)
{
    CONTEXT ctx;
    u64 val;
    void *callers[12];
    u32 i, n;
    int ok = 1;
    for (i = 0; i < (u32)(sizeof(ctx) / sizeof(u64)); i++)
        ((u64 *)&ctx)[i] = 0;
    g_rp_unwind_frames = 0;
    g_rp_unwind_ok = 0;
    val = rp_unwind_outer(&ctx);
    if (val != 0x6666) ok = 0;
    if (!g_rp_unwind_ok || g_rp_unwind_frames < 3) ok = 0;
    for (i = 0; i < 12; i++) callers[i] = 0;
    n = RtlWalkFrameChain(callers, 12, 0);
    if (n < 3) ok = 0;
    for (i = 0; i < n; i++) if (!callers[i]) ok = 0;
    if (!ok)
        kprintf("[reactos-port] unwind check: val=0x%llx walk=%u frames=%u uok=%d\n",
                val, n, g_rp_unwind_frames, g_rp_unwind_ok);
    kprintf("[reactos-port] AMD64 unwind (lookup+virt-unwind frames=%u walk=%u) : %s\n",
            (u32)g_rp_unwind_frames, n, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}


static int rp_rb_check_node(RTL_BALANCED_NODE *n, RTL_BALANCED_NODE *parent,
                            int *last, int *have_last)
{
    int lh, rh;
    if (!n) return 0;
    if (RTL_BALANCED_NODE_GET_PARENT_POINTER(n) != parent) return -1;
    if ((n->DUMMYUNIONNAME2.ParentValue & 1) &&
        ((n->Children[0] && (n->Children[0]->DUMMYUNIONNAME2.ParentValue & 1)) ||
         (n->Children[1] && (n->Children[1]->DUMMYUNIONNAME2.ParentValue & 1)))) return -1;
    lh = rp_rb_check_node(n->Children[0], n, last, have_last);
    if (lh < 0) return -1;
    if (!*have_last || rp_rb_item_from_node(n)->it.value > *last) {
        *last = rp_rb_item_from_node(n)->it.value;
        *have_last = 1;
    } else return -1;
    rh = rp_rb_check_node(n->Children[1], n, last, have_last);
    if (rh < 0 || lh != rh) return -1;
    return lh + ((n->DUMMYUNIONNAME2.ParentValue & 1) ? 0 : 1);
}

static int rp_test_rtl_ext(void)
{
    RTL_RB_TREE rb;
    rp_rb_item_t rb_nodes[20];
    static const int vals[20] = {44,51,6,66,69,20,87,80,72,86,90,16,54,61,62,14,27,39,42,41};
    int i, ok = 1, last = 0, have = 0;
    /* ---- RB tree insert/remove/invariants ---- */
    memset(&rb, 0, sizeof(rb));
    memset(rb_nodes, 0, sizeof(rb_nodes));
    for (i = 0; i < 20; i++) {
        RTL_BALANCED_NODE *p = rb.Root, *par = 0;
        BOOLEAN right = 0;
        rb_nodes[i].it.key = (u32)vals[i];
        rb_nodes[i].it.value = (u32)vals[i];
        while (p) {
            par = p;
            if (vals[i] < rp_rb_item_from_node(p)->it.value) { right = 0; p = p->Children[0]; }
            else { right = 1; p = p->Children[1]; }
        }
        RtlRbInsertNodeEx(&rb, par, right, &rb_nodes[i].node);
        if (!rb.Root || (rb.Root->DUMMYUNIONNAME2.ParentValue & 1)) { ok = 0; break; }
        last = 0; have = 0;
        if (rp_rb_check_node(rb.Root, 0, &last, &have) < 0) { ok = 0; break; }
        if (rb.Min != rb.Root || rb.Min->Children[0]) {
            RTL_BALANCED_NODE *m = rb.Root;
            while (m->Children[0]) m = m->Children[0];
            if (rb.Min != m) { ok = 0; break; }
        }
    }
    for (i = 0; i < 20 && ok; i++) {
        RtlRbRemoveNode(&rb, &rb_nodes[i].node);
        last = 0; have = 0;
        if (rb.Root) {
            if (rb.Root->DUMMYUNIONNAME2.ParentValue & 1) { ok = 0; break; }
            if (rp_rb_check_node(rb.Root, 0, &last, &have) < 0) { ok = 0; break; }
            RTL_BALANCED_NODE *m = rb.Root;
            while (m->Children[0]) m = m->Children[0];
            if (rb.Min != m) { ok = 0; break; }
        } else if (rb.Min) { ok = 0; break; }
    }
    kprintf("[reactos-port] RTL RB tree (20 insert/remove, parent/color/black-height/min) : %s\n", ok ? "PASS" : "FAIL");

    /* ---- RtlAvlInsertNodeEx/RtlAvlRemoveNode on RTL_AVL_TABLE ---- */
    {
        RTL_AVL_TABLE tab;
        void *nodes[8];
        int j, avlok = 1, avstage = 0;
        PRTL_BALANCED_LINKS prev = NULL;
        RtlInitializeGenericTableAvl(&tab, rp_avl_cmp, rp_avl_alloc, rp_avl_free, 0);
        memset(nodes, 0, sizeof(nodes));
        for (j = 0; j < 8; j++) {
            u8 *raw = (u8 *)kmalloc(32 + sizeof(rp_item_t));
            rp_item_t it;
            if (!raw) { avlok = 0; break; }
            memset(raw, 0, 32 + sizeof(rp_item_t));
            it.key = (u32)(j * 10 + 5);
            it.value = (u32)(0x100 + j);
            memcpy(raw + 32, &it, sizeof(it));
            nodes[j] = raw;
            if (j == 0) RtlAvlInsertNodeEx(&tab, 0, 0, (PRTL_BALANCED_LINKS)raw);
            else RtlAvlInsertNodeEx(&tab, prev, 1, (PRTL_BALANCED_LINKS)raw);
            prev = (PRTL_BALANCED_LINKS)raw;
        }
        if (RtlNumberGenericTableElementsAvl(&tab) != 8) { avlok = 0; avstage = 1; }
        for (j = 0; j < 8 && avlok; j++) {
            rp_item_t key, *got;
            key.key = (u32)(j * 10 + 5);
            got = (rp_item_t *)RtlLookupElementGenericTableAvl(&tab, &key);
            if (!got || got->value != (u32)(0x100 + j)) { avlok = 0; avstage = 2; break; }
            got = (rp_item_t *)RtlGetElementGenericTableAvl(&tab, (u32)j);
            if (!got || got->key != (u32)(j * 10 + 5)) { avlok = 0; avstage = 3; break; }
        }
        if (avlok && RtlGetElementGenericTableAvl(&tab, 8) != NULL) { avlok = 0; avstage = 4; }
        for (j = 0; j < 8 && avlok; j += 2) {
            if (!RtlAvlRemoveNode(&tab, (PRTL_BALANCED_LINKS)nodes[j])) { avlok = 0; avstage = 5; break; }
        }
        if (avlok && RtlNumberGenericTableElementsAvl(&tab) != 4) { avlok = 0; avstage = 6; }
        for (j = 0; j < 8; j++) kfree(nodes[j]);
        kprintf("[reactos-port] RTL AVL node Ex (insert/remove/get-element stage=%d) : %s\n", avstage, avlok ? "PASS" : "FAIL");
        ok &= avlok;
    }

    /* ---- RtlEnumerateGenericTableLikeADirectory ---- */
    {
        RTL_AVL_TABLE tab;
        u32 i, got = 0, expected = 0, dc = 0;
        void *restart = NULL;
        rp_item_t key, *p;
        int laz = 1;
        RtlInitializeGenericTableAvl(&tab, rp_avl_cmp, rp_avl_alloc, rp_avl_free, 0);
        for (i = 1; i <= 5; i++) {
            rp_item_t it; it.key = i * 10; it.value = i * 10;
            RtlInsertElementGenericTableAvl(&tab, &it, sizeof(it), NULL);
        }
        key.key = 20; key.value = 0;
        p = (rp_item_t *)RtlEnumerateGenericTableLikeADirectory(&tab, NULL, NULL, 0, &restart, &dc, &key);
        if (!p || p->key != 20) laz = 0;
        for (;;) {
            p = (rp_item_t *)RtlEnumerateGenericTableLikeADirectory(&tab, NULL, NULL, 1, &restart, &dc, &key);
            if (!p) break;
            if (p->key != 30 && p->key != 40 && p->key != 50) laz = 0;
            got++;
        }
        if (got != 3) laz = 0;
        /* lower bound when key deleted / absent */
        restart = NULL; dc = 0; key.key = 35; key.value = 0;
        p = (rp_item_t *)RtlEnumerateGenericTableLikeADirectory(&tab, NULL, NULL, 0, &restart, &dc, &key);
        if (!p || p->key != 40) laz = 0;
        /* deletion between calls: Buffer=30 deleted -> resume at 40 */
        restart = NULL; dc = 0; key.key = 20; key.value = 0;
        p = (rp_item_t *)RtlEnumerateGenericTableLikeADirectory(&tab, NULL, NULL, 0, &restart, &dc, &key);
        if (!p || p->key != 20) laz = 0;
        key.key = 30; key.value = 0;
        if (!RtlDeleteElementGenericTableAvl(&tab, &key)) laz = 0;
        p = (rp_item_t *)RtlEnumerateGenericTableLikeADirectory(&tab, NULL, NULL, 0, &restart, &dc, &key);
        if (!p || p->key != 40) laz = 0;
        expected = 4;
        kprintf("[reactos-port] RTL AVL enumerate like a directory (restart/delete/next) : %s\n", laz ? "PASS" : "FAIL");
        (void)expected; (void)got;
    }
    return ok ? 0 : 1;
}

/* ---------------- DPC / timer test ---------------- */
static volatile u32 g_rp_dpc_hits;
static volatile u64 g_rp_dpc_a1, g_rp_dpc_a2;
static void rp_dpc_cb(KDPC *d, void *ctx, void *a1, void *a2)
{
    (void)d; (void)ctx;
    g_rp_dpc_a1 = (u64)a1;
    g_rp_dpc_a2 = (u64)a2;
    g_rp_dpc_hits++;
}
static void rp_timer_dpc_cb(KDPC *d, void *ctx, void *a1, void *a2)
{
    (void)d; (void)ctx; (void)a1; (void)a2;
    g_rp_dpc_hits += 100;
}

static int rp_test_dpc_timer(void)
{
    KDPC dpc, tdpc;
    KTIMER timer;
    int ok = 1;
    u32 before;
    g_rp_dpc_hits = 0;
    KeInitializeDpc(&dpc, (void *)rp_dpc_cb, (void *)0x1234);
    if (!KeInsertQueueDpc(&dpc, 0xaa, 0xbb)) ok = 0;
    if (KeInsertQueueDpc(&dpc, 0xaa, 0xbb)) ok = 0; /* already queued */
    KeFlushQueuedDpcs();
    if (g_rp_dpc_hits != 1 || g_rp_dpc_a1 != 0xaa || g_rp_dpc_a2 != 0xbb) ok = 0;
    if (!KeInsertQueueDpc(&dpc, 1, 2)) ok = 0;
    if (!KeRemoveQueueDpc(&dpc)) ok = 0;
    KeFlushQueuedDpcs();
    if (g_rp_dpc_hits != 1) ok = 0;

    KeInitializeTimer(&timer);
    KeInitializeDpc(&tdpc, (void *)rp_timer_dpc_cb, 0);
    if (KeSetTimerEx(&timer, -500000i64, 0, &tdpc)) ok = 0; /* 50 ms relative */
    thread_sleep(14); /* 140 ms: timer must have fired on a PIT tick */
    if (g_rp_dpc_hits != 101) ok = 0;
    if (!KeReadStateTimer(&timer)) ok = 0;
    if (KeCancelTimer(&timer)) ok = 0; /* already expired */
    before = g_rp_dpc_hits;
    thread_sleep(4);
    if (g_rp_dpc_hits != before) ok = 0;
    kprintf("[reactos-port] Ke DPC/timer queue (flush/remove/50ms tick delivery) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}


/* ---------------- extended ReactOS port tests ---------------- */
static volatile u32 rp_many_hits, rp_period_hits, rp_queue_hits;
static u32 rp_la_allocs, rp_la_frees;
static void rp_many_dpc(KDPC *d, void *ctx, void *a1, void *a2)
{ (void)d; (void)ctx; (void)a1; (void)a2; rp_many_hits++; }
static void rp_period_dpc(KDPC *d, void *ctx, void *a1, void *a2)
{ (void)d; (void)ctx; (void)a1; (void)a2; rp_period_hits++; }
static void rp_queue_dpc(KDPC *d, void *ctx, void *a1, void *a2)
{ (void)d; (void)ctx; (void)a1; (void)a2; rp_queue_hits++; }
static void *rp_la_alloc(u32 pool, u64 size, u32 tag, void *ctx)
{ (void)pool; (void)tag; (void)ctx; rp_la_allocs++; return kmalloc(size); }
static void rp_la_free(void *p, void *ctx) { (void)ctx; rp_la_frees++; kfree(p); }

typedef struct { u32 magic, n, cap, flags; void *runs; } rp_mcb_t;
typedef struct { void *head; u32 count, magic; } rp_tun_t;
typedef struct rp_ctx { LIST_ENTRY Links; void *OwnerId; void *InstanceId; void (*FreeCallback)(void *); } rp_ctx_t;
typedef struct { u32 Length, pad0; u64 RootDirectory; UNICODE_STRING *ObjectName; u32 Attributes, pad1; void *SD; void *SQOS; } rp_oa_t;

extern void FsRtlInitializeMcb(void *, u32);
extern void FsRtlUninitializeMcb(void *);
extern void FsRtlAddMcbEntry(void *, u64, u64, u64);
extern void FsRtlRemoveMcbEntry(void *, u64, u64);
extern u32 FsRtlNumberOfRunsInMcb(void *);
extern u8 FsRtlLookupMcbEntry(void *, u64, u64 *, u64 *, u32 *);
extern u8 FsRtlGetNextMcbEntry(void *, u32, u64 *, u64 *, u64 *);
extern void FsRtlTruncateMcb(void *, u64);
extern u8 FsRtlSplitMcb(void *, u64, u64);
extern void FsRtlInitializeTunnelCache(void *);
extern void FsRtlDeleteTunnelCache(void *);
extern void FsRtlAddToTunnelCache(void *, u64, UNICODE_STRING *, UNICODE_STRING *, u8, u32, void *);
extern u8 FsRtlFindInTunnelCache(void *, u64, UNICODE_STRING *, UNICODE_STRING *, u32 *, void *);
extern u8 FsRtlDeleteKeyFromTunnelCache(void *, u64);
extern u32 FsRtlInsertPerFileContext(void **, void *);
extern void *FsRtlLookupPerFileContext(void **, void *, void *);
extern void *FsRtlRemovePerFileContext(void **, void *, void *);
extern void FsRtlTeardownPerFileContexts(void **);
extern void *FsRtlAllocateFileLock(u64, u64);
extern void FsRtlFreeFileLock(void *);
extern u8 FsRtlPrivateLock(void *, u64, i64 *, i64 *, void *, u32, u8, u8, void *, void *, void *, u8);
extern u8 FsRtlFastCheckLockForRead(void *, i64 *, i64 *, u32, u64, void *);
extern u8 FsRtlFastCheckLockForWrite(void *, i64 *, i64 *, u32, u64, void *);
extern u32 FsRtlFastUnlockSingle(void *, u64, i64 *, i64 *, void *, u32, void *, u8);
extern u32 FsRtlFastUnlockAll(void *, u64, void *, void *);

static u32 rp_widen(const char *s, WCHAR *out, u32 cap_chars)
{
    u32 n = 0;
    while (s[n] && n + 1 < cap_chars) { out[n] = (WCHAR)(u8)s[n]; n++; }
    out[n] = 0;
    return n * 2;
}

static int rp_test_dpc_timer_ext(void)
{
    enum { NT = 80, NQ = 96 };
    KTIMER *timers = (KTIMER *)kmalloc((u64)NT * sizeof(KTIMER));
    KDPC *dpcs = (KDPC *)kmalloc((u64)NT * sizeof(KDPC));
    KDPC *qdps = (KDPC *)kmalloc((u64)NQ * sizeof(KDPC));
    KTIMER pt;
    KDPC pd;
    int ok = 1;
    u32 i, before;

    if (!timers || !dpcs || !qdps) { ok = 0; goto out; }
    rp_many_hits = 0;
    for (i = 0; i < NT; i++) {
        KeInitializeTimer(&timers[i]);
        KeInitializeDpc(&dpcs[i], (void *)rp_many_dpc, (void *)(u64)i);
        KeSetTimerEx(&timers[i], -(i < 40 ? 300000i64 : 450000i64), 0, &dpcs[i]);
    }
    if (reactos_ke_timer_count() != NT) ok = 0;
    thread_sleep(12);
    if (rp_many_hits != NT) ok = 0;
    if (reactos_ke_timer_count() != 0) ok = 0;

    rp_period_hits = 0;
    KeInitializeTimer(&pt);
    KeInitializeDpc(&pd, (void *)rp_period_dpc, 0);
    if (KeSetTimerEx(&pt, -200000i64, 20, &pd)) ok = 0;
    thread_sleep(12);
    if (rp_period_hits < 3) ok = 0;
    if (!KeCancelTimer(&pt)) ok = 0;
    before = rp_period_hits;
    thread_sleep(5);
    if (rp_period_hits != before) ok = 0;
    if (KeReadStateTimer(&pt)) ok = 0;

    rp_queue_hits = 0;
    for (i = 0; i < NQ; i++) {
        KeInitializeDpc(&qdps[i], (void *)rp_queue_dpc, (void *)(u64)i);
        if (!KeInsertQueueDpc(&qdps[i], i, i)) ok = 0;
    }
    if (reactos_ke_dpc_queued_count() < NQ) ok = 0;
    KeFlushQueuedDpcs();
    if (rp_queue_hits != NQ) ok = 0;
    if (reactos_ke_dpc_queued_count() != 0) ok = 0;
    kprintf("[reactos-port] Ke DPC/timer dynamic wheel (%d timers, periodic, %d DPCs) : %s\n",
            NT, NQ, ok ? "PASS" : "FAIL");
out:
    if (timers) kfree(timers);
    if (dpcs) kfree(dpcs);
    if (qdps) kfree(qdps);
    return ok ? 0 : 1;
}

static int rp_test_lookaside(void)
{
    NT10_LOOKASIDE la;
    void *objs[6];
    int ok = 1;
    u32 i;
    rp_la_allocs = rp_la_frees = 0;
    ExInitializeLookasideListEx(&la, (u64)rp_la_alloc, (u64)rp_la_free, 0, 0, 64, 0x54414731, 4);
    if (sizeof(NT10_LOOKASIDE) != 0x80) ok = 0;
    for (i = 0; i < 6; i++) {
        objs[i] = ExAllocateFromLookasideListEx(&la);
        if (!objs[i]) ok = 0;
    }
    if (rp_la_allocs != 6 || la.AllocateMisses != 6) ok = 0;
    for (i = 0; i < 6; i++) {
        memset(objs[i], 0x55, 64);
        ExFreeToLookasideListEx(&la, objs[i]);
    }
    if (la.TotalFrees != 6 || la.FreeMisses != 2) ok = 0;
    if (Nt10LookasideDepth(&la) != 4) ok = 0;
    if (rp_la_frees != 2) ok = 0;
    for (i = 0; i < 4; i++) {
        objs[i] = ExAllocateFromLookasideListEx(&la);
        if (!objs[i]) ok = 0;
        ExFreeToLookasideListEx(&la, objs[i]);
    }
    if (la.TotalAllocates != 10 || la.AllocateMisses != 6) ok = 0; /* 4 cache hits */
    ExFlushLookasideListEx(&la);
    if (Nt10LookasideDepth(&la) != 0) ok = 0;
    if (rp_la_frees != 6) ok = 0;
    ExDeleteLookasideListEx(&la);
    kprintf("[reactos-port] Ex lookaside list (depth/misses/cache/flush) : %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

static int rp_test_object_manager(void)
{
    WCHAR tn1[8], tn2[8], on[32];
    UNICODE_STRING tns1, tns2, ons;
    void *type1 = NULL, *type2 = NULL, *obj = NULL, *opened = NULL, *newobj = NULL;
    u8 *buf = NULL;
    rp_oa_t oa;
    u64 handle = 0, handle2 = 0, refobj = NULL;
    u32 ret = 0, stg = 0;
    int ok = 1;
#define OBCHK(x) do { stg = __LINE__; if (!(x)) ok = 0; } while (0)
    stg = 1;
    tns1.Length = rp_widen("Nt10TestObj", tn1, 8); tns1.Buffer = tn1; tns1.MaximumLength = tns1.Length;
    tns2.Length = rp_widen("Nt10OtherObj", tn2, 8); tns2.Buffer = tn2; tns2.MaximumLength = tns2.Length;
    OBCHK(ObCreateObjectType(&tns1, NULL, NULL, &type1) == 0 && type1);
    OBCHK(ObCreateObjectType(&tns2, NULL, NULL, &type2) == 0 && type2);
    ons.Length = rp_widen("\\TestDir\\MyObject", on, 32); ons.Buffer = on; ons.MaximumLength = ons.Length;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.ObjectName = &ons;
    OBCHK(ObCreateObject(0, type1, &oa, 0, NULL, 64, 0, 0, &obj) == 0 && obj);
    OBCHK(ObGetObjectType(obj) == type1);
    buf = (u8 *)kmalloc(0x200);
    OBCHK(buf != NULL);
    if (buf) {
        OBCHK(ObQueryNameString(obj, buf, 0x200, &ret) == 0 && ret >= 16 + ons.Length);
        if (buf) {
            UNICODE_STRING *qn = (UNICODE_STRING *)buf;
            OBCHK(qn->Length == ons.Length);
            for (u32 i = 0; i < ons.Length / 2; i++)
                OBCHK(qn->Buffer[i] == on[i]);
        }
    }
    OBCHK(ObReferenceObjectByName(&ons, 0, NULL, 0, type1, 0, NULL, &opened) == 0 && opened == obj);
    OBCHK(ObReferenceObjectByName(&ons, 0, NULL, 0, type2, 0, NULL, &newobj) != 0);
    OBCHK(ObQueryNameString(obj, buf, 8, &ret) != 0);
    OBCHK(ObInsertObject(obj, NULL, 0x1f, 0, &newobj, &handle) == 0 && handle && newobj == obj);
    OBCHK(ObReferenceObjectByHandle((void *)handle, 0, type1, 0, &refobj, NULL) == 0 && refobj == obj);
    OBCHK(ObReferenceObjectByHandle((void *)handle, 0, type2, 0, &refobj, NULL) != 0);
    OBCHK(ObDuplicateObject(NULL, (void *)handle, NULL, &handle2, 0, 0, 0, 0) == 0 && handle2);
    OBCHK(ObCloseHandle((void *)handle2, 0) == 0);
    OBCHK(ObCloseHandle((void *)handle, 0) == 0);
    ObDereferenceObject(obj);
    ObDereferenceObject(newobj);
    if (opened) ObDereferenceObject(opened);
    ObDereferenceObject(obj);
    if (buf) kfree(buf);
    kprintf("[reactos-port] Ob object manager (type/ref/name/handle/duplicate) : %s (stage=%u)\n", ok ? "PASS" : "FAIL", stg);
#undef OBCHK
    return ok ? 0 : 1;
}

static int rp_test_registry_desktop(void)
{
    WCHAR path[128], name[64], out[256], vbuf[64];
    NT10_REG_KEY *k, *k2;
    NT10_REG_STATS st;
    NT10_DESKTOP_ADAPTER_INFO ds;
    u32 pbytes, nb, type = 0, len = 0, disp = 0, total = 0, last_nr = 0;
    u64 handle = 0, cookie = 0;
    const u32 dv = 0x12345678;
    int ok = 1;
    u32 stg = 0;
#define RCHK(x) do { stg = __LINE__; if (x) { ok = 0; goto done; } } while (0)

    nt10_reg_init();
    pbytes = rp_widen("\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion", path, 128);
    k = nt10_reg_lookup(NULL, path, pbytes, 1);
    RCHK((!k));
    nb = rp_widen("CurrentBuild", name, 64);
    RCHK((k && nt10_reg_query_value_raw(k, name, nb, &type, vbuf, sizeof(vbuf), &len) != 0));
    RCHK(type != 1 || len != 12); /* "19045\0" in UTF-16 */
    if (k) {
        RCHK((nt10_reg_key_stats(k, &st) != 0 || st.values < 4));
        RCHK((nt10_reg_key_full_path(k, out, sizeof(out), &nb) != 0));
        RCHK(out[nb / 2 - 1] != 'n'); /* ends with CurrentVersion */
        nb = rp_widen("TestDword", name, 64);
        RCHK((nt10_reg_set_value(k, name, nb, 4, &dv, 4) != 0));
        RCHK((nt10_reg_value_info(k, name, nb, &type, &len) != 0 || type != 4 || len != 4));
        RCHK((nt10_reg_delete_value(k, name, nb) != 0));
        RCHK((nt10_reg_value_info(k, name, nb, &type, &len) == 0));
    }
    /* create subtree and enumerate */
    pbytes = rp_widen("\\Registry\\Machine\\Software\\Nt10Test\\Child", path, 128);
    k2 = nt10_reg_create(NULL, path, pbytes, 1, &disp);
    RCHK((!k2 || disp != 1));
    pbytes = rp_widen("\\Registry\\Machine\\Software\\Nt10Test", path, 128);
    k = nt10_reg_lookup(NULL, path, pbytes, 1);
    RCHK((!k));
    RCHK((k && nt10_reg_enum_key(k, 0, out, 64, &nb, NULL) != 0));
    RCHK(nb != 10); /* "Child" UTF-16 = 10 bytes */
    RCHK(k && nt10_reg_delete_key(k, 0) == 0); /* has child -> must fail */
    /* handles */
    pbytes = rp_widen("\\Registry\\Machine\\Software", path, 128);
    k = nt10_reg_lookup(NULL, path, pbytes, 1);
    RCHK((!k || nt10_reg_handle_open(k, 0x20019, &handle) != 0 || !handle));
    RCHK((handle && nt10_reg_handle_key(handle, NULL) != k));
    RCHK((handle && !nt10_reg_handle_close(handle)));
    RCHK((handle && nt10_reg_handle_key(handle, NULL) != NULL));
    /* cleanup test subtree */
    pbytes = rp_widen("\\Registry\\Machine\\Software\\Nt10Test", path, 128);
    k = nt10_reg_lookup(NULL, path, pbytes, 1);
    if (k) {
        k2 = nt10_reg_lookup(k, (const WCHAR[]){'C','h','i','l','d'}, 10, 1);
        if (k2) nt10_reg_delete_key(k2, 0);
        RCHK((nt10_reg_delete_key(k, 0) != 0));
    }

    /* desktop adaptation (present but not installed) */
    reactos_desktop_init();
    RCHK((reactos_desktop_state() != NT10_DESKTOP_ADAPTED_NOT_INSTALLED));
    RCHK((reactos_desktop_get_adapter_info(&ds) != 0));
    RCHK(ds.mode != NT10_DESKTOP_ADAPTED_NOT_INSTALLED || ds.session_count != 1 ||
        ds.desktop_count != 0 || !(ds.missing_mask & NT10_DESKTOP_MISSING_WIN32K));
    RCHK((reactos_desktop_attach(0, 0, &cookie) == 0 || cookie != 0));
    RCHK((reactos_desktop_syscall(0x1ffe, 0,0,0,0,0,0) == 0));
    reactos_desktop_stats(&total, &last_nr);
    RCHK((total != 1 || last_nr != 0x1ffe));
done:
    kprintf("[reactos-port] registry core + desktop adapter (keys/values/handles/not-installed) : %s (stage=%u)\n",
            ok ? "PASS" : "FAIL", stg);
#undef RCHK
    return ok ? 0 : 1;
}

static int rp_test_fs_ext(void)
{
    rp_mcb_t mcb;
    rp_tun_t tun;
    u8 data[200], got[220];
    UNICODE_STRING nm;
    WCHAR nmbuf[32];
    rp_ctx_t c1, c2;
    void *head = NULL;
    void *lock;
    i64 off = 0, len = 100, off2, len2;
    u32 lbo = 0, ml = 0, idx = 0;
    u64 iosb[2];
    void *pa = (void *)0x1111, *pb = (void *)0x2222;
    int ok = 1;
    u32 i, stg = 0;
#define FCHK(x) do { stg = __LINE__; if (x) { ok = 0; goto done; } } while (0)

    /* dynamic MCB beyond 16 runs */
    memset(&mcb, 0, sizeof(mcb));
    FsRtlInitializeMcb(&mcb, 0);
    for (i = 0; i < 32; i++)
        FsRtlAddMcbEntry(&mcb, (u64)i * 0x2000, (u64)i * 0x3000, 0x1000);
    FCHK((FsRtlNumberOfRunsInMcb(&mcb) != 32));
    for (i = 0; i < 32; i++) {
        FCHK((!FsRtlLookupMcbEntry(&mcb, (u64)i * 0x2000 + 0x100, &lbo, &ml, &idx)));
        FCHK((lbo != (u32)(i * 0x3000 + 0x100)));
    }
    FCHK((!FsRtlGetNextMcbEntry(&mcb, 5, &iosb[0], &iosb[1], &ml) || iosb[0] != 5 * 0x2000));
    FsRtlRemoveMcbEntry(&mcb, 8 * 0x2000 + 0x400, 0x200);
    FCHK(FsRtlNumberOfRunsInMcb(&mcb) != 33); /* split adds one run */
    FCHK((!FsRtlSplitMcb(&mcb, 12 * 0x2000 + 0x800, 0)));
    FCHK((FsRtlNumberOfRunsInMcb(&mcb) != 34));
    FsRtlTruncateMcb(&mcb, 20 * 0x2000);
    FCHK((FsRtlNumberOfRunsInMcb(&mcb) != 22));
    FsRtlUninitializeMcb(&mcb);

    /* dynamic tunnel cache beyond 32 entries / 128 bytes */
    memset(&tun, 0, sizeof(tun));
    FsRtlInitializeTunnelCache(&tun);
    for (i = 0; i < 40; i++) {
        memset(data, (int)(i & 0xff), sizeof(data));
        FsRtlAddToTunnelCache(&tun, 0x1000 + i, NULL, NULL, 0, sizeof(data), data);
    }
    memset(got, 0, sizeof(got));
    ml = sizeof(got);
    FCHK((!FsRtlFindInTunnelCache(&tun, 0x1000 + 25, NULL, NULL, &ml, got) || ml != 200));
    FCHK((got[0] != 25 || got[199] != 25));
    FCHK((!FsRtlDeleteKeyFromTunnelCache(&tun, 0x1000 + 25)));
    ml = sizeof(got);
    FCHK((FsRtlFindInTunnelCache(&tun, 0x1000 + 25, NULL, NULL, &ml, got)));
    FsRtlDeleteTunnelCache(&tun);

    /* per-file contexts (linked list, owner match, remove) */
    memset(&c1, 0, sizeof(c1)); memset(&c2, 0, sizeof(c2));
    c1.OwnerId = (void *)0xA1; c1.InstanceId = (void *)0x11;
    c2.OwnerId = (void *)0xA2; c2.InstanceId = (void *)0x22;
    FCHK((FsRtlInsertPerFileContext(&head, &c1) != 0 || FsRtlInsertPerFileContext(&head, &c2) != 0));
    FCHK((FsRtlLookupPerFileContext(&head, (void *)0xA2, NULL) != &c2));
    FCHK((FsRtlLookupPerFileContext(&head, (void *)0xA1, (void *)0x11) != &c1));
    FCHK((FsRtlRemovePerFileContext(&head, (void *)0xA2, NULL) != &c2));
    FCHK((FsRtlLookupPerFileContext(&head, (void *)0xA2, NULL) != NULL));
    FsRtlTeardownPerFileContexts(&head);
    FCHK((head != NULL));

    /* byte-range file locks */
    lock = FsRtlAllocateFileLock(0, 0);
    if (!lock) { stg = 729; ok = 0; goto done; }
    {
        FCHK((!FsRtlPrivateLock(lock, 0x2000, &off, &len, pa, 0x11, 1, 1, iosb, 0, 0, 0)));
        off2 = 50; len2 = 20;
        FCHK((FsRtlFastCheckLockForRead(lock, &off2, &len2, 0, 0x2000, pb)));
        FCHK((FsRtlFastCheckLockForWrite(lock, &off2, &len2, 0, 0x2000, pb)));
        FCHK((!FsRtlFastCheckLockForRead(lock, &off2, &len2, 0, 0x2000, pa)));
        FCHK((!FsRtlFastCheckLockForWrite(lock, &off2, &len2, 0, 0x2000, pa)));
        FCHK((FsRtlFastCheckLockForRead(lock, &off2, &len2, 0, 0x3000, pb)));
        FCHK((FsRtlFastUnlockSingle(lock, 0x2000, &off, &len, pa, 0x99, 0, 0) == 0));
        FCHK((FsRtlFastUnlockSingle(lock, 0x2000, &off, &len, pa, 0x11, 0, 0) != 0));
        FCHK((!FsRtlFastCheckLockForWrite(lock, &off2, &len2, 0, 0x2000, pb)));
        FsRtlFreeFileLock(lock);
    }
done:
    kprintf("[reactos-port] FsRtl ext (dynamic MCB/tunnel, contexts, byte locks) : %s (stage=%u)\n", ok ? "PASS" : "FAIL", stg);
#undef FCHK
    return ok ? 0 : 1;
}
/* ---------------- SEH / dynamic function table tests ---------------- */
extern void rp_seh_test_func(void *rec);
extern void rp_seh_test_recovery(void);
extern u8 rp_seh_test_func_end[];
extern u64 rp_veh_test_func(void *rec);
extern void rp_veh_test_recovery(void);
static RUNTIME_FUNCTION g_rp_seh_rf;
static u32 g_rp_seh_unwind[3];
static volatile u32 g_rp_seh_eh_calls, g_rp_seh_uh_calls, g_rp_seh_target_calls;
static volatile i32 g_rp_seh_code;
static volatile u64 g_rp_seh_frame, g_rp_seh_dc_control;
static volatile u32 g_rp_veh_calls;
static volatile u64 g_rp_veh_seen_rip;
static volatile u64 g_rp_veh_seen_code;

static i32 rp_seh_handler(PEXCEPTION_RECORD rec, void *frame, CONTEXT *ctx, DISPATCHER_CONTEXT *dc)
{
    if (rec->ExceptionFlags & EXCEPTION_UNWINDING) {
        g_rp_seh_uh_calls++;
        if (rec->ExceptionFlags & EXCEPTION_TARGET_UNWIND) g_rp_seh_target_calls++;
        return ExceptionContinueSearch;
    }
    g_rp_seh_eh_calls++;
    g_rp_seh_code = rec->ExceptionCode;
    g_rp_seh_frame = (u64)frame;
    if (dc) g_rp_seh_dc_control = dc->ControlPc;
    /* Standard SEH flow: unwind to our establisher frame, then resume at
     * the recovery pad with RAX = 0x5678. Does not return. */
    RtlUnwindEx(frame, (void *)&rp_seh_test_recovery, rec, (void *)0x5678ULL, ctx, NULL);
    return ExceptionContinueSearch;
}

static i32 rp_veh_handler(EXCEPTION_POINTERS *ep)
{
    g_rp_veh_calls++;
    if (ep && ep->ExceptionRecord && ep->ExceptionRecord->ExceptionCode == (i32)0xE0005678) {
        g_rp_veh_seen_code = (u64)(u32)ep->ExceptionRecord->ExceptionCode;
        g_rp_veh_seen_rip = ep->ContextRecord->Rip;
        ep->ContextRecord->Rip = (u64)&rp_veh_test_recovery;
        return -1; /* EXCEPTION_CONTINUE_EXECUTION */
    }
    return 0; /* EXCEPTION_CONTINUE_SEARCH */
}

static PRUNTIME_FUNCTION rp_dyn_cb(u64 ControlPc, void *Context)
{
    (void)Context;
    if (ControlPc >= 0x300001100ULL && ControlPc < 0x300001200ULL) {
        static RUNTIME_FUNCTION rf = { 0x100, 0x200, 0x300 };
        return &rf;
    }
    return NULL;
}

static int rp_test_dynamic_function_table(void)
{
    RUNTIME_FUNCTION rf;
    PRUNTIME_FUNCTION p;
    u64 base = 0;
    int ok = 1;
    u64 id = 0x300001000ULL | 3ULL;
    rf.BeginAddress = 0x100; rf.EndAddress = 0x200; rf.UnwindData = 0x300;
    if (!RtlAddFunctionTable(&rf, 1, 0x300000000ULL)) ok = 0;
    p = RtlLookupFunctionEntry(0x300000150ULL, &base, NULL);
    if (p != &rf || base != 0x300000000ULL) ok = 0;
    if (!RtlDeleteFunctionTable(&rf)) ok = 0;
    base = 0;
    if (RtlLookupFunctionEntry(0x300000150ULL, &base, NULL) != NULL) ok = 0;

    if (!RtlInstallFunctionTableCallback(id, 0x300001000ULL, 0x1000, (void *)rp_dyn_cb, NULL, NULL)) ok = 0;
    p = RtlLookupFunctionEntry(0x300001150ULL, &base, NULL);
    if (!p || p->UnwindData != 0x300 || base != 0x300001000ULL) ok = 0;
    if (!RtlDeleteFunctionTable((PRUNTIME_FUNCTION)id)) ok = 0;
    if (RtlLookupFunctionEntry(0x300001150ULL, &base, NULL) != NULL) ok = 0;
    kprintf("[reactos-port] dynamic function table (add/lookup/callback/delete) : %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

static int rp_test_seh_dispatch_real(void)
{
    EXCEPTION_RECORD rec;
    u64 base = g_nt10_image_base;
    u8 *u = (u8 *)g_rp_seh_unwind;
    u64 ret;
    int ok = 1;
    memset(g_rp_seh_unwind, 0, sizeof(g_rp_seh_unwind));
    u[0] = 0x19; u[1] = 4; u[2] = 1; u[3] = 0; u[4] = 4; u[5] = 0x42;
    *(u32 *)(u + 8) = (u32)((u64)&rp_seh_handler - base);
    g_rp_seh_rf.BeginAddress = (u32)((u64)&rp_seh_test_func - base);
    g_rp_seh_rf.EndAddress = (u32)((u64)rp_seh_test_func_end - base);
    g_rp_seh_rf.UnwindData = (u32)((u64)u - base);
    if (!RtlAddFunctionTable(&g_rp_seh_rf, 1, base)) ok = 0;
    g_rp_seh_eh_calls = g_rp_seh_uh_calls = g_rp_seh_target_calls = 0;
    g_rp_seh_code = 0; g_rp_seh_frame = 0; g_rp_seh_dc_control = 0;
    memset(&rec, 0, sizeof(rec));
    rec.ExceptionCode = (i32)0xE0001234;
    rec.ExceptionAddress = (void *)0x12345678ULL;
    ret = ((u64 (*)(void *))&rp_seh_test_func)(&rec);
    if (ret != 0x5678ULL) ok = 0;
    if (g_rp_seh_eh_calls != 1) ok = 0;
    if (g_rp_seh_uh_calls < 1) ok = 0;
    if (g_rp_seh_target_calls < 1) ok = 0;
    if (g_rp_seh_code != (i32)0xE0001234) ok = 0;
    if (!g_rp_seh_frame) ok = 0;
    if (!g_rp_seh_dc_control) ok = 0;
    if (!RtlDeleteFunctionTable(&g_rp_seh_rf)) ok = 0;
    kprintf("[reactos-port] AMD64 SEH dispatch (RtlRaiseException->EHANDLER->RtlUnwindEx->RtlRestoreContext) ret=0x%llx eh=%u uh=%u tgt=%u : %s\n",
            ret, g_rp_seh_eh_calls, g_rp_seh_uh_calls, g_rp_seh_target_calls, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

static int rp_test_vectored_handler(void)
{
    EXCEPTION_RECORD rec;
    void *h;
    u64 ret;
    int ok = 1;
    g_rp_veh_calls = 0; g_rp_veh_seen_rip = 0; g_rp_veh_seen_code = 0;
    h = RtlAddVectoredExceptionHandler(1, rp_veh_handler);
    if (!h) ok = 0;
    memset(&rec, 0, sizeof(rec));
    rec.ExceptionCode = (i32)0xE0005678;
    ret = rp_veh_test_func(&rec);
    if (ret != 0x2468ULL) ok = 0;
    if (g_rp_veh_calls != 1) ok = 0;
    if (g_rp_veh_seen_code != (u64)0xE0005678u) ok = 0;
    if (!g_rp_veh_seen_rip) ok = 0;
    if (RtlRemoveVectoredExceptionHandler(h) != 1) ok = 0;
    kprintf("[reactos-port] vectored exception handler + RtlRestoreContext ret=0x%llx calls=%u : %s\n",
            ret, g_rp_veh_calls, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

extern int reactos_env_sync_selftest(void);
extern int reactos_sid_selftest(void);
extern int reactos_slist_selftest(void);
extern int reactos_ppb_selftest(void);
extern int reactos_lwip_selftest(void);
extern int reactos_afd_selftest(void);
extern int reactos_rtl_extra_selftest(void);
extern int win32k_gdi_selftest(void);
extern int win32k_user_selftest(void);
extern int win32k_gdi_draw_selftest(void);
extern int win32k_display_selftest(void);
extern int nt10_agent_selftest_kernel(void);
extern int nt10_agent_selftest_desktop(void);
extern int reactos_timerqueue_selftest(void);
extern int reactos_hive_selftest(void);
extern int win32k_core_selftest(void);
extern int reactos_lznt1_selftest(void);
extern int reactos_workqueue_selftest(void);
extern int reactos_wait_selftest(void);
extern int reactos_res_selftest(void);
extern int reactos_rangelist_selftest(void);
extern int reactos_largeint_selftest(void);
extern int reactos_error_selftest(void);
extern int reactos_strsafe_selftest(void);
extern int reactos_network_selftest(void);

int reactos_port_selftest(void)
{
    int fail = 0;
    kprintf("\n[reactos-port] selective ReactOS ports: RTL trees, AMD64 unwind/SEH, dynamic tables, Ke DPC/timer...\n");
    reactos_except_init();
    fail += rp_test_avl();
    fail += rp_test_rtl_ext();
    fail += rp_test_generic();
    fail += rp_test_unwind();
    fail += rp_test_dpc_timer();
    fail += rp_test_dpc_timer_ext();
    fail += rp_test_lookaside();
    fail += rp_test_object_manager();
    fail += rp_test_registry_desktop();
    fail += rp_test_fs_ext();
    fail += rp_test_dynamic_function_table();
    fail += rp_test_seh_dispatch_real();
    fail += rp_test_vectored_handler();
    fail += reactos_env_sync_selftest();
    fail += reactos_sid_selftest();
    fail += reactos_slist_selftest();
    fail += reactos_ppb_selftest();
    fail += reactos_lwip_selftest();
    fail += reactos_afd_selftest();
    fail += reactos_rtl_extra_selftest();
    fail += win32k_core_selftest();
    fail += win32k_gdi_selftest();
    fail += win32k_user_selftest();
    fail += win32k_gdi_draw_selftest();
    fail += win32k_display_selftest();
    fail += reactos_timerqueue_selftest();
    fail += reactos_hive_selftest();
    fail += reactos_lznt1_selftest();
    fail += reactos_workqueue_selftest();
    fail += reactos_wait_selftest();
    fail += reactos_res_selftest();
    fail += reactos_rangelist_selftest();
    fail += reactos_largeint_selftest();
    fail += reactos_error_selftest();
    fail += reactos_strsafe_selftest();
    fail += reactos_network_selftest();
    {
        extern int nt10_io_selftest(void);
        fail += nt10_io_selftest();
    }
    fail += nt10_agent_selftest_kernel();
    fail += nt10_agent_selftest_desktop();
    return fail;
}
