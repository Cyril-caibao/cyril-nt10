/* reactos_timerqueue.c — NT10 RTL timer queue on the ReactOS-derived Ke
 * KTIMER/KDPC wheel (round 18).  Exposes the Rtl*TimerQueue/Timer API
 * without needing a user-mode worker thread: kernel DPC callbacks run at
 * timer expiry, and periodic timers are re-armed by KeSetTimerEx(Period).
 */
#include "nt10.h"
#include "compat_abi.h"
#include "reactos_ke.h"

#ifndef NULL
#define NULL ((void *)0)
#endif
#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS 0u
#endif
#ifndef STATUS_NO_MEMORY
#define STATUS_NO_MEMORY 0xC0000017u
#endif
#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER 0xC000000Du
#endif

#define EXPORT __declspec(dllexport)
typedef void (*RTQ_CALLBACK)(void *param, u8 timer_or_wait_fired);

typedef struct rtq_timer {
    KTIMER kt;
    KDPC dpc;
    struct rtq_queue *q;
    RTQ_CALLBACK cb;
    void *param;
    u32 due_ms, period_ms, flags;
    int dead;
    struct rtq_timer *next;
} rtq_timer_t;

typedef struct rtq_queue {
    u32 magic;
    rtq_timer_t *timers;
} rtq_queue_t;

#define RTQ_MAGIC 0x52545131u /* "RTQ1" */

static void rtq_dpc(KDPC *d, void *ctx, void *a1, void *a2)
{
    rtq_timer_t *t = (rtq_timer_t *)ctx;
    (void)d; (void)a1; (void)a2;
    if (!t || t->dead || !t->cb) return;
    t->cb(t->param, 1); /* WT_EXECUTEDEFAULT = 0; fire flag = 1 */
}

EXPORT u32 RtlCreateTimerQueue(void **NewTimerQueue)
{
    rtq_queue_t *q;
    if (!NewTimerQueue) return STATUS_INVALID_PARAMETER;
    *NewTimerQueue = NULL;
    q = (rtq_queue_t *)kmalloc(sizeof(*q));
    if (!q) return STATUS_NO_MEMORY;
    memset(q, 0, sizeof(*q));
    q->magic = RTQ_MAGIC;
    *NewTimerQueue = q;
    return STATUS_SUCCESS;
}

EXPORT u32 RtlCreateTimer(void *TimerQueue, void **NewTimer, RTQ_CALLBACK Callback,
                          void *Parameter, u32 DueTime, u32 Period, u32 Flags)
{
    rtq_queue_t *q = (rtq_queue_t *)TimerQueue;
    rtq_timer_t *t;
    if (!q || q->magic != RTQ_MAGIC || !NewTimer || !Callback) return STATUS_INVALID_PARAMETER;
    *NewTimer = NULL;
    t = (rtq_timer_t *)kmalloc(sizeof(*t));
    if (!t) return STATUS_NO_MEMORY;
    memset(t, 0, sizeof(*t));
    t->q = q;
    t->cb = Callback;
    t->param = Parameter;
    t->due_ms = DueTime;
    t->period_ms = Period;
    t->flags = Flags;
    KeInitializeTimer(&t->kt);
    KeInitializeDpc(&t->dpc, (void *)rtq_dpc, t);
    t->next = q->timers;
    q->timers = t;
    KeSetTimerEx(&t->kt, -((i64)DueTime * 10000), Period, &t->dpc);
    *NewTimer = t;
    return STATUS_SUCCESS;
}

EXPORT u32 RtlUpdateTimer(void *TimerQueue, void *Timer, u32 DueTime, u32 Period)
{
    rtq_queue_t *q = (rtq_queue_t *)TimerQueue;
    rtq_timer_t *t = (rtq_timer_t *)Timer;
    if (!q || q->magic != RTQ_MAGIC || !t || t->dead || t->q != q) return STATUS_INVALID_PARAMETER;
    t->due_ms = DueTime;
    t->period_ms = Period;
    KeSetTimerEx(&t->kt, -((i64)DueTime * 10000), Period, &t->dpc);
    return STATUS_SUCCESS;
}

EXPORT u32 RtlDeleteTimer(void *TimerQueue, void *Timer, void *CompletionEvent)
{
    rtq_queue_t *q = (rtq_queue_t *)TimerQueue;
    rtq_timer_t *t = (rtq_timer_t *)Timer;
    rtq_timer_t **pp;
    (void)CompletionEvent;
    if (!q || q->magic != RTQ_MAGIC || !t || t->q != q) return STATUS_INVALID_PARAMETER;
    t->dead = 1;
    KeCancelTimer(&t->kt);
    KeFlushQueuedDpcs();
    for (pp = &q->timers; *pp; pp = &(*pp)->next) {
        if (*pp == t) { *pp = t->next; break; }
    }
    kfree(t);
    return STATUS_SUCCESS;
}

EXPORT u32 RtlDeleteTimerQueueEx(void *TimerQueue, void *CompletionEvent)
{
    rtq_queue_t *q = (rtq_queue_t *)TimerQueue;
    rtq_timer_t *t;
    (void)CompletionEvent;
    if (!q) return STATUS_INVALID_PARAMETER;
    if (q->magic != RTQ_MAGIC) return STATUS_INVALID_PARAMETER;
    t = q->timers;
    while (t) {
        rtq_timer_t *next = t->next;
        t->dead = 1;
        KeCancelTimer(&t->kt);
        kfree(t);
        t = next;
    }
    KeFlushQueuedDpcs();
    q->timers = NULL;
    q->magic = 0;
    kfree(q);
    return STATUS_SUCCESS;
}

EXPORT u32 RtlDeleteTimerQueue(void *TimerQueue)
{
    return RtlDeleteTimerQueueEx(TimerQueue, (void *)(i64)-1);
}

/* ---------------- selftest ---------------- */
static volatile u32 g_rtq_hits_one, g_rtq_hits_per;
static void rtq_test_cb(void *param, u8 fired)
{
    (void)fired;
    if (param == (void *)1) g_rtq_hits_one++;
    else if (param == (void *)2) g_rtq_hits_per++;
}



int reactos_timerqueue_selftest(void)
{
    int ok = 1;
    void *q = NULL, *t1 = NULL, *t2 = NULL;
    u32 before;
    g_rtq_hits_one = 0; g_rtq_hits_per = 0;
    if (RtlCreateTimerQueue(&q) != 0 || !q) ok = 0;
    if (RtlCreateTimer(q, &t1, rtq_test_cb, (void *)1, 20, 0, 0) != 0 || !t1) ok = 0;
    if (RtlCreateTimer(q, &t2, rtq_test_cb, (void *)2, 20, 20, 0) != 0 || !t2) ok = 0;
    thread_sleep(8); /* 80 ms */
    if (g_rtq_hits_one != 1) ok = 0;
    if (g_rtq_hits_per < 2) ok = 0;
    if (RtlUpdateTimer(q, t2, 20, 30) != 0) ok = 0;
    if (RtlDeleteTimer(q, t1, NULL) != 0) ok = 0;
    if (RtlDeleteTimerQueueEx(q, NULL) != 0) ok = 0;
    t1 = t2 = NULL;
    before = g_rtq_hits_per;
    thread_sleep(6);
    if (g_rtq_hits_per != before) ok = 0;
    kprintf("[reactos-port] RTL timer queue (one-shot/periodic update/delete on Ke timer wheel) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
