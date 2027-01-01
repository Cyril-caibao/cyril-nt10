/* reactos_workqueue.c — ReactOS-style executive/I/O work queues on NT10.
 *
 * Semantics follow ReactOS ntoskrnl/ex/work.c and ntoskrnl/io/iomgr/iowork.c:
 * work items are queued to Delayed/Critical/HyperCritical queues and executed
 * asynchronously by kernel worker threads, instead of the previous synchronous
 * call-through stubs in compat_more_sys.c / compat_io.c.
 *
 * NT10 implementation detail: one persistent kernel worker thread per queue,
 * backed by the real NT10 scheduler (thread_create/sched_yield/thread_sleep).
 * Queue nodes are small pool allocations; ex/io public entry points stay in
 * compat_more_sys.c and compat_io.c and forward here.
 */
#include "nt10.h"

typedef void (*wq_fn0)(void *);
typedef void (*wq_fn1)(void *, void *);

typedef struct wq_node {
    struct wq_node *next;
    void *routine;
    void *arg0;
    void *arg1;
    u32 kind; /* 0: routine(arg0), 1: routine(device=arg0, context=arg1) */
    u32 pad;
} wq_node;

typedef struct wq_queue {
    wq_node *head;
    wq_node *tail;
} wq_queue;

static wq_queue g_wq[3];
static volatile u32 g_wq_started;
static volatile u64 g_wq_processed[3];
static u64 g_wq_worker_tid[3];

