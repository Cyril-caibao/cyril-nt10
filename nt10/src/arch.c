/* arch.c — GDT/TSS/IDT/PIC/PIT and exception/IRQ dispatch for NT10 */
#include "nt10.h"

extern u8 g_kstack_top[];
extern u8 g_ist1_top[];
extern u8 g_irq_kstack_top[];
extern void nt10_syscall_entry(void);
extern void (*const g_isr_stub_table[])(void);
extern void isr_stub_default(void);
extern void nt10_lgdt(const void *gdtr);
extern void nt10_lidt(const void *idtr);
extern void nt10_ltr(u16 sel);

static inline void outb(u16 port, u8 v) {
    __asm__ __volatile__("outb %0, %1" : : "a"(v), "Nd"(port));
}
static inline u8 inb(u16 port) {
    u8 v;
    __asm__ __volatile__("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void io_wait(void) { outb(0x80, 0); }
static inline u64 read_cr2(void) {
    u64 v;
    __asm__ __volatile__("movq %%cr2, %0" : "=r"(v));
    return v;
}

typedef struct __attribute__((packed)) {
    u32 reserved0;
    u64 rsp0;
    u64 rsp1;
    u64 rsp2;
    u64 reserved1;
    u64 ist[7];
    u64 reserved2;
    u16 reserved3;
    u16 io_map_base;
} tss64_t;

_Static_assert(__builtin_offsetof(tss64_t, rsp0) == 4, "TSS rsp0 offset");
_Static_assert(__builtin_offsetof(tss64_t, ist) == 36, "TSS ist offset");
_Static_assert(__builtin_offsetof(tss64_t, io_map_base) == 102, "TSS io_map_base offset");
_Static_assert(sizeof(tss64_t) == 104, "TSS64 size");

typedef struct __attribute__((packed)) {
    u16 limit;
    u64 base;
} desc_ptr_t;

typedef struct __attribute__((packed)) {
    u16 off_lo;
    u16 selector;
    u8 ist;
    u8 type_attr;
    u16 off_mid;
    u32 off_hi;
    u32 zero;
} idt_entry_t;

_Static_assert(sizeof(idt_entry_t) == 16, "IDT entry size");

/* 0:null, 1:kcode, 2:kdata, 3:udata(0x1B), 4:ucode(0x23), 5-6:TSS(0x28) */
static u64 g_gdt[7] __attribute__((aligned(16)));
static tss64_t g_tss __attribute__((aligned(16)));
static idt_entry_t g_idt[256] __attribute__((aligned(16)));

volatile u64 g_ticks;
u64 g_timer_hz;
u64 g_last_fault_vec;
u64 g_last_fault_err;
u64 g_last_fault_rip;
u64 g_last_fault_cr2;
u64 g_fault_count;
u64 g_bp_count;
volatile u64 g_test_recover_rip;
volatile int g_expect_fault;
volatile int g_expect_bp;

typedef struct {
    u64 r15, r14, r13, r12, r11, r10, r9, r8;
    u64 rdi, rsi, rbp, rbx, rdx, rcx, rax;
    u64 vec, err;
    u64 rip, cs, rflags, rsp, ss;
} isr_frame_t;

void arch_init_gdt_tss(void) {
    desc_ptr_t gdtr;

    memset(g_gdt, 0, sizeof(g_gdt));
    memset(&g_tss, 0, sizeof(g_tss));
    g_gdt[1] = 0x00AF9A000000FFFFULL; /* 0x08 ring0 code, L=1 */
    g_gdt[2] = 0x00CF92000000FFFFULL; /* 0x10 ring0 data */
    g_gdt[3] = 0x00CFF2000000FFFFULL; /* 0x1B ring3 data */
    g_gdt[4] = 0x00AFFA000000FFFFULL; /* 0x23 ring3 code, L=1 */
    {
        u64 base = (u64)&g_tss;
        u32 limit = (u32)sizeof(g_tss) - 1;
        u64 flags = 0; /* byte granularity, 64-bit available TSS */
        u64 lo = ((u64)(limit & 0xFFFF))
               | (((base) & 0xFFFFULL) << 16)
               | (((base >> 16) & 0xFFULL) << 32)
               | (0x89ULL << 40) /* present, DPL0, available 64-bit TSS */
               | (((u64)((limit >> 16) & 0xF)) << 48)
               | (flags << 52)
               | (((base >> 24) & 0xFFULL) << 56);
        g_gdt[5] = lo;
        g_gdt[6] = base >> 32;
    }
    g_tss.rsp0 = (u64)g_irq_kstack_top; /* privilege-change IRQ stack (timer from ring3) */
    g_tss.ist[0] = (u64)g_ist1_top;     /* IST1 used by #DF */
    g_tss.io_map_base = (u16)sizeof(g_tss);

    gdtr.limit = (u16)(sizeof(g_gdt) - 1);
    gdtr.base = (u64)&g_gdt[0];
    nt10_lgdt(&gdtr);
    nt10_ltr(0x28);
}

void arch_set_tss_rsp0(u64 rsp0) {
    g_tss.rsp0 = rsp0;
}

static void idt_set(int vec, u64 handler, u8 ist, u8 attr) {
    idt_entry_t *e = &g_idt[vec];
    e->off_lo = (u16)(handler & 0xFFFF);
    e->selector = 0x08;
    e->ist = ist & 7;
    e->type_attr = attr;
    e->off_mid = (u16)((handler >> 16) & 0xFFFF);
    e->off_hi = (u32)((handler >> 32) & 0xFFFFFFFF);
    e->zero = 0;
}

void arch_init_idt(void) {
    desc_ptr_t idtr;
    int i;
    memset(g_idt, 0, sizeof(g_idt));
    for (i = 0; i < 48; i++) {
        /* #DF uses dedicated IST1 stack */
        idt_set(i, (u64)g_isr_stub_table[i], (i == 8) ? 1 : 0, 0x8E);
    }
    for (i = 48; i < 256; i++) {
        idt_set(i, (u64)isr_stub_default, 0, 0x8E);
    }
    idtr.limit = (u16)(sizeof(g_idt) - 1);
    idtr.base = (u64)&g_idt[0];
    nt10_lidt(&idtr);
}

static void pic_eoi(u32 irq) {
    if (irq >= 8) outb(0xA0, 0x20);
    outb(0x20, 0x20);
}

void arch_init_pic_pit(void) {
    /* 8259 remap: master -> 0x20..0x27, slave -> 0x28..0x2F */
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait();
    outb(0xA1, 0x28); io_wait();
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();
    /* mask everything except IRQ0 (PIT timer) */
    outb(0x21, 0xFE);
    outb(0xA1, 0xFF);

    /* PIT channel 0, mode 3 square wave, 100 Hz */
    {
        u32 div = 1193182u / 100u;
        outb(0x43, 0x36);
        outb(0x40, (u8)(div & 0xFF));
        outb(0x40, (u8)((div >> 8) & 0xFF));
        g_timer_hz = 100;
    }
}


static inline u64 rdmsr_u64(u32 msr) {
    u32 lo, hi;
    __asm__ __volatile__("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((u64)hi << 32) | lo;
}
static inline void wrmsr_u64(u32 msr, u64 v) {
    __asm__ __volatile__("wrmsr" : : "c"(msr), "a"((u32)v), "d"((u32)(v >> 32)));
}

void arch_init_syscall(void) {
    u64 efer = rdmsr_u64(0xC0000080u);
    wrmsr_u64(0xC0000080u, efer | 1ULL); /* EFER.SCE */
    /* STAR: SYSCALL CS=0x08 SS=0x10; SYSRET CS=0x23 SS=0x1B */
    wrmsr_u64(0xC0000081u, ((u64)0x13 << 48) | ((u64)0x08 << 32));
    wrmsr_u64(0xC0000082u, (u64)nt10_syscall_entry); /* LSTAR */
    wrmsr_u64(0xC0000084u, 0x700ULL); /* FMASK: clear TF|IF|DF on entry */
    kprintf("[arch] SYSCALL MSRs: EFER=0x%llx STAR=0x%llx LSTAR=0x%llx FMASK=0x%llx\n",
            rdmsr_u64(0xC0000080u), rdmsr_u64(0xC0000081u),
            rdmsr_u64(0xC0000082u), rdmsr_u64(0xC0000084u));
}

void arch_enable_interrupts(void) {
    __asm__ __volatile__("sti");
}

void isr_dispatch(void *frame_ptr) {
    isr_frame_t *f = (isr_frame_t *)frame_ptr;
    u32 vec = (u32)f->vec;
    if (vec == 32) {
        g_ticks++;
        { extern void ps_kuser_tick_update(void); ps_kuser_tick_update(); }
        pic_eoi(0);       /* EOI must happen before a possible context switch */
        { extern void reactos_ke_tick(void); reactos_ke_tick(); }
        sched_tick();     /* preemptive round-robin scheduler */
        return;
    }
    if (vec == 41) {
        /* Windows x64 __fastfail: INT 29h (vector 41), ECX = fail-fast code. */
        if ((f->cs & 3) == 3) {
            extern int nt10_user_exception_dispatch_fastfail(void *isr_frame, u64 fail_code);
            if (nt10_user_exception_dispatch_fastfail(frame_ptr, f->rcx)) return;
        }
        kprintf("NT10_FASTFAIL ring0 rip=0x%llx code=0x%llx\n", f->rip, f->rcx);
        qemu_exit(0x90u);
        return;
    }
    if (vec >= 33 && vec < 48) {
        /* Other PIC IRQs are masked in this milestone. */
        pic_eoi(vec - 32);
        return;
    }
    if (vec == 3) {
        g_bp_count++;
        if (g_expect_bp) {
            g_expect_bp = 0;
            return;
        }
    }
    if (g_expect_fault && g_test_recover_rip) {
        g_fault_count++;
        g_last_fault_vec = vec;
        g_last_fault_err = f->err;
        g_last_fault_rip = f->rip;
        g_last_fault_cr2 = (vec == 14) ? read_cr2() : 0;
        f->rip = g_test_recover_rip;
        g_test_recover_rip = 0;
        g_expect_fault = 0;
        return;
    }

    /* User-mode faults: deliver first-chance exception to ntdll dispatcher. */
    if ((f->cs & 3) == 3) {
        extern int nt10_user_exception_dispatch_isr(void *isr_frame, u64 vec, u64 err, u64 fault_addr);
        if (nt10_user_exception_dispatch_isr(frame_ptr, vec, f->err, (vec == 14) ? read_cr2() : 0))
            return;
        console_puts("\n[user] USER-MODE EXCEPTION (ring3) \n");
        kprintf("  vector=%u err=0x%llx rip=0x%llx rsp=0x%llx cs=0x%llx rflags=0x%llx\n",
                (u64)vec, f->err, f->rip, f->rsp, f->cs, f->rflags);
        if (vec == 14) kprintf("  cr2=0x%llx\n", read_cr2());
        kprintf("  rax=0x%llx rbx=0x%llx rcx=0x%llx rdx=0x%llx\n",
                f->rax, f->rbx, f->rcx, f->rdx);
        kprintf("  rsi=0x%llx rdi=0x%llx rbp=0x%llx r8=0x%llx r9=0x%llx\n",
                f->rsi, f->rdi, f->rbp, f->r8, f->r9);
        {
            int i;
            kprintf("  stack:");
            for (i = 0; i < 96; i++) {
                u64 v = 0;
                u64 a = f->rsp + (u64)i * 8;
                if (a >= 0x70000000ULL && a + 8 <= 0x70020000ULL) v = *(volatile u64 *)a;
                kprintf(" %llx", v);
            }
            kprintf("\n");
            {
                u64 *rv = (u64 *)0x70030800ULL;
                kprintf("  dllmain ret: kb=%llx ucrt=%llx bcrypt=%llx vcrt=%llx vcrt1=%llx py=%llx\n",
                        rv[0], rv[1], rv[2], rv[3], rv[4], rv[5]);
                kprintf("  py stage=%llu\n", *(volatile u64 *)0x70030848UL);
                {
                    u64 a;
                    int cnt = 0;
                    kprintf("  stack-codeptrs:");
                    for (a = 0x7001e000ULL; a + 8 <= 0x70020000ULL; a += 8) {
                        u64 v = *(volatile u64 *)a;
                        if ((v >= 0x200000000ULL && v < 0x201200000ULL) ||
                            (v >= 0x180000000ULL && v < 0x180020000ULL) ||
                            (v >= 0x190000000ULL && v < 0x190700000ULL)) {
                            kprintf(" %llx:%llx", a, v);
                            if (++cnt >= 40) break;
                        }
                    }
                    kprintf("\n");
                }
                {
                    u64 a;
                    int cnt = 0;
                    kprintf("  stack-status-scan:");
                    for (a = 0x70000000ULL; a + 4 <= 0x70020000ULL; a += 4) {
                        u32 v = *(volatile u32 *)a;
                        if ((v & 0xFFFF0000u) == 0xC0000000u && (v & 0xFFFFu) != 0) {
                            kprintf(" [%llx]=%x", a, (u64)v);
                            if (++cnt >= 12) break;
                        }
                    }
                    kprintf("\n");
                }
                kprintf("  kb nls_init ret=%llx ansi=%x oem=%x\n",
                        *(volatile u64 *)0x70030840UL,
                        *(volatile u32 *)0x2005b9240UL,
                        *(volatile u32 *)0x2005b9244UL);
                kprintf("  bcryptdbg: f68f4=%x i68a8=%x i6860=%x flags=%x f21740=%x iat816=%llx\n",
                        *(volatile u32 *)0x200821754ULL,
                        *(volatile u32 *)0x200821778ULL,
                        *(volatile u32 *)0x20082175cULL,
                        *(volatile u32 *)0x200821750ULL,
                        *(volatile u32 *)0x200821740ULL,
                        *(volatile u64 *)0x20081b838ULL);
                kprintf("  bcryptcs: c1=%llx %llx %llx %llx c2=%llx %llx %llx %llx\n",
                        *(volatile u64 *)0x2008219b0ULL, *(volatile u64 *)0x2008219b8ULL,
                        *(volatile u64 *)0x2008219c0ULL, *(volatile u64 *)0x2008219c8ULL,
                        *(volatile u64 *)0x200821640ULL, *(volatile u64 *)0x200821648ULL,
                        *(volatile u64 *)0x200821650ULL, *(volatile u64 *)0x200821658ULL);
                kprintf("  heapdbg: seeded=%llx csrport=%llx csrflags=%llx pebheap=%llx csrflagb=%x\n",
                        *(volatile u64 *)0x70030850ULL,
                        *(volatile u64 *)0x20016cc50ULL,
                        *(volatile u32 *)0x20016cc58ULL,
                        *(volatile u64 *)0x7ffc0030ULL,
                        *(volatile u32 *)0x20016c52cULL);
                kprintf("  kb dbg: gAnsiCP=%x checkpoint=%x apiSetHashN=%llx\n",
                        *(volatile u32 *)0x2005b9240UL,
                        *(volatile u32 *)0x2005b7ce0UL,
                        *(volatile u64 *)0x2005b98e8UL);
                kprintf("  dbg f0960=%llx f0968=%llx kuser300=%llx\n",
                        *(volatile u64 *)0x2006f0960ULL, *(volatile u64 *)0x2006f0968ULL,
                        *(volatile u64 *)0x7ffe0300ULL);
                kprintf("  ucrt[ef440]=%x cookie=%llx lockcnt=%u cs_lockcnt=%x cs_spin=%x icsx_enc=%llx\n",
                        *(volatile u32 *)0x2006ef440ULL,
                        *(volatile u64 *)0x2006ef450ULL,
                        *(volatile u32 *)0x2006f01a8ULL,
                        *(volatile u32 *)0x2006f0188ULL,
                        *(volatile u32 *)0x2006f01a0ULL,
                        *(volatile u64 *)0x2006f01f0ULL);
                kprintf("  ucrt[ef460]=%x [ef464]=%x [f0178]=%x\n",
                        *(volatile u32 *)0x2006ef460ULL,
                        *(volatile u32 *)0x2006ef464ULL,
                        *(volatile u32 *)0x2006f0178ULL);
                kprintf("  ucrt onexit tables: f1270=%llx %llx %llx | f1258=%llx %llx %llx\n",
                        *(volatile u64 *)0x2006f1270ULL, *(volatile u64 *)0x2006f1278ULL, *(volatile u64 *)0x2006f1280ULL,
                        *(volatile u64 *)0x2006f1258ULL, *(volatile u64 *)0x2006f1260ULL, *(volatile u64 *)0x2006f1268ULL);
                {
                    u64 *iv = (u64 *)0x70030880ULL;
                    int j;
                    kprintf("  xi ret:");
                    for (j = 0; j < 16; j++) kprintf(" %llx", iv[j]);
                    kprintf("\n");
                }
            }
        }
        kprintf("NT10_USER_EXCEPTION vector=%u rip=0x%llx\n", (u64)vec, f->rip);
        qemu_exit(0x60u + (vec & 0x1Fu));
    }
    /* AMD64 SEH dispatch for kernel-mode exceptions (ReactOS unwind port). */
    {
        extern int nt10_kernel_exception_dispatch(void *frame, u64 vec, u64 err, u64 fault_addr);
        if (nt10_kernel_exception_dispatch(f, vec, f->err, (vec == 14) ? read_cr2() : 0))
            return;
    }
    /* Unexpected kernel exception: bugcheck-style report, then stop QEMU. */
    console_puts("\n!!! NT10 KERNEL BUGCHECK: unexpected exception !!!\n");
    kprintf("  vector=%u err=0x%llx rip=0x%llx cs=0x%llx rflags=0x%llx\n",
            (u64)vec, f->err, f->rip, f->cs, f->rflags);
    if (vec == 14) kprintf("  cr2=0x%llx\n", read_cr2());
    kprintf("  rax=0x%llx rbx=0x%llx rcx=0x%llx rdx=0x%llx\n",
            f->rax, f->rbx, f->rcx, f->rdx);
    qemu_exit(0xE0 + vec);
    for (;;) __asm__ __volatile__("cli; hlt");
}
