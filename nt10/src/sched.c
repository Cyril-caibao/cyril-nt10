/* sched.c — real kernel threads, per-thread kernel stacks, preemptive
 * round-robin scheduler on the PIT IRQ0 tick (100 Hz). NT10 M1 + Ring3
 * multi-thread support (Round 41).
 *
 * Context-switch model (single CPU):
 *  - Timer IRQ enters isr_common on the interrupted thread's kernel stack,
 *    calls isr_dispatch() -> sched_tick(). sched_tick() may call
 *    arch_switch_context(&prev->rsp, next->rsp), which saves the Windows x64
 *    callee-saved registers on prev's stack and resumes next's saved stack.
 *  - A suspended thread's complete IRQ frame and C call chain stay on its own
 *    kernel stack, so resuming it returns through isr_common -> iretq to the
 *    exact interrupted RIP/RFLAGS/stack (ring0 or ring3).
 *  - Brand-new threads start via a synthetic stack frame returning into
 *    thread_trampoline(), which enables interrupts and calls entry(arg).
 *    Ring3 user threads go through RtlUserThreadStart via nt10_start_user_thread.
 *  - Blocking join/exit/sleep switch with interrupts disabled via the same primitive.
 *  - FXSAVE/FXRSTOR saves XMM/FPU state per user thread; GS_BASE/KERNEL_GS_BASE
 *    is reprogrammed on every switch according to the thread's user/syscall state.
 */
#include "nt10.h"

#define NT10_MAX_THREADS   16
#define NT10_KSTACK_SIZE   16384
#define NT10_DEFAULT_PRIO  16
#define NT10_DEFAULT_QUANT 3
#define IA32_GS_BASE       0xC0000101u
#define IA32_KERNEL_GS_BASE 0xC0000102u

#define THREAD_FREE    0
#define THREAD_READY   1
#define THREAD_RUNNING 2
#define THREAD_BLOCKED 3
#define THREAD_ZOMBIE  4
#define THREAD_SLEEPING 5
#define THREAD_WAITING  6
#define THREAD_SUSPENDED 7

typedef struct nt10_kobj nt10_kobj;
extern void nt10_kobj_signal(nt10_kobj *obj);
extern void nt10_kobj_put(nt10_kobj *obj);

_Static_assert(__builtin_offsetof(nt10_uctx_t, user_rsp) == 0x00, "uctx rsp");
_Static_assert(__builtin_offsetof(nt10_uctx_t, user_rip) == 0x08, "uctx rip");
_Static_assert(__builtin_offsetof(nt10_uctx_t, user_rflags) == 0x10, "uctx rflags");
_Static_assert(__builtin_offsetof(nt10_uctx_t, saved_regs) == 0x18, "uctx regs");
_Static_assert(__builtin_offsetof(nt10_uctx_t, kstack_top) == 0x58, "uctx kstack");
_Static_assert(__builtin_offsetof(nt10_uctx_t, teb_va) == 0x60, "uctx teb");
_Static_assert(__builtin_offsetof(nt10_uctx_t, arg7) == 0x68, "uctx arg7");
_Static_assert(__builtin_offsetof(nt10_uctx_t, in_syscall) == 0x70, "uctx in_syscall");
_Static_assert(__builtin_offsetof(nt10_uctx_t, is_user) == 0x74, "uctx is_user");

typedef struct nt10_thread {
    u64 rsp;          /* saved kernel stack pointer at arch_switch_context */
    u64 kstack_base;
    u64 kstack_top;   /* also programmed into TSS.rsp0 when current */
    u64 entry;        /* u64 (*)(void *) for kernel threads; StartRoutine for user */
    u64 arg;
    u64 exit_code;
    u32 tid;
    u32 state;
    u32 priority;     /* higher value = more important */
    u32 quantum;      /* ticks per round-robin slice */
    u32 ticks_left;
    u32 is_idle;
    u64 wake_tick;
    void *wait_obj;
    u64 wait_deadline;
    u32 wait_result;
    u32 wait_pad;
    u64 ready_seq;    /* FIFO ordering within a priority */
    struct nt10_thread *joiner;
    char name[16];

    /* Ring3 user-thread state (Round 41). */
    nt10_uctx_t uctx;
    u32 user_tid;         /* TEB ClientId.UniqueThread visible to user mode */
    u32 is_user_thread;
    u32 has_fpu;
    u32 alerted;
    u32 alert_obj;        /* wait key for NtWaitForAlertByThreadId */
    u32 alert_pad;
    u32 suspend_count;
    u32 sched_pad;
    u64 teb_va;
    u64 thread_handle;    /* kernel event handle returned by NtCreateThreadEx */
    void *exit_event;     /* referenced notification event for thread handle */
    u8 fpu_state[512] __attribute__((aligned(16)));
} nt10_thread_t;

