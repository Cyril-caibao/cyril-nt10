/* reactos_port_selftest.c — kernel selftests for the selective ReactOS ports:
 * 1) RTL AVL / splay generic tables; 2) AMD64 unwind core; 3) DPC/timer queue. */
#include "reactos_port.h"
#include "reactos_unwind.h"
#include "reactos_ke.h"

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

int reactos_port_selftest(void)
{
    int fail = 0;
    kprintf("\n[reactos-port] selective ReactOS ports: RTL trees, AMD64 unwind, Ke DPC/timer...\n");
    fail += rp_test_avl();
    fail += rp_test_generic();
    fail += rp_test_unwind();
    fail += rp_test_dpc_timer();
    return fail;
}
