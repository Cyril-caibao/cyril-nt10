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

static int um_range_ok(u64 a, u64 n) {
    u64 p, e;
    if (a < 0x10000ULL || a >= 0x800000000000ULL) return 0;
    p = a & ~0xFFFULL;
    e = (a + (n ? n : 1) - 1) & ~0xFFFULL;
    if (e < p || e >= 0x800000000000ULL) return 0;
    for (; p <= e; p += 0x1000ULL) {
        if (!vmm_user_is_mapped(p)) return 0;
    }
    return 1;
}
void isr_dispatch(void *frame_ptr) {
    isr_frame_t *f = (isr_frame_t *)frame_ptr;
    u32 vec = (u32)f->vec;
    if (vec == 32) {
        g_ticks++;
        { extern void ps_update_kuser_time(u64 ticks); ps_update_kuser_time(g_ticks); }
        pic_eoi(0);       /* EOI must happen before a possible context switch */
        { extern void reactos_ke_tick(void); reactos_ke_tick(); }
        sched_tick();     /* preemptive round-robin scheduler */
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

    /* User-mode faults are reported as user exceptions, not kernel bugchecks. */
    if ((f->cs & 3) == 3) {
        console_puts("\n[user] USER-MODE EXCEPTION (ring3) \n");
        kprintf("  vector=%u err=0x%llx rip=0x%llx rsp=0x%llx cs=0x%llx rflags=0x%llx\n",
                (u64)vec, f->err, f->rip, f->rsp, f->cs, f->rflags);
        if (vec == 14) kprintf("  cr2=0x%llx\n", read_cr2());
        kprintf("  rax=0x%llx rbx=0x%llx rcx=0x%llx rdx=0x%llx\n",
                f->rax, f->rbx, f->rcx, f->rdx);
        kprintf("  rsi=0x%llx rdi=0x%llx rbp=0x%llx r8=0x%llx r9=0x%llx\n",
                f->rsi, f->rdi, f->rbp, f->r8, f->r9);
        kprintf("  r10=0x%llx r11=0x%llx r12=0x%llx r13=0x%llx r14=0x%llx r15=0x%llx\n",
                f->r10, f->r11, f->r12, f->r13, f->r14, f->r15);
        {
            u32 mi;
            kprintf("  ripmod: rip=0x%llx", f->rip);
            for (mi = 0; mi < pe_module_count(); mi++) {
                const char *mn = 0; u64 mb = 0, ms = 0, me = 0;
                if (!pe_module_get(mi, &mn, &mb, &ms, &me)) break;
                if (f->rip >= mb && f->rip < mb + ms) {
                    kprintf(" %s+0x%llx", mn, f->rip - mb); break;
                }
            }
            if (um_range_ok(f->rip, 16)) {
                u32 bi;
                kprintf(" bytes:");
                for (bi = 0; bi < 16; bi++) kprintf(" %02x", *(volatile u8 *)(f->rip + bi));
            }
            kprintf("\n");
        }
        if (f->rsi >= 0x10000ULL && f->rsi < (1ULL << 47) && vmm_user_is_mapped(f->rsi + 0x50ULL))
            kprintf("  mwdbg: rsi=0x%llx [rsi+0x50]=0x%llx\n", f->rsi, *(volatile u64 *)(f->rsi + 0x50ULL));
        kprintf("  edge-globals: nowfn=0x%llx qpcfreq=%llu f43acd0=0x%llx f43acc0=0x%llx rdi[0..3]=%llx %llx %llx %llx\n",
                *(volatile u64 *)(0x18042d9f0ULL), *(volatile u64 *)(0x18044e440ULL),
                *(volatile u64 *)(0x18043acd0ULL), *(volatile u64 *)(0x18043acc0ULL),
                *(volatile u64 *)(f->rdi), *(volatile u64 *)(f->rdi + 8),
                *(volatile u64 *)(f->rdi + 0x10), *(volatile u64 *)(f->rdi + 0x18));
        kprintf("  msedge-iat: slot=0x%llx dynapi6=0x%llx g1b=%x g2b=%x\n",
                *(volatile u64 *)(0x217402588ULL), *(volatile u64 *)(0x7ff500c0ULL),
                *(volatile u32 *)(0x218225d84ULL), *(volatile u32 *)(0x218225d9cULL));
        kprintf("  msedge-lazy: gfn=%llx guard=%x handle=%llx g1=%x g2=%x tlsidx=%u epoch=%x tls0=%llx tls4=%x\n",
                *(volatile u64 *)(0x218272f88ULL), *(volatile u32 *)(0x218272f90ULL),
                *(volatile u64 *)(0x218225d90ULL), *(volatile u32 *)(0x218225d88ULL),
                *(volatile u32 *)(0x218225d98ULL), *(volatile u32 *)(0x2181949e0ULL),
                *(volatile u32 *)(0x218018008ULL), *(volatile u64 *)(0x7e004000ULL),
                *(volatile u32 *)(0x7e004004ULL));
        kprintf("  msedge-sysinfo: %llx %llx %llx %llx %llx %llx %llx %llx\n",
                *(volatile u64 *)(0x217d25ca0ULL), *(volatile u64 *)(0x217d25ca8ULL),
                *(volatile u64 *)(0x217d25cb0ULL), *(volatile u64 *)(0x217d25cb8ULL),
                *(volatile u64 *)(0x217d25cc0ULL), *(volatile u64 *)(0x217d25cc8ULL),
                *(volatile u64 *)(0x217d25cd0ULL), *(volatile u64 *)(0x217d25cd8ULL));
        if (um_range_ok(f->rcx, 0x40)) {
            kprintf("  rcxmem: %llx %llx %llx %llx %llx %llx %llx %llx\n",
                    *(volatile u64 *)(f->rcx), *(volatile u64 *)(f->rcx + 8),
                    *(volatile u64 *)(f->rcx + 0x10), *(volatile u64 *)(f->rcx + 0x18),
                    *(volatile u64 *)(f->rcx + 0x20), *(volatile u64 *)(f->rcx + 0x28),
                    *(volatile u64 *)(f->rcx + 0x30), *(volatile u64 *)(f->rcx + 0x38));
        }
        if (um_range_ok(f->rdx, 0x30)) {
            kprintf("  rdxmem: %llx %llx %llx %llx %llx %llx\n",
                    *(volatile u64 *)(f->rdx), *(volatile u64 *)(f->rdx + 8),
                    *(volatile u64 *)(f->rdx + 0x10), *(volatile u64 *)(f->rdx + 0x18),
                    *(volatile u64 *)(f->rdx + 0x20), *(volatile u64 *)(f->rdx + 0x28));
        }
        if (um_range_ok(f->rdi, 0x20)) {
            u64 q0 = *(volatile u64 *)(f->rdi), q1 = *(volatile u64 *)(f->rdi + 8);
            u64 q2 = *(volatile u64 *)(f->rdi + 0x10), q3 = *(volatile u64 *)(f->rdi + 0x18);
            i64 flag = (i64)(signed char)(q3 >> 56);
            const u8 *datap; u64 slen; char sb[160]; u64 si;
            kprintf("  rdihdr: %llx %llx %llx %llx\n", q0, q1, q2, q3);
            if (flag >= 0) { datap = (const u8 *)f->rdi; slen = (u64)flag; }
            else { datap = (const u8 *)q0; slen = q1; }
            if (slen > 150) slen = 150;
            if (datap && um_range_ok((u64)datap, slen ? slen : 1)) {
                for (si = 0; si < slen; si++) {
                    u8 ch = datap[si];
                    sb[si] = (ch >= 32 && ch < 127) ? (char)ch : '?';
                }
                sb[si] = 0;
                kprintf("  rdistr(len=%llu): \"%s\"\n", slen, sb);
            }
        }
        if (um_range_ok(f->rsi, 0x20)) {
            kprintf("  rsihdr: %llx %llx %llx %llx\n",
                    *(volatile u64 *)(f->rsi), *(volatile u64 *)(f->rsi + 8),
                    *(volatile u64 *)(f->rsi + 0x10), *(volatile u64 *)(f->rsi + 0x18));
        }
        if (um_range_ok(f->rdi, 0x130)) {
            u64 p108 = *(volatile u64 *)(f->rdi + 0x108);
            kprintf("  rdiobj: +e0=%llx +108=%llx +128=%llx +100=%llx +110=%llx\n",
                    *(volatile u64 *)(f->rdi + 0xe0), p108, *(volatile u64 *)(f->rdi + 0x128),
                    *(volatile u64 *)(f->rdi + 0x100), *(volatile u64 *)(f->rdi + 0x110));
            {
                u64 wlen = *(volatile u64 *)(f->rdi + 8);
                u64 wptr = *(volatile u64 *)(f->rdi);
                if (wptr >= 0x10000ULL && wptr < 0x800000000000ULL && wlen > 0 && wlen < 64) {
                    char wb[160]; u64 wi;
                    for (wi = 0; wi < wlen && wi < 40; wi++) {
                        u16 c = *(volatile u16 *)(wptr + wi * 2);
                        wb[wi] = (c >= 32 && c < 127) ? (char)c : '?';
                    }
                    wb[wi] = 0;
                    kprintf("  rdi-wstr(len=%llu): \"%s\"\n", wlen, wb);
                }
            }
            if (um_range_ok(p108, 0x28)) {
                kprintf("  [rdx]=%llx [rdx+8]=%llx [rdx+16]=%llx [rdx+24]=%llx [rdx+32]=%llx\n",
                        *(volatile u64 *)(p108), *(volatile u64 *)(p108 + 8),
                        *(volatile u64 *)(p108 + 16), *(volatile u64 *)(p108 + 24),
                        *(volatile u64 *)(p108 + 32));
            }
        }
        if (um_range_ok(0x501d0000ULL, 0x80)) {
            kprintf("  heapmem@501d0000:");
            for (int hi = 0; hi < 16; hi++) kprintf(" %llx", *(volatile u64 *)(0x501d0000ULL + (u64)hi * 8));
            kprintf("\n");
        }
        if (um_range_ok(0x501d4c00ULL, 0x60)) {
            kprintf("  heapmem@501d4c00:");
            for (int hi = 0; hi < 12; hi++) kprintf(" %llx", *(volatile u64 *)(0x501d4c00ULL + (u64)hi * 8));
            kprintf("\n");
        }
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
                u64 a2;
                kprintf("  stack-ascii:");
                for (a2 = f->rsp; a2 + 8 <= f->rsp + 0x700ULL && a2 + 8 <= 0x70020000ULL; a2 += 8) {
                    u64 v = *(volatile u64 *)a2;
                    char b8[9]; int k2, ok2 = 1;
                    for (k2 = 0; k2 < 8; k2++) { char c2 = (char)((v >> (k2 * 8)) & 0xff); if (c2 < 32 || c2 > 126) { ok2 = 0; break; } b8[k2] = c2; }
                    if (ok2) { b8[8] = 0; kprintf(" [%llx]\"%s\"", a2 - f->rsp, b8); }
                }
                kprintf("\n");
            }
            {
                u64 a; int cnt = 0; u32 mi2;
                kprintf("  stackmods:");
                for (a = f->rsp; a + 8 <= f->rsp + 0x1400ULL && a + 8 <= 0x70020000ULL; a += 8) {
                    u64 v = *(volatile u64 *)a;
                    if (v < 0x200000000ULL || v >= 0x220000000ULL) continue;
                    for (mi2 = 0; mi2 < pe_module_count(); mi2++) {
                        const char *mn = 0; u64 mb = 0, ms = 0, me = 0;
                        if (!pe_module_get(mi2, &mn, &mb, &ms, &me)) break;
                        if (v >= mb && v < mb + ms) {
                            kprintf(" +%llx:%s+0x%llx", a - f->rsp, mn, v - mb);
                            cnt++; break;
                        }
                    }
                    if (cnt >= 70) break;
                }
                kprintf("\n");
            }
            if (um_range_ok(f->rdi, 0x5d0)) {
                kprintf("  this568: %llx %llx %llx %llx %llx %llx %llx %llx %llx %llx %llx %llx eng=%x\n",
                        *(volatile u64 *)(f->rdi + 0x568), *(volatile u64 *)(f->rdi + 0x570),
                        *(volatile u64 *)(f->rdi + 0x578), *(volatile u64 *)(f->rdi + 0x580),
                        *(volatile u64 *)(f->rdi + 0x588), *(volatile u64 *)(f->rdi + 0x590),
                        *(volatile u64 *)(f->rdi + 0x598), *(volatile u64 *)(f->rdi + 0x5a0),
                        *(volatile u64 *)(f->rdi + 0x5a8), *(volatile u64 *)(f->rdi + 0x5b0),
                        *(volatile u64 *)(f->rdi + 0x5b8), *(volatile u64 *)(f->rdi + 0x5c0),
                        *(volatile u32 *)(f->rdi + 0x5c8));
                kprintf("  this4d0: %llx %llx %llx %llx\n",
                        *(volatile u64 *)(f->rdi + 0x4d0), *(volatile u64 *)(f->rdi + 0x4d8),
                        *(volatile u64 *)(f->rdi + 0x4e0), *(volatile u64 *)(f->rdi + 0x4e8));
            }
            if (um_range_ok(0x70030800ULL, 0x58)) {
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