extern u8 g_irq_kstack_top[];

static nt10_thread_t g_threads[NT10_MAX_THREADS] __attribute__((aligned(16)));
static u8 g_thread_stacks[NT10_MAX_THREADS][NT10_KSTACK_SIZE] __attribute__((aligned(16)));
static nt10_thread_t *volatile g_current;
static nt10_thread_t *g_idle;
static u64 g_ready_seq;
static u64 g_ctx_switches;
static u64 g_preemptions;

nt10_uctx_t *g_syscall_ctx_cur;
u64 g_syscall_arg7;

static inline u64 irq_save(void) {
    u64 f;
    __asm__ __volatile__("pushfq; popq %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void irq_restore(u64 f) {
    __asm__ __volatile__("pushq %0; popfq" :: "r"(f) : "memory");
}
static inline void wrmsr_u64(u32 msr, u64 v) {
    __asm__ __volatile__("wrmsr" : : "c"(msr), "a"((u32)v), "d"((u32)(v >> 32)));
}

static u64 idle_thread_entry(void *arg);
static void thread_trampoline(void);
static void sched_switch_locked(nt10_thread_t *next);
static void sched_schedule_locked(void);
static nt10_thread_t *sched_pick_next_locked(void);

static void name_copy(char *dst, const char *src, u64 cap) {
    u64 i = 0;
    if (!src) src = "thread";
    while (i + 1 < cap && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

/* Build the initial kernel stack for a new thread. Layout matches what
 * arch_switch_context pops: 8 callee-saved regs then a return address.
 * After the final `ret`, RSP is 8 (mod 16), i.e. a normal x64 function entry. */
static void build_initial_stack(nt10_thread_t *t) {
    u64 top = t->kstack_top; /* 16-byte aligned */
    u64 *ret_slot = (u64 *)(top - 16);
    u64 *ctx = ret_slot - 8; /* top - 80 */
    int i;
    memset((void *)(top - 512), 0, 512);
    *ret_slot = (u64)(u64 (*)(void))thread_trampoline;
    for (i = 0; i < 8; i++) ctx[i] = 0; /* r15 r14 r13 r12 rsi rdi rbp rbx */
    t->rsp = (u64)ctx;
}

static void sched_apply_gs_state(nt10_thread_t *t) {
    u64 gs = 0, kgs = 0;
    if (t && t->is_user_thread) {
        if (t->uctx.in_syscall) {
            gs = 0;
            kgs = t->teb_va;
        } else {
            gs = t->teb_va;
            kgs = 0;
        }
    }
    wrmsr_u64(IA32_GS_BASE, gs);
    wrmsr_u64(IA32_KERNEL_GS_BASE, kgs);
}

static nt10_thread_t *sched_pick_next_locked(void) {
    nt10_thread_t *best = 0;
    int i;
    for (i = 0; i < NT10_MAX_THREADS; i++) {
        nt10_thread_t *t = &g_threads[i];
        if (t->state != THREAD_READY || t->is_idle) continue;
        if (!best || t->priority > best->priority ||
            (t->priority == best->priority && t->ready_seq < best->ready_seq))
            best = t;
    }
    if (!best) best = g_idle; /* fallback: idle loop */
    return best;
}

static void sched_switch_locked(nt10_thread_t *next) {
    nt10_thread_t *prev = g_current;
    if (!next) next = g_idle;
    if (next == prev) {
        next->state = THREAD_RUNNING;
        next->ticks_left = next->quantum;
        return;
    }

    /* Save/restore XMM/FPU state per user thread. Kernel C never uses SSE. */
    if (prev && prev->has_fpu)
        nt10_fpu_save((void *)prev->fpu_state);

    if (next != g_idle) {
        next->state = THREAD_RUNNING;
        next->ticks_left = next->quantum;
    }
    g_current = next;
    arch_set_tss_rsp0(next->kstack_top);
    g_syscall_ctx_cur = &next->uctx;
    g_syscall_arg7 = next->uctx.arg7;
    sched_apply_gs_state(next);
    if (next->has_fpu)
        nt10_fpu_restore((void *)next->fpu_state);
    g_ctx_switches++;

    /* User threads that exited are never resumed; their scheduler slot can be
     * reused as soon as we switch away (their kernel/TEB/user stacks stay
     * allocated until a future reclaim pass). */
    if (prev && prev->state == THREAD_ZOMBIE && prev->is_user_thread && prev->tid >= 2)
        prev->state = THREAD_FREE;

    arch_switch_context(&prev->rsp, next->rsp);
    /* Resumed later on prev's own stack; g_current has been restored to prev. */
}

/* Caller has already made g_current non-runnable (BLOCKED/ZOMBIE) or READY. */
static void sched_schedule_locked(void) {
    nt10_thread_t *next = sched_pick_next_locked();
    if (next == g_current) {
        if (g_current->state != THREAD_ZOMBIE && g_current->state != THREAD_BLOCKED) {
            g_current->state = THREAD_RUNNING;
            g_current->ticks_left = g_current->quantum;
        }
        return;
    }
    sched_switch_locked(next);
}

static void thread_trampoline(void) {
    nt10_thread_t *t = g_current;
    u64 code;
    arch_enable_interrupts(); /* we entered via ret from a cli'd scheduler path */
    if (t->is_user_thread) {
        u64 ntdll = pe_find_module("ntdll.dll");
        u64 entry = ntdll ? ntdll + 0x52680ULL : 0; /* RtlUserThreadStart */
        if (!entry) {
            kprintf("[sched] user thread tid=%u: ntdll not mapped\n", t->tid);
            thread_exit(0xC0000135ULL);
        }
        kprintf("[sched] starting user tid=%u user_tid=0x%x rip=0x%llx rsp=0x%llx teb=0x%llx start=0x%llx arg=0x%llx\n",
                t->tid, t->user_tid, entry, t->uctx.user_rsp, t->teb_va, t->entry, t->arg);
        nt10_start_user_thread(entry, t->uctx.user_rsp, t->teb_va, t->entry, t->arg);
        for (;;) __asm__ __volatile__("cli; hlt");
    }
    if (t->entry) {
        u64 (*fn)(void *) = (u64 (*)(void *))t->entry;
        code = fn((void *)t->arg);
    } else {
        code = 0;
    }
    thread_exit(code);
    for (;;) __asm__ __volatile__("cli; hlt");
}

static u64 idle_thread_entry(void *arg) {
    (void)arg;
    for (;;) {
        __asm__ __volatile__("hlt");
        sched_yield();
    }
    return 0;
}

void sched_init(void) {
    nt10_thread_t *main_t;
    u64 flags = irq_save();
    memset(g_threads, 0, sizeof(g_threads));

    /* tid 0: boot/main thread. It already owns the live boot stack; the TSS
     * rsp0 stack used for ring3 interrupts/syscalls on main is g_irq_kstack (32 KiB). */
    main_t = &g_threads[0];
    main_t->tid = 0;
    main_t->state = THREAD_RUNNING;
    main_t->priority = NT10_DEFAULT_PRIO;
    main_t->quantum = NT10_DEFAULT_QUANT;
    main_t->ticks_left = main_t->quantum;
    main_t->kstack_top = (u64)g_irq_kstack_top;
    main_t->kstack_base = (u64)g_irq_kstack_top - 32768;
    main_t->is_user_thread = 1;
    main_t->has_fpu = 1;
    main_t->user_tid = 0x104;
    main_t->uctx.kstack_top = main_t->kstack_top;
    main_t->uctx.is_user = 1;
    main_t->uctx.in_syscall = 0;
    name_copy(main_t->name, "main", sizeof(main_t->name));
    g_current = main_t;
    g_syscall_ctx_cur = &main_t->uctx;
    g_syscall_arg7 = 0;

    /* tid 1: idle thread, used only when no runnable thread exists. */
    g_idle = &g_threads[1];
    g_idle->tid = 1;
    g_idle->is_idle = 1;
    g_idle->priority = 0;
    g_idle->quantum = 1;
    g_idle->ticks_left = 1;
    g_idle->state = THREAD_READY;
    g_idle->kstack_base = (u64)g_thread_stacks[1];
    g_idle->kstack_top = (u64)g_thread_stacks[1] + NT10_KSTACK_SIZE;
    g_idle->entry = (u64)(u64 (*)(void *))idle_thread_entry;
    g_idle->uctx.kstack_top = g_idle->kstack_top;
    name_copy(g_idle->name, "idle", sizeof(g_idle->name));
    build_initial_stack(g_idle);

    g_ready_seq = 0;
    g_ctx_switches = 0;
    g_preemptions = 0;
    arch_set_tss_rsp0(main_t->kstack_top);
    irq_restore(flags);
}

void sched_bind_main_user(u64 teb_va, u32 user_tid) {
    nt10_thread_t *t = &g_threads[0];
    t->teb_va = teb_va;
    t->user_tid = user_tid;
    t->is_user_thread = 1;
    t->has_fpu = 1;
    t->uctx.teb_va = teb_va;
    t->uctx.is_user = 1;
    t->uctx.kstack_top = t->kstack_top;
    kprintf("[sched] main user bound: teb=0x%llx user_tid=0x%x kstack_top=0x%llx\n",
            teb_va, user_tid, t->kstack_top);
}

int thread_create(const char *name, u64 (*entry)(void *), void *arg, int priority) {
    u64 flags = irq_save();
    int i;
    for (i = 2; i < NT10_MAX_THREADS; i++) {
        nt10_thread_t *t = &g_threads[i];
        if (t->state != THREAD_FREE) continue;
        memset(t, 0, sizeof(*t));
        t->tid = (u32)i;
        t->kstack_base = (u64)g_thread_stacks[i];
        t->kstack_top = t->kstack_base + NT10_KSTACK_SIZE;
        t->entry = (u64)entry;
        t->arg = (u64)arg;
        t->priority = (priority > 0) ? (u32)priority : NT10_DEFAULT_PRIO;
        if (t->priority > 31) t->priority = 31;
        t->quantum = NT10_DEFAULT_QUANT;
        t->ticks_left = t->quantum;
        t->uctx.kstack_top = t->kstack_top;
        name_copy(t->name, name, sizeof(t->name));
        build_initial_stack(t);
        t->state = THREAD_READY;
        t->ready_seq = ++g_ready_seq;
        irq_restore(flags);
        return i;
    }
    irq_restore(flags);
    return -1;
}

static void fpu_init_default(u8 *st) {
    memset(st, 0, 512);
    *(volatile u16 *)(st + 0) = 0x037F;  /* FCW */
    *(volatile u32 *)(st + 24) = 0x1F80; /* MXCSR */
}

int sched_create_user_thread(const char *name, u64 start_routine, u64 start_context,
                             u64 user_stack_top, u64 teb_va, u32 user_tid,
                             u64 thread_handle, u32 *out_tid, int start_suspended) {
    u64 flags = irq_save();
    int i;
    for (i = 2; i < NT10_MAX_THREADS; i++) {
        nt10_thread_t *t = &g_threads[i];
        if (t->state != THREAD_FREE) continue;
        memset(t, 0, sizeof(*t));
        t->tid = (u32)i;
        t->kstack_base = (u64)g_thread_stacks[i];
        t->kstack_top = t->kstack_base + NT10_KSTACK_SIZE;
        t->entry = start_routine;
        t->arg = start_context;
        t->priority = NT10_DEFAULT_PRIO;
        t->quantum = NT10_DEFAULT_QUANT;
        t->ticks_left = t->quantum;
        t->is_user_thread = 1;
        t->has_fpu = 1;
        t->user_tid = user_tid;
        t->teb_va = teb_va;
        t->thread_handle = thread_handle;
        t->uctx.user_rsp = user_stack_top;
        t->uctx.user_rip = 0;
        t->uctx.user_rflags = 0x202;
        t->uctx.kstack_top = t->kstack_top;
        t->uctx.teb_va = teb_va;
        t->uctx.in_syscall = 0;
        t->uctx.is_user = 1;
        fpu_init_default(t->fpu_state);
        name_copy(t->name, name, sizeof(t->name));
        build_initial_stack(t);
        if (start_suspended) {
            t->state = THREAD_SUSPENDED;
            t->suspend_count = 1;
        } else {
            t->state = THREAD_READY;
            t->ready_seq = ++g_ready_seq;
        }
        if (out_tid) *out_tid = (u32)i;
        kprintf("[sched] user thread created tid=%u user_tid=0x%x start=0x%llx ctx=0x%llx rsp=0x%llx teb=0x%llx handle=0x%llx%s\n",
                (u32)i, user_tid, start_routine, start_context, user_stack_top, teb_va, thread_handle,
                start_suspended ? " (suspended)" : "");
        irq_restore(flags);
        return 0;
    }
    irq_restore(flags);
    return -1;
}

int sched_set_thread_exit_event(u32 tid, void *event_obj) {
    u64 flags;
    if (tid >= NT10_MAX_THREADS) return -1;
    flags = irq_save();
    g_threads[tid].exit_event = event_obj;
    irq_restore(flags);
    return 0;
}

/* Round 42: NtSuspendThread / NtResumeThread and CREATE_SUSPENDED.
 * Windows keeps a per-thread suspend count; a thread runs again only when
 * the count drops back to zero.  For the current thread, suspend blocks the
 * syscall exit path in the scheduler until another thread resumes it. */
int sched_suspend_thread_by_tid(u32 tid, u32 *prev_count) {
    nt10_thread_t *t;
    u64 flags;
    if (tid >= NT10_MAX_THREADS) return -1;
    flags = irq_save();
    t = &g_threads[tid];
    if (t->state == THREAD_FREE || t->state == THREAD_ZOMBIE || t->is_idle) {
        irq_restore(flags);
        return -1;
    }
    if (prev_count) *prev_count = t->suspend_count;
    t->suspend_count++;
    if (t->suspend_count == 1) {
        if (t == g_current) {
            t->state = THREAD_SUSPENDED;
            sched_schedule_locked();
        } else if (t->state == THREAD_READY) {
            t->state = THREAD_SUSPENDED;
        }
    }
    irq_restore(flags);
    return 0;
}

int sched_resume_thread_by_tid(u32 tid, u32 *prev_count) {
    nt10_thread_t *t;
    u64 flags;
    if (tid >= NT10_MAX_THREADS) return -1;
    flags = irq_save();
    t = &g_threads[tid];
    if (t->state == THREAD_FREE || t->state == THREAD_ZOMBIE || t->is_idle) {
        irq_restore(flags);
        return -1;
    }
    if (prev_count) *prev_count = t->suspend_count;
    if (t->suspend_count > 0) {
        t->suspend_count--;
        if (t->suspend_count == 0 && t->state == THREAD_SUSPENDED) {
            t->state = THREAD_READY;
            t->ready_seq = ++g_ready_seq;
        }
    }
    irq_restore(flags);
    return 0;
}

/* A woken thread with a nonzero suspend count stays suspended until resumed. */
static void make_ready_locked(nt10_thread_t *t) {
    if (t->suspend_count > 0) {
        t->state = THREAD_SUSPENDED;
    } else {
        t->state = THREAD_READY;
        t->ready_seq = ++g_ready_seq;
    }
}

static void notify_exit_locked(nt10_thread_t *cur, u64 exit_code) {
    if (cur->exit_event) {
        nt10_kobj *ev = (nt10_kobj *)cur->exit_event;
        cur->exit_event = 0;
        nt10_kobj_signal(ev);
        nt10_kobj_put(ev);
    }
    nt10_thread_exit_notify(cur->tid, exit_code);
}

void thread_exit(u64 exit_code) {
    nt10_thread_t *cur = g_current;
    u64 flags = irq_save();
    cur->exit_code = exit_code;
    cur->state = THREAD_ZOMBIE;
    notify_exit_locked(cur, exit_code);
    if (cur->joiner) {
        nt10_thread_t *j = cur->joiner;
        if (j->state == THREAD_BLOCKED) {
            make_ready_locked(j);
        }
        cur->joiner = 0;
    }
    sched_schedule_locked();
    irq_restore(flags);
    for (;;) __asm__ __volatile__("cli; hlt");
}

void sched_exit_current_thread(u64 exit_status) {
    thread_exit(exit_status);
}

int sched_terminate_thread_by_tid(u32 tid, u64 exit_status) {
    nt10_thread_t *t;
    u64 flags;
    if (tid >= NT10_MAX_THREADS) return -1;
    if ((u32)sched_current_tid() == tid) {
        sched_exit_current_thread(exit_status);
        return 0;
    }
    t = &g_threads[tid];
    flags = irq_save();
    if (t->state == THREAD_FREE || t->state == THREAD_ZOMBIE) { irq_restore(flags); return 0; }
    t->exit_code = exit_status;
    t->state = THREAD_ZOMBIE;
    t->wait_obj = 0;
    t->wait_deadline = 0;
    notify_exit_locked(t, exit_status);
    if (t->is_user_thread && t->tid >= 2)
        t->state = THREAD_FREE; /* not currently running on single CPU */
    irq_restore(flags);
    return 0;
}

int thread_join(int tid, u64 *exit_code) {
    nt10_thread_t *t;
    u64 flags;
    if (tid < 2 || tid >= NT10_MAX_THREADS) return -1;
    t = &g_threads[tid];
    flags = irq_save();
    if (t->state == THREAD_FREE) { irq_restore(flags); return -1; }
    while (t->state != THREAD_ZOMBIE) {
        if (t->joiner && t->joiner != g_current) { irq_restore(flags); return -1; }
        t->joiner = g_current;
        g_current->state = THREAD_BLOCKED;
        sched_schedule_locked(); /* returns after target exits and wakes us */
    }
    if (exit_code) *exit_code = t->exit_code;
    t->state = THREAD_FREE;
    t->joiner = 0;
    t->rsp = 0;
    irq_restore(flags);
    return 0;
}

void sched_yield(void) {
    nt10_thread_t *cur;
    nt10_thread_t *next;
    u64 flags = irq_save();
    cur = g_current;
    if (!cur) { irq_restore(flags); return; }
    if (cur->is_idle) {
        next = sched_pick_next_locked();
        if (next && next != cur) {
            cur->state = THREAD_READY;
            sched_switch_locked(next);
        }
        irq_restore(flags);
        return;
    }
    cur->state = THREAD_READY;
    cur->ready_seq = ++g_ready_seq;
    cur->ticks_left = cur->quantum;
    next = sched_pick_next_locked();
    if (next == cur || next == g_idle) {
        cur->state = THREAD_RUNNING;
        cur->ticks_left = cur->quantum;
        irq_restore(flags);
        return;
    }
    sched_switch_locked(next);
    irq_restore(flags);
}

static void wake_sleepers_locked(u64 now) {
    int i;
    for (i = 0; i < NT10_MAX_THREADS; i++) {
        nt10_thread_t *t = &g_threads[i];
        if (t->state == THREAD_SLEEPING) {
            if ((i64)(now - t->wake_tick) >= 0) {
                t->wake_tick = 0;
                make_ready_locked(t);
            }
        } else if (t->state == THREAD_WAITING) {
            if (t->wait_deadline && (i64)(now - t->wait_deadline) >= 0) {
                t->wait_deadline = 0;
                t->wait_obj = 0;
                t->wait_result = 0; /* timeout */
                make_ready_locked(t);
            }
        }
    }
}

/* Block the current thread for at least `ticks` PIT ticks. Other READY threads
 * run while it sleeps; with none, the scheduler falls back to the idle thread. */
void thread_sleep(u64 ticks) {
    nt10_thread_t *cur;
    u64 flags;
    if (ticks == 0) return;
    flags = irq_save();
    cur = g_current;
    if (!cur || cur->is_idle) { irq_restore(flags); return; }
    cur->wake_tick = g_ticks + ticks;
    cur->state = THREAD_SLEEPING;
    sched_schedule_locked();
    irq_restore(flags);
}

/* Dispatcher wait/wake support (ReactOS KEVENT/KSEMAPHORE style blocking).
 * Caller holds interrupts disabled; sched_block_current_locked switches away
 * until signaled or timed out (timeout_ticks == 0 means infinite). */
void sched_wake_waiters_locked(void *obj, int wake_all)
{
    int i;
    for (i = 0; i < NT10_MAX_THREADS; i++) {
        nt10_thread_t *t = &g_threads[i];
        if (t->state != THREAD_WAITING || t->wait_obj != obj) continue;
        t->wait_obj = 0;
        t->wait_deadline = 0;
        t->wait_result = 1; /* signaled */
        make_ready_locked(t);
        if (!wake_all) break;
    }
}

int sched_block_current_locked(void *obj, u64 timeout_ticks)
{
    nt10_thread_t *cur = g_current;
    if (!cur || cur->is_idle) return 1;
    cur->wait_obj = obj;
    cur->wait_result = 0;
    cur->wait_deadline = timeout_ticks ? (g_ticks + timeout_ticks) : 0;
    cur->state = THREAD_WAITING;
    sched_schedule_locked();
    return (int)cur->wait_result;
}

/* WaitOnAddress / NtWaitForAlertByThreadId kernel side.
 * Returns 1 when alerted (STATUS_ALERTED), 0 on timeout. */
u64 sched_wait_alert_current(int timed, u64 timeout_ticks)
{
    nt10_thread_t *cur = g_current;
    u64 flags;
    int res;
    if (!cur) return 0;
    flags = irq_save();
    if (cur->alerted) {
        cur->alerted = 0;
        irq_restore(flags);
        return 1;
    }
    if (timed && timeout_ticks == 0) {
        irq_restore(flags);
        return 0;
    }
    cur->wait_obj = &cur->alert_obj;
    cur->wait_result = 0;
    cur->wait_deadline = timeout_ticks ? (g_ticks + timeout_ticks) : 0;
    cur->state = THREAD_WAITING;
    sched_schedule_locked();
    res = cur->alerted ? 1 : 0;
    cur->alerted = 0;
    cur->wait_obj = 0;
    cur->wait_deadline = 0;
    irq_restore(flags);
    return (u64)res;
}

int sched_alert_user_tid(u32 user_tid)
{
    u64 flags = irq_save();
    int i;
    for (i = 0; i < NT10_MAX_THREADS; i++) {
        nt10_thread_t *t = &g_threads[i];
        if (t->state == THREAD_FREE || t->state == THREAD_ZOMBIE) continue;
        if (t->user_tid != user_tid) continue;
        t->alerted = 1;
        if (t->state == THREAD_WAITING && t->wait_obj == (void *)&t->alert_obj)
            sched_wake_waiters_locked((void *)&t->alert_obj, 1);
        irq_restore(flags);
        return 1;
    }
    irq_restore(flags);
    return 0;
}

u32 sched_user_tid_of_tid(u32 tid) {
    if (tid >= NT10_MAX_THREADS) return 0;
    return g_threads[tid].user_tid;
}

int sched_tid_from_user_tid(u32 user_tid, u32 *out_tid) {
    int i;
    for (i = 0; i < NT10_MAX_THREADS; i++) {
        nt10_thread_t *t = &g_threads[i];
        if (t->state == THREAD_FREE || t->state == THREAD_ZOMBIE) continue;
        if (t->user_tid == user_tid) {
            if (out_tid) *out_tid = (u32)i;
            return 1;
        }
    }
    return 0;
}

u32 sched_user_tid_from_handle(u64 handle) {
    int i;
    for (i = 2; i < NT10_MAX_THREADS; i++) {
        nt10_thread_t *t = &g_threads[i];
        if (t->state == THREAD_FREE || t->state == THREAD_ZOMBIE) continue;
        if (t->thread_handle == handle) return t->user_tid;
    }
    return 0;
}

u64 sched_thread_teb(u32 tid) {
    if (tid >= NT10_MAX_THREADS) return 0;
    return g_threads[tid].teb_va;
}

u64 sched_thread_kstack_top(u32 tid) {
    if (tid >= NT10_MAX_THREADS) return 0;
    return g_threads[tid].kstack_top;
}

int sched_thread_alive(u32 tid) {
    if (tid >= NT10_MAX_THREADS) return 0;
    return g_threads[tid].state != THREAD_FREE && g_threads[tid].state != THREAD_ZOMBIE;
}

/* Called from isr_dispatch() for PIT IRQ0 with interrupts disabled. */
extern void nt10_kobj_timer_tick(u64 now_ticks);
void sched_tick(void) {
    nt10_thread_t *cur = g_current;
    nt10_thread_t *next;
    if (!cur) return;
    nt10_kobj_timer_tick(g_ticks);
    wake_sleepers_locked(g_ticks);
    if (cur->is_idle) {
        next = sched_pick_next_locked();
        if (next && next != cur) {
            cur->state = THREAD_READY;
            sched_switch_locked(next);
        }
        return;
    }
    if (cur->ticks_left > 0) cur->ticks_left--;
    if (cur->ticks_left > 0) return;
    /* Quantum expired: round-robin to the next highest-priority READY thread */
    cur->state = THREAD_READY;
    cur->ready_seq = ++g_ready_seq;
    cur->ticks_left = cur->quantum;
    next = sched_pick_next_locked();
    if (!next || next == cur || next == g_idle) {
        cur->state = THREAD_RUNNING;
        cur->ticks_left = cur->quantum;
        return;
    }
    g_preemptions++;
    sched_switch_locked(next);
}

int sched_current_tid(void) {
    return g_current ? (int)g_current->tid : -1;
}

/* Round 41: ThreadAmILastThread (NtQueryInformationThread class 0xc) needs
 * to know whether the caller is the only runnable/live thread of the
 * process.  Kernel worker slots (idle thread 0) are not counted. */
int sched_user_thread_count(void) {
    int i, n = 0;
    u64 flags = irq_save();
    for (i = 0; i < NT10_MAX_THREADS; i++) {
        nt10_thread_t *t = &g_threads[i];
        if (t->is_idle || !t->is_user_thread) continue;
        if (t->state == THREAD_FREE || t->state == THREAD_ZOMBIE) continue;
        n++;
    }
    irq_restore(flags);
    return n;
}
u64 sched_context_switches(void) { return g_ctx_switches; }
u64 sched_preemptions(void) { return g_preemptions; }

/* NT10 SEH unwind helper: bounds of the kernel stack currently in use.
 * Boot stack (g_kstack), IRQ stack (g_irq_kstack), syscall stack and
 * per-thread stacks are separate mappings; unwinding must stay inside the
 * active region. */
extern u8 g_kstack_bottom[], g_kstack_top[];
extern u8 g_irq_kstack_bottom[], g_irq_kstack_top[];
extern u8 g_syscall_kstack_bottom[], g_syscall_kstack_top[];
void nt10_current_stack_bounds(u64 *low, u64 *high)
{
    u64 rsp;
    __asm__ __volatile__("movq %%rsp, %0" : "=r"(rsp));
    if (rsp >= (u64)g_kstack_bottom && rsp < (u64)g_kstack_top) {
        *low = (u64)g_kstack_bottom; *high = (u64)g_kstack_top; return;
    }
    if (rsp >= (u64)g_irq_kstack_bottom && rsp < (u64)g_irq_kstack_top) {
        *low = (u64)g_irq_kstack_bottom; *high = (u64)g_irq_kstack_top; return;
    }
    if (rsp >= (u64)g_syscall_kstack_bottom && rsp < (u64)g_syscall_kstack_top) {
        *low = (u64)g_syscall_kstack_bottom; *high = (u64)g_syscall_kstack_top; return;
    }
    {
        u32 i;
        for (i = 0; i < NT10_MAX_THREADS; i++) {
            u64 b = (u64)g_thread_stacks[i];
            if (rsp >= b && rsp < b + NT10_KSTACK_SIZE) {
                *low = b; *high = b + NT10_KSTACK_SIZE; return;
            }
        }
    }
    if (g_current && g_current->kstack_base && rsp >= g_current->kstack_base &&
        rsp < g_current->kstack_top) {
        *low = g_current->kstack_base; *high = g_current->kstack_top; return;
    }
    *low = rsp - 0x10000;
    *high = rsp + 0x40000;
}
