/* nt10.h — NT10 kernel shared types and boot interface */
#ifndef NT10_H
#define NT10_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef signed long long i64;

#define NT10_BOOT_MAGIC   0x4E54313050453130ULL /* "NT10PE10" */
#define NT10_RETURN_MAGIC 0x4E543130ULL         /* "NT10" */

/* Boot information passed from our UEFI loader (already after ExitBootServices). */
typedef struct _NT10_BOOT_INFO {
    u64 magic;
    u64 load_base;
    u64 image_base_pe;
    u64 reloc_delta;
    u64 image_size;
    u64 memmap;            /* EFI_MEMORY_DESCRIPTOR array physical pointer */
    u64 memmap_size;
    u64 memmap_desc_size;
    u64 memmap_version;
    /* Optional original-Windows compatibility probe payloads (0 if absent) */
    u64 compat_python_exe;
    u64 compat_python_exe_size;
    u64 compat_python_dll;
    u64 compat_python_dll_size;
    u64 compat_java_exe;
    u64 compat_java_exe_size;
    u64 compat_jvm_dll;
    u64 compat_jvm_dll_size;
    u64 compat_pack;
    u64 compat_pack_size;
    u64 compat_nls_locale;
    u64 compat_nls_locale_size;
    u64 compat_pyzip;
    u64 compat_pyzip_size;
    u64 compat_pypth;
    u64 compat_pypth_size;
    u64 compat_flags;
    /* Round 12: configurable command line + on-demand DLL/PYD rootfs archive */
    u64 compat_tool_exe;
    u64 compat_tool_exe_size;
    u64 compat_cmdline;
    u64 compat_cmdline_size;
    u64 compat_rootfs;
    u64 compat_rootfs_size;
    /* Round-5: seeded RAMFS directory tree payload (NT10TR01 TLV archive) */
    u64 compat_tree;
    u64 compat_tree_size;
} NT10_BOOT_INFO;

/* arch.c / arch.S */
void arch_init_gdt_tss(void);
void arch_init_idt(void);
void arch_init_pic_pit(void);
void arch_init_syscall(void);
void arch_enable_interrupts(void);
void arch_set_tss_rsp0(u64 rsp0);
void arch_switch_context(u64 *old_rsp, u64 new_rsp);
extern volatile u64 g_ticks;
extern u64 g_timer_hz;
extern u64 g_last_fault_vec;
extern u64 g_last_fault_err;
extern u64 g_last_fault_rip;
extern u64 g_last_fault_cr2;
extern u64 g_fault_count;
extern u64 g_bp_count;
extern volatile u64 g_test_recover_rip;
extern volatile int g_expect_fault;
extern volatile int g_expect_bp;
void isr_dispatch(void *frame);
void arch_load_idt_raw(const void *idtr);
void arch_load_gdt_raw(const void *gdtr);
void nt10_probe_div0(void);
void nt10_probe_div0_recover(void);
void nt10_probe_ud2(void);
void nt10_probe_ud2_recover(void);
void nt10_probe_gp(void);
void nt10_probe_gp_recover(void);
void nt10_probe_pf(void);
void nt10_probe_pf_recover(void);
void nt10_probe_int3(void);

/* lib.c / console */
void *memset(void *dst, int c, u64 n);
void *memcpy(void *dst, const void *src, u64 n);
void *memmove(void *dst, const void *src, u64 n);
u64 strlen(const char *s);
int strcmp(const char *a, const char *b);
void console_init(void);
void console_putc(char c);
void console_puts(const char *s);
int kvsnprintf(char *buf, u64 cap, const char *fmt, __builtin_va_list ap);
int ksnprintf(char *buf, u64 cap, const char *fmt, ...);
void kprintf(const char *fmt, ...);
u64 mmio_read64(u64 addr);

/* mm.c */
void pmm_init(NT10_BOOT_INFO *bi);
u64 pmm_alloc_page(void);
u64 pmm_alloc_pages(u64 n);
void pmm_free_page(u64 pa);
void pmm_free_pages(u64 pa, u64 n);
u64 pmm_total_pages(void);
u64 pmm_free_page_count(void);
void vmm_init(NT10_BOOT_INFO *bi);
u64 vmm_get_cr3(void);
u64 vmm_direct_base(void);
void heap_init(void);
void *kmalloc(u64 size);
void kfree(void *ptr);
u64 heap_used_blocks(void);
u64 heap_free_bytes(void);
int vmm_map_user_page(u64 va, u64 pa, u64 flags);
int vmm_user_is_mapped(u64 va);
u64 vmm_user_get_pte(u64 va);
int vmm_user_set_flags(u64 va, u64 flags);
int vmm_user_unmap_page(u64 va);
u64 vmm_user_alloc_pages(u64 hint, u64 pages, u64 flags);
u64 vmm_user_reserve(u64 hint, u64 size);
u64 vmm_user_commit(u64 base, u64 size, u64 flags);
void vmm_user_release(u64 base, u64 size);
int vmm_user_range_reserved(u64 base, u64 size);

/* ps.c */
void ps_init_user_environment(u64 image_base, u64 stack_base, u64 stack_limit);
void ps_set_nls_blob(u64 blob, u64 size);
void ps_set_cmdline_blob(u64 blob, u64 size);
extern u64 g_nls_locale_va;
extern u64 g_nls_locale_size;
u64 ps_get_teb(void);
u64 ps_get_peb(void);
u64 ps_get_kuser_shared_data(void);

