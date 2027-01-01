/* sched.c — real kernel threads, per-thread kernel stacks, preemptive
 * round-robin scheduler on the PIT IRQ0 tick (100 Hz). NT10 M1.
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
 *  - Blocking join/exit/sleep switch with interrupts disabled via the same primitive.
 *  - Not yet saved here: XMM/FPU state per thread. The kernel is compiled with
 *    -mno-sse/-mno-mmx, so kernel C code never touches XMM; the sole ring3
 *    thread (main/Python) keeps its XMM state in CPU across kernel switches.
 *    Multiple ring3 user threads will need FXSAVE/XSAVE per thread.
 */
#include "nt10.h"

#define NT10_MAX_THREADS   16
#define NT10_KSTACK_SIZE   16384
#define NT10_DEFAULT_PRIO  16
#define NT10_DEFAULT_QUANT 3

#define THREAD_FREE    0
#define THREAD_READY   1
#define THREAD_RUNNING 2
#define THREAD_BLOCKED 3
#define THREAD_ZOMBIE  4
#define THREAD_SLEEPING 5
#define THREAD_WAITING  6

typedef struct nt10_thread {
    u64 rsp;          /* saved kernel stack pointer at arch_switch_context */
    u64 kstack_base;
    u64 kstack_top;   /* also programmed into TSS.rsp0 when current */
    u64 entry;        /* u64 (*)(void *) */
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
} nt10_thread_t;

extern u8 g_irq_kstack_top[];

static nt10_thread_t g_threads[NT10_MAX_THREADS];
static u8 g_thread_stacks[NT10_MAX_THREADS][NT10_KSTACK_SIZE] __attribute__((aligned(16)));
static nt10_thread_t *volatile g_current;
static nt10_thread_t *g_idle;
static u64 g_ready_seq;
static u64 g_ctx_switches;
static u64 g_preemptions;

static inline u64 irq_save(void) {
    u64 f;
    __asm__ __volatile__("pushfq; popq %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void irq_restore(u64 f) {
    __asm__ __volatile__("pushq %0; popfq" :: "r"(f) : "memory");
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
    /* Zero the top 512 bytes so no stale data is visible on the new stack */
    memset((void *)(top - 512), 0, 512);
    *ret_slot = (u64)(u64 (*)(void))thread_trampoline;
    for (i = 0; i < 8; i++) ctx[i] = 0; /* r15 r14 r13 r12 rsi rdi rbp rbx */
    t->rsp = (u64)ctx;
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
    if (next != g_idle) {
        next->state = THREAD_RUNNING;
        next->ticks_left = next->quantum;
    }
    g_current = next;
    arch_set_tss_rsp0(next->kstack_top);
    g_ctx_switches++;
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
     * rsp0 stack used for ring3 interrupts on main is g_irq_kstack (32 KiB). */
    main_t = &g_threads[0];
    main_t->tid = 0;
    main_t->state = THREAD_RUNNING;
    main_t->priority = NT10_DEFAULT_PRIO;
    main_t->quantum = NT10_DEFAULT_QUANT;
    main_t->ticks_left = main_t->quantum;
    main_t->kstack_top = (u64)g_irq_kstack_top;
    main_t->kstack_base = (u64)g_irq_kstack_top - 32768;
    name_copy(main_t->name, "main", sizeof(main_t->name));
    g_current = main_t;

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
    name_copy(g_idle->name, "idle", sizeof(g_idle->name));
    build_initial_stack(g_idle);

    g_ready_seq = 0;
    g_ctx_switches = 0;
    g_preemptions = 0;
    arch_set_tss_rsp0(main_t->kstack_top);
    irq_restore(flags);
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

void thread_exit(u64 exit_code) {
    nt10_thread_t *cur = g_current;
    u64 flags = irq_save();
    cur->exit_code = exit_code;
    cur->state = THREAD_ZOMBIE;
    if (cur->joiner) {
        nt10_thread_t *j = cur->joiner;
        if (j->state == THREAD_BLOCKED) {
            j->state = THREAD_READY;
            j->ready_seq = ++g_ready_seq;
        }
        cur->joiner = 0;
    }
    sched_schedule_locked();
    irq_restore(flags);
    for (;;) __asm__ __volatile__("cli; hlt");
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
                t->state = THREAD_READY;
                t->ready_seq = ++g_ready_seq;
            }
        } else if (t->state == THREAD_WAITING) {
            if (t->wait_deadline && (i64)(now - t->wait_deadline) >= 0) {
                t->wait_deadline = 0;
                t->wait_obj = 0;
                t->wait_result = 0; /* timeout */
                t->state = THREAD_READY;
                t->ready_seq = ++g_ready_seq;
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
        t->state = THREAD_READY;
        t->ready_seq = ++g_ready_seq;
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

/* Called from isr_dispatch() for PIT IRQ0 with interrupts disabled. */
void sched_tick(void) {
    nt10_thread_t *cur = g_current;
    nt10_thread_t *next;
    if (!cur) return;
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