static inline u64 wq_irq_save(void)
{
    u64 f;
    __asm__ __volatile__("pushfq; popq %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void wq_irq_restore(u64 f)
{
    __asm__ __volatile__("pushq %0; popfq" :: "r"(f) : "memory");
}

static u64 wq_worker_entry(void *arg)
{
    u32 q = (u32)(u64)arg;
    if (q > 2) q = 0;
    g_wq_worker_tid[q] = (u64)sched_current_tid();

    for (;;) {
        wq_node *n = 0;
        u64 flags = wq_irq_save();
        if (g_wq[q].head) {
            n = g_wq[q].head;
            g_wq[q].head = n->next;
            if (!g_wq[q].head) g_wq[q].tail = 0;
        }
        wq_irq_restore(flags);

        if (!n) {
            /* Idle worker sleeps one tick instead of spinning; priorities are
             * kept below the boot/main thread so queued work never starves it. */
            thread_sleep(1);
            continue;
        }
        if (n->kind == 0) {
            wq_fn0 fn = (wq_fn0)n->routine;
            if (fn) fn(n->arg0);
        } else {
            wq_fn1 fn = (wq_fn1)n->routine;
            if (fn) fn(n->arg0, n->arg1);
        }
        kfree(n);
        __atomic_add_fetch(&g_wq_processed[q], 1, __ATOMIC_RELEASE);
    }
    return 0;
}

static void wq_ensure_workers(void)
{
    u32 i;
    int start = 0;
    u64 flags = wq_irq_save();
    if (!g_wq_started) {
        g_wq_started = 1;
        start = 1;
    }
    wq_irq_restore(flags);
    if (!start) return;

    /* NT10 scheduler uses higher value = higher priority; keep workers
     * below the main thread (16) and idle when queues are empty. */
    for (i = 0; i < 3; i++) {
        static const char *names[3] = { "wq-delay", "wq-crit", "wq-hyper" };
        int prio = (i == 0) ? 4 : (i == 1 ? 6 : 8);
        thread_create(names[i], wq_worker_entry, (void *)(u64)i, prio);
    }
}

static int wq_enqueue(u32 kind, void *routine, void *arg0, void *arg1, u32 queue)
{
    wq_node *n;
    u64 flags;
    u32 q = queue;
    if (q > 2) q = 1;
    if (!routine) return 0;

    wq_ensure_workers();

    n = (wq_node *)kmalloc(sizeof(*n));
    if (!n) return 0;
    memset(n, 0, sizeof(*n));
    n->routine = routine;
    n->arg0 = arg0;
    n->arg1 = arg1;
    n->kind = kind;

    flags = wq_irq_save();
    if (g_wq[q].tail) g_wq[q].tail->next = n;
    else g_wq[q].head = n;
    g_wq[q].tail = n;
    wq_irq_restore(flags);
    return 1;
}

/* Called by compat_more_sys.c ExQueueWorkItem/ExTryQueueWorkItem. */
int nt10_workqueue_queue_ex(void *routine, void *parameter, u32 queue)
{
    return wq_enqueue(0, routine, parameter, 0, queue);
}

/* Called by compat_io.c IoQueueWorkItem/Ex/ToNode. */
int nt10_workqueue_queue_io(void *routine, void *device, void *context, u32 queue)
{
    return wq_enqueue(1, routine, device, context, queue);
}

u64 nt10_workqueue_stats(u32 queue)
{
    if (queue > 2) return 0;
    return __atomic_load_n(&g_wq_processed[queue], __ATOMIC_ACQUIRE);
}

u64 nt10_workqueue_worker_tid(u32 queue)
{
    if (queue > 2) return 0;
    return g_wq_worker_tid[queue];
}

/* ------------------------------------------------------------------ */
typedef struct wq_test_item {
    void *flink;
    void *blink;
    wq_fn0 routine;
    void *parameter;
} wq_test_item;

extern void ExQueueWorkItem(void *wi, u32 queue);

static volatile u64 g_wq_t_call_count;
static volatile u64 g_wq_t_arg;
static volatile u64 g_wq_t_cb_tid;
static volatile u64 g_wq_t_dev;
static volatile u64 g_wq_t_ctx;
static volatile u64 g_wq_t_io_calls;

static void wq_test_ex_cb(void *parameter)
{
    g_wq_t_arg = (u64)parameter;
    g_wq_t_cb_tid = (u64)sched_current_tid();
    __atomic_add_fetch(&g_wq_t_call_count, 1, __ATOMIC_RELEASE);
}

static void wq_test_io_cb(void *device, void *context)
{
    g_wq_t_dev = (u64)device;
    g_wq_t_ctx = (u64)context;
    __atomic_add_fetch(&g_wq_t_io_calls, 1, __ATOMIC_RELEASE);
}

int reactos_workqueue_selftest(void)
{
    wq_test_item item;
    u32 i;
    int ok = 1;
    u64 main_tid = (u64)sched_current_tid();

    memset((void *)&item, 0, sizeof(item));
    item.routine = wq_test_ex_cb;
    item.parameter = (void *)0x11223344ULL;

    /* public ExQueueWorkItem path through compat_more_sys.c */
    ExQueueWorkItem(&item, 1);
    for (i = 0; i < 800; i++) {
        if (__atomic_load_n(&g_wq_t_call_count, __ATOMIC_ACQUIRE)) break;
        thread_sleep(1);
    }
    if (__atomic_load_n(&g_wq_t_call_count, __ATOMIC_ACQUIRE) == 0) ok = 0;
    if (g_wq_t_arg != 0x11223344ULL) ok = 0;
    if (g_wq_t_cb_tid == 0 || g_wq_t_cb_tid == main_tid) ok = 0;

    /* I/O work item path through nt10_workqueue_queue_io (compat_io wrapper) */
    if (!nt10_workqueue_queue_io((void *)wq_test_io_cb, (void *)0xAABBCCDDULL,
                                 (void *)0x55667788ULL, 2)) ok = 0;
    for (i = 0; i < 800; i++) {
        if (__atomic_load_n(&g_wq_t_io_calls, __ATOMIC_ACQUIRE)) break;
        thread_sleep(1);
    }
    if (__atomic_load_n(&g_wq_t_io_calls, __ATOMIC_ACQUIRE) == 0) ok = 0;
    if (g_wq_t_dev != 0xAABBCCDDULL || g_wq_t_ctx != 0x55667788ULL) ok = 0;

    if (nt10_workqueue_stats(1) < 1 || nt10_workqueue_stats(2) < 1) ok = 0;
    if (!nt10_workqueue_worker_tid(1) || !nt10_workqueue_worker_tid(2)) ok = 0;

    kprintf("[reactos-port] executive/I-O work queues async worker threads (ex/io dispatch) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