/* pe.c */
int pe_load_image(const u8 *raw, u64 raw_size, u64 base_hint, void *out_result);
void pe_map_probe(const char *tag, u64 raw_addr, u64 raw_size, u64 base_hint);
int pe_register_module(const char *name, u64 base);
u64 pe_find_module(const char *name);
int pe_lookup_export(u64 base, const char *name, u64 *out_va);
int pe_lookup_export_ordinal(u64 base, u32 ordinal, u64 *out_va);
void pe_bind_imports(const char *tag);
void pe_bind_all_imports(void);
int pe_load_package(const u8 *pak, u64 size);
int nt10_rootfs_lookup(const char *name, const u8 **data, u64 *size);
u32 nt10_rootfs_entry_count(void);
int nt10_rootfs_get_entry(u32 idx, const char **name, u64 *size);
void nt10_set_rootfs_blob(u64 addr, u64 size);
int pe_load_dynamic_module(const char *name, u64 *out_base);
u64 pe_entry_point(u64 base);
u32 pe_module_count(void);
int pe_module_get(u32 index, const char **name, u64 *base, u64 *image_size, u64 *entry);

/* nt10_dll.c — preloaded module runtime loader hooks for CPython .pyd */
void nt10_dll_init_hooks(void);
int nt10_dll_patch_iat_function(const char *dllname, const char *fname, u64 newva);
u64 nt10_dll_load_name(const char *path);
u64 nt10_dll_get_handle(const char *path);
u64 nt10_dll_lookup(u64 base, const char *name, int by_ordinal, u32 ordinal);
int nt10_dll_name_for_base(u64 base, char *out, u64 cap);


/* security.c — CFG / LoadConfig metadata and GFIDS validator */
extern u64 g_nt10_image_base;
extern u64 g_nt10_gfids_table;
extern u64 g_nt10_gfids_count;
int nt10_cfg_is_valid_target(u64 target);
u64 nt10_cfg_callee(u64 arg);
u64 nt10_cfg_dispatch_call_test(void *fn, u64 arg);

/* sched.c — kernel threads and preemptive scheduler */
void sched_init(void);
void sched_tick(void);
void sched_yield(void);
void thread_exit(u64 exit_code) __attribute__((noreturn));
void thread_sleep(u64 ticks);
int sched_block_current_locked(void *obj, u64 timeout_ticks);
void sched_wake_waiters_locked(void *obj, int wake_all);
int thread_create(const char *name, u64 (*entry)(void *), void *arg, int priority);
int thread_join(int tid, u64 *exit_code);
int sched_current_tid(void);
int sched_user_thread_count(void);
u64 sched_context_switches(void);
u64 sched_preemptions(void);

/* Per-thread ring3 user context (shared by arch.S syscall entry/exit). */
typedef struct nt10_uctx {
    u64 user_rsp;          /* 0x00 */
    u64 user_rip;          /* 0x08 */
    u64 user_rflags;       /* 0x10 */
    u64 saved_regs[8];     /* 0x18: rbx rbp rdi rsi r12 r13 r14 r15 */
    u64 kstack_top;        /* 0x58 */
    u64 teb_va;            /* 0x60 */
    u64 arg7;              /* 0x68 */
    u32 in_syscall;        /* 0x70 */
    u32 is_user;           /* 0x74 */
} nt10_uctx_t;

extern nt10_uctx_t *g_syscall_ctx_cur;
extern u64 g_syscall_arg7;
int sched_create_user_thread(const char *name, u64 start_routine, u64 start_context,
                             u64 user_stack_top, u64 teb_va, u32 user_tid,
                             u64 thread_handle, u32 *out_tid, int start_suspended);
int sched_suspend_thread_by_tid(u32 tid, u32 *prev_count);
int sched_resume_thread_by_tid(u32 tid, u32 *prev_count);
void sched_bind_main_user(u64 teb_va, u32 user_tid);
int sched_terminate_thread_by_tid(u32 tid, u64 exit_status);
void sched_exit_current_thread(u64 exit_status) __attribute__((noreturn));
u32 sched_user_tid_of_tid(u32 tid);
int sched_tid_from_user_tid(u32 user_tid, u32 *out_tid);
u32 sched_user_tid_from_handle(u64 handle);
u64 sched_thread_teb(u32 tid);
u64 sched_thread_kstack_top(u32 tid);
int sched_thread_alive(u32 tid);
int sched_alert_user_tid(u32 user_tid);
u64 sched_wait_alert_current(int timed, u64 timeout_ticks);
int sched_set_thread_exit_event(u32 tid, void *event_obj);
void nt10_thread_exit_notify(u32 tid, u64 exit_code);
u64 ps_init_new_thread_teb(u64 teb, u64 stack_base, u64 stack_limit, u32 user_tid);
void nt10_fpu_save(void *area);
void nt10_fpu_restore(void *area);
void nt10_enter_ring3(u64 entry, u64 user_rsp, u64 teb_va);
void nt10_start_user_thread(u64 rip, u64 rsp, u64 teb_va, u64 arg1, u64 arg2);

/* syscall.c */
u64 KiSystemService(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6);
int ring3_selftest(void);
void python_attempt(void);
void nt10_set_py_files(u64 zip, u64 zipsz, u64 pth, u64 pthsz, u64 tree, u64 treesz);

/* nt10krnl.c */
void qemu_exit(u32 code);

#endif
