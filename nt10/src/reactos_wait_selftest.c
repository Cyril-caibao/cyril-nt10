/* reactos_wait_selftest.c — self-test for NT10 blocking dispatcher waits
 * (ReactOS KEVENT notification/synchronization + timeout semantics layered on
 * the NT10 scheduler wait queue). */
#include "nt10.h"

extern void KeInitializeEvent(void *e, u32 type, u8 state);
extern u32 KeSetEvent(void *e, u32 increment, u8 wait);
extern u32 KeResetEvent(void *e);
extern u32 KeWaitForSingleObject(void *obj, u32 reason, u8 mode, u8 alertable, u64 *timeout);
extern u32 KeWaitForMultipleObjects(u32 count, void **objs, u32 type, u32 reason,
                                    u8 mode, u8 alertable, u64 *timeout, void *wait_block);

typedef struct { u32 type; volatile u32 signal; u32 size; u32 pad; } wait_event_t;

static u64 wait_signal_worker(void *arg)
{
    thread_sleep(2);
    KeSetEvent(arg, 0, 0);
    return 0;
}

int reactos_wait_selftest(void)
{
    wait_event_t ev, ev2;
    u64 ex = 0;
    u64 timeout;
    u32 st, i;
    int ok = 1, tid;

    /* 1) NotificationEvent: blocks until worker signals; remains signaled. */
    memset(&ev, 0, sizeof(ev));
    KeInitializeEvent(&ev, 0, 0);
    tid = thread_create("wt-notify", wait_signal_worker, &ev, 12);
    st = KeWaitForSingleObject(&ev, 0, 0, 0, 0);
    if (tid >= 0) thread_join(tid, &ex);
    if (st != 0 || ev.signal != 1) ok = 0;

    /* 2) SynchronizationEvent: auto-reset on successful wait. */
    memset(&ev, 0, sizeof(ev));
    KeInitializeEvent(&ev, 1, 0);
    tid = thread_create("wt-sync", wait_signal_worker, &ev, 12);
    st = KeWaitForSingleObject(&ev, 0, 0, 0, 0);
    if (tid >= 0) thread_join(tid, &ex);
    if (st != 0 || ev.signal != 0) ok = 0;

    /* 3) Zero timeout poll on unsignaled event -> STATUS_TIMEOUT. */
    memset(&ev, 0, sizeof(ev));
    KeInitializeEvent(&ev, 0, 0);
    timeout = 0;
    st = KeWaitForSingleObject(&ev, 0, 0, 0, &timeout);
    if (st != 0x102) ok = 0;

    /* 4) Relative timeout expires while blocked -> STATUS_TIMEOUT. */
    timeout = 3 * 10000ULL; /* 3 PIT ticks in 100ns units */
    st = KeWaitForSingleObject(&ev, 0, 0, 0, &timeout);
    if (st != 0x102) ok = 0;

    /* 5) Already-signaled notification and sync events. */
    KeInitializeEvent(&ev, 0, 1);
    if (KeWaitForSingleObject(&ev, 0, 0, 0, 0) != 0 || ev.signal != 1) ok = 0;
    KeInitializeEvent(&ev, 1, 1);
    if (KeWaitForSingleObject(&ev, 0, 0, 0, 0) != 0 || ev.signal != 0) ok = 0;

    /* 6) KeWaitForMultipleObjects returns the signaled index. */
    KeInitializeEvent(&ev, 0, 0);
    KeInitializeEvent(&ev2, 0, 1);
    {
        void *objs[2]; objs[0] = &ev; objs[1] = &ev2;
        st = KeWaitForMultipleObjects(2, objs, 0, 0, 0, 0, 0, 0);
        if (st != 1) ok = 0;
    }

    /* leave no spawned waiter behind */
    for (i = 0; i < 20; i++) thread_sleep(1);
    (void)KeResetEvent;

    kprintf("[reactos-port] KEVENT blocking wait/wake + notification/sync auto-reset + timeout : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
