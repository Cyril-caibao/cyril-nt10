/* syscall.c — NT10 native NT syscall dispatcher and ring3 bring-up probes.
 * Syscall numbers follow stock Windows 10 22H2 build 19045 x64 ntoskrnl.
 * The entry path is the real SYSCALL/SYSRET MSR ABI (nt10_syscall_entry). */
#include "nt10.h"
#include "reactos_registry.h"
#include "reactos_vfat.h"
#include "reactos_desktop.h"
#include "reactos_ws2.h"
#include "reactos_com.h"
#include "kernel_net_events.h"
#include "reactos_unwind.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

extern u8 g_umtest_bin_start[];
extern u8 g_umtest_bin_end[];
extern void nt10_enter_ring3(u64 entry, u64 user_rsp, u64 teb_va);

/* ReactOS-ported I/O manager + RAMFS (reactos_iomgr.c / reactos_io_file.c / reactos_ramfs.c) */
extern void nt10_io_init(void);
extern int afd_native_init(void);
extern void nt10_ramfs_set_payload(u64 zip, u64 zipsz, u64 pth, u64 pthsz);
extern void nt10_ramfs_set_tree(const u8 *tree, u64 treesz);
extern int nt10_ramfs_read_file(const char *path, u8 **out, u64 *out_size);
extern int nt10_ramfs_write_file(const char *path, const u8 *data, u64 size);
extern int nt10_io_sys_create(const char *low_path, u64 access, u64 share, u64 disp, u64 opts, u64 attrs, u64 *out_handle, u64 *out_info);
extern int nt10_io_sys_create_ea(const char *low_path, u64 access, u64 share, u64 disp, u64 opts, u64 attrs, const void *ea, u32 ealen, u64 *out_handle, u64 *out_info);
extern int nt10_io_sys_open(const char *low_path, u64 access, u64 share, u64 opts, u64 *out_handle, u64 *out_info);
extern void *nt10_io_file_from_handle(u64 handle);
extern int nt10_io_read(void *fo, i64 *offset_ptr, void *buf, u32 len, u32 *done);
extern int nt10_io_write(void *fo, i64 *offset_ptr, void *buf, u32 len, u32 *done);
extern int nt10_io_query_info(void *fo, u32 cls, void *buf, u32 len, u32 *done);
extern int nt10_io_set_info(void *fo, u32 cls, void *buf, u32 len);
extern int nt10_io_query_volume(void *fo, u32 cls, void *buf, u32 len, u32 *done);
extern int nt10_io_device_ioctl(void *fo, u32 code, void *inbuf, u32 inlen, void *outbuf, u32 outlen, u32 *done);
extern int nt10_io_query_directory(void *fo, u32 cls, void *buf, u32 len, void *name, u32 namelen, u32 *done, u8 restart);
extern int nt10_io_query_directory_ex(void *fo, u32 cls, void *buf, u32 len, void *name, u32 namelen, u32 *done, u8 restart, u8 single);
extern int nt10_io_query_full_attributes(const char *low_path, void *info, u32 len);
extern int nt10_io_query_attributes(const char *low_path, void *info, u32 len);
extern int nt10_io_close_handle(u64 handle);
extern u64 nt10_io_file_handle_dup(u64 handle);
extern u64 nt10_io_handle_valid(u64 handle);
extern u32 nt10_io_handle_query_name(u64 handle, char *out, u32 cap);
extern u32 nt10_kobj_iocp_bind_file(u64 file_handle, u64 iocp_handle, u64 key);
extern u32 nt10_kobj_iocp_unbind_file(u64 file_handle);
extern u32 nt10_kobj_iocp_post_file(u64 file_handle, u64 apc_ctx, u32 status, u64 info);
static void fs_iosb(u64 iosb, u64 status, u64 info);
#define NT10_IO_HANDLE_BASE 0x50000ULL
#define NT10_IO_HANDLE_LIMIT (NT10_IO_HANDLE_BASE + 64ULL * 4ULL)
static int io_handle_is_new(u64 h)
{
    return h >= NT10_IO_HANDLE_BASE && h < NT10_IO_HANDLE_LIMIT && ((h - NT10_IO_HANDLE_BASE) % 4ULL) == 0;
}

static volatile u64 g_r3_display_count;
static volatile u64 g_r3_entry_ticks;
static volatile u64 g_r3_mem_alloc_count;
static volatile u64 g_r3_mem_protect_count;
static volatile u64 g_r3_mem_query_count;
static volatile u64 g_r3_mem_free_count;
static volatile int g_python_mode;
u64 g_nt10_rng_stub_va; /* shared with pe.c: ring3 BCryptGenRandom shim */

#define NT_STATUS_SUCCESS                0ULL
#define NT_STATUS_ACCESS_VIOLATION       0xC0000005ULL
#define NT_STATUS_INVALID_HANDLE         0xC0000008ULL
#define NT_STATUS_INVALID_PARAMETER      0xC000000DULL
#define NT_STATUS_NO_MEMORY              0xC0000017ULL
#define NT_STATUS_CONFLICTING_ADDRESSES  0xC0000018ULL
#define NT_STATUS_INFO_LENGTH_MISMATCH   0xC0000004ULL
#define NT_STATUS_BUFFER_TOO_SMALL       0xC0000023ULL
#define NT_STATUS_NOT_MAPPED             0xC000007AULL
#define NT_STATUS_INVALID_INFO_CLASS     0xC0000003ULL
#define NT_STATUS_NOT_IMPLEMENTED        0xC0000002ULL
#define NT_STATUS_INVALID_CID            0xC000000BULL
#define NT_STATUS_ALERTED                0x00000101ULL
#define NT_STATUS_TIMEOUT                0x00000102ULL
#define NT_STATUS_OBJECT_NAME_NOT_FOUND  0xC0000034ULL
#define NT_STATUS_NO_SUCH_FILE           0xC000000FULL
#define NT_STATUS_NO_MORE_FILES          0x80000006ULL
#define NT_STATUS_INVALID_IMAGE_HASH     0xC0000428ULL
#define NT_STATUS_ATOM_NOT_FOUND_UNUSED  0xC0000222ULL
#define NT_STATUS_BUFFER_OVERFLOW        0x80000005ULL
#define NT_STATUS_NO_MORE_ENTRIES        0x8000001AULL
#define NT_STATUS_OBJECT_NAME_COLLISION  0xC0000035ULL
#define NT_STATUS_OBJECT_PATH_NOT_FOUND  0xC000003AULL
#define NT_STATUS_INSUFFICIENT_RESOURCES 0xC000009AULL
#define NT_STATUS_DIRECTORY_NOT_EMPTY    0xC0000101ULL
#define NT_STATUS_ACCESS_DENIED          0xC0000022ULL
#define NT_STATUS_FILE_IS_A_DIRECTORY    0xC00000BAULL
#define NT_STATUS_NOT_A_DIRECTORY        0xC0000103ULL
#define NT_STATUS_DISK_FULL              0xC000007FULL

#define PAGE_NOACCESS           0x01ULL
#define PAGE_READONLY           0x02ULL
#define PAGE_READWRITE          0x04ULL
#define PAGE_EXECUTE            0x10ULL
#define PAGE_EXECUTE_READ       0x20ULL
#define PAGE_EXECUTE_READWRITE  0x40ULL
#define MEM_COMMIT              0x1000ULL
#define MEM_RESERVE             0x2000ULL
#define MEM_DECOMMIT            0x4000ULL
#define MEM_RELEASE             0x8000ULL
#define NX_BIT                  (1ULL << 63)

typedef struct {
    u16 Length;
    u16 MaximumLength;
    u32 Pad;
    u64 Buffer;
} ustr_t;

typedef struct {
    u64 BaseAddress;
    u64 AllocationBase;
    u32 AllocationProtect;
    u32 __pad1;
    u64 RegionSize;
    u32 State;
    u32 Protect;
    u32 Type;
    u32 __pad2;
} mbi_t;

static int user_ptr_ok(u64 addr, u64 len) {
    u64 va, last;
    if (addr < 0x10000ULL || addr >= (1ULL << 39)) return 0;
    if (len == 0) return 1;
    if (addr + len < addr) return 0;
    va = addr & ~0xFFFULL;
    last = (addr + len - 1) & ~0xFFFULL;
    while (va <= last) {
        if (!vmm_user_is_mapped(va)) return 0;
        if (va + 0x1000ULL < va) return 0;
        va += 0x1000ULL;
    }
    return 1;
}

static int sys_read_user_cstr(u64 ptr, char *out, u64 cap) {
    if (!ptr || !cap) return 0;
    for (u64 i = 0; i + 1 < cap; i++) {
        if (!user_ptr_ok(ptr + i, 1)) { out[i] = 0; return 0; }
        char c = *(volatile char *)(ptr + i);
        out[i] = c;
        if (!c) return 1;
    }
    out[cap - 1] = 0;
    return 0;
}

static int sys_read_user_wstr_ascii(u64 ptr, char *out, u64 cap) {
    if (!ptr || !cap) return 0;
    for (u64 i = 0; i + 1 < cap; i++) {
        u64 at = ptr + i * 2;
        if (at < ptr || !user_ptr_ok(at, 2)) { out[i] = 0; return 0; }
        u16 c = *(volatile u16 *)at;
        if (!c) { out[i] = 0; return 1; }
        out[i] = (c < 0x80) ? (char)c : '?';
    }
    out[cap - 1] = 0;
    return 0;
}

static u64 sys_dll_load_w(u64 path, u64 hfile, u64 flags) {
    char nm[512];
    (void)hfile; (void)flags;
    if (!sys_read_user_wstr_ascii(path, nm, sizeof(nm))) return 0;
    return nt10_dll_load_name(nm);
}
static u64 sys_dll_load_a(u64 path, u64 hfile, u64 flags) {
    char nm[512];
    (void)hfile; (void)flags;
    if (!sys_read_user_cstr(path, nm, sizeof(nm))) return 0;
    return nt10_dll_load_name(nm);
}
static u64 sys_dll_get_proc(u64 hmod, u64 name) {
    if (name && name < 0x10000ULL) return nt10_dll_lookup(hmod, 0, 1, (u32)name);
    char nm[256];
    if (!sys_read_user_cstr(name, nm, sizeof(nm))) return 0;
    return nt10_dll_lookup(hmod, nm, 0, 0);
}
static u64 sys_dll_get_handle_w(u64 path) {
    char nm[512];
    if (!path) return nt10_dll_get_handle(0);
    if (!sys_read_user_wstr_ascii(path, nm, sizeof(nm))) return 0;
    return nt10_dll_get_handle(nm);
}
static u64 sys_dll_get_handle_a(u64 path) {
    char nm[512];
    if (!path) return nt10_dll_get_handle(0);
    if (!sys_read_user_cstr(path, nm, sizeof(nm))) return 0;
    return nt10_dll_get_handle(nm);
}
static u64 sys_dll_get_file_name_w(u64 hmod, u64 buf, u64 size) {
    char name[96], full[160];
    u64 base = hmod ? hmod : pe_find_module("python.exe");
    if (!size || !buf) return 0;
    if (!nt10_dll_name_for_base(base, name, sizeof(name))) return 0;
    const char *pfx = "C:\\Python312\\";
    u64 k = 0;
    while (pfx[k] && k + 1 < sizeof(full)) { full[k] = pfx[k]; k++; }
    u64 j = 0;
    while (name[j] && k + 1 < sizeof(full)) { full[k++] = name[j++]; }
    full[k] = 0;
    if (k + 1 > size) return 0;
    if (!user_ptr_ok(buf, (k + 1) * 2)) return 0;
    for (u64 i = 0; i <= k; i++) *(volatile u16 *)(buf + i * 2) = (u16)(u8)full[i];
    return k;
}

static u64 sys_dll_get_handle_ex_w(u64 flags, u64 name_or_addr, u64 phmod) {
    u64 h = 0;
    u64 fl = flags & 0xFFFFFFFFULL;
    if (!phmod || !user_ptr_ok(phmod, 8)) return 0;
    if (fl & 0x4ULL) { /* GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS */
        u32 n = pe_module_count();
        for (u32 i = 0; i < n; i++) {
            u64 mb = 0, msz = 0;
            if (pe_module_get(i, 0, &mb, &msz, 0) && name_or_addr >= mb &&
                name_or_addr < mb + msz) { h = mb; break; }
        }
        if (!h) return 0;
    } else {
        char nm[512];
        if (!name_or_addr) h = nt10_dll_get_handle(0);
        else if (!sys_read_user_wstr_ascii(name_or_addr, nm, sizeof(nm))) return 0;
        else h = nt10_dll_get_handle(nm);
        if (!h) return 0;
    }
    *(volatile u64 *)phmod = h;
    return 1;
}

extern u64 g_syscall_user_rsp;
static u64 sys_duplicate_object(u64 sp, u64 sh, u64 tp, u64 out, u64 access, u64 attrs) {
    (void)sp; (void)tp; (void)access; (void)attrs;
    /* Win64 ABI: NtDuplicateObject has 7 args; Options is the first stack arg. */
    u64 ursp = g_syscall_user_rsp;
    u64 opts = (ursp && user_ptr_ok(ursp, 0x40)) ? (u32)*(volatile u64 *)(ursp + 0x38) : 0;
    if (out && !user_ptr_ok(out, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if (out) *(volatile u64 *)out = 0;
    u64 nh = 0;
    u64 kind = nt10_kobj_handle_kind(sh);
    if (kind) {
        if ((opts & 1ULL) && (nt10_kobj_get_handle_flags(sh) & 2u))
            return 0xC0000235ULL; /* source protected from close: leave it untouched */
        u32 hflags = 0;
        if (opts & 4ULL) { /* DUPLICATE_SAME_ATTRIBUTES */
            hflags = nt10_kobj_get_handle_flags(sh) & 1u; /* inherit only; protect not inherited */
        } else if (attrs & 2ULL) { /* OBJ_INHERIT */
            hflags = 1u;
        }
        nh = nt10_kobj_duplicate_ex(sh, hflags);
        if (!nh) return NT_STATUS_INVALID_HANDLE;
    } else if (io_handle_is_new(sh)) {
        nh = nt10_io_file_handle_dup(sh);
        if (!nh) return NT_STATUS_INSUFFICIENT_RESOURCES;
    } else {
        nh = sh; /* best-effort for console/pseudo handles */
    }
    if (out) *(volatile u64 *)out = nh;
    if (opts & 1ULL) { /* DUPLICATE_CLOSE_SOURCE */
        if (kind) {
            int cr = nt10_kobj_close_checked(sh);
            if (cr == 2) return 0xC0000235ULL; /* STATUS_HANDLE_NOT_CLOSABLE */
        } else if (io_handle_is_new(sh)) nt10_io_close_handle(sh);
    }
    return NT_STATUS_SUCCESS;
}

static u64 sys_set_information_object(u64 handle, u64 cls64, u64 info, u32 len) {
    u32 cls = (u32)cls64;
    if (cls == 4) { /* ObjectHandleFlagInformation */
        if (!info || len < 2) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!user_ptr_ok(info, 2)) return NT_STATUS_ACCESS_VIOLATION;
        u8 inherit = *(volatile u8 *)info;
        u8 protect = *(volatile u8 *)(info + 1);
        if (nt10_kobj_handle_kind(handle)) {
            u32 st = nt10_kobj_set_handle_flags(handle, (inherit ? 1u : 0u) | (protect ? 2u : 0u));
            if (st) return st;
            kprintf("[kobj] SetInformationObject handle=0x%llx inherit=%u protect=%u\n",
                    handle, (u32)inherit, (u32)protect);
        }
        return NT_STATUS_SUCCESS;
    }
    return NT_STATUS_SUCCESS;
}

static u64 protect_to_pte(u64 protect) {
    switch (protect & 0xFFULL) {
    case PAGE_NOACCESS:          return 0ULL;
    case PAGE_READONLY:          return 0x5ULL | NX_BIT;
    case PAGE_READWRITE:         return 0x7ULL | NX_BIT;
    case PAGE_EXECUTE:           return 0x5ULL;
    case PAGE_EXECUTE_READ:      return 0x5ULL;
    case PAGE_EXECUTE_READWRITE: return 0x7ULL;
    default:                     return 0x7ULL | NX_BIT;
    }
}

static u64 pte_to_protect(u64 pte) {
    int rw = (pte & 0x2ULL) != 0;
    int nx = (pte & NX_BIT) != 0;
    if (!rw) return nx ? PAGE_READONLY : PAGE_EXECUTE_READ;
    return nx ? PAGE_READWRITE : PAGE_EXECUTE_READWRITE;
}

static u64 sys_display_string(u64 ustr_addr) {
    ustr_t us;
    u64 buf;
    u32 len, chars, i;
    char out[513];
    if (!user_ptr_ok(ustr_addr, sizeof(ustr_t))) return NT_STATUS_ACCESS_VIOLATION;
    memcpy(&us, (void *)ustr_addr, sizeof(us));
    len = us.Length;
    buf = us.Buffer;
    if (len > 1024) len = 1024;
    if (!user_ptr_ok(buf, len)) return NT_STATUS_ACCESS_VIOLATION;
    chars = len / 2;
    for (i = 0; i < chars; i++) {
        u16 ch = ((volatile u16 *)buf)[i];
        out[i] = (ch < 0x80) ? (char)ch : '?';
    }
    out[chars] = 0;
    console_puts("[r3] ");
    console_puts(out);
    if (chars == 0 || out[chars - 1] != '\n') console_putc('\n');
    g_r3_display_count++;
    kprintf("[syscall] NtDisplayString (#0xDC) handled: ustr=0x%llx len=%llu\n",
            ustr_addr, (u64)len);
    return NT_STATUS_SUCCESS;
}

/* Track VirtualAlloc-style regions (MEM_RESERVE and MEM_RESERVE|MEM_COMMIT)
 * so MEM_RELEASE with RegionSize=0 frees exactly the original allocation.
 * Without this, adjacent allocations get merged: RtlFreeHeap(buf,0) walked
 * every contiguous mapped page and unmapped the neighboring Python arena. */
#define VM_REC_MAX 1024
typedef struct { u64 base, size; } vm_rec_t;
static vm_rec_t g_vm_recs[VM_REC_MAX];
static void vm_rec_add(u64 base, u64 size) {
    int i, slot = -1;
    for (i = 0; i < VM_REC_MAX; i++) {
        if (g_vm_recs[i].size && g_vm_recs[i].base == base) { g_vm_recs[i].size = size; return; }
        if (!g_vm_recs[i].size && slot < 0) slot = i;
    }
    if (slot >= 0) { g_vm_recs[slot].base = base; g_vm_recs[slot].size = size; }
}
static int vm_rec_take(u64 base, u64 *size) {
    int i;
    for (i = 0; i < VM_REC_MAX; i++) {
        if (g_vm_recs[i].size && g_vm_recs[i].base == base) {
            if (size) *size = g_vm_recs[i].size;
            g_vm_recs[i].size = 0;
            return 1;
        }
    }
    return 0;
}
static int vm_rec_get(u64 base, u64 *size) {
    int i;
    for (i = 0; i < VM_REC_MAX; i++) {
        if (g_vm_recs[i].size && g_vm_recs[i].base == base) {
            if (size) *size = g_vm_recs[i].size;
            return 1;
        }
    }
    return 0;
}

/* High-VA fallback reservation pool for NtAllocateVirtualMemory.
 * Shared mm.c owns the low 0x50000000..0x5F000000 (240 MiB) arena with a
 * 128-slot reservation table.  Chromium/Edge reserves much larger address
 * ranges (hundreds of MiB to GiB) and many regions; keep those in this
 * syscall-layer table (64 GiB..504 GiB, inside PML4[0]/512 GiB) instead of
 * modifying the shared read-only mm.c.  Commit/release still use vmm_*. */
#define VM_FB_MAX 256
typedef struct { u64 base, size; } vm_fb_t;
static vm_fb_t g_vm_fb[VM_FB_MAX];
static u64 g_vm_fb_cursor = 0x1000000000ULL; /* 64 GiB */
#define VM_FB_LOW  0x1000000000ULL
#define VM_FB_HIGH 0x7E00000000ULL

static int vm_fb_overlap(u64 a, u64 asz, u64 b, u64 bsz)
{
    return (a < b + bsz) && (b < a + asz);
}
static int vm_fb_conflict(u64 base, u64 size)
{
    int i;
    for (i = 0; i < VM_FB_MAX; i++)
        if (g_vm_fb[i].size && vm_fb_overlap(base, size, g_vm_fb[i].base, g_vm_fb[i].size))
            return 1;
    return 0;
}
static u64 vm_fb_reserve(u64 size)
{
    int tries, i;
    if (!size) return 0;
    size = (size + 0xFFFULL) & ~0xFFFULL;
    for (tries = 0; tries < VM_FB_MAX + 4; tries++) {
        u64 base = g_vm_fb_cursor & ~0xFFFFULL;
        int clash = 0;
        if (base < VM_FB_LOW || base + size < base || base + size > VM_FB_HIGH)
            base = VM_FB_LOW;
        for (i = 0; i < VM_FB_MAX; i++) {
            if (!g_vm_fb[i].size) continue;
            if (vm_fb_overlap(base, size, g_vm_fb[i].base, g_vm_fb[i].size)) {
                base = (g_vm_fb[i].base + g_vm_fb[i].size + 0xFFFFULL) & ~0xFFFFULL;
                clash = 1;
                break;
            }
        }
        if (clash) { g_vm_fb_cursor = base; continue; }
        for (i = 0; i < VM_FB_MAX; i++) {
            if (!g_vm_fb[i].size) {
                g_vm_fb[i].base = base;
                g_vm_fb[i].size = size;
                g_vm_fb_cursor = base + size;
                return base;
            }
        }
        return 0;
    }
    return 0;
}
static void vm_fb_release(u64 base, u64 size)
{
    int i;
    u64 end = base + size;
    if (!size || end < base) return;
    for (i = 0; i < VM_FB_MAX; i++) {
        u64 rb, re;
        if (!g_vm_fb[i].size) continue;
        rb = g_vm_fb[i].base; re = rb + g_vm_fb[i].size;
        if (!vm_fb_overlap(base, size, rb, re)) continue;
        if (base <= rb && re <= end) { g_vm_fb[i].size = 0; }
        else if (base <= rb && end < re) { g_vm_fb[i].base = end; g_vm_fb[i].size = re - end; }
        else if (rb < base && end >= re) { g_vm_fb[i].size = base - rb; }
        else {
            int j, slot = -1;
            for (j = 0; j < VM_FB_MAX; j++) if (!g_vm_fb[j].size) { slot = j; break; }
            g_vm_fb[i].size = base - rb;
            if (slot >= 0) { g_vm_fb[slot].base = end; g_vm_fb[slot].size = re - end; }
        }
    }
}

/* NtAllocateVirtualMemory(ProcessHandle, BaseAddress*, ZeroBits, RegionSize*,
 *                         AllocationType, Protect) — syscall 0x18. */
static u64 sys_allocate_virtual_memory(u64 process, u64 base_ptr, u64 zero_bits,
                                       u64 size_ptr, u64 alloc_type, u64 protect) {
    u64 base, size, aligned_size, flags, va;
    (void)zero_bits;
    alloc_type &= 0xFFFFFFFFULL;
    protect &= 0xFFFFFFFFULL;
    if (process != ~0ULL && process != 0xFFFFFFFFULL) return NT_STATUS_INVALID_HANDLE;
    if (!user_ptr_ok(base_ptr, 8) || !user_ptr_ok(size_ptr, 8))
        return NT_STATUS_ACCESS_VIOLATION;
    base = *(volatile u64 *)base_ptr;
    size = *(volatile u64 *)size_ptr;
    if (size == 0) return NT_STATUS_INVALID_PARAMETER;
    aligned_size = (size + 0xFFFULL) & ~0xFFFULL;
    /* NT10 user page tables support PML4[0] (<512 GiB); allow large
     * reservations up to 256 GiB instead of the old 256 MiB cap that made
     * Chromium/Edge VirtualAlloc/operator new fail with ERROR_NOT_ENOUGH_MEMORY. */
    if (aligned_size < size || aligned_size > 0x4000000000ULL) {
        kprintf("[syscall] NtAllocateVirtualMemory rejected size=0x%llx (aligned=0x%llx)\n", size, aligned_size);
        return NT_STATUS_NO_MEMORY;
    }
    flags = protect_to_pte(protect);
    if (flags == 0) flags = 0x7ULL;
    if ((alloc_type & 0x2000ULL) && !(alloc_type & 0x1000ULL)) {
        u64 hint = base & ~0xFFFFULL;
        u64 req = aligned_size;
        /* NT10 page tables currently cover PML4[0] (<512 GiB).  Chromium
         * picks random 64-bit hint addresses across the full 128 TiB Windows
         * user range; reject hints outside the supported VA window and let
         * vm_fb_reserve place the reservation in the 64..504 GiB pool,
         * returning the actual base to the caller (VirtualAlloc contract). */
        if (hint >= 0x8000000000ULL || aligned_size > 0x8000000000ULL - hint) hint = 0;
        va = 0;
        if (!hint || !vm_fb_conflict(hint, aligned_size))
            va = vmm_user_reserve(hint, aligned_size);
        if (!va) va = vm_fb_reserve(aligned_size);
        if (!va) {
            kprintf("[syscall] NtAllocateVirtualMemory reserve FAIL hint=0x%llx size=0x%llx\n", hint, req);
            return base ? NT_STATUS_CONFLICTING_ADDRESSES : NT_STATUS_NO_MEMORY;
        }
        *(volatile u64 *)base_ptr = va;
        *(volatile u64 *)size_ptr = aligned_size;
        vm_rec_add(va, aligned_size);
        g_r3_mem_alloc_count++;
        kprintf("[syscall] NtAllocateVirtualMemory (#0x18): type=0x%llx prot=0x%llx -> reserve base=0x%llx size=0x%llx\n",
                alloc_type, protect, va, aligned_size);
        return NT_STATUS_SUCCESS;
    }
    /* ntdll RtlAllocateHeap large-block path issues MEM_COMMIT with
     * BaseAddress == 0 (Windows treats this as a fresh committed region).
     * Fall through to the combined reserve+commit path instead of failing. */
    if ((alloc_type & 0x1000ULL) && !(alloc_type & 0x2000ULL) && base != 0) {
        u64 hint = base & ~0xFFFULL;
        if (!vmm_user_commit(hint, aligned_size, flags)) {
            kprintf("[syscall] NtAllocateVirtualMemory commit FAIL base=0x%llx size=0x%llx pte=0x%llx mapped=%d\n",
                    hint, aligned_size, vmm_user_get_pte(hint), vmm_user_is_mapped(hint));
            return NT_STATUS_CONFLICTING_ADDRESSES;
        }
        *(volatile u64 *)base_ptr = hint;
        *(volatile u64 *)size_ptr = aligned_size;
        g_r3_mem_alloc_count++;
        kprintf("[syscall] NtAllocateVirtualMemory (#0x18): type=0x%llx prot=0x%llx -> commit base=0x%llx size=0x%llx\n",
                alloc_type, protect, hint, aligned_size);
        return NT_STATUS_SUCCESS;
    }
    {
        u64 hint = base & ~0xFFFFULL;
        va = 0;
        /* Fast path for <=256 MiB combined allocations in the low arena. */
        if (aligned_size <= 0x10000000ULL)
            va = vmm_user_alloc_pages(hint, aligned_size >> 12, flags);
        if (!va) {
            /* Large or low-arena-exhausted MEM_RESERVE|MEM_COMMIT: reserve
             * (low arena first, then high fallback pool) and commit pages. */
            if (hint >= 0x8000000000ULL || aligned_size > 0x8000000000ULL - hint) hint = 0;
            if (!hint || !vm_fb_conflict(hint, aligned_size))
                va = vmm_user_reserve(hint, aligned_size);
            if (!va) va = vm_fb_reserve(aligned_size);
            if (va) {
                if (!vmm_user_commit(va, aligned_size, flags)) {
                    kprintf("[syscall] NtAllocateVirtualMemory combined commit FAIL base=0x%llx size=0x%llx\n",
                            va, aligned_size);
                    vm_fb_release(va, aligned_size);
                    vmm_user_release(va, aligned_size);
                    va = 0;
                }
            }
        }
        if (!va) {
            kprintf("[syscall] NtAllocateVirtualMemory combined FAIL hint=0x%llx size=0x%llx\n", hint, aligned_size);
            return base ? NT_STATUS_CONFLICTING_ADDRESSES : NT_STATUS_NO_MEMORY;
        }
        *(volatile u64 *)base_ptr = va;
        *(volatile u64 *)size_ptr = aligned_size;
        vm_rec_add(va, aligned_size);
        g_r3_mem_alloc_count++;
        kprintf("[syscall] NtAllocateVirtualMemory (#0x18): type=0x%llx prot=0x%llx -> base=0x%llx size=0x%llx\n",
                alloc_type, protect, va, aligned_size);
        return NT_STATUS_SUCCESS;
    }
}

/* NtFreeVirtualMemory(ProcessHandle, BaseAddress*, RegionSize*, FreeType) — 0x1e. */
static u64 sys_free_virtual_memory(u64 process, u64 base_ptr, u64 size_ptr, u64 free_type) {
    u64 base, size, end, va;
    free_type &= 0xFFFFFFFFULL;
    if (process != ~0ULL && process != 0xFFFFFFFFULL) return NT_STATUS_INVALID_HANDLE;
    if (!user_ptr_ok(base_ptr, 8) || !user_ptr_ok(size_ptr, 8))
        return NT_STATUS_ACCESS_VIOLATION;
    base = *(volatile u64 *)base_ptr;
    size = *(volatile u64 *)size_ptr;
    if ((base & 0xFFFULL) != 0 || base == 0) return NT_STATUS_INVALID_PARAMETER;
    if (free_type == MEM_RELEASE && size == 0) {
        /* Release without explicit size: use the recorded VirtualAlloc extent;
         * fall back to contiguous pages only for untracked reservations. */
        if (!vm_rec_get(base, &size)) {
            u64 count = 0;
            while (count < 0x100000ULL && vmm_user_is_mapped(base + count * 0x1000ULL)) count++;
            size = count * 0x1000ULL;
        }
    }
    if (free_type == MEM_RELEASE) {
        vm_rec_take(base, 0);
        vm_fb_release(base, size);
    }
    if (size == 0) return NT_STATUS_INVALID_PARAMETER;
    size = (size + 0xFFFULL) & ~0xFFFULL;
    end = base + size;
    if (end < base) return NT_STATUS_INVALID_PARAMETER;
    if (free_type == MEM_DECOMMIT) {
        for (va = base; va < end; va += 0x1000ULL) {
            if (vmm_user_is_mapped(va)) vmm_user_unmap_page(va);
        }
    } else {
        vmm_user_release(base, size);
    }
    /* Note: Windows' NtFreeVirtualMemory leaves *BaseAddress and *RegionSize
     * untouched on success; RtlCreateHeap relies on this when freeing the
     * alignment prefix of a freshly reserved region (base += size). */
    g_r3_mem_free_count++;
    kprintf("[syscall] NtFreeVirtualMemory (#0x1E): base=0x%llx size=0x%llx type=0x%llx\n",
            base, size, free_type);
    return NT_STATUS_SUCCESS;
}

/* NtProtectVirtualMemory(ProcessHandle, BaseAddress*, RegionSize*, NewProtect,
 *                        OldProtect*) — syscall 0x50. */
static u64 sys_protect_virtual_memory(u64 process, u64 base_ptr, u64 size_ptr,
                                      u64 new_protect, u64 old_ptr) {
    u64 base, size, start, end, va, flags, old_protect = PAGE_READWRITE;
    if (process != ~0ULL && process != 0xFFFFFFFFULL) return NT_STATUS_INVALID_HANDLE;
    if (!user_ptr_ok(base_ptr, 8) || !user_ptr_ok(size_ptr, 8))
        return NT_STATUS_ACCESS_VIOLATION;
    if (old_ptr && !user_ptr_ok(old_ptr, 4)) return NT_STATUS_ACCESS_VIOLATION;
    base = *(volatile u64 *)base_ptr;
    size = *(volatile u64 *)size_ptr;
    if (size == 0) return NT_STATUS_INVALID_PARAMETER;
    start = base & ~0xFFFULL;
    end = (base + size + 0xFFFULL) & ~0xFFFULL;
    if (end < start) return NT_STATUS_INVALID_PARAMETER;
    flags = protect_to_pte(new_protect);
    for (va = start; va < end; va += 0x1000ULL) {
        u64 pte = vmm_user_get_pte(va);
        if (!(pte & 1ULL)) return NT_STATUS_NOT_MAPPED;
        if (va == start) old_protect = pte_to_protect(pte);
        if (flags == 0) {
            /* PAGE_NOACCESS is not supported by the bring-up PTE helper; fail
             * rather than silently leaving the page readable. */
            return NT_STATUS_NOT_IMPLEMENTED;
        }
        vmm_user_set_flags(va, flags);
    }
    if (old_ptr) *(volatile u32 *)old_ptr = (u32)old_protect;
    g_r3_mem_protect_count++;
    kprintf("[syscall] NtProtectVirtualMemory (#0x50): base=0x%llx size=0x%llx new=0x%llx old=0x%llx\n",
            base, size, new_protect, old_protect);
    return NT_STATUS_SUCCESS;
}

/* NtQueryVirtualMemory(ProcessHandle, BaseAddress, MemoryInformationClass,
 *                      MemoryInformation, Length, ReturnLength*) — 0x23. */
static u64 sys_query_virtual_memory(u64 process, u64 base, u64 info_class,
                                    u64 info_ptr, u64 length, u64 retlen_ptr) {
    mbi_t mbi;
    u64 region_pages = 0;
    u64 pte;
    if (process != ~0ULL && process != 0xFFFFFFFFULL) return NT_STATUS_INVALID_HANDLE;
    if (info_class == 6) { /* MemoryImageInformation */
        u32 ci, cn = pe_module_count();
        u64 ib = 0, isz = 0;
        if (length < 0x18) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!user_ptr_ok(info_ptr, 0x18)) return NT_STATUS_ACCESS_VIOLATION;
        for (ci = 0; ci < cn; ci++) {
            const char *mn = 0; u64 mb = 0, ms = 0, me = 0;
            if (!pe_module_get(ci, &mn, &mb, &ms, &me)) break;
            if (base >= mb && base < mb + ms) { ib = mb; isz = ms; break; }
        }
        if (!ib) return NT_STATUS_NOT_MAPPED;
        memset((void *)info_ptr, 0, 0x18);
        *(volatile u64 *)(info_ptr + 0x00) = ib;
        *(volatile u64 *)(info_ptr + 0x08) = isz;
        *(volatile u32 *)(info_ptr + 0x10) = 0;
        if (retlen_ptr) *(volatile u64 *)retlen_ptr = 0x18;
        kprintf("[syscall] NtQueryVirtualMemory class=6 base=0x%llx -> image=0x%llx size=0x%llx\n", base, ib, isz);
        return NT_STATUS_SUCCESS;
    }
    if (info_class != 0) return NT_STATUS_NOT_IMPLEMENTED;
    if (length < sizeof(mbi_t)) return NT_STATUS_INFO_LENGTH_MISMATCH;
    if (!user_ptr_ok(info_ptr, sizeof(mbi_t))) return NT_STATUS_ACCESS_VIOLATION;
    if (retlen_ptr && !user_ptr_ok(retlen_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    base &= ~0xFFFULL;
    pte = vmm_user_get_pte(base);
    if (!(pte & 1ULL)) return NT_STATUS_ACCESS_VIOLATION;
    while (region_pages < 0x10000ULL &&
           (vmm_user_get_pte(base + region_pages * 0x1000ULL) & 1ULL)) {
        region_pages++;
    }
    mbi.BaseAddress = base;
    mbi.AllocationBase = base;
    mbi.AllocationProtect = (u32)pte_to_protect(pte);
    mbi.__pad1 = 0;
    mbi.RegionSize = region_pages * 0x1000ULL;
    mbi.State = MEM_COMMIT;
    mbi.Protect = (u32)pte_to_protect(pte);
    mbi.Type = 0x20000ULL; /* MEM_PRIVATE */
    mbi.__pad2 = 0;
    memcpy((void *)info_ptr, &mbi, sizeof(mbi));
    if (retlen_ptr) *(volatile u64 *)retlen_ptr = sizeof(mbi_t);
    g_r3_mem_query_count++;
    kprintf("[syscall] NtQueryVirtualMemory (#0x23): base=0x%llx state=0x%llx protect=0x%llx region=0x%llx\n",
            base, (u64)mbi.State, (u64)mbi.Protect, mbi.RegionSize);
    return NT_STATUS_SUCCESS;
}

/* NT10 custom syscall 0x1e1: user-mode ole32/combase/winrt stubs ->
 * kernel reactos_com user bridge table. */
static u64 sys_com_user(u64 op, u64 *args) {
    GUID g, iid;
    char buf[128];
    unsigned int cookie = 0;
    u64 fac = 0;
    int st = COM_E_INVALIDARG;
    if (!args) return (u64)(u32)COM_E_INVALIDARG;
    switch ((unsigned int)op) {
    case COM_USER_OP_REGISTER_CLASS:
        if (!args[0] || !args[1] || !args[3] ||
            !user_ptr_ok(args[0], sizeof(GUID)) || !user_ptr_ok(args[1], 1) ||
            !user_ptr_ok(args[3], 4)) return (u64)(u32)COM_E_INVALIDARG;
        memcpy(&g, (const void *)args[0], sizeof(GUID));
        if (!sys_read_user_cstr(args[1], buf, sizeof(buf))) return (u64)(u32)COM_E_INVALIDARG;
        st = com_user_register_class(&g, buf, args[2], &cookie);
        if (st == S_OK) *(volatile u32 *)args[3] = cookie;
        return (u64)(u32)st;
    case COM_USER_OP_REVOKE_CLASS:
        return (u64)(u32)com_user_revoke_class((unsigned int)args[0]);
    case COM_USER_OP_CLSID_FROM_PROGID:
        if (!args[0] || !args[1] || !user_ptr_ok(args[0], 1) ||
            !user_ptr_ok(args[1], sizeof(GUID))) return (u64)(u32)COM_E_INVALIDARG;
        if (!sys_read_user_cstr(args[0], buf, sizeof(buf))) return (u64)(u32)COM_E_INVALIDARG;
        st = com_user_clsid_from_progid(buf, &g);
        if (st == S_OK) memcpy((void *)args[1], &g, sizeof(GUID));
        return (u64)(u32)st;
    case COM_USER_OP_PROGID_FROM_CLSID:
        if (!args[0] || !args[1] || !user_ptr_ok(args[0], sizeof(GUID)) ||
            !user_ptr_ok(args[1], 1)) return (u64)(u32)COM_E_INVALIDARG;
        memcpy(&g, (const void *)args[0], sizeof(GUID));
        st = com_user_progid_from_clsid(&g, buf, sizeof(buf));
        if (st == S_OK) {
            u64 n = 0;
            while (buf[n]) n++;
            if (!user_ptr_ok(args[1], n + 1)) return (u64)(u32)COM_E_INVALIDARG;
            for (u64 i = 0; i <= n; i++) ((volatile char *)args[1])[i] = buf[i];
        }
        return (u64)(u32)st;
    case COM_USER_OP_GET_CLASS_OBJECT:
        if (!args[0] || !args[2] || !user_ptr_ok(args[0], sizeof(GUID)) ||
            !user_ptr_ok(args[2], 8)) return (u64)(u32)COM_E_INVALIDARG;
        memcpy(&g, (const void *)args[0], sizeof(GUID));
        (void)iid;
        st = com_user_get_class_object(&g, &fac);
        if (st == S_OK) *(volatile u64 *)args[2] = fac;
        return (u64)(u32)st;
    case COM_USER_OP_WINRT_INIT:
        return (u64)(u32)com_winrt_initialize();
    case COM_USER_OP_WINRT_UNINIT:
        return (u64)(u32)com_winrt_uninitialize();
    case COM_USER_OP_WINRT_REGISTER:
        if (!args[0] || !user_ptr_ok(args[0], 1)) return (u64)(u32)COM_E_INVALIDARG;
        if (!sys_read_user_cstr(args[0], buf, sizeof(buf))) return (u64)(u32)COM_E_INVALIDARG;
        return (u64)(u32)com_user_winrt_register(buf, args[1]);
    case COM_USER_OP_WINRT_GET_FACTORY:
        if (!args[0] || !args[2] || !user_ptr_ok(args[0], 1) ||
            !user_ptr_ok(args[2], 8)) return (u64)(u32)COM_E_INVALIDARG;
        if (!sys_read_user_cstr(args[0], buf, sizeof(buf))) return (u64)(u32)COM_E_INVALIDARG;
        (void)iid;
        st = com_user_winrt_get_factory(buf, &fac);
        if (st == S_OK) *(volatile u64 *)args[2] = fac;
        return (u64)(u32)st;
    default:
        return (u64)(u32)COM_E_INVALIDARG;
    }
}

static u64 sys_query_performance_counter(u64 counter_ptr, u64 freq_ptr) {
    u64 ticks, counter;
    if (!counter_ptr && !freq_ptr) return NT_STATUS_INVALID_PARAMETER;
    if (counter_ptr && !user_ptr_ok(counter_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if (freq_ptr && !user_ptr_ok(freq_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    ticks = g_ticks;
    counter = ticks * 100000ULL; /* 100 Hz PIT ticks -> 100 ns units */
    if (counter_ptr) *(volatile u64 *)counter_ptr = counter;
    if (freq_ptr) *(volatile u64 *)freq_ptr = 10000000ULL;
    return NT_STATUS_SUCCESS;
}

static u64 sys_query_system_time(u64 out_ptr) {
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    /* Round 40: NtQuerySystemTime returns absolute FILETIME (100ns since 1601). */
    *(volatile u64 *)out_ptr = 0x01DD9A4C35B18000ULL + g_ticks * 100000ULL;
    return NT_STATUS_SUCCESS;
}

static u64 sys_query_information_process(u64 handle, u64 cls, u64 buf, u64 len, u64 retlen) {
    (void)handle;
    if (cls == 0x24) { /* ProcessCookie */
        if (len < 4) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!user_ptr_ok(buf, 4)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u32 *)buf = 0x5A17C0DEu;
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 4;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0) { /* ProcessBasicInformation */
        if (len < 0x30) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!user_ptr_ok(buf, 0x30)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u64 *)(buf + 0x00) = 0;                 /* ExitStatus */
        *(volatile u64 *)(buf + 0x08) = ps_get_peb();      /* PebBaseAddress */
        *(volatile u64 *)(buf + 0x10) = 1;                 /* AffinityMask */
        *(volatile u32 *)(buf + 0x18) = 8;                 /* BasePriority */
        *(volatile u64 *)(buf + 0x20) = 0x100;             /* UniqueProcessId */
        *(volatile u64 *)(buf + 0x28) = 4;                 /* InheritedFromUniqueProcessId */
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0x30;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0x07 || cls == 0x1E || cls == 0x1F || cls == 0x20) { /* debug port/object handle/flags */
        if (len < 8) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!user_ptr_ok(buf, 8)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u64 *)buf = 0;
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 8;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0x18) { /* ProcessSessionInformation */
        if (len < 4) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!user_ptr_ok(buf, 4)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u32 *)buf = 0;
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 4;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0x56) { /* ProcessEnclaveInformation: must fail (no VBS/enclave) */
        kprintf("[syscall] NtQueryInformationProcess class=0x56 -> STATUS_INVALID_INFO_CLASS\n");
        return NT_STATUS_INVALID_INFO_CLASS;
    }
    if (buf && len && user_ptr_ok(buf, len)) {
        u64 i;
        for (i = 0; i < len; i++) ((volatile u8 *)buf)[i] = 0;
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = (u32)len;
        kprintf("[syscall] NtQueryInformationProcess class=0x%llx len=0x%llx -> zeroed SUCCESS\n", cls, len);
        return NT_STATUS_SUCCESS;
    }
    kprintf("[syscall] NtQueryInformationProcess class=0x%llx len=0x%llx unhandled\n", cls, len);
    return NT_STATUS_NOT_IMPLEMENTED;
}

static u64 sys_query_system_information(u64 cls, u64 buf, u64 len, u64 retlen) {
    if (cls == 0x32) { /* SystemCodeIntegrityInformation */
        if (len < 8) {
            if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 8;
            return NT_STATUS_INFO_LENGTH_MISMATCH;
        }
        if (!user_ptr_ok(buf, 8)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u64 *)buf = 0;
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 8;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0x1c) { /* SystemTimeAdjustmentInformation (12 bytes: 3 ULONG) */
        u8 *b;
        if (len < 0x0c) {
            if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0x0c;
            return NT_STATUS_INFO_LENGTH_MISMATCH;
        }
        if (!user_ptr_ok(buf, 0x0c)) return NT_STATUS_ACCESS_VIOLATION;
        b = (u8 *)buf;
        *(volatile u32 *)(b + 0x00) = 156250; /* TimeAdjustment (100ns) */
        *(volatile u32 *)(b + 0x04) = 156250; /* TimeIncrement (100ns) */
        *(volatile u32 *)(b + 0x08) = 1;      /* TimeAdjustmentDisabled */
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0x0c;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 1) { /* SystemProcessorInformation (12 bytes on x64) */
        u8 *b;
        if (len < 0x0c) {
            if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0x0c;
            return NT_STATUS_INFO_LENGTH_MISMATCH;
        }
        if (!user_ptr_ok(buf, 0x0c)) return NT_STATUS_ACCESS_VIOLATION;
        b = (u8 *)buf;
        *(volatile u16 *)(b + 0x00) = 9;       /* PROCESSOR_ARCHITECTURE_AMD64 */
        *(volatile u16 *)(b + 0x02) = 6;       /* ProcessorLevel */
        *(volatile u16 *)(b + 0x04) = 0x9e0a;  /* ProcessorRevision */
        *(volatile u16 *)(b + 0x06) = 1;       /* MaximumProcessors */
        *(volatile u32 *)(b + 0x08) = 0;       /* ProcessorFeatureBits */
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0x0c;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0) { /* SystemBasicInformation (0x40 bytes on x64) */
        u8 *b;
        u32 i;
        if (len < 0x40) {
            if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0x40;
            return NT_STATUS_INFO_LENGTH_MISMATCH;
        }
        if (!user_ptr_ok(buf, 0x40)) return NT_STATUS_ACCESS_VIOLATION;
        b = (u8 *)buf;
        for (i = 0; i < 0x40; i++) b[i] = 0;
        *(volatile u32 *)(b + 0x00) = 0;              /* Reserved */
        *(volatile u32 *)(b + 0x04) = 156250;         /* TimerResolution (100ns) */
        *(volatile u32 *)(b + 0x08) = 0x1000;         /* PageSize */
        *(volatile u32 *)(b + 0x0C) = (u32)pmm_total_pages(); /* NumberOfPhysicalPages */
        *(volatile u32 *)(b + 0x10) = 1;              /* LowestPhysicalPageNumber */
        *(volatile u32 *)(b + 0x14) = (u32)pmm_total_pages(); /* HighestPhysicalPageNumber */
        *(volatile u32 *)(b + 0x18) = 0x10000;        /* AllocationGranularity */
        *(volatile u64 *)(b + 0x20) = 0x10000ULL;     /* MinimumUserModeAddress */
        *(volatile u64 *)(b + 0x28) = 0x7FFFFFFEFFFFULL; /* MaximumUserModeAddress */
        *(volatile u64 *)(b + 0x30) = 1ULL;           /* ActiveProcessorsAffinityMask */
        b[0x38] = 1;                                  /* NumberOfProcessors */
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0x40;
        return NT_STATUS_SUCCESS;
    }
    if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0;
    kprintf("[syscall] NtQuerySystemInformation class=0x%llx len=0x%llx unhandled\n", cls, len);
    return NT_STATUS_NOT_IMPLEMENTED;
}

static u32 g_fake_handle_next = 0x200;
static u64 fake_handle_new(void) {
    u64 h = g_fake_handle_next;
    g_fake_handle_next += 4;
    return h;
}

/* NtCreateEvent(EventHandle*, DesiredAccess, ObjectAttributes*, EventType, InitialState) - 0x48 */
extern u64 g_syscall_user_rsp;
extern u64 g_syscall_user_rip;
extern u64 KeQuerySystemTime(u64 *out);

/* ---------------- handle-backed kernel dispatcher events ---------------- */
static int sys_get_oa_name(u64 oa, char *out, unsigned cap);
static u64 sys_event_timeout_to_rel(u64 timeout_ptr, i64 *out_rel)
{
    i64 tv;
    *out_rel = 0;
    if (!timeout_ptr) return 0; /* no timeout */
    if (!user_ptr_ok(timeout_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    tv = *(volatile i64 *)timeout_ptr;
    if (tv == 0) { *out_rel = 0; return 1; }
    if (tv < 0) { *out_rel = -tv; return 1; }
    {
        u64 now = 0;
        (void)KeQuerySystemTime(&now);
        *out_rel = (tv > (i64)now) ? (tv - (i64)now) : 0;
    }
    return 1;
}

static u64 sys_create_event(u64 out_ptr, u64 access, u64 oa, u64 etype, u64 initial) {
    char name[80];
    u64 h;
    (void)access;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if ((u32)etype > 1) return NT_STATUS_INVALID_PARAMETER;
    name[0] = 0;
    if (oa) (void)sys_get_oa_name(oa, name, sizeof(name));
    if (name[0] && nt10_kobj_name_in_use(name)) return NT_STATUS_OBJECT_NAME_COLLISION;
    h = nt10_kobj_create_event((u32)etype, (u32)initial, name[0] ? name : NULL);
    if (!h) return NT_STATUS_INSUFFICIENT_RESOURCES;
    *(volatile u64 *)out_ptr = h;
    kprintf("[kobj] NtCreateEvent type=%u initial=%u name=\"%s\" -> handle=0x%llx\n",
            (u32)etype, (u32)initial, name, h);
    return NT_STATUS_SUCCESS;
}

static u64 sys_open_event(u64 out_ptr, u64 access, u64 oa) {
    char name[80];
    u64 h;
    (void)access;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    name[0] = 0;
    if (oa) (void)sys_get_oa_name(oa, name, sizeof(name));
    if (!name[0]) return NT_STATUS_INVALID_PARAMETER;
    h = nt10_kobj_open_event(name);
    if (!h) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    *(volatile u64 *)out_ptr = h;
    kprintf("[kobj] NtOpenEvent name=\"%s\" -> handle=0x%llx\n", name, h);
    return NT_STATUS_SUCCESS;
}

static u64 sys_create_timer(u64 out_ptr, u64 access, u64 oa, u64 timer_type) {
    char name[80];
    u64 h;
    (void)access;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if (timer_type > 1) return NT_STATUS_INVALID_PARAMETER;
    name[0] = 0;
    if (oa) sys_get_oa_name(oa, name, sizeof(name));
    if (name[0] && nt10_kobj_name_in_use(name)) return NT_STATUS_OBJECT_NAME_COLLISION;
    h = nt10_kobj_create_timer((u32)timer_type, name[0] ? name : NULL);
    if (!h) return 0xC000009Au; /* STATUS_INSUFFICIENT_RESOURCES */
    *(volatile u64 *)out_ptr = h;
    if (g_python_mode) kprintf("[kobj] NtCreateTimer type=%llu name=\"%s\" -> handle=0x%llx\n", timer_type, name, h);
    return NT_STATUS_SUCCESS;
}

static u64 sys_set_timer(u64 handle, u64 due_ptr, u64 apc, u64 ctx, u64 resume, u64 period, u64 prev_ptr) {
    i64 due;
    u32 prev = 0;
    u32 st;
    (void)apc; (void)ctx; (void)resume;
    if (!due_ptr || !user_ptr_ok(due_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if (prev_ptr && !user_ptr_ok(prev_ptr, 1)) return NT_STATUS_ACCESS_VIOLATION;
    due = *(volatile i64 *)due_ptr;
    st = nt10_kobj_set_timer(handle, due, (u32)period, &prev);
    if (st == 0 && prev_ptr) *(volatile u8 *)prev_ptr = (u8)prev;
    if (g_python_mode) kprintf("[kobj] NtSetTimer handle=0x%llx due=%lld period=%llu -> 0x%x\n", handle, (long long)due, period, st);
    return st;
}

static u64 sys_set_timer_ex(u64 handle, u64 cls, u64 info, u64 len) {
    i64 due;
    u32 period, prev = 0, st;
    u64 prev_ptr;
    if (cls != 0) return NT_STATUS_INVALID_INFO_CLASS; /* TimerSetCoalescableTimer */
    if (len < 0x30 || !user_ptr_ok(info, 0x30)) return NT_STATUS_INFO_LENGTH_MISMATCH;
    due = *(volatile i64 *)(info + 0x00);
    period = *(volatile u32 *)(info + 0x20);
    prev_ptr = *(volatile u64 *)(info + 0x28);
    if (prev_ptr && !user_ptr_ok(prev_ptr, 1)) return NT_STATUS_ACCESS_VIOLATION;
    st = nt10_kobj_set_timer(handle, due, period, &prev);
    if (st == 0 && prev_ptr) *(volatile u8 *)prev_ptr = (u8)prev;
    if (g_python_mode) kprintf("[kobj] NtSetTimerEx handle=0x%llx due=%lld period=%u -> 0x%x\n", handle, (long long)due, period, st);
    return st;
}

static u64 sys_cancel_timer(u64 handle, u64 prev_ptr) {
    u32 prev = 0;
    u32 st;
    if (prev_ptr && !user_ptr_ok(prev_ptr, 1)) return NT_STATUS_ACCESS_VIOLATION;
    st = nt10_kobj_cancel_timer(handle, &prev);
    if (st == 0 && prev_ptr) *(volatile u8 *)prev_ptr = (u8)prev;
    return st;
}

static u64 sys_query_timer(u64 handle, u64 cls, u64 info, u64 len, u64 retlen) {
    u32 state = 0, st;
    (void)cls;
    if (len < 4) return NT_STATUS_INFO_LENGTH_MISMATCH;
    if (!user_ptr_ok(info, 4)) return NT_STATUS_ACCESS_VIOLATION;
    st = nt10_kobj_query_timer(handle, &state);
    if (st != 0) return st;
    *(volatile u32 *)info = state;
    if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 4;
    return NT_STATUS_SUCCESS;
}

static u64 sys_set_event(u64 handle, u64 prev_ptr) {
    nt10_kobj *o = nt10_kobj_event_ref(handle);
    u32 prev;
    if (!o) return NT_STATUS_INVALID_HANDLE;
    if (prev_ptr && !user_ptr_ok(prev_ptr, 4)) { nt10_kobj_put(o); return NT_STATUS_ACCESS_VIOLATION; }
    prev = nt10_kobj_read_state(o);
    nt10_kobj_signal(o);
    if (prev_ptr) *(volatile u32 *)prev_ptr = prev;
    nt10_kobj_put(o);
    return NT_STATUS_SUCCESS;
}

static u64 sys_reset_event(u64 handle, u64 prev_ptr) {
    nt10_kobj *o = nt10_kobj_event_ref(handle);
    u32 prev;
    if (!o) return NT_STATUS_INVALID_HANDLE;
    if (prev_ptr && !user_ptr_ok(prev_ptr, 4)) { nt10_kobj_put(o); return NT_STATUS_ACCESS_VIOLATION; }
    prev = nt10_kobj_reset(o);
    if (prev_ptr) *(volatile u32 *)prev_ptr = prev;
    nt10_kobj_put(o);
    return NT_STATUS_SUCCESS;
}

static u64 sys_clear_event(u64 handle) {
    nt10_kobj *o = nt10_kobj_event_ref(handle);
    if (!o) return NT_STATUS_INVALID_HANDLE;
    (void)nt10_kobj_reset(o);
    nt10_kobj_put(o);
    return NT_STATUS_SUCCESS;
}

static u64 sys_pulse_event(u64 handle, u64 prev_ptr) {
    nt10_kobj *o = nt10_kobj_event_ref(handle);
    u32 prev;
    if (!o) return NT_STATUS_INVALID_HANDLE;
    if (prev_ptr && !user_ptr_ok(prev_ptr, 4)) { nt10_kobj_put(o); return NT_STATUS_ACCESS_VIOLATION; }
    prev = nt10_kobj_pulse(o);
    if (prev_ptr) *(volatile u32 *)prev_ptr = prev;
    nt10_kobj_put(o);
    return NT_STATUS_SUCCESS;
}

static u64 sys_wait_single(u64 handle, u64 alertable, u64 timeout_ptr) {
    i64 rel = 0;
    u64 tst = sys_event_timeout_to_rel(timeout_ptr, &rel);
    u32 st;
    (void)alertable;
    if (tst == NT_STATUS_ACCESS_VIOLATION) return NT_STATUS_ACCESS_VIOLATION;
    if (handle >= 0x90000000ULL) {
        st = nt10_kobj_wait_handle(handle, tst ? &rel : NULL);
        if (st == 0x102 && timeout_ptr && user_ptr_ok(timeout_ptr, 8))
            *(volatile i64 *)timeout_ptr = 0;
        return (u64)st;
    }
    /* Preserve prior permissive behavior for non-kobj handles (section,
     * console, process pseudo-handles) that NT10 completes synchronously. */
    if (timeout_ptr && user_ptr_ok(timeout_ptr, 8)) *(volatile i64 *)timeout_ptr = 0;
    return NT_STATUS_SUCCESS;
}

static u64 sys_wait_multiple(u64 count, u64 handles_ptr, u64 wait_type, u64 alertable, u64 timeout_ptr) {
    u64 handles[64];
    i64 rel = 0;
    u64 tst;
    u32 st;
    (void)alertable;
    if (!count || count > 64 || !handles_ptr) return NT_STATUS_INVALID_PARAMETER;
    if (!user_ptr_ok(handles_ptr, count * 8)) return NT_STATUS_ACCESS_VIOLATION;
    tst = sys_event_timeout_to_rel(timeout_ptr, &rel);
    if (tst == NT_STATUS_ACCESS_VIOLATION) return NT_STATUS_ACCESS_VIOLATION;
    for (u64 i = 0; i < count; i++) handles[i] = *(volatile u64 *)(handles_ptr + i * 8);
    st = nt10_kobj_wait_multi(handles, (u32)count, (u8)(wait_type ? 0 : 1),
                              tst ? &rel : NULL);
    if (st == 0x102 && timeout_ptr && user_ptr_ok(timeout_ptr, 8))
        *(volatile i64 *)timeout_ptr = 0;
    return (u64)st;
}


static u64 sys_device_io_control(u64 handle, u64 event, u64 apc, u64 ctx, u64 iosb, u64 code) {
    (void)event; (void)apc;
    u64 ursp = g_syscall_user_rsp;
    u64 inbuf = *(volatile u64 *)(ursp + 0x38);
    u32 inlen = (u32)*(volatile u64 *)(ursp + 0x40);
    u64 outbuf = *(volatile u64 *)(ursp + 0x48);
    u32 outlen = (u32)*(volatile u64 *)(ursp + 0x50);
    code = (u32)code;
    if (io_handle_is_new(handle)) {
        void *fo = nt10_io_file_from_handle(handle);
        if (!fo) return NT_STATUS_INVALID_HANDLE;
        if (inbuf && inlen && !user_ptr_ok(inbuf, inlen)) return NT_STATUS_ACCESS_VIOLATION;
        if (outbuf && outlen && !user_ptr_ok(outbuf, outlen)) return NT_STATUS_ACCESS_VIOLATION;
        if (inlen > 0x10000 || outlen > 0x10000) return NT_STATUS_INVALID_PARAMETER;
        u32 done = 0;
        int ist = nt10_io_device_ioctl(fo, code, (void *)inbuf, inlen, (void *)outbuf, outlen, &done);
        fs_iosb(iosb, (u64)(u32)ist, (ist >= 0) ? (u64)done : 0);
        if (nt10_kobj_iocp_post_file(handle, ctx, (u32)ist, (ist >= 0) ? (u64)done : 0) == 0)
            kprintf("[fs/io] DeviceIoControl handle=0x%llx code=0x%llx -> status=0x%x info=%u (IOCP posted)\n", handle, code, (u32)ist, done);
        else
            kprintf("[fs/io] DeviceIoControl handle=0x%llx code=0x%llx -> status=0x%x info=%u\n", handle, code, (u32)ist, done);
        return (u64)(u32)ist;
    }
    kprintf("[NtDeviceIoControlFile] handle=0x%llx code=0x%llx in=0x%llx/%llu out=0x%llx/%llu iosb=0x%llx\n",
            handle, code, inbuf, (u64)inlen, outbuf, (u64)outlen, iosb);
    if (inbuf && inlen && user_ptr_ok(inbuf, inlen)) {
        kprintf("  in bytes:");
        for (u64 i = 0; i < inlen && i < 64; i++) kprintf(" %02x", *(volatile u8 *)(inbuf + i));
        kprintf("\n");
    }
    if (outbuf && outlen && user_ptr_ok(outbuf, outlen) && outlen <= 0x1000) {
        for (u64 i = 0; i < outlen; i++) *(volatile u8 *)(outbuf + i) = 0;
    }
    if (iosb && user_ptr_ok(iosb, 0x10)) {
        *(volatile u64 *)iosb = NT_STATUS_SUCCESS;
        *(volatile u64 *)(iosb + 8) = outlen;
    }
    return NT_STATUS_SUCCESS;
}

static const char *qo_type_name(u32 kind, u32 *tlen)
{
    const char *n = "Unknown";
    switch (kind) {
    case 1: n = "Event"; break;
    case 2: n = "Semaphore"; break;
    case 3: n = "Mutant"; break;
    case 4: n = "IoCompletion"; break;
    }
    u32 l = 0; while (n[l]) l++;
    if (tlen) *tlen = l;
    return n;
}

static void qo_copy_utf16(u64 dst, const char *s, u32 nchars)
{
    for (u32 i = 0; i < nchars; i++) *(volatile u16 *)(dst + (u64)i * 2) = (u16)(u8)s[i];
    *(volatile u16 *)(dst + (u64)nchars * 2) = 0;
}

static int fs_handle_query_name(u64 h, char *out, u32 cap);

/* Generic NtQueryObject support for kernel dispatcher objects and for NT10's
 * file / registry handles (io manager file handle, legacy rootfs handle,
 * registry key handle).  ObjectTypesInformation (class 3) still enumerates the
 * 4 dispatcher object types. */
static u64 sys_query_object(u64 handle, u64 cls64, u64 info, u32 len, u64 retlen_ptr) {
    u32 cls = (u32)cls64;
    u32 rl_ok = (retlen_ptr && user_ptr_ok(retlen_ptr, 4)) ? 1 : 0;
    if (cls == 3) { /* ObjectTypesInformation: all kernel object type records */
        static const u32 kinds[4] = {1u, 2u, 3u, 4u}; /* Event, Semaphore, Mutant, IoCompletion */
        u32 need = 8;
        for (int i = 0; i < 4; i++) {
            u32 tl = 0; (void)qo_type_name(kinds[i], &tl);
            u32 esz = (0x68u + (tl + 1u) * 2u + 7u) & ~7u;
            need += esz;
        }
        if (rl_ok) *(volatile u32 *)retlen_ptr = need;
        if (!info || len < need) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!user_ptr_ok(info, need)) return NT_STATUS_ACCESS_VIOLATION;
        memset((void *)info, 0, need);
        *(volatile u32 *)info = 4; /* NumberOfTypes */
        u64 off = 8;
        for (int i = 0; i < 4; i++) {
            u32 kind = kinds[i];
            u32 tl = 0; const char *tn = qo_type_name(kind, &tl);
            u32 esz = (0x68u + (tl + 1u) * 2u + 7u) & ~7u;
            u64 e = info + off;
            *(volatile u16 *)(e + 0x00) = (u16)(tl * 2);
            *(volatile u16 *)(e + 0x02) = (u16)((tl + 1) * 2);
            *(volatile u64 *)(e + 0x08) = e + 0x68;
            qo_copy_utf16(e + 0x68, tn, tl);
            u32 objs = 0, hs = 0;
            nt10_kobj_type_stats(kind, &objs, &hs);
            *(volatile u32 *)(e + 0x10) = objs;
            *(volatile u32 *)(e + 0x14) = hs;
            *(volatile u32 *)(e + 0x28) = objs;
            *(volatile u32 *)(e + 0x2C) = hs;
            *(volatile u32 *)(e + 0x54) = 0x001F0003;
            *(volatile u8 *)(e + 0x5A) = (u8)kind;
            off += esz;
        }
        return NT_STATUS_SUCCESS;
    }
    if (cls == 4) { /* ObjectHandleFlagInformation */
        if (!info || len < 2) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!user_ptr_ok(info, 2)) return NT_STATUS_ACCESS_VIOLATION;
        u32 hfl = nt10_kobj_handle_kind(handle) ? nt10_kobj_get_handle_flags(handle) : 0;
        *(volatile u8 *)info = (hfl & 1u) ? 1 : 0;
        *(volatile u8 *)(info + 1) = (hfl & 2u) ? 1 : 0;
        if (rl_ok) *(volatile u32 *)retlen_ptr = 2;
        return NT_STATUS_SUCCESS;
    }

    u32 kind = nt10_kobj_handle_kind(handle);
    u32 total_objs = 0, total_handles = 0;
    const char *tname = "Unknown";
    u32 tlen = 7;
    u16 wname[320];
    u32 nchars = 0;
    memset(wname, 0, sizeof(wname));

    if (kind) {
        u32 hc = 0, rc = 0, k2 = 0;
        char nm[64];
        if (nt10_kobj_object_info(handle, &k2, &hc, &rc, nm, sizeof(nm)) != 0)
            return NT_STATUS_INVALID_HANDLE;
        u32 nlen = 0; while (nm[nlen] && nlen < 63) nlen++;
        tname = qo_type_name(kind, &tlen);
        nt10_kobj_type_stats(kind, &total_objs, &total_handles);
        for (u32 i = 0; i < nlen; i++) wname[i] = (u16)(u8)nm[i];
        nchars = nlen;
        (void)hc; (void)rc;
    } else {
        NT10_REG_KEY *rk = nt10_reg_handle_key(handle, NULL);
        if (rk) {
            WCHAR path[300];
            u32 pb = 0;
            tname = "Key"; tlen = 3;
            if (nt10_reg_key_full_path(rk, path, sizeof(path), &pb) == 0 && pb >= 2) {
                u32 n = pb / 2;
                if (n > 290) n = 290;
                for (u32 i = 0; i < n; i++) wname[i] = (u16)path[i];
                nchars = n;
            }
        } else if (nt10_io_handle_valid(handle)) {
            char nm[96];
            tname = "File"; tlen = 4;
            nm[0] = 0;
            (void)nt10_io_handle_query_name(handle, nm, sizeof(nm));
            u32 n = 0; while (nm[n] && n < 90) { wname[n] = (u16)(u8)nm[n]; n++; }
            nchars = n;
        } else {
            char legacy_nm[64];
            legacy_nm[0] = 0;
            if (fs_handle_query_name(handle, legacy_nm, sizeof(legacy_nm))) {
                tname = "File"; tlen = 4;
                u32 n = 0; while (legacy_nm[n] && n < 40) { wname[n] = (u16)(u8)legacy_nm[n]; n++; }
                nchars = n;
            } else {
                kprintf("[syscall] NtQueryObject handle=0x%llx class=%lu len=%u -> INVALID_HANDLE (unknown handle)\n",
                        handle, cls, len);
                return NT_STATUS_INVALID_HANDLE;
            }
        }
    }

    u32 name_sz = 16 + (nchars + 1) * 2;
    u32 type_sz = 0x68 + (tlen + 1) * 2;

    if (cls == 0) { /* OBJECT_BASIC_INFORMATION (56 bytes) */
        const u32 need = 0x38;
        if (rl_ok) *(volatile u32 *)retlen_ptr = need;
        if (!info || len < need) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!user_ptr_ok(info, need)) return NT_STATUS_ACCESS_VIOLATION;
        memset((void *)info, 0, need);
        *(volatile u32 *)(info + 0x00) = 0;          /* Attributes */
        *(volatile u32 *)(info + 0x04) = 0x001F0003; /* GrantedAccess */
        *(volatile u32 *)(info + 0x08) = 1;          /* HandleCount */
        *(volatile u32 *)(info + 0x0C) = 1;          /* PointerCount */
        *(volatile u32 *)(info + 0x24) = nchars ? name_sz : 0;
        *(volatile u32 *)(info + 0x28) = type_sz;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 1) { /* OBJECT_NAME_INFORMATION */
        const u32 need = nchars ? name_sz : 18;
        if (rl_ok) *(volatile u32 *)retlen_ptr = need;
        if (!info || len < need) return NT_STATUS_BUFFER_TOO_SMALL;
        if (!user_ptr_ok(info, need)) return NT_STATUS_ACCESS_VIOLATION;
        memset((void *)info, 0, need);
        *(volatile u16 *)(info + 0x00) = (u16)(nchars * 2);
        *(volatile u16 *)(info + 0x02) = (u16)((nchars + 1) * 2);
        *(volatile u64 *)(info + 0x08) = info + 0x10;
        for (u32 i = 0; i < nchars; i++) *(volatile u16 *)(info + 0x10 + (u64)i * 2) = wname[i];
        *(volatile u16 *)(info + 0x10 + (u64)nchars * 2) = 0;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 2) { /* OBJECT_TYPE_INFORMATION */
        if (rl_ok) *(volatile u32 *)retlen_ptr = type_sz;
        if (!info || len < type_sz) return NT_STATUS_BUFFER_TOO_SMALL;
        if (!user_ptr_ok(info, type_sz)) return NT_STATUS_ACCESS_VIOLATION;
        memset((void *)info, 0, type_sz);
        *(volatile u16 *)(info + 0x00) = (u16)(tlen * 2);
        *(volatile u16 *)(info + 0x02) = (u16)((tlen + 1) * 2);
        *(volatile u64 *)(info + 0x08) = info + 0x68;
        qo_copy_utf16(info + 0x68, tname, tlen);
        *(volatile u32 *)(info + 0x10) = total_objs;
        *(volatile u32 *)(info + 0x14) = total_handles;
        *(volatile u32 *)(info + 0x28) = total_objs;
        *(volatile u32 *)(info + 0x2C) = total_handles;
        *(volatile u32 *)(info + 0x54) = 0x001F0003;
        *(volatile u8 *)(info + 0x5A) = (u8)kind;
        return NT_STATUS_SUCCESS;
    }
    kprintf("[syscall] NtQueryObject handle=0x%llx class=%lu len=%u -> NOT_IMPLEMENTED (class)\n",
            handle, cls, len);
    return NT_STATUS_NOT_IMPLEMENTED;
}

static int sys_get_oa_name(u64 oa, char *out, unsigned cap) {
    u64 us = (oa && user_ptr_ok(oa, 0x30)) ? *(volatile u64 *)(oa + 0x10) : 0;
    u64 buf = (us && user_ptr_ok(us, 0x10)) ? *(volatile u64 *)(us + 8) : 0;
    unsigned len = (us && user_ptr_ok(us, 0x10)) ? *(volatile u16 *)us : 0;
    unsigned n = 0;
    if (!buf || !len || len > 2048 || !user_ptr_ok(buf, len)) { if (cap) out[0] = 0; return 0; }
    for (unsigned i = 0; i < len / 2 && n + 1 < cap; i++) {
        u16 c = *(volatile u16 *)(buf + (u64)i * 2);
        out[n++] = (c >= 32 && c < 127) ? (char)c : '?';
    }
    if (cap) out[n] = 0;
    return (int)n;
}


/* ---- Minimal read-only RAM filesystem for the original Python runtime ---- */
#define FS_MAX 16
#define FS_HANDLE_BASE 0x40000ULL
#define FILE_ATTRIBUTE_DIRECTORY 0x10U
#define FILE_ATTRIBUTE_NORMAL 0x80U
typedef struct {
    int used;
    u32 permanent;
    const u8 *data;
    u64 size;
    u64 pos;
    u64 dir_index;
    u32 attrs;
    u64 ctime_ft, atime_ft, mtime_ft; /* VFAT timestamp cache */
    char name[48];
    u8 is_vfat;         /* path opened from D: VFAT volume */
    u8 is_vfat_dir;     /* D: directory handle for QueryDirectoryFile */
    u8 delete_pending;  /* VFAT handle marked for delete-on-close */
    char vpath[160];    /* ASCII view of VFAT relative path */
    WCHAR wvpath[260];  /* exact UTF-16 VFAT relative path */
    u32 wvpath_len;
    u64 vfat_slot_off;  /* absolute byte offset of SFN directory entry */
    u8 *heap_data;      /* owned copy (VFAT/D: files), freed on close */
} fs_entry_t;
typedef struct {
    const u8 *data;
    u64 size;
    u32 attrs;
    u64 ctime_ft, atime_ft, mtime_ft;
    char name[48];
    u8 is_vfat;
    u8 is_vfat_dir;
    char vpath[160];
    WCHAR wvpath[260];
    u32 wvpath_len;
    u64 vfat_slot_off;
    u8 *heap_data;      /* owned buffer handed to fs_handle_new */
} fs_lookup_t;
static fs_entry_t g_fs_entries[FS_MAX];
static const u8 *g_fs_pyzip;
static u64 g_fs_pyzip_size;
/* Round 31: read-only VFAT volume mounted on D: (image loaded into RAMFS). */
static u8 *g_vfat_img;
static nt10_vfat_vol g_vfat_vol;
static int g_vfat_ready;
static const u8 *g_fs_pypth;
static u64 g_fs_pypth_size;

void nt10_set_py_files(u64 zip, u64 zipsz, u64 pth, u64 pthsz, u64 tree, u64 treesz) {
    g_fs_pyzip = (const u8 *)zip; g_fs_pyzip_size = zipsz;
    g_fs_pypth = (const u8 *)pth; g_fs_pypth_size = pthsz;
    nt10_io_init();
    afd_native_init();
    nt10_ramfs_set_payload(zip, zipsz, pth, pthsz);
    nt10_ramfs_set_tree((const u8 *)tree, treesz);
    kprintf("[fs] python312.zip=0x%llx/%llu python312._pth=0x%llx/%llu tree=0x%llx/%llu (io/ramfs payload updated)\n", zip, zipsz, pth, pthsz, tree, treesz);
    /* Round 31: mount a FAT12/16/32 image from the RAMFS tree as drive D: */
    {
        static const char *vcands[] = { "vfat.img", "sqlmap\\vfat.img" };
        u8 *vb = 0; u64 vsz = 0;
        int have = 0; const char *vsrc = "";
        for (u32 vi = 0; vi < 2 && !have; vi++) {
            have = nt10_ramfs_read_file(vcands[vi], &vb, &vsz);
            if (have) vsrc = vcands[vi];
        }
        if (have && vb && vsz) {
            u32 mst = nt10_vfat_mount(vb, vsz, &g_vfat_vol);
            if (mst == 0) {
                g_vfat_img = vb; g_vfat_ready = 1;
                kprintf("[vfat] mounted RAMFS image %s bytes=%llu as D: type=FAT%u bps=%u clusters=%u\n",
                        vsrc, vsz, g_vfat_vol.fat_type, g_vfat_vol.bps, g_vfat_vol.nclusters);
            } else {
                kprintf("[vfat] mount failed status=0x%x bytes=%llu\n", mst, vsz);
                kfree(vb);
            }
        } else {
            kprintf("[vfat] no vfat.img in RAMFS tree; D: not mounted\n");
        }
    }
    /* Boot-time registry hive restore: first a real Windows SYSTEM hive placed
     * in the tree at Windows\System32\config\SYSTEM (regf), then NT10's own
     * NTH1 snapshot nt10_hive.sav written by NtFlushKey. */
    (void)nt10_reg_root();
    {
        static const char *cands[] = {
            "Windows\\System32\\config\\SYSTEM",
            "sqlmap\\Windows\\System32\\config\\SYSTEM",
            "nt10_hive.sav",
            "sqlmap\\nt10_hive.sav"
        };
        u8 *hb = 0; u64 hsz = 0;
        int have = 0; const char *src = "";
        for (u32 ci = 0; ci < 4 && !have; ci++) {
            have = nt10_ramfs_read_file(cands[ci], &hb, &hsz);
            if (have) src = cands[ci];
        }
        if (have && hb && hsz) {
            u32 st = nt10_reg_hive_load(hb, hsz);
            kprintf("[reg] hive auto-load source=%s bytes=%llu status=0x%x keys=%u values=%u\n",
                    src, hsz, st, nt10_reg_count_keys(), nt10_reg_count_values());
            kfree(hb);
        } else {
            kprintf("[reg] no hive image in RAMFS; using in-memory seeded registry\n");
        }
    }
}

static void fs_oa_lower(u64 oa, char *out, unsigned cap) {
    u64 us = (oa && user_ptr_ok(oa, 0x30)) ? *(volatile u64 *)(oa + 0x10) : 0;
    u64 buf = (us && user_ptr_ok(us, 0x10)) ? *(volatile u64 *)(us + 8) : 0;
    unsigned len = (us && user_ptr_ok(us, 0x10)) ? *(volatile u16 *)us : 0;
    unsigned n = 0;
    if (!buf || !len || len > 2048 || !user_ptr_ok(buf, len)) { if (cap) out[0] = 0; return; }
    for (unsigned i = 0; i < len / 2 && n + 1 < cap; i++) {
        u16 c = *(volatile u16 *)(buf + (u64)i * 2);
        if (c >= 'A' && c <= 'Z') c = (u16)(c - 'A' + 'a');
        out[n++] = (c < 128) ? (char)c : '?';
    }
    if (cap) out[n] = 0;
}

static u32 fs_oa_lower_w(u64 oa, WCHAR *out, u32 cap) {
    u64 us = (oa && user_ptr_ok(oa, 0x30)) ? *(volatile u64 *)(oa + 0x10) : 0;
    u64 buf = (us && user_ptr_ok(us, 0x10)) ? *(volatile u64 *)(us + 8) : 0;
    unsigned len = (us && user_ptr_ok(us, 0x10)) ? *(volatile u16 *)us : 0;
    u32 n = 0;
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!buf || !len || len > 2048 || !user_ptr_ok(buf, len)) return 0;
    for (unsigned i = 0; i < len / 2 && n + 1 < cap; i++) {
        u16 c = *(volatile u16 *)(buf + (u64)i * 2);
        out[n++] = (WCHAR)c;
    }
    out[n] = 0;
    return n;
}

static int fs_has_suffix(const char *s, const char *suf) {
    unsigned a = 0, b = 0;
    while (s[a]) a++; while (suf[b]) b++;
    if (b > a) return 0;
    for (unsigned i = 0; i < b; i++) if (s[a - b + i] != suf[i]) return 0;
    return 1;
}


/* ---- Round 12: read-only view of entries inside python312.zip ----
 * sqlmap derives data-file paths from __file__, which is a virtual path inside
 * the embedded zip (e.g. C:\Python312\python312.zip\data\xml\...).  The zip is
 * repacked with ZIP_STORED so the kernel can hand out direct pointers to its
 * in-memory bytes without needing an inflate implementation. */
static u32 zr16(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8); }
static u32 zr32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static int zip_norm_rel(const char *in, char *out, unsigned cap) {
    unsigned n = 0;
    while (*in && n + 1 < cap) {
        char c = *in++;
        if (c == '\\') c = '/';
        if (c >= 'A' && c <= 'Z') c += 32;
        out[n++] = c;
    }
    out[n] = 0;
    while (n > 0 && out[n-1] == '/') out[--n] = 0;
    return (int)n;
}
static int zip_find_path(const char *rel, const u8 **data, u64 *size, u32 *attrs) {
    const u8 *z = g_fs_pyzip;
    u64 sz = g_fs_pyzip_size, cd_off = 0;
    u32 cnt = 0, i;
    unsigned rel_len = 0;
    int found_dir = 0;
    while (rel[rel_len]) rel_len++;
    if (!z || sz < 22) return 0;
    {
        u64 min = sz > 65557ULL ? sz - 65557ULL : 0;
        u64 p;
        int ok = 0;
        for (p = sz - 22ULL; ; p--) {
            if (zr32(z + p) == 0x06054b50U) {
                u32 cmt = zr16(z + p + 20);
                if (p + 22ULL + cmt == sz) {
                    cnt = zr16(z + p + 10);
                    cd_off = zr32(z + p + 16);
                    if (cd_off < sz) { ok = 1; break; }
                }
            }
            if (p == min) break;
        }
        if (!ok) return 0;
    }
    if (rel_len == 0) { /* root of archive */
        if (data) *data = 0; if (size) *size = 0; if (attrs) *attrs = FILE_ATTRIBUTE_DIRECTORY;
        return 2;
    }
    {
        u64 p = cd_off;
        for (i = 0; i < cnt && p + 46 <= sz; i++) {
            u32 nlen, elen, clen, method, csize, usize, lho;
            const u8 *nm;
            unsigned k, match = 1;
            if (zr32(z + p) != 0x02014b50U) break;
            method = zr16(z + p + 10);
            csize = zr32(z + p + 20);
            usize = zr32(z + p + 24);
            nlen = zr16(z + p + 28);
            elen = zr16(z + p + 30);
            clen = zr16(z + p + 32);
            lho = zr32(z + p + 42);
            if (p + 46 + nlen > sz) break;
            nm = z + p + 46;
            if (nlen == rel_len) {
                for (k = 0; k < nlen; k++) {
                    u8 c = nm[k];
                    if (c >= 'A' && c <= 'Z') c += 32;
                    if (c != (u8)rel[k]) { match = 0; break; }
                }
                if (match) {
                    u64 doff;
                    if (method != 0) {
                        kprintf("[fs] zip entry %s uses method=%u (expected stored)\n", rel, method);
                        return 0;
                    }
                    if (lho + 30ULL > sz || zr32(z + lho) != 0x04034b50U) return 0;
                    doff = (u64)lho + 30ULL + zr16(z + lho + 26) + zr16(z + lho + 28);
                    if (doff > sz || csize > sz - doff) return 0;
                    if (data) *data = z + doff;
                    if (size) *size = csize;
                    if (attrs) *attrs = FILE_ATTRIBUTE_NORMAL;
                    return 1;
                }
            } else if (nlen > rel_len && nm[rel_len] == '/') {
                for (k = 0; k < rel_len; k++) {
                    u8 c = nm[k];
                    if (c >= 'A' && c <= 'Z') c += 32;
                    if (c != (u8)rel[k]) { match = 0; break; }
                }
                if (match) found_dir = 1;
            }
            p += 46ULL + nlen + elen + clen;
        }
    }
    if (found_dir) {
        if (data) *data = 0; if (size) *size = 0; if (attrs) *attrs = FILE_ATTRIBUTE_DIRECTORY;
        return 2;
    }
    return 0;
}

/* Map "\??\D:\..." / "D:\..." onto the mounted VFAT volume.
 * Round 38: preserve UTF-16 relative paths and directory-entry identifiers. */
static int vfat_d_prefix_w(const WCHAR *w, u32 len)
{
    u32 i = 0;
    if (len >= 4 && w[0] == '\\' &&
        ((w[1] == '?' && w[2] == '?' && w[3] == '\\') ||
         (w[1] == '\\' && w[2] == '?' && w[3] == '\\')))
        i = 4;
    if (i + 2 <= len && (w[i] == 'd' || w[i] == 'D') && w[i + 1] == ':')
        return (int)(i + 2);
    return 0;
}

static int vfat_path_is_d_w(const WCHAR *w, u32 len)
{
    return w && vfat_d_prefix_w(w, len) != 0;
}

static u32 vfat_path_rel_w(const WCHAR *w, u32 len, WCHAR *rel, u32 cap)
{
    u32 i = 0, n = 0;
    int p = vfat_d_prefix_w(w, len);
    if (!p) return 0;
    i = (u32)p;
    while (i < len) {
        WCHAR c = w[i++];
        if (c == '\\' || c == '/') {
            if (n > 0 && rel[n - 1] != '\\') {
                if (n + 1 >= cap) return 0xFFFFFFFFu;
                rel[n++] = '\\';
            }
        } else {
            if (n + 1 >= cap) return 0xFFFFFFFFu;
            rel[n++] = c;
        }
    }
    while (n > 0 && rel[n - 1] == '\\') n--;
    rel[n] = 0;
    return n;
}

static int vfat_fs_lookup_w(const WCHAR *wlow, const char *low, fs_lookup_t *r) {
    WCHAR rel[260];
    u32 rn = 0;
    nt10_vfat_entry ent;
    u32 ost;
    if (!g_vfat_ready) return 0;
    if (!wlow || !wlow[0]) {
        WCHAR tmp[260];
        u32 n = 0;
        if (!low || !low[0]) return 0;
        while (low[n] && n + 1 < 260) {
            WCHAR c = (WCHAR)(u8)low[n];
            if (c >= 'A' && c <= 'Z') c = (WCHAR)(c + 32);
            tmp[n] = c;
            n++;
        }
        tmp[n] = 0;
        return vfat_fs_lookup_w(tmp, low, r);
    }
    {
        u32 wl = 0;
        while (wlow[wl]) wl++;
        if (!vfat_path_is_d_w(wlow, wl)) return 0;
        rn = vfat_path_rel_w(wlow, wl, rel, 260);
    }
    if (rn == 0xFFFFFFFFu) return -1;
    memset(&ent, 0, sizeof(ent));
    ost = nt10_vfat_open_w(&g_vfat_vol, rel, rn, &ent);
    if (ost != 0) {
        char arel[160];
        u32 k = 0;
        for (; k < rn && k + 1 < sizeof(arel); k++)
            arel[k] = (rel[k] >= 32 && rel[k] < 127) ? (char)rel[k] : '?';
        arel[k] = 0;
        kprintf("[vfat] D: open \"%s\" -> status=0x%x\n", arel, ost);
        return -1;
    }
    r->is_vfat = 1;
    r->wvpath_len = rn;
    for (u32 i = 0; i <= rn && i < 260; i++) r->wvpath[i] = rel[i];
    for (u32 i = 0; i < rn && i + 1 < sizeof(r->vpath); i++)
        r->vpath[i] = (rel[i] >= 32 && rel[i] < 127) ? (char)rel[i] : '?';
    r->vpath[(rn < sizeof(r->vpath)) ? rn : sizeof(r->vpath) - 1] = 0;
    r->vfat_slot_off = ent.slot_off;
    {
        u32 fa = (u32)ent.attrs & 0x3Fu;
        if (ent.is_dir) fa |= FILE_ATTRIBUTE_DIRECTORY;
        else if (fa == 0) fa = FILE_ATTRIBUTE_NORMAL;
        r->attrs = fa;
        r->ctime_ft = ent.create_ft;
        r->atime_ft = ent.access_ft;
        r->mtime_ft = ent.write_ft;
    }
    if (ent.is_dir) {
        r->data = 0; r->size = 0; r->heap_data = 0;
        r->is_vfat_dir = 1;
        if (!rn) {
            r->name[0] = 'd'; r->name[1] = ':'; r->name[2] = 0;
        } else {
            WCHAR wb = rel[rn - 1];
            u32 start = rn - 1;
            while (start > 0 && rel[start - 1] != '\\') start--;
            unsigned n = 0;
            for (u32 i = start; i < rn && n < 47; i++) {
                WCHAR c = rel[i];
                if (c >= 'A' && c <= 'Z') c = (WCHAR)(c + 32);
                r->name[n++] = (c >= 32 && c < 127) ? (char)c : '?';
            }
            r->name[n] = 0;
            (void)wb;
        }
        return 1;
    }
    r->is_vfat_dir = 0;
    if (ent.size) {
        u8 *buf = (u8 *)kmalloc(ent.size);
        u32 got = 0;
        if (!buf) return -1;
        if (nt10_vfat_read(&g_vfat_vol, &ent, 0, buf, ent.size, &got) != 0 || got != ent.size) {
            kfree(buf); return -1;
        }
        r->heap_data = buf;
        r->data = buf;
    }
    r->size = ent.size;
    {
        u32 start = rn;
        while (start > 0 && rel[start - 1] != '\\') start--;
        unsigned n = 0;
        for (u32 i = start; i < rn && n < 47; i++) {
            WCHAR c = rel[i];
            if (c >= 'A' && c <= 'Z') c = (WCHAR)(c + 32);
            r->name[n++] = (c >= 32 && c < 127) ? (char)c : '?';
        }
        r->name[n] = 0;
    }
    return 1;
}

static int vfat_fs_lookup(const char *low, fs_lookup_t *r) {
    return vfat_fs_lookup_w(0, low, r);
}

static int fs_lookup_w(const WCHAR *wlow, const char *low, fs_lookup_t *r) {
    const char *base = low;
    for (const char *p = low; *p; p++) if (*p == '\\' || *p == '/') base = p + 1;
    unsigned bn = 0; while (base[bn] && bn < 47) bn++;
    memset(r, 0, sizeof(*r)); r->attrs = FILE_ATTRIBUTE_NORMAL;
    for (unsigned i = 0; i < bn; i++) r->name[i] = base[i];
    if (g_vfat_ready) {
        int vr = vfat_fs_lookup_w(wlow, low, r);
        if (vr > 0) return 1;
        if (vr < 0) return 0;
    }
    if (fs_has_suffix(low, "python312.zip") && g_fs_pyzip) {
        r->data = g_fs_pyzip; r->size = g_fs_pyzip_size; return 1;
    }
    /* Round 12: virtual file paths inside python312.zip (sqlmap data files).
     * Only regular files are exposed: advertising zip sub-directories makes
     * CPython's startup probe take the filesystem path instead of zipimport. */
    if (g_fs_pyzip) {
        const char *p;
        /* find "python312.zip" followed by a path separator */
        for (p = low; *p; p++) {
            if (p[0]=='p' && p[1]=='y' && p[2]=='t' && p[3]=='h' && p[4]=='o' && p[5]=='n' &&
                p[6]=='3' && p[7]=='1' && p[8]=='2' && p[9]=='.' && p[10]=='z' && p[11]=='i' && p[12]=='p' &&
                (p[13]=='\\' || p[13]=='/')) {
                char rel[200];
                const u8 *zd = 0; u64 zs = 0; u32 za = 0;
                int kind;
                zip_norm_rel(p + 14, rel, sizeof(rel));
                kind = zip_find_path(rel, &zd, &zs, &za);
                if (kind == 1) { r->data = zd; r->size = zs; r->attrs = za; return 1; }
                break;
            }
        }
    }
    if ((fs_has_suffix(low, "python312._pth") || fs_has_suffix(low, "python._pth")) && g_fs_pypth) {
        r->data = g_fs_pypth; r->size = g_fs_pypth_size; return 1;
    }
    if (fs_has_suffix(low, "python312.dll") || fs_has_suffix(low, "python.exe") ||
        fs_has_suffix(low, "python3.dll") || fs_has_suffix(low, "vcruntime140.dll") ||
        fs_has_suffix(low, "vcruntime140_1.dll")) return 1;
    /* Round 12: files from the NT10RF01 rootfs archive (PYDs/extra DLLs) */
    {
        const u8 *rdata = 0; u64 rsize = 0;
        if (nt10_rootfs_lookup(low, &rdata, &rsize)) {
            r->data = rdata; r->size = rsize; return 1;
        }
    }
    /* directory C:\Python312 (with or without trailing slash) */
    {
        char tmp[200]; unsigned n = 0;
        while (low[n] && n + 1 < sizeof(tmp)) { tmp[n] = low[n]; n++; }
        while (n > 0 && (tmp[n-1] == '\\' || tmp[n-1] == '/')) n--;
        tmp[n] = 0;
        if (fs_has_suffix(tmp, "python312") && !fs_has_suffix(tmp, ".dll")) {
            r->attrs = FILE_ATTRIBUTE_DIRECTORY; return 1;
        }
    }
    return 0;
}

static int fs_lookup(const char *low, fs_lookup_t *r) {
    WCHAR tmp[260];
    u32 n = 0;
    if (low) {
        while (low[n] && n + 1 < 260) { tmp[n] = (WCHAR)(u8)low[n]; n++; }
    }
    tmp[n] = 0;
    return fs_lookup_w(tmp, low, r);
}

static u64 fs_handle_new(const fs_lookup_t *r) {
    for (u32 i = 0; i < FS_MAX; i++) {
        if (!g_fs_entries[i].used) {
            g_fs_entries[i].used = 1;
            g_fs_entries[i].data = r->data;
            g_fs_entries[i].size = r->size;
            g_fs_entries[i].pos = 0;
            g_fs_entries[i].dir_index = 0;
            g_fs_entries[i].attrs = r->attrs;
            g_fs_entries[i].ctime_ft = r->ctime_ft;
            g_fs_entries[i].atime_ft = r->atime_ft;
            g_fs_entries[i].mtime_ft = r->mtime_ft;
            g_fs_entries[i].is_vfat = r->is_vfat;
            g_fs_entries[i].is_vfat_dir = r->is_vfat_dir;
            g_fs_entries[i].delete_pending = 0;
            g_fs_entries[i].wvpath_len = r->wvpath_len;
            for (u32 k = 0; k < 260; k++) g_fs_entries[i].wvpath[k] = r->wvpath[k];
            g_fs_entries[i].vfat_slot_off = r->vfat_slot_off;
            {
                u32 k;
                for (k = 0; k + 1 < sizeof(r->vpath) && r->vpath[k]; k++)
                    g_fs_entries[i].vpath[k] = r->vpath[k];
                g_fs_entries[i].vpath[k] = 0;
            }
            g_fs_entries[i].heap_data = r->heap_data;
            for (u32 k = 0; k < 47 && k < sizeof(r->name); k++) g_fs_entries[i].name[k] = r->name[k];
            return FS_HANDLE_BASE + (u64)i * 4;
        }
    }
    return 0;
}

static fs_entry_t *fs_handle_get(u64 h) {
    if (h < FS_HANDLE_BASE) return 0;
    u64 idx = (h - FS_HANDLE_BASE) / 4;
    if ((h - FS_HANDLE_BASE) % 4 || idx >= FS_MAX) return 0;
    return g_fs_entries[idx].used ? &g_fs_entries[idx] : 0;
}

static int fs_handle_query_name(u64 h, char *out, u32 cap) {
    fs_entry_t *e = fs_handle_get(h);
    if (!e) return 0;
    if (cap) {
        u32 i = 0;
        for (; i + 1 < cap && e->name[i]; i++) out[i] = e->name[i];
        out[i] = 0;
    }
    return 1;
}

static void fs_iosb(u64 iosb, u64 status, u64 info) {
    if (iosb && user_ptr_ok(iosb, 0x10)) {
        *(volatile u64 *)iosb = status;
        *(volatile u64 *)(iosb + 8) = info;
    }
}


static u64 sys_query_directory_file_io(u64 handle, u64 iosb, u64 info, u64 len,
                                        u64 cls64, u64 single_entry, u64 fname_ustr, u64 restart_flag) {
    u32 cls = (u32)cls64;
    u8 restart = (u8)(restart_flag ? 1 : 0);
    u8 single = (u8)(single_entry ? 1 : 0);
    void *fo = nt10_io_file_from_handle(handle);
    u32 ulen = (u32)len;
    if (!fo) return NT_STATUS_INVALID_HANDLE;
    if (!info || ulen == 0) return NT_STATUS_INVALID_PARAMETER;
    if (ulen > 0x100000) ulen = 0x100000;
    if (!user_ptr_ok(info, ulen)) return NT_STATUS_ACCESS_VIOLATION;
    char pat[160]; u32 patlen = 0;
    if (fname_ustr) {
        u16 uslen = 0; u64 usbuf = 0;
        if (user_ptr_ok(fname_ustr, 0x10)) {
            uslen = *(volatile u16 *)fname_ustr;
            usbuf = *(volatile u64 *)(fname_ustr + 8);
        }
        if (uslen && usbuf && user_ptr_ok(usbuf, uslen)) {
            u32 n = uslen / 2; if (n > 159) n = 159;
            for (u32 i = 0; i < n; i++) pat[i] = (char)(*(volatile u16 *)(usbuf + i * 2) & 0x7F);
            pat[n] = 0; patlen = n;
        }
    }
    u32 done = 0;
    int st = (int)nt10_io_query_directory_ex(fo, cls, (void *)info, ulen, patlen ? pat : 0, patlen,
                                             &done, restart, single);
    fs_iosb(iosb, (u64)(u32)st, st >= 0 ? (u64)done : 0);
    if ((u32)st != 0x80000006u)
        kprintf("[fs/io] QueryDirectory handle=0x%llx class=%u len=%u restart=%u single=%u -> status=0x%x done=%u\n",
                handle, cls, ulen, restart, single, (u32)st, done);
    return (u64)(u32)st;
}

/* Round 38: NtCreateFile on the mounted D: VFAT volume.  Supports
 * FILE_SUPERSEDE/OPEN/CREATE/OPEN_IF/OVERWRITE/OVERWRITE_IF and basic
 * directory/non-directory options, returning a legacy fs handle. */
static u64 sys_create_file_vfat(const WCHAR *wlow, u32 wlen, const char *nm,
                                u64 access, u64 disp, u64 opts, u64 out_ptr, u64 iosb) {
    WCHAR rel[260];
    u32 rn, ost, st = 0;
    int exists, want_dir = (opts & 0x1) ? 1 : 0;
    int non_dir = (opts & 0x40) ? 1 : 0;
    nt10_vfat_entry ent;
    u64 create_info = 1;
    rn = vfat_path_rel_w(wlow, wlen, rel, 260);
    if (rn == 0xFFFFFFFFu) {
        fs_iosb(iosb, NT_STATUS_OBJECT_NAME_NOT_FOUND, 0);
        return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    }
    ost = nt10_vfat_open_w(&g_vfat_vol, rel, rn, &ent);
    exists = (ost == 0);
    if (!exists && ost != NT_STATUS_OBJECT_NAME_NOT_FOUND) {
        fs_iosb(iosb, ost, 0);
        return ost;
    }
    /* FAT read-only attribute: data-modifying opens/truncations are denied;
     * attribute/delete access (used to clear read-only) stays allowed. */
    if (exists && !ent.is_dir && (ent.attrs & 0x01u) &&
        (((u32)access & (0x2u | 0x4u | 0x40000000u)) ||
         (u32)disp == 0 || (u32)disp == 4 || (u32)disp == 5)) {
        fs_iosb(iosb, NT_STATUS_ACCESS_DENIED, 0);
        kprintf("[vfat] CreateFile \"%s\" on read-only file -> ACCESS_DENIED (access=0x%llx disp=%llu)\n",
                nm, access, disp);
        return NT_STATUS_ACCESS_DENIED;
    }
    switch ((u32)disp) {
    case 0: /* FILE_SUPERSEDE */
        if (exists) {
            if (ent.is_dir) st = NT_STATUS_FILE_IS_A_DIRECTORY;
            else if (want_dir) st = NT_STATUS_NOT_A_DIRECTORY;
            else { st = nt10_vfat_truncate(&g_vfat_vol, rel, rn, 0); create_info = 0; }
        } else {
            st = nt10_vfat_create(&g_vfat_vol, rel, rn, want_dir ? 1 : 0, 0x20);
            create_info = 2;
        }
        break;
    case 1: /* FILE_OPEN */
        if (!exists) st = NT_STATUS_OBJECT_NAME_NOT_FOUND;
        break;
    case 2: /* FILE_CREATE */
        if (exists) st = NT_STATUS_OBJECT_NAME_COLLISION;
        else {
            st = nt10_vfat_create(&g_vfat_vol, rel, rn, want_dir ? 1 : 0, 0x20);
            create_info = 2;
        }
        break;
    case 3: /* FILE_OPEN_IF */
        if (!exists) {
            st = nt10_vfat_create(&g_vfat_vol, rel, rn, want_dir ? 1 : 0, 0x20);
            create_info = 2;
        }
        break;
    case 4: /* FILE_OVERWRITE */
        if (!exists) st = NT_STATUS_OBJECT_NAME_NOT_FOUND;
        else if (ent.is_dir) st = NT_STATUS_FILE_IS_A_DIRECTORY;
        else if (want_dir) st = NT_STATUS_NOT_A_DIRECTORY;
        else { st = nt10_vfat_truncate(&g_vfat_vol, rel, rn, 0); create_info = 4; }
        break;
    case 5: /* FILE_OVERWRITE_IF */
        if (exists) {
            if (ent.is_dir) st = NT_STATUS_FILE_IS_A_DIRECTORY;
            else if (want_dir) st = NT_STATUS_NOT_A_DIRECTORY;
            else { st = nt10_vfat_truncate(&g_vfat_vol, rel, rn, 0); create_info = 4; }
        } else {
            st = nt10_vfat_create(&g_vfat_vol, rel, rn, want_dir ? 1 : 0, 0x20);
            create_info = 2;
        }
        break;
    default:
        st = NT_STATUS_INVALID_PARAMETER;
        break;
    }
    if (!st) {
        ost = nt10_vfat_open_w(&g_vfat_vol, rel, rn, &ent);
        if (ost) st = ost;
        else if (want_dir && !ent.is_dir) st = NT_STATUS_NOT_A_DIRECTORY;
        else if (non_dir && ent.is_dir) st = NT_STATUS_FILE_IS_A_DIRECTORY;
    }
    if (st) {
        fs_iosb(iosb, st, 0);
        kprintf("[vfat] CreateFile \"%s\" disp=%llu opts=0x%llx -> status=0x%x\n",
                nm, disp, opts, (u32)st);
        return (u64)st;
    }
    {
        fs_lookup_t r;
        if (!fs_lookup_w(wlow, "", &r)) {
            fs_iosb(iosb, NT_STATUS_OBJECT_NAME_NOT_FOUND, 0);
            return NT_STATUS_OBJECT_NAME_NOT_FOUND;
        }
        {
            u64 h = fs_handle_new(&r);
            if (!h) { fs_iosb(iosb, NT_STATUS_NO_MEMORY, 0); return NT_STATUS_NO_MEMORY; }
            *(volatile u64 *)out_ptr = h;
            fs_iosb(iosb, NT_STATUS_SUCCESS, create_info);
            kprintf("[vfat] CreateFile \"%s\" disp=%llu opts=0x%llx -> handle=0x%llx size=%llu info=%llu\n",
                    nm, disp, opts, h, r.size, create_info);
            return NT_STATUS_SUCCESS;
        }
    }
}

static u64 sys_create_file(u64 out_ptr, u64 access, u64 oa, u64 iosb, u64 alloc_size, u64 attrs) {
    char nm[160], low[200]; fs_lookup_t r;
    WCHAR wlow[260];
    u32 wlow_len;
    u64 share = 7, disp = 3, opts = 0x60;
    u64 ea_buf = 0; u32 ea_len = 0;
    (void)alloc_size;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    sys_get_oa_name(oa, nm, sizeof(nm));
    fs_oa_lower(oa, low, sizeof(low));
    wlow_len = fs_oa_lower_w(oa, wlow, 260);
    {
        u64 ursp = g_syscall_user_rsp;
        if (ursp) {
            /* ShareAccess/CreateDisposition/CreateOptions are 32-bit ULONGs:
             * the Win32 wrappers only write the low dword of each stack slot,
             * leaving stale stack garbage in the upper dword. */
            share = (u32)*(volatile u64 *)(ursp + 0x38);
            disp  = (u32)*(volatile u64 *)(ursp + 0x40);
            opts  = (u32)*(volatile u64 *)(ursp + 0x48);
            ea_buf = *(volatile u64 *)(ursp + 0x50);
            ea_len = (u32)*(volatile u64 *)(ursp + 0x58);
        }
    }
    if (ea_len) {
        if (!ea_buf || ea_len > 0x10000 || !user_ptr_ok(ea_buf, ea_len)) {
            fs_iosb(iosb, NT_STATUS_ACCESS_VIOLATION, 0);
            return NT_STATUS_ACCESS_VIOLATION;
        }
    }
    if (g_vfat_ready && vfat_path_is_d_w(wlow, wlow_len))
        return sys_create_file_vfat(wlow, wlow_len, nm, access, disp, opts, out_ptr, iosb);
    /* ReactOS-ported I/O manager (RAMFS volume) first; fall back to the legacy
     * Python-suffix mini FS for paths the new stack does not own. */
    if (low[0]) {
        u64 ih = 0, cinfo = 0;
        int ist = nt10_io_sys_create_ea(low, access, share, disp, opts, attrs,
                                        (const void *)ea_buf, ea_len, &ih, &cinfo);
        if (ist == 0 && ih) {
            *(volatile u64 *)out_ptr = ih;
            fs_iosb(iosb, NT_STATUS_SUCCESS, 1);
            kprintf("[fs/io] CreateFile \"%s\" -> io handle=0x%llx (create_info=%llu)\n", nm, ih, cinfo);
            return NT_STATUS_SUCCESS;
        }
        if (ist != (int)0xC0000034 && ist != (int)0xC000003Au) {
            fs_iosb(iosb, (u64)(u32)ist, 0);
            kprintf("[fs/io] CreateFile \"%s\" -> status=0x%x\n", nm, (u32)ist);
            return (u64)(u32)ist;
        }
    }
    if (!fs_lookup_w(wlow, low, &r)) {
        kprintf("[fs] CreateFile \"%s\" -> NOT FOUND\n", nm);
        fs_iosb(iosb, NT_STATUS_OBJECT_NAME_NOT_FOUND, 0);
        return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    }
    {
        u64 h = fs_handle_new(&r);
        if (!h) { fs_iosb(iosb, NT_STATUS_NO_MEMORY, 0); return NT_STATUS_NO_MEMORY; }
        *(volatile u64 *)out_ptr = h;
        fs_iosb(iosb, NT_STATUS_SUCCESS, 1);
        kprintf("[fs] CreateFile \"%s\" -> handle=0x%llx size=%llu attrs=0x%x\n", nm, h, r.size, r.attrs);
        return NT_STATUS_SUCCESS;
    }
}

static void fs_vfat_refresh(fs_entry_t *e) {
    nt10_vfat_entry fe;
    if (!e || !e->is_vfat) return;
    if (nt10_vfat_open_w(&g_vfat_vol, e->wvpath, e->wvpath_len, &fe) == 0) {
        u32 fa = (u32)fe.attrs & 0x3Fu;
        if (fe.is_dir) fa |= FILE_ATTRIBUTE_DIRECTORY;
        else if (fa == 0) fa = FILE_ATTRIBUTE_NORMAL;
        e->size = fe.size;
        e->vfat_slot_off = fe.slot_off;
        e->attrs = fa;
        e->ctime_ft = fe.create_ft;
        e->atime_ft = fe.access_ft;
        e->mtime_ft = fe.write_ft;
    }
}

static u64 sys_query_information_file(u64 handle, u64 iosb, u64 info, u64 len, u64 cls64) {
    u32 cls = (u32)cls64;
    fs_entry_t *e = fs_handle_get(handle);
    u64 n = 0;
    if (!info || !user_ptr_ok(info, len ? len : 1)) return NT_STATUS_ACCESS_VIOLATION;
    if (io_handle_is_new(handle)) {
        void *fo = nt10_io_file_from_handle(handle);
        if (!fo) return NT_STATUS_INVALID_HANDLE;
        u32 done = 0;
        int ist = nt10_io_query_info(fo, cls, (void *)info, (u32)len, &done);
        if (ist == (int)0xC00000BB) ist = (int)0xC0000002;
        fs_iosb(iosb, (u64)(u32)ist, (u64)done);
        if (ist != 0)
            kprintf("[fs/io] QueryInformationFile handle=0x%llx class=%u len=%llu -> status=0x%x info=%u\n",
                    handle, cls, len, (u32)ist, done);
        return (u64)(u32)ist;
    }
    if (!e) {
        /* Std handles (stdin/stdout/stderr) and other non-FS handles still get
         * queried by ucrt / CPython (e.g. FileAllInformation to check seekability). */
        static fs_entry_t dummy;
        dummy.used = 1; dummy.data = 0; dummy.size = 0; dummy.pos = 0; dummy.attrs = FILE_ATTRIBUTE_NORMAL;
        dummy.name[0] = 0;
        if (cls == 4 || cls == 5 || cls == 6 || cls == 14 || cls == 18 || cls == 59) e = &dummy;
        else {
            kprintf("[fs] NtQueryInformationFile unhandled handle=0x%llx class=%llu len=%llu\n", handle, cls, len);
            return NT_STATUS_INVALID_HANDLE;
        }
    }
    if (e && e->is_vfat) fs_vfat_refresh(e);
    switch (cls) {
    case 4: /* FileBasicInformation */
        if (len < 40) return NT_STATUS_INFO_LENGTH_MISMATCH;
        memset((void *)info, 0, 40);
        {
            u64 ct = e->ctime_ft ? e->ctime_ft : 0x01D0000000000000ULL;
            u64 at = e->atime_ft ? e->atime_ft : 0x01D0000000000000ULL;
            u64 wt = e->mtime_ft ? e->mtime_ft : 0x01D0000000000000ULL;
            *(volatile u64 *)(info + 0) = ct;
            *(volatile u64 *)(info + 8) = at;
            *(volatile u64 *)(info + 16) = wt;
            *(volatile u64 *)(info + 24) = wt;
        }
        *(volatile u32 *)(info + 32) = e->attrs;
        n = 40; break;
    case 5: /* FileStandardInformation */
        if (len < 24) return NT_STATUS_INFO_LENGTH_MISMATCH;
        memset((void *)info, 0, 24);
        *(volatile u64 *)(info + 0) = (e->size + 0xFFFULL) & ~0xFFFULL;
        *(volatile u64 *)(info + 8) = e->size;
        *(volatile u32 *)(info + 16) = 1;
        *(volatile u8 *)(info + 20) = 0;
        *(volatile u8 *)(info + 21) = (e->attrs & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        n = 24; break;
    case 6: /* FileInternalInformation */
        if (len < 8) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (e->is_vfat && e->vfat_slot_off)
            *(volatile u64 *)info = (e->vfat_slot_off / 32ULL) + 1ULL;
        else
            *(volatile u64 *)info = 1;
        n = 8; break;
    case 9: /* FileNameInformation */
        if (e->is_vfat) {
            WCHAR full[300];
            u32 p = 0, total, chars = 0;
            static const WCHAR pre[] = {'\\','?','?','\\','D',':','\\'};
            for (u32 i = 0; i < 7; i++) full[p++] = pre[i];
            for (u32 i = 0; i < e->wvpath_len && i < 259 && p + 1 < 300; i++)
                full[p++] = e->wvpath[i];
            total = 4 + (p + 1) * 2;
            if (len < 4) return NT_STATUS_INFO_LENGTH_MISMATCH;
            *(volatile u32 *)info = p * 2;
            for (u32 i = 0; i < p && 4 + (u64)(i + 1) * 2 <= len; i++) {
                *(volatile u16 *)(info + 4 + (u64)i * 2) = (u16)full[i];
                chars++;
            }
            n = 4 + (u64)chars * 2;
            if (len < total) {
                fs_iosb(iosb, NT_STATUS_BUFFER_TOO_SMALL, total);
                return NT_STATUS_BUFFER_TOO_SMALL;
            }
        } else {
            char full[200]; u32 p = 0;
            const char *pre = "\\Python312\\";
            u32 total; u32 chars = 0;
            while (pre[p]) { full[p] = pre[p]; p++; }
            for (u32 i = 0; e->name[i] && p < 190; i++) full[p++] = e->name[i];
            full[p] = 0;
            total = 4 + (p + 1) * 2;
            if (len < 4) return NT_STATUS_INFO_LENGTH_MISMATCH;
            *(volatile u32 *)info = p * 2;
            for (u32 i = 0; i < p && 4 + (i + 1) * 2 <= len; i++) {
                *(volatile u16 *)(info + 4 + (u64)i * 2) = (u16)(u8)full[i];
                chars++;
            }
            n = 4 + (u64)chars * 2;
            if (len < total) { fs_iosb(iosb, NT_STATUS_BUFFER_TOO_SMALL, total); return NT_STATUS_BUFFER_TOO_SMALL; }
        }
        break;
    case 14: /* FilePositionInformation */
        if (len < 8) return NT_STATUS_INFO_LENGTH_MISMATCH;
        *(volatile u64 *)info = e->pos;
        n = 8; break;
    case 59: /* FileIdInformation */
        if (len < 24) return NT_STATUS_INFO_LENGTH_MISMATCH;
        memset((void *)info, 0, 24);
        if (e->is_vfat) {
            u64 fid = (e->vfat_slot_off / 32ULL) + 1ULL;
            u64 serial = 0;
            if (g_vfat_ready && g_vfat_img) {
                u32 off = (g_vfat_vol.fat_type == 32) ? 67 : 39;
                if ((u64)off + 4 <= g_vfat_vol.size) {
                    serial = (u64)g_vfat_img[off] | ((u64)g_vfat_img[off+1] << 8) |
                             ((u64)g_vfat_img[off+2] << 16) | ((u64)g_vfat_img[off+3] << 24);
                }
            }
            *(volatile u64 *)(info + 0) = serial;
            *(volatile u64 *)(info + 8) = fid;
            *(volatile u64 *)(info + 16) = 0;
        } else {
            *(volatile u64 *)(info + 0) = 0x1234ABCDULL;
            *(volatile u64 *)(info + 8) = 0x1122334455667788ULL;
            *(volatile u64 *)(info + 16) = 1;
        }
        n = 24; break;
    case 18: /* FileAllInformation */
        if (len < 0x68) return NT_STATUS_INFO_LENGTH_MISMATCH;
        memset((void *)info, 0, 0x68);
        {
            u64 ct = e->ctime_ft ? e->ctime_ft : 0x01D0000000000000ULL;
            u64 at = e->atime_ft ? e->atime_ft : 0x01D0000000000000ULL;
            u64 wt = e->mtime_ft ? e->mtime_ft : 0x01D0000000000000ULL;
            *(volatile u64 *)(info + 0) = ct;
            *(volatile u64 *)(info + 8) = at;
            *(volatile u64 *)(info + 16) = wt;
            *(volatile u64 *)(info + 24) = wt;
        }
        *(volatile u32 *)(info + 32) = e->attrs;
        *(volatile u64 *)(info + 40) = (e->size + 0xFFFULL) & ~0xFFFULL;
        *(volatile u64 *)(info + 48) = e->size;
        *(volatile u32 *)(info + 56) = 1;
        *(volatile u8 *)(info + 60) = 0;
        *(volatile u8 *)(info + 61) = (e->attrs & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
        *(volatile u64 *)(info + 64) = 1;
        *(volatile u32 *)(info + 72) = 0;
        *(volatile u32 *)(info + 76) = 0;
        *(volatile u64 *)(info + 80) = e->pos;
        *(volatile u32 *)(info + 88) = 0;
        *(volatile u32 *)(info + 92) = 0;
        *(volatile u32 *)(info + 96) = 0;
        n = 0x68; break;
    case 16: /* FileModeInformation */
        if (len < 4) return NT_STATUS_INFO_LENGTH_MISMATCH;
        *(volatile u32 *)info = 0;
        n = 4; break;
    case 17: /* FileAlignmentInformation */
        if (len < 4) return NT_STATUS_INFO_LENGTH_MISMATCH;
        *(volatile u32 *)info = 0;
        n = 4; break;
    case 34: /* FileNetworkOpenInformation */
        if (len < 56) return NT_STATUS_INFO_LENGTH_MISMATCH;
        memset((void *)info, 0, 56);
        {
            u64 ct = e->ctime_ft ? e->ctime_ft : 0x01D0000000000000ULL;
            u64 at = e->atime_ft ? e->atime_ft : 0x01D0000000000000ULL;
            u64 wt = e->mtime_ft ? e->mtime_ft : 0x01D0000000000000ULL;
            *(volatile u64 *)(info + 0) = ct;
            *(volatile u64 *)(info + 8) = at;
            *(volatile u64 *)(info + 16) = wt;
            *(volatile u64 *)(info + 24) = wt;
            *(volatile u64 *)(info + 32) = (e->size + 4095ULL) & ~4095ULL;
            *(volatile u64 *)(info + 40) = e->size;
            *(volatile u32 *)(info + 48) = e->attrs;
            *(volatile u32 *)(info + 52) = 0;
        }
        n = 56; break;
    case 35: /* FileAttributeTagInformation */
        if (len < 8) return NT_STATUS_INFO_LENGTH_MISMATCH;
        *(volatile u32 *)(info + 0) = e->attrs;
        *(volatile u32 *)(info + 4) = 0; /* no reparse tag */
        n = 8; break;
    default:
        kprintf("[fs] QueryInformationFile handle=0x%llx class=%llu len=%llu -> NOT_IMPLEMENTED\n", handle, cls, len);
        return NT_STATUS_NOT_IMPLEMENTED;
    }
    fs_iosb(iosb, NT_STATUS_SUCCESS, n);
    return NT_STATUS_SUCCESS;
}

static u64 sys_set_information_file(u64 handle, u64 iosb, u64 info, u64 len, u64 cls64) {
    u32 cls = (u32)cls64;
    fs_entry_t *e = fs_handle_get(handle);
    if ((cls == 30 || cls == 61) && handle >= 1 && handle <= 64 && !io_handle_is_new(handle)) {
        if (!info || len < 16 || !user_ptr_ok(info, 16)) return NT_STATUS_INFO_LENGTH_MISMATCH;
        u64 port = *(volatile u64 *)info;
        u64 key = *(volatile u64 *)(info + 8);
        u32 bst = nt10_kobj_iocp_bind_file(handle, port, key);
        fs_iosb(iosb, (u64)bst, 0);
        return (u64)bst;
    }
    if (io_handle_is_new(handle)) {
        void *fo = nt10_io_file_from_handle(handle);
        if (!fo) return NT_STATUS_INVALID_HANDLE;
        if (info && len && !user_ptr_ok(info, len > 0x10000 ? 0x10000 : len)) return NT_STATUS_ACCESS_VIOLATION;
        if (cls == 30 || cls == 61) { /* FileCompletionInformation / FileReplaceCompletionInformation */
            if (!info || len < 16 || !user_ptr_ok(info, 16)) return NT_STATUS_INFO_LENGTH_MISMATCH;
            u64 port = *(volatile u64 *)info;
            u64 key = *(volatile u64 *)(info + 8);
            u32 bst = nt10_kobj_iocp_bind_file(handle, port, key);
            fs_iosb(iosb, (u64)bst, 0);
            kprintf("[fs/io] SetInformationFile handle=0x%llx class=%u CompletionPort=0x%llx Key=0x%llx -> status=0x%x\n",
                    handle, cls, port, key, bst);
            return (u64)bst;
        }
        int ist = nt10_io_set_info(fo, cls, (void *)info, (u32)(len > 0x10000 ? 0x10000 : len));
        if (ist == (int)0xC00000BB) ist = (int)0xC0000002;
        fs_iosb(iosb, (u64)(u32)ist, 0);
        kprintf("[fs/io] SetInformationFile handle=0x%llx class=%u len=%llu -> status=0x%x\n",
                handle, cls, len, (u32)ist);
        return (u64)(u32)ist;
    }
    if (cls == 14 && e && info && user_ptr_ok(info, 8) && len >= 8) {
        e->pos = *(volatile u64 *)info;
        fs_iosb(iosb, NT_STATUS_SUCCESS, 0);
        return NT_STATUS_SUCCESS;
    }
    if (cls == 14 && !e) { /* console/std handles: position is not meaningful */
        fs_iosb(iosb, NT_STATUS_SUCCESS, 0);
        return NT_STATUS_SUCCESS;
    }
    if ((cls == 13 || cls == 64) && e) { /* FileDispositionInformation(Ex) */
        u8 del;
        if (cls == 13) {
            if (!info || len < 1 || !user_ptr_ok(info, 1)) return NT_STATUS_INFO_LENGTH_MISMATCH;
            del = (*(volatile u8 *)info) ? 1 : 0;
        } else {
            u32 flags;
            if (!info || len < 4 || !user_ptr_ok(info, 4)) return NT_STATUS_INFO_LENGTH_MISMATCH;
            flags = *(volatile u32 *)info;
            del = (flags & 1u) ? 1 : 0; /* FILE_DISPOSITION_FLAG_DELETE */
            if (del && e->is_vfat && (e->attrs & 0x01u) && !(flags & 0x10u)) {
                fs_iosb(iosb, NT_STATUS_ACCESS_DENIED, 0);
                return NT_STATUS_ACCESS_DENIED;
            }
        }
        if (e->is_vfat) {
            if (cls == 13 && del && (e->attrs & 0x01u)) {
                fs_iosb(iosb, NT_STATUS_ACCESS_DENIED, 0);
                return NT_STATUS_ACCESS_DENIED;
            }
            if (del && e->is_vfat_dir) {
                int empty = 1;
                u32 dst = nt10_vfat_dir_is_empty(&g_vfat_vol, e->wvpath, e->wvpath_len, &empty);
                if (dst) { fs_iosb(iosb, dst, 0); return dst; }
                if (!empty) {
                    fs_iosb(iosb, NT_STATUS_DIRECTORY_NOT_EMPTY, 0);
                    kprintf("[vfat] Delete directory \"%s\" -> DIRECTORY_NOT_EMPTY\n", e->vpath);
                    return NT_STATUS_DIRECTORY_NOT_EMPTY;
                }
            }
            e->delete_pending = del;
            kprintf("[vfat] SetDisposition(Ex) \"%s\" delete=%u%s\n", e->vpath, (unsigned)del,
                    (cls == 64) ? " [class64]" : "");
        }
        fs_iosb(iosb, NT_STATUS_SUCCESS, 0);
        return NT_STATUS_SUCCESS;
    }
    if (cls == 4 && e) { /* FileBasicInformation */
        if (!info || len < 40 || !user_ptr_ok(info, 40)) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (e->is_vfat) {
            u32 attr = *(volatile u32 *)(info + 32);
            u64 ct = *(volatile u64 *)(info + 0);
            u64 at = *(volatile u64 *)(info + 8);
            u64 wt = *(volatile u64 *)(info + 16);
            u32 mask = 0, st = 0;
            if (attr) {
                st = nt10_vfat_set_attrs(&g_vfat_vol, e->wvpath, e->wvpath_len, attr);
                if (st) { fs_iosb(iosb, st, 0); return st; }
            }
            if (ct && ct != ~0ULL) mask |= NT10_VFAT_TIME_CREATE;
            if (at && at != ~0ULL) mask |= NT10_VFAT_TIME_ACCESS;
            if (wt && wt != ~0ULL) mask |= NT10_VFAT_TIME_WRITE;
            if (mask) {
                st = nt10_vfat_set_times(&g_vfat_vol, e->wvpath, e->wvpath_len,
                                         mask, ct, at, wt);
                if (st) { fs_iosb(iosb, st, 0); return st; }
            }
            fs_vfat_refresh(e);
            kprintf("[vfat] SetBasicInfo \"%s\" attrs=0x%x mask=%u -> attrs=0x%x\n",
                    e->vpath, attr, mask, e->attrs);
        }
        fs_iosb(iosb, NT_STATUS_SUCCESS, 0);
        return NT_STATUS_SUCCESS;
    }
    if (cls == 19 && e) { /* FileAllocationInformation */
        if (!info || len < 8 || !user_ptr_ok(info, 8)) return NT_STATUS_INFO_LENGTH_MISMATCH;
        /* FAT has no separate allocation size: clusters follow EOF, which is
         * adjusted by FileEndOfFileInformation. Accept without shrinking data. */
        if (e->is_vfat)
            kprintf("[vfat] SetAllocation \"%s\" size=%llu (FAT allocation follows EOF)\n",
                    e->vpath, *(volatile u64 *)info);
        fs_iosb(iosb, NT_STATUS_SUCCESS, 0);
        return NT_STATUS_SUCCESS;
    }
    if (cls == 20 && e) { /* FileEndOfFileInformation */
        if (!info || len < 8 || !user_ptr_ok(info, 8)) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (e->is_vfat) {
            u64 ns = *(volatile u64 *)info;
            u32 st = nt10_vfat_truncate(&g_vfat_vol, e->wvpath, e->wvpath_len, ns);
            if (st) { fs_iosb(iosb, st, 0); return st; }
            e->size = ns;
            if (e->heap_data) { kfree(e->heap_data); e->heap_data = 0; e->data = 0; }
            fs_iosb(iosb, NT_STATUS_SUCCESS, 0);
            kprintf("[vfat] SetEndOfFile \"%s\" -> size=%llu\n", e->vpath, ns);
            return NT_STATUS_SUCCESS;
        }
        fs_iosb(iosb, NT_STATUS_SUCCESS, 0);
        return NT_STATUS_SUCCESS;
    }
    if (cls == 10 && e && e->is_vfat) { /* FileRenameInformation */
        WCHAR newname[260], rel[260];
        u32 nlen = 0, rn = 0, st;
        u32 fnlen;
        u64 rootdir;
        int replace;
        if (!info || len < 20 || !user_ptr_ok(info, (len > 0x10000) ? 0x10000 : len))
            return NT_STATUS_INFO_LENGTH_MISMATCH;
        replace = (*(volatile u8 *)info) ? 1 : 0;
        rootdir = *(volatile u64 *)(info + 8);
        fnlen = *(volatile u32 *)(info + 16);
        (void)rootdir;
        if ((fnlen & 1u) || (u64)fnlen > len - 20 || fnlen / 2 > 259 || !user_ptr_ok(info + 20, fnlen))
            return NT_STATUS_INFO_LENGTH_MISMATCH;
        nlen = fnlen / 2;
        for (u32 i = 0; i < nlen; i++)
            newname[i] = (WCHAR)*(volatile u16 *)(info + 20 + (u64)i * 2);
        newname[nlen] = 0;
        {
            int is_abs = 0;
            if (nlen >= 4 && newname[0] == '\\' && newname[1] == '?' && newname[2] == '?' && newname[3] == '\\') is_abs = 1;
            if (nlen >= 4 && newname[0] == '\\' && newname[1] == '\\' && newname[2] == '?' && newname[3] == '\\') is_abs = 1;
            if (nlen >= 2 && (newname[0] == 'd' || newname[0] == 'D') && newname[1] == ':') is_abs = 1;
            if (is_abs) {
                rn = vfat_path_rel_w(newname, nlen, rel, 260);
                if (rn == 0xFFFFFFFFu) return NT_STATUS_INVALID_PARAMETER;
            } else if (newname[0] == '\\' || newname[0] == '/') {
                u32 k = 0;
                while (k < nlen && (newname[k] == '\\' || newname[k] == '/')) k++;
                while (k < nlen && rn + 1 < 260) {
                    WCHAR c = newname[k++];
                    if (c == '/' || c == '\\') {
                        if (rn > 0 && rel[rn - 1] != '\\') rel[rn++] = '\\';
                    } else rel[rn++] = c;
                }
                while (rn > 0 && rel[rn - 1] == '\\') rn--;
                rel[rn] = 0;
            } else {
                int has_sep = 0;
                for (u32 i = 0; i < nlen; i++) if (newname[i] == '\\' || newname[i] == '/') has_sep = 1;
                if (has_sep) {
                    for (u32 i = 0; i < nlen && rn + 1 < 260; i++) {
                        WCHAR c = newname[i];
                        if (c == '/') c = '\\';
                        if (c == '\\' && rn > 0 && rel[rn - 1] == '\\') continue;
                        if (rn == 0 && c == '\\') continue;
                        rel[rn++] = c;
                    }
                    while (rn > 0 && rel[rn - 1] == '\\') rn--;
                    rel[rn] = 0;
                } else {
                    u32 last = 0xFFFFFFFFu;
                    for (u32 i = 0; i < e->wvpath_len; i++) if (e->wvpath[i] == '\\') last = i;
                    if (last != 0xFFFFFFFFu) {
                        for (u32 i = 0; i <= last && rn + 1 < 260; i++) rel[rn++] = e->wvpath[i];
                    }
                    for (u32 i = 0; i < nlen && rn + 1 < 260; i++) rel[rn++] = newname[i];
                    rel[rn] = 0;
                }
            }
        }
        if (rn == 0 || rn > 255) return NT_STATUS_INVALID_PARAMETER;
        {
            char oldnm[160];
            unsigned oi;
            for (oi = 0; oi + 1 < sizeof(oldnm) && e->vpath[oi]; oi++) oldnm[oi] = e->vpath[oi];
            oldnm[oi] = 0;
        st = nt10_vfat_rename(&g_vfat_vol, e->wvpath, e->wvpath_len, rel, rn, replace);
        if (st) {
            fs_iosb(iosb, st, 0);
            kprintf("[vfat] Rename \"%s\" -> \"?\" status=0x%x\n", oldnm, (u32)st);
            return st;
        }
        e->wvpath_len = rn;
        for (u32 i = 0; i <= rn && i < 260; i++) e->wvpath[i] = (i < rn) ? rel[i] : 0;
        for (u32 i = 0; i < rn && i + 1 < sizeof(e->vpath); i++)
            e->vpath[i] = (rel[i] >= 32 && rel[i] < 127) ? (char)rel[i] : '?';
        e->vpath[(rn < sizeof(e->vpath)) ? rn : sizeof(e->vpath) - 1] = 0;
        {
            u32 start = rn;
            while (start > 0 && rel[start - 1] != '\\') start--;
            u32 k = 0;
            for (u32 i = start; i < rn && k < 47; i++) {
                WCHAR c = rel[i];
                if (c >= 'A' && c <= 'Z') c = (WCHAR)(c + 32);
                e->name[k++] = (c >= 32 && c < 127) ? (char)c : '?';
            }
            e->name[k] = 0;
        }
        fs_iosb(iosb, NT_STATUS_SUCCESS, 0);
        kprintf("[vfat] Rename \"%s\" -> \"%s\" replace=%d -> ok\n", oldnm, e->vpath, replace);
        return NT_STATUS_SUCCESS;
        }
    }
    kprintf("[fs] SetInformationFile handle=0x%llx class=%llu len=%llu -> NOT_IMPLEMENTED\n", handle, cls, len);
    return NT_STATUS_NOT_IMPLEMENTED;
}

static u64 sys_query_full_attributes_file(u64 oa, u64 info) {
    char nm[160], low[200]; fs_lookup_t r; WCHAR wlow[260]; u32 wlow_len;
    sys_get_oa_name(oa, nm, sizeof(nm));
    fs_oa_lower(oa, low, sizeof(low));
    wlow_len = fs_oa_lower_w(oa, wlow, 260); (void)wlow_len;
    if (low[0] && info && user_ptr_ok(info, 0x38)) {
        int ist = nt10_io_query_full_attributes(low, (void *)info, 0x38);
        if (ist == 0) {
            kprintf("[fs/io] QueryFullAttributes \"%s\" -> io ok\n", nm);
            return NT_STATUS_SUCCESS;
        }
        if (ist != (int)0xC0000034 && ist != (int)0xC000003Au) return (u64)(u32)ist;
    }
    if (!fs_lookup_w(wlow, low, &r)) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    if (info && user_ptr_ok(info, 0x38)) {
        memset((void *)info, 0, 0x38);
        *(volatile u64 *)(info + 32) = (r.size + 0xFFFULL) & ~0xFFFULL;
        *(volatile u64 *)(info + 40) = r.size;
        *(volatile u32 *)(info + 48) = r.attrs;
    }
    kprintf("[fs] QueryFullAttributes \"%s\" -> attrs=0x%x size=%llu\n", nm, r.attrs, r.size);
    return NT_STATUS_SUCCESS;
}

static u64 sys_open_file(u64 out_ptr, u64 access, u64 oa, u64 iosb, u64 share, u64 opts) {
    static const char dev[] = "\\Device\\KsecDD";
    u64 us = (oa && user_ptr_ok(oa, 0x30)) ? *(volatile u64 *)(oa + 0x10) : 0;
    u64 buf = (us && user_ptr_ok(us, 0x10)) ? *(volatile u64 *)(us + 8) : 0;
    u16 len = (us && user_ptr_ok(us, 0x10)) ? *(volatile u16 *)us : 0;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    int match = (len == 28 && buf && user_ptr_ok(buf, 28));
    for (int i = 0; match && i < 14; i++) {
        if (*(volatile u16 *)(buf + (u64)i * 2) != (u16)(u8)dev[i]) match = 0;
    }
    { char nm[160]; sys_get_oa_name(oa, nm, sizeof(nm));
      kprintf("[NtOpenFile] path=\"%s\" access=%llx share=%llx opts=%llx matchKsecDD=%d\n", nm, access, share, opts, match); }
    if (match) {
        *(volatile u64 *)out_ptr = fake_handle_new();
        if (iosb && user_ptr_ok(iosb, 0x10)) {
            *(volatile u64 *)iosb = NT_STATUS_SUCCESS;
            *(volatile u64 *)(iosb + 8) = 0;
        }
        kprintf("[NtOpenFile] \\Device\\KsecDD -> fake handle 0x%llx\n", *(volatile u64 *)out_ptr);
        return NT_STATUS_SUCCESS;
    }
    /* Round 12: allow opening our RAM/rootfs files and directories (needed by
     * KernelBase FindFirstFileExW/FindNextFileW directory enumeration).  Try
     * the ReactOS-derived I/O manager (RAMFS) first, then fall back to the
     * boot-time fs/tree/rootfs registry. */
    {
        char low[200]; fs_lookup_t r; WCHAR wlow[260]; u32 wlow_len;
        unsigned n;
        fs_oa_lower(oa, low, sizeof(low));
        wlow_len = fs_oa_lower_w(oa, wlow, 260); (void)wlow_len;
        n = 0; while (low[n]) n++;
        while (n > 0 && (low[n-1] == '\\' || low[n-1] == '/')) low[--n] = 0;
        if (n >= 2 && low[n-2] == '\\' && low[n-1] == '*') { low[n-2] = 0; }
        else if (n >= 4 && low[n-4] == '\\' && low[n-3] == '*' && low[n-2] == '.' && low[n-1] == '*') { low[n-4] = 0; }
        if (low[0]) {
            u64 ih = 0, cinfo = 0;
            int ist = nt10_io_sys_open(low, access, share, opts, &ih, &cinfo);
            if (ist == 0 && ih) {
                *(volatile u64 *)out_ptr = ih;
                if (iosb && user_ptr_ok(iosb, 0x10)) {
                    *(volatile u64 *)iosb = NT_STATUS_SUCCESS;
                    *(volatile u64 *)(iosb + 8) = 1;
                }
                kprintf("[fs/io] OpenFile \"%s\" -> io handle=0x%llx\n", low, ih);
                return NT_STATUS_SUCCESS;
            }
            if (ist != (int)0xC0000034 && ist != (int)0xC000003A) {
                if (iosb && user_ptr_ok(iosb, 0x10)) { *(volatile u64 *)iosb = (u64)(u32)ist; *(volatile u64 *)(iosb + 8) = 0; }
                kprintf("[fs/io] OpenFile \"%s\" -> status=0x%x\n", low, (u32)ist);
                return (u64)(u32)ist;
            }
        }
        if (fs_lookup_w(wlow, low, &r)) {
            u64 h;
            if (r.is_vfat && (r.attrs & 0x01u) &&
                ((u32)access & (0x2u | 0x4u | 0x40000000u))) {
                fs_iosb(iosb, NT_STATUS_ACCESS_DENIED, 0);
                kprintf("[NtOpenFile] \"%s\" write access on read-only file -> ACCESS_DENIED\n", low);
                return NT_STATUS_ACCESS_DENIED;
            }
            h = fs_handle_new(&r);
            if (!h) return NT_STATUS_NO_MEMORY;
            *(volatile u64 *)out_ptr = h;
            fs_iosb(iosb, NT_STATUS_SUCCESS, 1);
            kprintf("[NtOpenFile] fs path -> handle=0x%llx attrs=0x%x size=%llu\n", h, r.attrs, r.size);
            return NT_STATUS_SUCCESS;
        }
    }
    return NT_STATUS_OBJECT_NAME_NOT_FOUND;
}

/* Round 39: NtFsControlFile for the control codes Python/kernelbase probe.
 * FAT has no reparse points: FSCTL_GET_REPARSE_POINT returns
 * STATUS_NOT_A_REPARSE_POINT like a real Windows volume. */
#define NT_STATUS_NOT_A_REPARSE_POINT 0xC000050BULL
static u64 sys_fs_control_file(u64 handle, u64 event, u64 apc, u64 ctx,
                               u64 iosb, u64 code)
{
    (void)event; (void)apc; (void)ctx;
    code = (u32)code;
    if (code == 0x000900A8u) { /* FSCTL_GET_REPARSE_POINT */
        fs_iosb(iosb, NT_STATUS_NOT_A_REPARSE_POINT, 0);
        return NT_STATUS_NOT_A_REPARSE_POINT;
    }
    fs_iosb(iosb, 0xC00000BBULL, 0); /* STATUS_NOT_SUPPORTED */
    kprintf("[fs] NtFsControlFile handle=0x%llx code=0x%x -> NOT_SUPPORTED\n", handle, code);
    return 0xC00000BBULL;
}

static u64 sys_query_volume_information_file(u64 handle, u64 iosb, u64 info, u64 len, u64 cls64) {
    u32 cls = (u32)cls64;
    kprintf("[NtQueryVolumeInformationFile] handle=0x%llx iosb=0x%llx info=0x%llx len=%llu cls=%u\n", handle, iosb, info, len, cls);
    if (io_handle_is_new(handle)) {
        void *fo = nt10_io_file_from_handle(handle);
        if (!fo) return NT_STATUS_INVALID_HANDLE;
        if (info && len && len <= 0x10000 && !user_ptr_ok(info, len)) return NT_STATUS_ACCESS_VIOLATION;
        u32 done = 0;
        int ist = nt10_io_query_volume(fo, cls, (void *)info, (u32)len, &done);
        if (ist == (int)0xC00000BB) ist = (int)0xC0000002;
        fs_iosb(iosb, (u64)(u32)ist, (u64)done);
        return (u64)(u32)ist;
    }
    if (cls == 4 && len >= 8) { /* FileFsDeviceInformation */
        /* Report DISK for std handles too: Python treats FILE_DEVICE_CONSOLE as a
         * Windows console and goes down the CONIN$/CONOUT$ + ConDrv IOCTL path,
         * which this console does not implement.  As a disk-like fd it uses
         * ucrt _read/_write -> NtReadFile/NtWriteFile on our std handles. */
        u32 devtype = 7U;
        if (info && user_ptr_ok(info, 8)) {
            *(volatile u32 *)(info + 0) = devtype;
            *(volatile u32 *)(info + 4) = 0;
        }
        if (iosb && user_ptr_ok(iosb, 0x10)) {
            *(volatile u64 *)iosb = NT_STATUS_SUCCESS;
            *(volatile u64 *)(iosb + 8) = 8;
        }
        return NT_STATUS_SUCCESS;
    }
    if (cls == 1 && len >= 24) { /* FileFsVolumeInformation */
        if (info && user_ptr_ok(info, 24)) {
            memset((void *)info, 0, 24);
            *(volatile u64 *)(info + 0) = 0x01D0000000000000ULL;
            *(volatile u32 *)(info + 8) = 0x1234ABCDU;
            *(volatile u32 *)(info + 12) = 0;
            *(volatile u8 *)(info + 16) = 0;
        }
        if (iosb && user_ptr_ok(iosb, 0x10)) {
            *(volatile u64 *)iosb = NT_STATUS_SUCCESS;
            *(volatile u64 *)(iosb + 8) = 24;
        }
        return NT_STATUS_SUCCESS;
    }
    kprintf("[NtQueryVolumeInformationFile] handle=0x%llx class=%llu len=%llu -> NOT_IMPLEMENTED\n", handle, cls, len);
    return NT_STATUS_NOT_IMPLEMENTED;
}


/* ---- Round 12: NtQueryDirectoryFile / NtQueryDirectoryFileEx for C:\Python312 ---- */
static int fs_ci_eq(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}
static int fs_pattern_match(const char *pat, const char *name) {
    if (!pat || !pat[0] || fs_ci_eq(pat, "*") || fs_ci_eq(pat, "*.*")) return 1;
    /* simple * and ? wildcard matcher (case-insensitive) */
    const char *p = pat, *n = name, *star = 0, *ss = 0;
    while (*n) {
        char cn = *n; if (cn >= 'A' && cn <= 'Z') cn += 32;
        if (*p == '?') { p++; n++; continue; }
        if (*p == '*') { star = p++; ss = n; continue; }
        {
            char cp = *p; if (cp >= 'A' && cp <= 'Z') cp += 32;
            if (cp == cn && *p) { p++; n++; continue; }
        }
        if (star) { p = star + 1; n = ++ss; continue; }
        return 0;
    }
    while (*p == '*') p++;
    return *p == 0;
}
static int fs_read_ustr_ascii(u64 ustr, char *out, unsigned cap) {
    u16 len; u64 buf; unsigned n = 0, i;
    if (out && cap) out[0] = 0;
    if (!ustr || !user_ptr_ok(ustr, 16)) return 0;
    len = *(volatile u16 *)ustr;
    buf = *(volatile u64 *)(ustr + 8);
    if (len > 1024 || !buf || !user_ptr_ok(buf, len)) return 0;
    for (i = 0; i < len / 2 && n + 1 < cap; i++) {
        u16 c = *(volatile u16 *)(buf + (u64)i * 2);
        out[n++] = (c >= 32 && c < 127) ? (char)c : '?';
    }
    if (cap) out[n] = 0;
    return (int)n;
}
/* Round 37: emit NtQueryDirectoryFile records for a mounted VFAT directory.
 * The pure buffer builder is also called by the kernel selftest. */
static u32 fs_vfat_win_attrs(const nt10_vfat_dirent *de) {
    u32 a = (u32)de->attrs & 0x3Fu;
    if (de->is_dir) a |= FILE_ATTRIBUTE_DIRECTORY;
    else if (a == 0) a = FILE_ATTRIBUTE_NORMAL;
    return a;
}

static int fs_pattern_match_w(const WCHAR *pat, u32 plen, const WCHAR *name, u32 nlen)
{
    u32 pi = 0, ni = 0, star = 0xFFFFFFFFu, ss = 0;
    if (!pat || !plen) return 1;
    if (plen == 1 && pat[0] == '*') return 1;
    if (plen == 3 && pat[0] == '*' && pat[1] == '.' && pat[2] == '*') return 1;
    while (ni < nlen) {
        WCHAR cn = name[ni];
        if (cn >= 'A' && cn <= 'Z') cn = (WCHAR)(cn + 32);
        if (pi < plen && pat[pi] == '?') { pi++; ni++; continue; }
        if (pi < plen && pat[pi] == '*') { star = pi++; ss = ni; continue; }
        if (pi < plen) {
            WCHAR cp = pat[pi];
            if (cp >= 'A' && cp <= 'Z') cp = (WCHAR)(cp + 32);
            if (cp == cn) { pi++; ni++; continue; }
        }
        if (star != 0xFFFFFFFFu) { pi = star + 1; ni = ++ss; continue; }
        return 0;
    }
    while (pi < plen && pat[pi] == '*') pi++;
    return pi == plen;
}

static u32 fs_read_ustr_wide(u64 ustr, WCHAR *out, u32 cap)
{
    u16 len; u64 buf; u32 n = 0, i;
    if (out && cap) out[0] = 0;
    if (!out || !cap || !ustr || !user_ptr_ok(ustr, 16)) return 0;
    len = *(volatile u16 *)ustr;
    buf = *(volatile u64 *)(ustr + 8);
    if (len > 1024 || !buf || !user_ptr_ok(buf, len)) return 0;
    for (i = 0; i < len / 2 && n + 1 < cap; i++)
        out[n++] = (WCHAR)*(volatile u16 *)(buf + (u64)i * 2);
    out[n] = 0;
    return n;
}

/* Round 38: emit NtQueryDirectoryFile records for a mounted VFAT directory,
 * preserving UTF-16 LFN names and deriving FileId from the real directory slot. */
static u64 fs_vfat_query_dir_w(const nt10_vfat_vol *vol, fs_entry_t *e, u8 *outbuf,
                               u32 length, u32 cls, int single,
                               const WCHAR *pat, u32 patlen, u64 *out_bytes) {
    u32 name_off;
    u64 off = 0, bytes = 0;
    u32 entries = 0;
    WCHAR pathw[260]; u32 pathlen = 0;
    if (out_bytes) *out_bytes = 0;
    if (!vol || !e || !outbuf) return NT_STATUS_INVALID_PARAMETER;
    switch (cls) {
    case 1: name_off = 64; break;   /* FileDirectoryInformation */
    case 2: name_off = 68; break;   /* FileFullDirectoryInformation */
    case 3: name_off = 94; break;   /* FileBothDirectoryInformation */
    case 12: name_off = 12; break;  /* FileNamesInformation */
    case 37: name_off = 104; break; /* FileIdBothDirectoryInformation */
    case 38: name_off = 80; break;  /* FileIdFullDirectoryInformation */
    default: return NT_STATUS_INVALID_INFO_CLASS;
    }
    if (e->wvpath_len) {
        pathlen = e->wvpath_len;
        if (pathlen > 259) pathlen = 259;
        for (u32 i = 0; i < pathlen; i++) pathw[i] = e->wvpath[i];
    } else if (e->vpath[0]) {
        while (e->vpath[pathlen] && pathlen < 259) {
            pathw[pathlen] = (WCHAR)(u8)e->vpath[pathlen];
            pathlen++;
        }
    }
    pathw[pathlen] = 0;
    {
        u32 start_idx = (e->dir_index > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (u32)e->dir_index;
    for (;;) {
        nt10_vfat_dirent de;
        u32 idx = (e->dir_index > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (u32)e->dir_index;
        u32 est = nt10_vfat_enum_dir_w(vol, pathw, pathlen, idx, &de);
        if (est == NT10_VFAT_NO_MORE_FILES) break;
        if (est != 0) {
            if (entries == 0) return (u64)est;
            break;
        }
        if (pat && patlen && !fs_pattern_match_w(pat, patlen, de.wname, de.wname_len)) {
            e->dir_index++;
            continue;
        }
        {
            u64 name_bytes = (u64)de.wname_len * 2;
            u64 rec_len = (name_off + name_bytes + 7ULL) & ~7ULL;
            if (rec_len > length || off + rec_len > length || off + rec_len < off) {
                if (entries == 0) return NT_STATUS_INFO_LENGTH_MISMATCH;
                break;
            }
            u8 *p = outbuf + off;
            u32 fattrs = fs_vfat_win_attrs(&de);
            u64 alloc = (de.size + 4095ULL) & ~4095ULL;
            u64 fid = (de.slot_off / 32ULL) + 1ULL;
            memset(p, 0, rec_len);
            *(volatile u32 *)(p + 0) = 0; /* NextEntryOffset patched below */
            *(volatile u32 *)(p + 4) = (u32)fid;
            if (cls != 12) {
                u64 dct = de.create_ft ? de.create_ft : 0x01D0000000000000ULL;
                u64 dat = de.access_ft ? de.access_ft : 0x01D0000000000000ULL;
                u64 dwt = de.write_ft ? de.write_ft : 0x01D0000000000000ULL;
                *(volatile u64 *)(p + 8) = dct;
                *(volatile u64 *)(p + 16) = dat;
                *(volatile u64 *)(p + 24) = dwt;
                *(volatile u64 *)(p + 32) = dwt;
                *(volatile u64 *)(p + 40) = de.size;
                *(volatile u64 *)(p + 48) = alloc;
                *(volatile u32 *)(p + 56) = fattrs;
                *(volatile u32 *)(p + 60) = (u32)name_bytes;
                if (cls == 2 || cls == 3) *(volatile u32 *)(p + 64) = 0;
                if (cls == 3) *(volatile u8 *)(p + 68) = 0;
                if (cls == 37) { *(volatile u8 *)(p + 68) = 0; *(volatile u64 *)(p + 96) = fid; }
                if (cls == 38) *(volatile u64 *)(p + 72) = fid;
            } else {
                *(volatile u32 *)(p + 8) = (u32)name_bytes;
            }
            for (u32 k = 0; k < de.wname_len; k++)
                *(volatile u16 *)(p + name_off + (u64)k * 2) = (u16)de.wname[k];
            off += rec_len;
            entries++;
            e->dir_index++;
            if (single) break;
        }
    }
    if (entries == 0) {
        /* Windows returns STATUS_NO_SUCH_FILE (-> ERROR_FILE_NOT_FOUND) for
         * a fresh scan that matches nothing (e.g. FindFirstFileW on an empty
         * directory); only an exhausted/resumed scan returns NO_MORE_FILES. */
        return (start_idx == 0) ? NT_STATUS_NO_SUCH_FILE : 0x80000006ULL;
    }
    }
    {
        u64 p = 0;
        u32 n = 0;
        while (n < entries) {
            u32 nm = (cls == 12) ? (*(volatile u32 *)(outbuf + p + 8) / 2)
                                 : (*(volatile u32 *)(outbuf + p + 60) / 2);
            u64 rec_len = (name_off + (u64)nm * 2 + 7ULL) & ~7ULL;
            *(volatile u32 *)(outbuf + p) = (n + 1 < entries) ? (u32)rec_len : 0;
            p += rec_len;
            n++;
        }
    }
    bytes = off;
    if (out_bytes) *out_bytes = bytes;
    return NT_STATUS_SUCCESS;
}

static u64 fs_vfat_query_dir(const nt10_vfat_vol *vol, fs_entry_t *e, u8 *outbuf,
                             u32 length, u32 cls, int single, const char *pat,
                             u64 *out_bytes) {
    WCHAR wp[160];
    u32 n = 0;
    if (pat) {
        while (pat[n] && n + 1 < 160) {
            wp[n] = (WCHAR)(u8)pat[n];
            n++;
        }
    }
    wp[n] = 0;
    return fs_vfat_query_dir_w(vol, e, outbuf, length, cls, single, wp, n, out_bytes);
}

/* Kernel selftest for the VFAT VFS query builder (synthetic FAT12 image). */
static u16 vfs_t_r16(const u8 *p) { return (u16)((u16)p[0] | ((u16)p[1] << 8)); }
static void vfs_t_w16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void vfs_t_w32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static void vfs_t_fat12(u8 *fat, u32 cl, u32 val) {
    u32 off = cl + (cl >> 1);
    u16 w = vfs_t_r16(fat + off);
    if (cl & 1u) w = (u16)((w & 0x000Fu) | ((val & 0xFFFu) << 4));
    else w = (u16)((w & 0xF000u) | (val & 0xFFFu));
    vfs_t_w16(fat + off, w);
}
static void vfs_t_entry(u8 *e, const char *base, const char *ext, u8 attr, u32 cl, u32 size) {
    memset(e, 0, 32);
    memset(e, ' ', 11);
    for (u32 i = 0; i < 8 && base[i]; i++) e[i] = (u8)base[i];
    for (u32 i = 0; i < 3 && ext[i]; i++) e[8 + i] = (u8)ext[i];
    e[11] = attr;
    vfs_t_w16(e + 26, (u16)cl);
    vfs_t_w32(e + 28, size);
}
static int vfs_t_name_eq(const u8 *rec, u32 name_off, const char *want) {
    u32 n = 0;
    while (want[n]) n++;
    for (u32 i = 0; i < n; i++) {
        u16 c = (u16)(*(volatile u16 *)(rec + name_off + (u64)i * 2));
        if (c != (u16)(u8)want[i]) return 0;
    }
    return 1;
}

int reactos_vfat_vfs_selftest(void) {
    const u32 bps = 512, total_sec = 32, img_size = bps * total_sec;
    u8 *img = (u8 *)kmalloc(img_size);
    nt10_vfat_vol vol;
    fs_entry_t e;
    u8 buf[512];
    u64 bytes = 0, st;
    int ok = 1;
    if (!img) return 1;
    memset(img, 0, img_size);
    img[0] = 0xEB; img[1] = 0x3C; img[2] = 0x90;
    memcpy(img + 3, "NT10FAT ", 8);
    vfs_t_w16(img + 11, (u16)bps);
    img[13] = 1;
    vfs_t_w16(img + 14, 1);
    img[16] = 1;
    vfs_t_w16(img + 17, 16);
    vfs_t_w16(img + 19, (u16)total_sec);
    img[21] = 0xF8;
    vfs_t_w16(img + 22, 1);
    vfs_t_w16(img + 24, 32);
    vfs_t_w16(img + 26, 64);
    img[510] = 0x55; img[511] = 0xAA;
    {
        u8 *fat = img + bps;
        vfs_t_fat12(fat, 0, 0xFF8);
        vfs_t_fat12(fat, 1, 0xFFF);
        vfs_t_fat12(fat, 2, 0xFFF); /* SUBDIR */
        vfs_t_fat12(fat, 3, 0xFFF); /* HELLO.TXT */
        vfs_t_fat12(fat, 4, 0xFFF); /* SUBDIR/IN.TXT */
    }
    {
        u8 *root = img + 2 * bps;
        vfs_t_entry(root + 0, "HELLO", "TXT", 0x20, 3, 5);
        vfs_t_entry(root + 32, "SUBDIR", "", 0x10, 2, 0);
        u8 *dir = img + 3 * bps;
        vfs_t_entry(dir + 0, ".", "", 0x10, 2, 0);
        vfs_t_entry(dir + 32, "..", "", 0x10, 0, 0);
        vfs_t_entry(dir + 64, "IN", "TXT", 0x20, 4, 5);
    }
    if (nt10_vfat_mount(img, img_size, &vol) != 0) ok = 0;
    memset(&e, 0, sizeof(e));
    e.attrs = FILE_ATTRIBUTE_DIRECTORY;
    if (ok) {
        st = fs_vfat_query_dir(&vol, &e, buf, sizeof(buf), 1, 0, "", &bytes);
        if (st != 0 || bytes == 0 || e.dir_index != 2) ok = 0;
        if (ok) {
            u32 next = *(volatile u32 *)buf;
            if (!next || next >= bytes ||
                !vfs_t_name_eq(buf, 64, "HELLO.TXT") ||
                *(volatile u64 *)(buf + 40) != 5 ||
                *(volatile u32 *)(buf + 56) != 0x20) ok = 0;
            if (ok) {
                u8 *r2 = buf + next;
                if (*(volatile u32 *)r2 != 0 ||
                    !vfs_t_name_eq(r2, 64, "SUBDIR") ||
                    *(volatile u32 *)(r2 + 56) != 0x10) ok = 0;
            }
        }
        st = fs_vfat_query_dir(&vol, &e, buf, sizeof(buf), 1, 0, "", &bytes);
        if (st != 0x80000006ULL) ok = 0;
    }
    if (ok) {
        e.dir_index = 0;
        st = fs_vfat_query_dir(&vol, &e, buf, sizeof(buf), 1, 1, "*.txt", &bytes);
        if (st != 0 || e.dir_index != 1 || bytes == 0 ||
            *(volatile u32 *)buf != 0 ||
            !vfs_t_name_eq(buf, 64, "HELLO.TXT")) ok = 0;
        e.dir_index = 0;
        st = fs_vfat_query_dir(&vol, &e, buf, sizeof(buf), 1, 1, "", &bytes);
        if (st != 0 || e.dir_index != 1 || !vfs_t_name_eq(buf, 64, "HELLO.TXT")) ok = 0;
        st = fs_vfat_query_dir(&vol, &e, buf, sizeof(buf), 1, 0, "", &bytes);
        if (st != 0 || e.dir_index != 2 || *(volatile u32 *)buf != 0 ||
            !vfs_t_name_eq(buf, 64, "SUBDIR")) ok = 0;
    }
    if (ok) {
        memset(&e, 0, sizeof(e));
        e.attrs = FILE_ATTRIBUTE_DIRECTORY;
        const char vp[] = "subdir";
        for (u32 i = 0; i < sizeof(vp); i++) e.vpath[i] = vp[i];
        st = fs_vfat_query_dir(&vol, &e, buf, sizeof(buf), 1, 0, "", &bytes);
        if (st != 0 || e.dir_index != 1 || bytes == 0 ||
            !vfs_t_name_eq(buf, 64, "IN.TXT")) ok = 0;
        st = fs_vfat_query_dir(&vol, &e, buf, sizeof(buf), 1, 0, "", &bytes);
        if (st != 0x80000006ULL) ok = 0;
    }
    if (ok) {
        e.dir_index = 0; e.vpath[0] = 0;
        st = fs_vfat_query_dir(&vol, &e, buf, sizeof(buf), 12, 0, "", &bytes);
        if (st != 0 || bytes == 0 || *(volatile u32 *)(buf + 8) != 18) ok = 0;
        st = fs_vfat_query_dir(&vol, &e, buf, sizeof(buf), 99, 0, "", &bytes);
        if (st != NT_STATUS_INVALID_INFO_CLASS) ok = 0;
    }
    if (ok) {
        static const WCHAR wn[] = {0x4E2D, 0x6587, '.', 'T', 'X', 'T'};
        nt10_vfat_entry ce;
        if (nt10_vfat_create(&vol, wn, 6, 0, 0x20) != 0) ok = 0;
        else if (nt10_vfat_open_w(&vol, wn, 6, &ce) != 0) ok = 0;
        else {
            if (ce.name_len != 6) ok = 0;
            else for (u32 i = 0; i < 6; i++)
                if (ce.name[i] != wn[i]) { ok = 0; break; }
        }
        if (ok) {
            u64 expfid = (ce.slot_off / 32ULL) + 1ULL;
            memset(&e, 0, sizeof(e));
            e.attrs = FILE_ATTRIBUTE_DIRECTORY;
            st = fs_vfat_query_dir_w(&vol, &e, buf, sizeof(buf), 37, 1, wn, 6, &bytes);
            if (st != 0 || bytes == 0 || *(volatile u32 *)buf != 0) ok = 0;
            else if (*(volatile u32 *)(buf + 60) != 12 ||
                     *(volatile u64 *)(buf + 96) != expfid ||
                     *(volatile u32 *)(buf + 4) != (u32)expfid) ok = 0;
            else for (u32 i = 0; i < 6; i++)
                if (*(volatile u16 *)(buf + 104 + i * 2) != wn[i]) { ok = 0; break; }
        }
    }
    kfree(img);
    kprintf("[reactos-port] VFAT VFS directory query (D:\\ root/subdir handles, FileDirectory/FileNames records, wildcard pattern, SingleEntry/restart, NextEntryOffset chain) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

static u64 sys_query_directory_file_fs(u64 handle, u64 iosb, u64 info_buf, u64 length,
                                       u64 cls64, u64 single_entry, u64 fname_ustr, u64 restart) {
    static const char *fixed_names[] = {
        "python.exe", "python312.dll", "python3.dll", "python312.zip", "python312._pth",
        "vcruntime140.dll", "vcruntime140_1.dll"
    };
    fs_entry_t *e = fs_handle_get(handle);
    u32 cls = (u32)cls64;
    char pat[128];
    WCHAR patw[160];
    u32 patwlen = 0;
    char names[48][56];
    u64 sizes[48];
    u32 attrs[48], count = 0, i;
    u64 off = 0;
    u32 entries = 0;
    if (!e) return NT_STATUS_INVALID_HANDLE;
    if (!(e->attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        kprintf("[fs] QueryDirectoryFile handle=0x%llx not a directory (attrs=0x%x)\n", handle, e->attrs);
        return NT_STATUS_INVALID_PARAMETER;
    }
    if (restart) e->dir_index = 0;
    pat[0] = 0; patw[0] = 0;
    if (fname_ustr) {
        fs_read_ustr_ascii(fname_ustr, pat, sizeof(pat));
        patwlen = fs_read_ustr_wide(fname_ustr, patw, 160);
    }
    kprintf("[fs] QueryDirectoryFile handle=0x%llx name=%s cls=%u len=%llu single=%llu restart=%llu pat=\"%s\" idx=%llu\n",
            handle, e->name, cls, length, single_entry, restart, pat, e->dir_index);
    if (e->is_vfat_dir) {
        u64 rbytes = 0, rst;
        if (!info_buf || !length || length > 0x100000 ||
            !user_ptr_ok(info_buf, (u32)length)) {
            fs_iosb(iosb, NT_STATUS_ACCESS_VIOLATION, 0);
            return NT_STATUS_ACCESS_VIOLATION;
        }
        rst = fs_vfat_query_dir_w(&g_vfat_vol, e, (u8 *)info_buf, (u32)length, cls,
                                  (int)single_entry, patw, patwlen, &rbytes);
        fs_iosb(iosb, (u64)(u32)rst, rst == NT_STATUS_SUCCESS ? rbytes : 0);
        kprintf("[vfat] QueryDirectory \"D:\\%s\" class=%u pattern=\"%s\" -> status=0x%x bytes=%llu next_idx=%llu\n",
                e->vpath, cls, pat, (u32)rst, rbytes, e->dir_index);
        return rst;
    }
    if (!fs_ci_eq(e->name, "python312")) {
        fs_iosb(iosb, NT_STATUS_NO_SUCH_FILE, 0);
        return NT_STATUS_NO_SUCH_FILE;
    }
    for (i = 0; i < sizeof(fixed_names)/sizeof(fixed_names[0]); i++) {
        unsigned k = 0;
        while (fixed_names[i][k] && k + 1 < sizeof(names[0])) { names[count][k] = fixed_names[i][k]; k++; }
        names[count][k] = 0;
        sizes[count] = 0; attrs[count] = FILE_ATTRIBUTE_NORMAL;
        count++;
    }
    {
        u32 rc = nt10_rootfs_entry_count();
        for (i = 0; i < rc && count < 48; i++) {
            const char *rn = 0; u64 rsz = 0;
            if (!nt10_rootfs_get_entry(i, &rn, &rsz) || !rn) continue;
            unsigned k = 0;
            while (rn[k] && k + 1 < sizeof(names[0])) { names[count][k] = rn[k]; k++; }
            names[count][k] = 0;
            sizes[count] = rsz; attrs[count] = FILE_ATTRIBUTE_NORMAL;
            count++;
        }
    }
    while (e->dir_index < count) {
        u32 idx = (u32)e->dir_index;
        u64 name_bytes = 0, name_off = 0, rec_len;
        unsigned k;
        if (pat[0] && !fs_pattern_match(pat, names[idx])) { e->dir_index++; continue; }
        for (k = 0; names[idx][k]; k++) name_bytes += 2;
        if (cls == 1) name_off = 64;         /* FileDirectoryInformation */
        else if (cls == 2) name_off = 68;    /* FileFullDirectoryInformation */
        else if (cls == 3) name_off = 94;    /* FileBothDirectoryInformation */
        else if (cls == 12) name_off = 12;   /* FileNamesInformation */
        else if (cls == 37) name_off = 104;  /* FileIdBothDirectoryInformation */
        else if (cls == 38) name_off = 80;   /* FileIdFullDirectoryInformation */
        else {
            kprintf("[fs] QueryDirectoryFile class %u unsupported\n", cls);
            return NT_STATUS_INVALID_INFO_CLASS;
        }
        rec_len = (name_off + name_bytes + 7ULL) & ~7ULL;
        if (info_buf + off + rec_len > info_buf + length || off + rec_len < off) {
            if (entries == 0) return NT_STATUS_INFO_LENGTH_MISMATCH;
            break;
        }
        {
            u8 *p = (u8 *)(info_buf + off);
            u64 alloc = (sizes[idx] + 4095ULL) & ~4095ULL;
            memset(p, 0, rec_len);
            *(volatile u32 *)(p + 0) = 0; /* NextEntryOffset filled below */
            *(volatile u32 *)(p + 4) = idx + 1;
            if (cls != 12) {
                *(volatile u64 *)(p + 8) = 0x01D0000000000000ULL;
                *(volatile u64 *)(p + 16) = 0x01D0000000000000ULL;
                *(volatile u64 *)(p + 24) = 0x01D0000000000000ULL;
                *(volatile u64 *)(p + 32) = 0x01D0000000000000ULL;
                *(volatile u64 *)(p + 40) = sizes[idx];
                *(volatile u64 *)(p + 48) = alloc;
                *(volatile u32 *)(p + 56) = attrs[idx];
                *(volatile u32 *)(p + 60) = (u32)name_bytes;
                if (cls == 2 || cls == 3) *(volatile u32 *)(p + 64) = 0; /* EaSize */
                if (cls == 3) *(volatile u8 *)(p + 68) = 0;              /* ShortNameLength */
                if (cls == 37) { *(volatile u8 *)(p + 68) = 0; *(volatile u64 *)(p + 96) = idx + 1; }
                if (cls == 38) { *(volatile u64 *)(p + 72) = idx + 1; }
            } else {
                *(volatile u32 *)(p + 8) = (u32)name_bytes;
            }
            for (k = 0; names[idx][k]; k++)
                *(volatile u16 *)(p + name_off + (u64)k * 2) = (u16)(u8)names[idx][k];
        }
        off += rec_len;
        entries++;
        e->dir_index++;
        if (single_entry) break;
    }
    if (entries == 0) {
        fs_iosb(iosb, 0x80000006ULL, 0); /* STATUS_NO_MORE_FILES */
        return 0x80000006ULL;
    }
    /* patch NextEntryOffset chain */
    {
        u64 p = 0; u32 n = 0;
        while (n < entries) {
            u32 next = *(volatile u32 *)(info_buf + p);
            u64 rec_len = (cls == 1 ? 64 : cls == 2 ? 68 : cls == 3 ? 94 : cls == 12 ? 12 : cls == 37 ? 104 : 80);
            unsigned nm = 0;
            if (cls == 12) nm = *(volatile u32 *)(info_buf + p + 8) / 2;
            else nm = *(volatile u32 *)(info_buf + p + 60) / 2;
            rec_len = (rec_len + (u64)nm * 2 + 7ULL) & ~7ULL;
            next = (n + 1 < entries) ? (u32)rec_len : 0;
            *(volatile u32 *)(info_buf + p) = next;
            p += rec_len; n++;
        }
    }
    {
        u64 info_off = 0;
        (void)info_off;
        fs_iosb(iosb, NT_STATUS_SUCCESS, off);
    }
    kprintf("[fs] QueryDirectoryFile -> entries=%u bytes=%llu next_idx=%llu\n", entries, off, e->dir_index);
    return NT_STATUS_SUCCESS;
}

static u64 sys_query_directory_file(u64 handle, u64 iosb, u64 info_buf, u64 length,
                                    u64 cls64, u64 single_entry, u64 fname_ustr, u64 restart) {
    if (io_handle_is_new(handle)) {
        return sys_query_directory_file_io(handle, iosb, info_buf, length, cls64,
                                           single_entry, fname_ustr, restart);
    }
    return sys_query_directory_file_fs(handle, iosb, info_buf, length, cls64,
                                       single_entry, fname_ustr, restart);
}

static u64 sys_query_attributes_file(u64 oa, u64 info) {
    char nm[160], low[200]; fs_lookup_t r; WCHAR wlow[260]; u32 wlow_len;
    sys_get_oa_name(oa, nm, sizeof(nm));
    fs_oa_lower(oa, low, sizeof(low));
    wlow_len = fs_oa_lower_w(oa, wlow, 260); (void)wlow_len;
    if (low[0] && info && user_ptr_ok(info, 0x28)) {
        int ist = nt10_io_query_attributes(low, (void *)info, 0x28);
        if (ist == 0) {
            kprintf("[fs/io] QueryAttributes \"%s\" -> io ok\n", nm);
            return NT_STATUS_SUCCESS;
        }
        if (ist != (int)0xC0000034 && ist != (int)0xC000003Au) return (u64)(u32)ist;
    }
    if (!fs_lookup_w(wlow, low, &r)) {
        kprintf("[fs] QueryAttributes \"%s\" -> NOT FOUND\n", nm);
        return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    }
    if (info && user_ptr_ok(info, 0x28)) {
        memset((void *)info, 0, 0x28);
        *(volatile u64 *)(info + 0) = 0x01D0000000000000ULL;
        *(volatile u64 *)(info + 8) = 0x01D0000000000000ULL;
        *(volatile u64 *)(info + 16) = 0x01D0000000000000ULL;
        *(volatile u64 *)(info + 24) = 0x01D0000000000000ULL;
        *(volatile u32 *)(info + 32) = r.attrs;
    }
    kprintf("[fs] QueryAttributes \"%s\" -> attrs=0x%x size=%llu\n", nm, r.attrs, r.size);
    return NT_STATUS_SUCCESS;
}

static u64 sys_read_file(u64 handle, u64 ev, u64 apc, u64 ctx, u64 iosb, u64 buf) {
    u64 ursp = g_syscall_user_rsp;
    /* NtReadFile.Length is a 32-bit ULONG; the upper dword of the user stack
     * slot is not initialized by the Win32 ReadFile wrapper. */
    u64 len = (u32)*(volatile u64 *)(ursp + 0x38);
    u64 boff_ptr = *(volatile u64 *)(ursp + 0x40);
    fs_entry_t *e = fs_handle_get(handle);
    (void)ev; (void)apc; (void)ctx;
    if (io_handle_is_new(handle)) {
        void *fo = nt10_io_file_from_handle(handle);
        if (!fo) return NT_STATUS_INVALID_HANDLE;
        if (len == 0) { fs_iosb(iosb, NT_STATUS_SUCCESS, 0); return NT_STATUS_SUCCESS; }
        if (len > 0x10000000ULL || !buf || !user_ptr_ok(buf, len)) return NT_STATUS_ACCESS_VIOLATION;
        i64 bo = 0; i64 *bop = 0;
        if (boff_ptr && user_ptr_ok(boff_ptr, 8)) { bo = *(volatile i64 *)boff_ptr; bop = &bo; }
        u32 done = 0;
        int ist = nt10_io_read(fo, bop, (void *)buf, (u32)len, &done);
        fs_iosb(iosb, (u64)(u32)ist, ist == 0 ? (u64)done : 0);
        if (nt10_kobj_iocp_post_file(handle, ctx, (u32)ist, ist == 0 ? (u64)done : 0) == 0)
            kprintf("[fs/io] ReadFile handle=0x%llx len=%llu -> status=0x%x done=%u (IOCP posted)\n", handle, len, (u32)ist, done);
        else
            kprintf("[fs/io] ReadFile handle=0x%llx len=%llu -> status=0x%x done=%u\n", handle, len, (u32)ist, done);
        return (u64)(u32)ist;
    }
    if (!e) {
        if (iosb && user_ptr_ok(iosb, 0x10)) {
            *(volatile u64 *)iosb = NT_STATUS_SUCCESS;
            *(volatile u64 *)(iosb + 8) = 0; /* EOF / 0 bytes */
        }
        kprintf("[NtReadFile] handle=0x%llx -> 0 bytes (EOF)\n", handle);
        return NT_STATUS_SUCCESS;
    }
    if (e->is_vfat) {
        nt10_vfat_entry fe;
        u64 off = e->pos, n = 0;
        u32 st, got = 0;
        if (e->is_vfat_dir) return NT_STATUS_INVALID_PARAMETER;
        st = nt10_vfat_open_w(&g_vfat_vol, e->wvpath, e->wvpath_len, &fe);
        if (st) { fs_iosb(iosb, st, 0); return st; }
        if (boff_ptr && user_ptr_ok(boff_ptr, 8)) {
            i64 bo = *(volatile i64 *)boff_ptr;
            if (bo >= 0) off = (u64)bo;
        }
        if (len && (!buf || !user_ptr_ok(buf, len))) return NT_STATUS_ACCESS_VIOLATION;
        if (len && off < fe.size) {
            n = len;
            if (n > (u64)fe.size - off) n = (u64)fe.size - off;
            if (n > 0xFFFFFFFFULL) n = 0xFFFFFFFFULL;
            st = nt10_vfat_read(&g_vfat_vol, &fe, off, (void *)buf, (u32)n, &got);
            if (st) { fs_iosb(iosb, st, 0); return st; }
        }
        e->size = fe.size;
        e->vfat_slot_off = fe.slot_off;
        e->pos = off + got;
        fs_iosb(iosb, NT_STATUS_SUCCESS, got);
        kprintf("[vfat] ReadFile \"%s\" off=%llu len=%llu -> %u\n", e->vpath, off, len, got);
        return NT_STATUS_SUCCESS;
    }
    {
        u64 off = e->pos;
        u64 n = 0;
        if (boff_ptr && user_ptr_ok(boff_ptr, 8)) {
            i64 bo = *(volatile i64 *)boff_ptr;
            if (bo >= 0) off = (u64)bo;
        }
        if (len && buf && user_ptr_ok(buf, len) && e->data && off < e->size) {
            n = len;
            if (n > e->size - off) n = e->size - off;
            memcpy((void *)buf, e->data + off, n);
            e->pos = off + n;
        }
        fs_iosb(iosb, NT_STATUS_SUCCESS, n);
        kprintf("[fs] ReadFile handle=0x%llx off=%llu len=%llu -> %llu\n", handle, off, len, n);
        return NT_STATUS_SUCCESS;
    }
}

static u64 sys_write_file(u64 handle, u64 ev, u64 apc, u64 ctx, u64 iosb, u64 buf) {
    (void)ev; (void)apc;
    u64 ursp = g_syscall_user_rsp;
    /* NtWriteFile.Length is a 32-bit ULONG; the upper dword on the user stack
     * slot is garbage left by the Win32 WriteFile wrapper.  Reading 64 bits
     * there made Python's exit-time stdout flush fail with errno 22. */
    u64 len = (u32)(*(volatile u64 *)(ursp + 0x38));
    if (!buf || !user_ptr_ok(buf, len)) {
        kprintf("[console] write REJECT handle=0x%llx buf=0x%llx len=%llu ursp=0x%llx\n",
                handle, buf, len, ursp);
        if (iosb && user_ptr_ok(iosb, 0x10)) { *(volatile u64 *)iosb = 0xC000000DULL; *(volatile u64 *)(iosb + 8) = 0; }
        return 0xC000000DULL;
    }
    if (io_handle_is_new(handle)) {
        void *fo = nt10_io_file_from_handle(handle);
        if (!fo) return NT_STATUS_INVALID_HANDLE;
        u64 boff_ptr = ursp ? *(volatile u64 *)(ursp + 0x40) : 0;
        i64 bo = 0; i64 *bop = 0;
        if (boff_ptr && user_ptr_ok(boff_ptr, 8)) { bo = *(volatile i64 *)boff_ptr; bop = &bo; }
        u64 wlen = len > 0x7FFFFFFFULL ? 0x7FFFFFFFULL : len;
        u32 done = 0;
        int ist = nt10_io_write(fo, bop, (void *)buf, (u32)wlen, &done);
        fs_iosb(iosb, (u64)(u32)ist, ist == 0 ? (u64)done : 0);
        if (nt10_kobj_iocp_post_file(handle, ctx, (u32)ist, ist == 0 ? (u64)done : 0) == 0)
            kprintf("[fs/io] WriteFile handle=0x%llx len=%llu -> status=0x%x done=%u (IOCP posted)\n", handle, len, (u32)ist, done);
        else
            kprintf("[fs/io] WriteFile handle=0x%llx len=%llu -> status=0x%x done=%u\n", handle, len, (u32)ist, done);
        return (u64)(u32)ist;
    }
    if (handle == 0x104 || handle == 0x108) {
        kprintf("[console] write handle=0x%llx len=%llu\n", handle, len);
        for (u64 i = 0; i < len; i++) console_putc(*(volatile char *)(buf + i));
        if (iosb && user_ptr_ok(iosb, 0x10)) {
            *(volatile u64 *)iosb = NT_STATUS_SUCCESS;
            *(volatile u64 *)(iosb + 8) = len;
        }
        return NT_STATUS_SUCCESS;
    }
    {
        fs_entry_t *e = fs_handle_get(handle);
        if (e && e->is_vfat) {
            nt10_vfat_entry fe;
            u64 off = e->pos;
            u32 st, got = 0;
            if (e->is_vfat_dir) {
                fs_iosb(iosb, NT_STATUS_FILE_IS_A_DIRECTORY, 0);
                return NT_STATUS_FILE_IS_A_DIRECTORY;
            }
            st = nt10_vfat_open_w(&g_vfat_vol, e->wvpath, e->wvpath_len, &fe);
            if (st) { fs_iosb(iosb, st, 0); return st; }
            if (fe.attrs & 0x01u) {
                fs_iosb(iosb, NT_STATUS_ACCESS_DENIED, 0);
                kprintf("[vfat] WriteFile \"%s\" read-only -> ACCESS_DENIED\n", e->vpath);
                return NT_STATUS_ACCESS_DENIED;
            }
            if (ursp) {
                u64 boff_ptr = *(volatile u64 *)(ursp + 0x40);
                if (boff_ptr && user_ptr_ok(boff_ptr, 8)) {
                    i64 bo = *(volatile i64 *)boff_ptr;
                    if (bo >= 0) off = (u64)bo;
                }
            }
            if (off > 0xFFFFFFFFULL || len > 0xFFFFFFFFULL) {
                fs_iosb(iosb, NT_STATUS_DISK_FULL, 0);
                return NT_STATUS_DISK_FULL;
            }
            st = nt10_vfat_write(&g_vfat_vol, e->wvpath, e->wvpath_len,
                                 off, (const void *)buf, (u32)len, &got);
            if (st == 0) {
                e->pos = off + got;
                if (nt10_vfat_open_w(&g_vfat_vol, e->wvpath, e->wvpath_len, &fe) == 0) {
                    e->size = fe.size;
                    e->vfat_slot_off = fe.slot_off;
                }
                if (e->heap_data) { kfree(e->heap_data); e->heap_data = 0; e->data = 0; }
            }
            fs_iosb(iosb, st, st == 0 ? (u64)got : 0);
            kprintf("[vfat] WriteFile \"%s\" off=%llu len=%llu -> status=0x%x done=%u\n",
                    e->vpath, off, len, st, got);
            return (u64)st;
        }
    }
    kprintf("[NtWriteFile] handle=0x%llx len=%llu (unhandled handle)\n", handle, len);
    if (iosb && user_ptr_ok(iosb, 0x10)) { *(volatile u64 *)iosb = NT_STATUS_SUCCESS; *(volatile u64 *)(iosb + 8) = len; }
    return NT_STATUS_SUCCESS;
}

/* ---------------- Ring3 user threads (Round 41) ---------------- */
typedef struct {
    u32 used;
    u32 tid;
    u32 user_tid;
    u32 alive;
    u64 handle;
    u64 teb;
    u64 exit_code;
} nt10_thread_entry_t;

static nt10_thread_entry_t g_tentries[64];
static u32 g_next_user_tid = 0x200;

static void fill_current_thread_entry(nt10_thread_entry_t *e) {
    u32 tid = (u32)sched_current_tid();
    memset(e, 0, sizeof(*e));
    e->used = 1;
    e->tid = tid;
    e->user_tid = sched_user_tid_of_tid(tid);
    e->alive = sched_thread_alive(tid) ? 1u : 0u;
    e->teb = sched_thread_teb(tid);
    e->exit_code = 0;
}

static nt10_thread_entry_t *thread_entry_by_tid(u32 tid) {
    u32 i;
    for (i = 0; i < 64; i++)
        if (g_tentries[i].used && g_tentries[i].tid == tid) return &g_tentries[i];
    return NULL;
}

static nt10_thread_entry_t *thread_entry_by_handle(u64 handle) {
    u32 i;
    for (i = 0; i < 64; i++)
        if (g_tentries[i].used && g_tentries[i].handle == handle) return &g_tentries[i];
    return NULL;
}

static int resolve_thread_handle(u64 handle, nt10_thread_entry_t *out) {
    nt10_thread_entry_t *e;
    if (handle == 0 || handle == (u64)-1 || handle == (u64)-2) {
        fill_current_thread_entry(out);
        return 1;
    }
    e = thread_entry_by_handle(handle);
    if (e) { *out = *e; return 1; }
    /* Fallback: raw kernel thread id handles are still accepted. */
    if (handle < 16) {
        u32 tid = (u32)handle;
        if (tid == (u32)sched_current_tid()) { fill_current_thread_entry(out); return 1; }
        e = thread_entry_by_tid(tid);
        if (e) { *out = *e; return 1; }
    }
    return 0;
}

void nt10_thread_exit_notify(u32 tid, u64 exit_code) {
    nt10_thread_entry_t *e = thread_entry_by_tid(tid);
    if (e) {
        e->alive = 0;
        e->exit_code = exit_code;
    }
    kprintf("[thread] exit tid=%u exit_code=0x%llx\n", tid, exit_code);
}

/* NtCreateThreadEx(ThreadHandle*, DesiredAccess, ObjectAttributes*, ProcessHandle,
 *                  StartRoutine, Argument, CreateFlags, ZeroBits, StackSize,
 *                  MaximumStackSize, AttributeList) - 0xc2 */
static u64 sys_create_thread_ex(u64 out_ptr, u64 access, u64 oa, u64 process,
                                u64 start, u64 arg, u64 flags) {
    u64 stack_pages = 64; /* 256 KiB default */
    u64 stack_size = 0;
    u64 user_rsp = g_syscall_user_rsp;
    u64 stack_base, stack_top, teb, handle, event_handle;
    u32 user_tid, tid = 0;
    int rc;
    nt10_thread_entry_t *ent = NULL;
    (void)access; (void)oa;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if (!start || start >= (1ULL << 47)) return NT_STATUS_INVALID_PARAMETER;
    if (process != (u64)-1 && process != (u64)-2 && process != 0)
        return NT_STATUS_INVALID_HANDLE;
    if (user_rsp && user_ptr_ok(user_rsp + 0x48, 8))
        stack_size = *(volatile u64 *)(user_rsp + 0x48);
    if (stack_size >= 0x10000ULL && stack_size <= 0x400000ULL) {
        stack_pages = (stack_size + 0xFFFULL) >> 12;
        if (stack_pages < 16) stack_pages = 16;
        if (stack_pages > 256) stack_pages = 256;
    }
    kprintf("[thread] NtCreateThreadEx start=0x%llx arg=0x%llx flags=0x%llx stack_size=0x%llx pages=%llu\n",
            start, arg, flags, stack_size, stack_pages);

    stack_base = vmm_user_alloc_pages(0, stack_pages, 0x7ULL | (1ULL << 63));
    if (!stack_base) {
        kprintf("[thread] user stack alloc FAILED (%llu pages)\n", stack_pages);
        return NT_STATUS_NO_MEMORY;
    }
    stack_top = stack_base + stack_pages * 0x1000ULL;
    memset((void *)(stack_top - 0x1000ULL), 0, 0x1000);
    user_rsp = stack_top - 8; /* entry sees RSP%16==8 with a zero return address */
    *(volatile u64 *)user_rsp = 0;

    teb = vmm_user_alloc_pages(0, 2, 0x7ULL | (1ULL << 63));
    if (!teb) {
        kprintf("[thread] TEB alloc FAILED\n");
        return NT_STATUS_NO_MEMORY;
    }
    user_tid = g_next_user_tid++;
    ps_init_new_thread_teb(teb, stack_top, stack_base, user_tid);

    event_handle = nt10_kobj_create_event(0, 0, NULL);
    if (!event_handle) {
        kprintf("[thread] exit event create FAILED\n");
        return NT_STATUS_INSUFFICIENT_RESOURCES;
    }
    rc = sched_create_user_thread("user", start, arg, user_rsp, teb, user_tid,
                                  event_handle, &tid, (flags & 1ULL) ? 1 : 0);
    if (rc != 0) {
        (void)nt10_kobj_close(event_handle);
        return NT_STATUS_INSUFFICIENT_RESOURCES;
    }
    {
        nt10_kobj *ev = nt10_kobj_event_ref(event_handle);
        if (ev) (void)sched_set_thread_exit_event(tid, ev);
    }
    ent = thread_entry_by_tid(tid);
    if (!ent) {
        u32 i;
        for (i = 0; i < 64; i++) if (!g_tentries[i].used) { ent = &g_tentries[i]; break; }
    }
    if (ent) {
        memset(ent, 0, sizeof(*ent));
        ent->used = 1;
        ent->tid = tid;
        ent->user_tid = user_tid;
        ent->alive = 1;
        ent->handle = event_handle;
        ent->teb = teb;
        ent->exit_code = 0;
    }
    *(volatile u64 *)out_ptr = event_handle;
    kprintf("[thread] created tid=%u user_tid=0x%x handle=0x%llx teb=0x%llx stack=0x%llx..0x%llx\n",
            tid, user_tid, event_handle, teb, stack_base, stack_top);
    return NT_STATUS_SUCCESS;
}

static u64 sys_alert_thread_by_thread_id(u64 thread_id) {
    u32 utid = (u32)thread_id;
    if (!sched_alert_user_tid(utid)) {
        kprintf("[thread] NtAlertThreadByThreadId(0x%x) -> STATUS_INVALID_CID\n", utid);
        return NT_STATUS_INVALID_CID;
    }
    kprintf("[thread] NtAlertThreadByThreadId(0x%x) -> ok\n", utid);
    return NT_STATUS_SUCCESS;
}

static u64 sys_wait_for_alert_by_thread_id(u64 address, u64 timeout_ptr) {
    i64 rel = 0;
    u64 tst = sys_event_timeout_to_rel(timeout_ptr, &rel);
    u64 ticks = 0;
    int timed;
    if (tst == NT_STATUS_ACCESS_VIOLATION) return NT_STATUS_ACCESS_VIOLATION;
    timed = (tst == 1);
    if (timed && rel > 0) {
        ticks = ((u64)rel + 9999ULL) / 10000ULL;
        if (ticks == 0) ticks = 1;
    }
    if (sched_wait_alert_current(timed, ticks)) return NT_STATUS_ALERTED;
    return NT_STATUS_TIMEOUT;
}

/* Round 42: NtResumeThread (0x52), NtSuspendThread (0x1bd). */
static u64 sys_resume_thread(u64 handle, u64 prev_ptr) {
    nt10_thread_entry_t ent;
    u32 prev = 0;
    if (!resolve_thread_handle(handle, &ent)) return NT_STATUS_INVALID_HANDLE;
    if (prev_ptr && !user_ptr_ok(prev_ptr, 4)) return NT_STATUS_ACCESS_VIOLATION;
    if (sched_resume_thread_by_tid(ent.tid, &prev) != 0) return NT_STATUS_INVALID_HANDLE;
    if (prev_ptr) *(volatile u32 *)prev_ptr = prev;
    kprintf("[thread] NtResumeThread handle=0x%llx tid=%u prev=%u\n", handle, ent.tid, prev);
    return NT_STATUS_SUCCESS;
}

static u64 sys_suspend_thread(u64 handle, u64 prev_ptr) {
    nt10_thread_entry_t ent;
    u32 prev = 0;
    if (!resolve_thread_handle(handle, &ent)) return NT_STATUS_INVALID_HANDLE;
    if (prev_ptr && !user_ptr_ok(prev_ptr, 4)) return NT_STATUS_ACCESS_VIOLATION;
    if (sched_suspend_thread_by_tid(ent.tid, &prev) != 0) return NT_STATUS_INVALID_HANDLE;
    if (prev_ptr) *(volatile u32 *)prev_ptr = prev;
    kprintf("[thread] NtSuspendThread handle=0x%llx tid=%u prev=%u\n", handle, ent.tid, prev);
    return NT_STATUS_SUCCESS;
}

static u64 sys_query_information_thread(u64 handle, u64 cls, u64 buf, u64 len, u64 retlen) {
    nt10_thread_entry_t ent;
    nt10_thread_entry_t *e;
    if (!resolve_thread_handle(handle, &ent)) {
        kprintf("[NtQueryInformationThread] handle=0x%llx class=0x%llx -> INVALID_HANDLE\n", handle, cls);
        return NT_STATUS_INVALID_HANDLE;
    }
    e = &ent;
    if (cls == 0x00) { /* ThreadBasicInformation */
        if (len < 0x30) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!buf || !user_ptr_ok(buf, 0x30)) return NT_STATUS_ACCESS_VIOLATION;
        memset((void *)buf, 0, 0x30);
        *(volatile u32 *)(buf + 0x00) = e->alive ? 0u : (u32)e->exit_code;
        *(volatile u64 *)(buf + 0x08) = e->teb;
        *(volatile u64 *)(buf + 0x10) = 0x100ULL;          /* UniqueProcess */
        *(volatile u64 *)(buf + 0x18) = e->user_tid;       /* UniqueThread */
        *(volatile u64 *)(buf + 0x20) = 1ULL;              /* AffinityMask */
        *(volatile u32 *)(buf + 0x28) = 16;                /* Priority */
        *(volatile u32 *)(buf + 0x2c) = 8;                 /* BasePriority */
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0x30;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0x0c) { /* ThreadAmILastThread (BOOLEAN) */
        u8 last = (sched_user_thread_count() <= 1) ? 1u : 0u;
        if (len < 1) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!buf || !user_ptr_ok(buf, 1)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u8 *)buf = last;
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 1;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0x02 || cls == 0x03) { /* Priority / BasePriority */
        if (len < 4) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!buf || !user_ptr_ok(buf, 4)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u32 *)buf = (cls == 0x02) ? 16u : 8u;
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 4;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0x04) { /* AffinityMask */
        if (len < 8) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!buf || !user_ptr_ok(buf, 8)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u64 *)buf = 1ULL;
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 8;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0x07) { /* ThreadTimes */
        if (len < 0x40) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!buf || !user_ptr_ok(buf, 0x40)) return NT_STATUS_ACCESS_VIOLATION;
        memset((void *)buf, 0, 0x40);
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0x40;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0x11) { /* ThreadHideFromDebugger */
        if (len < 1) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!buf || !user_ptr_ok(buf, 1)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u8 *)buf = 0;
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 1;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0x2a) { /* ThreadDynamicCodePolicyInfo */
        if (buf && user_ptr_ok(buf, 4) && len >= 4) *(volatile u32 *)buf = 0;
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 4;
        return NT_STATUS_SUCCESS;
    }
    kprintf("[NtQueryInformationThread] handle=0x%llx class=0x%llx len=0x%llx -> NOT_IMPLEMENTED\n", handle, cls, len);
    return NT_STATUS_NOT_IMPLEMENTED;
}

/* NtCreateSemaphore(SemaphoreHandle*, DesiredAccess, ObjectAttributes*, InitialCount, MaximumCount) - 0xC0 */
static u64 sys_create_semaphore(u64 out_ptr, u64 access, u64 oa, u64 initial, u64 maxc) {
    char name[80];
    u64 h;
    (void)access;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if (maxc == 0 || initial > maxc) return NT_STATUS_INVALID_PARAMETER;
    name[0] = 0;
    if (oa) (void)sys_get_oa_name(oa, name, sizeof(name));
    if (name[0] && nt10_kobj_name_in_use(name)) return NT_STATUS_OBJECT_NAME_COLLISION;
    h = nt10_kobj_create_semaphore((u32)initial, (u32)maxc, name[0] ? name : NULL);
    if (!h) return NT_STATUS_INSUFFICIENT_RESOURCES;
    *(volatile u64 *)out_ptr = h;
    kprintf("[kobj] NtCreateSemaphore initial=%u max=%u name=\"%s\" -> handle=0x%llx\n",
            (u32)initial, (u32)maxc, name, h);
    return NT_STATUS_SUCCESS;
}

static u64 sys_open_semaphore(u64 out_ptr, u64 access, u64 oa) {
    char name[80];
    u64 h;
    (void)access;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    name[0] = 0;
    if (oa) (void)sys_get_oa_name(oa, name, sizeof(name));
    if (!name[0]) return NT_STATUS_INVALID_PARAMETER;
    h = nt10_kobj_open_semaphore(name);
    if (!h) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    *(volatile u64 *)out_ptr = h;
    kprintf("[kobj] NtOpenSemaphore name=\"%s\" -> handle=0x%llx\n", name, h);
    return NT_STATUS_SUCCESS;
}

/* NtReleaseSemaphore(Handle, ReleaseCount, PreviousCount*) - 0x0a */
static u64 sys_release_semaphore(u64 handle, u64 release_count, u64 prev_ptr) {
    u32 prev = 0;
    u32 st;
    if ((u32)release_count == 0) return NT_STATUS_INVALID_PARAMETER;
    if (prev_ptr && !user_ptr_ok(prev_ptr, 4)) return NT_STATUS_ACCESS_VIOLATION;
    st = nt10_kobj_release_semaphore(handle, (u32)release_count, &prev);
    if (st == 0 && prev_ptr) *(volatile u32 *)prev_ptr = prev;
    return (u64)st;
}

static u64 sys_query_semaphore(u64 handle, u64 cls, u64 buf, u32 len, u64 retlen_ptr) {
    u32 cur = 0, maxc = 0;
    u32 st;
    if (cls != 0) return NT_STATUS_INVALID_INFO_CLASS;
    if (len < 8) return NT_STATUS_INFO_LENGTH_MISMATCH;
    if (!buf || !user_ptr_ok(buf, 8)) return NT_STATUS_ACCESS_VIOLATION;
    st = nt10_kobj_query_semaphore(handle, &cur, &maxc);
    if (st) return (u64)st;
    *(volatile u32 *)buf = cur;
    *(volatile u32 *)(buf + 4) = maxc;
    if (retlen_ptr && user_ptr_ok(retlen_ptr, 4)) *(volatile u32 *)retlen_ptr = 8;
    return NT_STATUS_SUCCESS;
}
/* ---------------- mutant dispatcher objects ---------------- */
#define NT10_STATUS_MUTANT_NOT_OWNED 0xC0000046u
/* NtCreateMutant(MutantHandle*, DesiredAccess, ObjectAttributes*, BOOLEAN InitialOwner) - 0xB4 */
static u64 sys_create_mutant(u64 out_ptr, u64 access, u64 oa, u64 initial_owner) {
    char name[80];
    u64 h;
    (void)access;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    name[0] = 0;
    if (oa) (void)sys_get_oa_name(oa, name, sizeof(name));
    if (name[0] && nt10_kobj_name_in_use(name)) return NT_STATUS_OBJECT_NAME_COLLISION;
    h = nt10_kobj_create_mutant((u8)initial_owner ? 1u : 0u, name[0] ? name : NULL);
    if (!h) return NT_STATUS_INSUFFICIENT_RESOURCES;
    *(volatile u64 *)out_ptr = h;
    kprintf("[kobj] NtCreateMutant owner=%u name=\"%s\" -> handle=0x%llx\n",
            (u32)((u8)initial_owner ? 1u : 0u), name, h);
    return NT_STATUS_SUCCESS;
}

/* NtOpenMutant(MutantHandle*, DesiredAccess, ObjectAttributes*) - 0x125 */
static u64 sys_open_mutant(u64 out_ptr, u64 access, u64 oa) {
    char name[80];
    u64 h;
    (void)access;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    name[0] = 0;
    if (oa) (void)sys_get_oa_name(oa, name, sizeof(name));
    if (!name[0]) return NT_STATUS_INVALID_PARAMETER;
    h = nt10_kobj_open_mutant(name);
    if (!h) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    *(volatile u64 *)out_ptr = h;
    kprintf("[kobj] NtOpenMutant name=\"%s\" -> handle=0x%llx\n", name, h);
    return NT_STATUS_SUCCESS;
}

/* NtReleaseMutant(MutantHandle, PLONG PreviousCount) - 0x20 */
static u64 sys_release_mutant(u64 handle, u64 prev_ptr) {
    u32 prev = 0;
    u32 st;
    if (prev_ptr && !user_ptr_ok(prev_ptr, 4)) return NT_STATUS_ACCESS_VIOLATION;
    st = nt10_kobj_release_mutant(handle, &prev);
    if (st == 0 && prev_ptr) *(volatile u32 *)prev_ptr = prev;
    return (u64)st;
}

/* NtQueryMutant(MutantHandle, MutantInformationClass, MutantInformation,
 *               MutantInformationLength, ReturnLength*) - 0x156 */
static u64 sys_query_mutant(u64 handle, u64 cls, u64 buf, u32 len, u64 retlen_ptr) {
    u32 count = 0, owned = 0, abandoned = 0, owner_tid = 0;
    u32 st;
    if (cls == 0) { /* MutantBasicInformation: MUTANT_BASIC_INFORMATION (8 bytes) */
        if (len < 8) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!buf || !user_ptr_ok(buf, 8)) return NT_STATUS_ACCESS_VIOLATION;
        st = nt10_kobj_query_mutant(handle, &count, &owned, &abandoned, &owner_tid);
        if (st) return (u64)st;
        memset((void *)buf, 0, 8);
        *(volatile u32 *)buf = count;
        *(volatile u8 *)(buf + 4) = (u8)(owned ? 1 : 0);
        *(volatile u8 *)(buf + 5) = (u8)(abandoned ? 1 : 0);
        if (retlen_ptr && user_ptr_ok(retlen_ptr, 4)) *(volatile u32 *)retlen_ptr = 8;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 1) { /* MutantOwnerInformation: CLIENT_ID (16 bytes) */
        if (len < 16) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!buf || !user_ptr_ok(buf, 16)) return NT_STATUS_ACCESS_VIOLATION;
        st = nt10_kobj_query_mutant(handle, &count, &owned, &abandoned, &owner_tid);
        if (st) return (u64)st;
        memset((void *)buf, 0, 16);
        *(volatile u64 *)buf = 0x100; /* single process id used by NT10 */
        if (owned) *(volatile u64 *)(buf + 8) = (u64)owner_tid + 4;
        if (retlen_ptr && user_ptr_ok(retlen_ptr, 4)) *(volatile u32 *)retlen_ptr = 16;
        return NT_STATUS_SUCCESS;
    }
    return NT_STATUS_INVALID_INFO_CLASS;
}
/* ---------------- I/O completion port syscall bridge ---------------- */
static u64 sys_create_io_completion(u64 out_ptr, u64 access, u64 oa, u64 count) {
    char name[80];
    (void)access;
    if (!out_ptr || !user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    name[0] = 0;
    if (oa) (void)sys_get_oa_name(oa, name, sizeof(name));
    if (name[0] && nt10_kobj_name_in_use(name)) return NT_STATUS_OBJECT_NAME_COLLISION;
    u64 h = nt10_kobj_create_io_completion((u32)count, name[0] ? name : NULL);
    if (!h) return NT_STATUS_INSUFFICIENT_RESOURCES;
    *(volatile u64 *)out_ptr = h;
    kprintf("[kobj] NtCreateIoCompletion depth=%u name=\"%s\" -> handle=0x%llx\n",
            (u32)count, name, h);
    return NT_STATUS_SUCCESS;
}

static u64 sys_open_io_completion(u64 out_ptr, u64 access, u64 oa) {
    char name[80];
    (void)access;
    if (!out_ptr || !user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    name[0] = 0;
    if (oa) (void)sys_get_oa_name(oa, name, sizeof(name));
    if (!name[0]) return NT_STATUS_INVALID_PARAMETER;
    u64 h = nt10_kobj_open_io_completion(name);
    if (!h) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    *(volatile u64 *)out_ptr = h;
    kprintf("[kobj] NtOpenIoCompletion name=\"%s\" -> handle=0x%llx\n", name, h);
    return NT_STATUS_SUCCESS;
}

static u64 sys_set_io_completion(u64 handle, u64 key, u64 apc, u64 status, u64 info) {
    u32 st = nt10_kobj_set_io_completion(handle, key, apc, (u32)status, info);
    if (st == 0)
        kprintf("[kobj] NtSetIoCompletion handle=0x%llx key=0x%llx apc=0x%llx status=0x%x info=0x%llx\n",
                handle, key, apc, (u32)status, info);
    return (u64)st;
}

static u64 sys_remove_io_completion(u64 handle, u64 key_ptr, u64 apc_ptr, u64 iosb_ptr, u64 timeout_ptr) {
    i64 rel = 0;
    u64 tst = sys_event_timeout_to_rel(timeout_ptr, &rel);
    if (tst == NT_STATUS_ACCESS_VIOLATION) return NT_STATUS_ACCESS_VIOLATION;
    if (key_ptr && !user_ptr_ok(key_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if (apc_ptr && !user_ptr_ok(apc_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if (iosb_ptr && !user_ptr_ok(iosb_ptr, 16)) return NT_STATUS_ACCESS_VIOLATION;
    u64 key = 0, apc = 0, info = 0; u32 status = 0;
    u32 st = nt10_kobj_remove_io_completion(handle, tst ? &rel : NULL,
                                            &key, &apc, &status, &info);
    if (st == 0) {
        if (key_ptr) *(volatile u64 *)key_ptr = key;
        if (apc_ptr) *(volatile u64 *)apc_ptr = apc;
        if (iosb_ptr) {
            *(volatile u64 *)iosb_ptr = (u64)status;
            *(volatile u64 *)(iosb_ptr + 8) = info;
        }
        kprintf("[kobj] NtRemoveIoCompletion handle=0x%llx -> key=0x%llx apc=0x%llx status=0x%x info=0x%llx\n",
                handle, key, apc, status, info);
    } else if (st == 0x102 && timeout_ptr && user_ptr_ok(timeout_ptr, 8)) {
        *(volatile i64 *)timeout_ptr = 0;
    }
    return (u64)st;
}

static u64 sys_remove_io_completion_ex(u64 handle, u64 info_ptr, u32 count, u64 removed_ptr,
                                       u64 timeout_ptr, u64 alertable) {
    (void)alertable;
    if (!count) return NT_STATUS_INVALID_PARAMETER;
    if (count > 0x10000u) return NT_STATUS_INVALID_PARAMETER;
    if (!info_ptr || !user_ptr_ok(info_ptr, (u64)count * 32ULL)) return NT_STATUS_ACCESS_VIOLATION;
    if (removed_ptr && !user_ptr_ok(removed_ptr, 4)) return NT_STATUS_ACCESS_VIOLATION;
    i64 rel = 0;
    u64 tst = sys_event_timeout_to_rel(timeout_ptr, &rel);
    if (tst == NT_STATUS_ACCESS_VIOLATION) return NT_STATUS_ACCESS_VIOLATION;
    if (removed_ptr) *(volatile u32 *)removed_ptr = 0;
    u32 n = 0;
    for (;;) {
        u64 key = 0, apc = 0, info = 0; u32 status = 0;
        const i64 *tp = NULL;
        i64 z = 0;
        if (n == 0) tp = tst ? &rel : NULL;
        else tp = &z;
        u32 st = nt10_kobj_remove_io_completion(handle, tp, &key, &apc, &status, &info);
        if (n == 0 && st != 0) {
            if (st == 0x102 && timeout_ptr && user_ptr_ok(timeout_ptr, 8))
                *(volatile i64 *)timeout_ptr = 0;
            return (u64)st;
        }
        if (n > 0 && st != 0) break; /* drained */
        u64 dst = info_ptr + (u64)n * 32ULL;
        *(volatile u64 *)dst = key;
        *(volatile u64 *)(dst + 8) = apc;
        *(volatile u64 *)(dst + 16) = (u64)status;
        *(volatile u64 *)(dst + 24) = info;
        n++;
        if (n >= count) break;
    }
    if (removed_ptr) *(volatile u32 *)removed_ptr = n;
    kprintf("[kobj] NtRemoveIoCompletionEx handle=0x%llx count=%u -> removed=%u\n",
            handle, count, n);
    return NT_STATUS_SUCCESS;
}

static u64 sys_query_io_completion(u64 handle, u64 cls, u64 buf, u32 len, u64 retlen_ptr) {
    if ((u32)cls != 0) return NT_STATUS_INVALID_INFO_CLASS;
    if (len < 4) return NT_STATUS_INFO_LENGTH_MISMATCH;
    if (!buf || !user_ptr_ok(buf, 4)) return NT_STATUS_ACCESS_VIOLATION;
    u32 depth = 0, count = 0;
    u32 st = nt10_kobj_query_io_completion(handle, &depth, &count);
    if (st) return (u64)st;
    *(volatile i32 *)buf = (i32)depth;
    if (retlen_ptr && user_ptr_ok(retlen_ptr, 4)) *(volatile u32 *)retlen_ptr = 4;
    return NT_STATUS_SUCCESS;
}

/* ---------------- registry syscall bridge (ReactOS config port) ---------------- */
static u64 sys_read_unicode(u64 ustr_addr, WCHAR *buf, u32 max_bytes, u32 *out_bytes)
{
    u16 len;
    u64 ptr, copy_len;
    if (out_bytes) *out_bytes = 0;
    if (!ustr_addr) return NT_STATUS_INVALID_PARAMETER;
    if (!user_ptr_ok(ustr_addr, 16)) return NT_STATUS_ACCESS_VIOLATION;
    len = *(volatile u16 *)ustr_addr;
    ptr = *(volatile u64 *)(ustr_addr + 8);
    if (len & 1) return NT_STATUS_INVALID_PARAMETER;
    copy_len = len;
    if (copy_len > max_bytes) return NT_STATUS_BUFFER_OVERFLOW;
    if (copy_len && !user_ptr_ok(ptr, copy_len)) return NT_STATUS_ACCESS_VIOLATION;
    if (copy_len) memcpy(buf, (void *)ptr, copy_len);
    if (buf) buf[copy_len / 2] = 0;
    if (out_bytes) *out_bytes = (u32)copy_len;
    return NT_STATUS_SUCCESS;
}
static u64 sys_read_oa_name(u64 oa_addr, WCHAR *name_buf, u32 max_bytes,
                            u32 *out_bytes, u32 *attrs_out)
{
    u64 ustr, root;
    u64 st;
    if (attrs_out) *attrs_out = 0;
    if (!oa_addr) return NT_STATUS_INVALID_PARAMETER;
    if (!user_ptr_ok(oa_addr, 48)) return NT_STATUS_ACCESS_VIOLATION;
    root = *(volatile u64 *)(oa_addr + 8);
    ustr = *(volatile u64 *)(oa_addr + 16);
    if (attrs_out) *attrs_out = *(volatile u32 *)(oa_addr + 24);
    if (attrs_out) {
        /* expose RootDirectory to callers via high bits? keep separate helper below */
        (void)root;
    }
    if (!ustr) return NT_STATUS_INVALID_PARAMETER;
    st = sys_read_unicode(ustr, name_buf, max_bytes, out_bytes);
    return st;
}
static u64 sys_read_oa_root(u64 oa_addr)
{
    if (!oa_addr || !user_ptr_ok(oa_addr, 16)) return 0;
    return *(volatile u64 *)(oa_addr + 8);
}
/* NtOpenKey / NtOpenKeyEx */
static u64 sys_open_key(u64 out_ptr, u64 access, u64 oa, u64 ex_options) {
    WCHAR name[256];
    u32 nbytes = 0, attrs = 0;
    NT10_REG_KEY *key;
    u64 handle = 0;
    u64 st;
    (void)ex_options;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    *(volatile u64 *)out_ptr = 0;
    st = sys_read_oa_name(oa, name, sizeof(name) - 2, &nbytes, &attrs);
    if (st) return st;
    if (!nbytes) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    {
        NT10_REG_KEY *base = NULL;
        u64 root = sys_read_oa_root(oa);
        if (name[0] != '\\' && root) {
            base = nt10_reg_handle_key(root, NULL);
            if (!base) return NT_STATUS_INVALID_HANDLE;
        }
        key = nt10_reg_lookup(base, name, nbytes, (attrs & 0x40) ? 1 : 0);
    }
    if (!key) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    st = nt10_reg_handle_open(key, (u32)access, &handle);
    if (st) return st;
    *(volatile u64 *)out_ptr = handle;
    return NT_STATUS_SUCCESS;
}
static u64 sys_create_key(u64 out_ptr, u64 access, u64 oa, u64 title,
                          u64 class_ustr, u64 options)
{
    WCHAR name[256];
    u32 nbytes = 0, attrs = 0, disp = 0;
    NT10_REG_KEY *key;
    u64 handle = 0, st;
    (void)title; (void)class_ustr; (void)options;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    *(volatile u64 *)out_ptr = 0;
    st = sys_read_oa_name(oa, name, sizeof(name) - 2, &nbytes, &attrs);
    if (st) return st;
    if (!nbytes) return NT_STATUS_INVALID_PARAMETER;
    {
        NT10_REG_KEY *base = NULL;
        u64 root = sys_read_oa_root(oa);
        if (name[0] != '\\' && root) {
            base = nt10_reg_handle_key(root, NULL);
            if (!base) return NT_STATUS_INVALID_HANDLE;
        }
        key = nt10_reg_create(base, name, nbytes, (attrs & 0x40) ? 1 : 1, &disp);
    }
    if (!key) return NT_STATUS_INSUFFICIENT_RESOURCES;
    st = nt10_reg_handle_open(key, (u32)access, &handle);
    if (st) return st;
    *(volatile u64 *)out_ptr = handle;
    return NT_STATUS_SUCCESS;
}
static u64 sys_query_value_key(u64 handle, u64 name_ustr, u64 info_class,
                               u64 buf, u64 len, u64 retlen_ptr)
{
    WCHAR name[256];
    u32 nbytes = 0, type = 0, data_len = 0, required = 0, off = 0;
    NT10_REG_KEY *key;
    u64 st;
    key = nt10_reg_handle_key(handle, NULL);
    if (!key) return NT_STATUS_INVALID_HANDLE;
    st = name_ustr ? sys_read_unicode(name_ustr, name, sizeof(name) - 2, &nbytes) : (nbytes = 0, 0);
    if (st) return st;
    st = nt10_reg_value_info(key, name, nbytes, &type, &data_len);
    if (st) return st;
    if (info_class == 0) {              /* KeyValueBasicInformation */
        required = 12 + nbytes;
        off = 12;
    } else if (info_class == 1 || info_class == 3) { /* FullInformation */
        required = 20 + nbytes + data_len;
        off = 20 + nbytes;
    } else {                              /* PartialInformation (2,4) */
        required = 12 + data_len;
        off = 12;
    }
    if (retlen_ptr) {
        if (!user_ptr_ok(retlen_ptr, 4)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u32 *)retlen_ptr = required;
    }
    if (!buf || len < required) {
        if (buf && len && !user_ptr_ok(buf, len)) return NT_STATUS_ACCESS_VIOLATION;
        return (info_class == 0 || info_class == 1 || info_class == 3) ?
               NT_STATUS_BUFFER_TOO_SMALL : NT_STATUS_BUFFER_OVERFLOW;
    }
    if (!user_ptr_ok(buf, required)) return NT_STATUS_ACCESS_VIOLATION;
    if (info_class == 0) {
        *(volatile u32 *)(buf + 0) = 0;
        *(volatile u32 *)(buf + 4) = type;
        *(volatile u32 *)(buf + 8) = nbytes;
        if (nbytes) memcpy((void *)(buf + 12), name, nbytes);
        return NT_STATUS_SUCCESS;
    }
    if (info_class == 1 || info_class == 3) {
        *(volatile u32 *)(buf + 0) = 0;
        *(volatile u32 *)(buf + 4) = type;
        *(volatile u32 *)(buf + 8) = off;
        *(volatile u32 *)(buf + 12) = data_len;
        *(volatile u32 *)(buf + 16) = nbytes;
        if (nbytes) memcpy((void *)(buf + 20), name, nbytes);
    } else {
        *(volatile u32 *)(buf + 0) = 0;
        *(volatile u32 *)(buf + 4) = type;
        *(volatile u32 *)(buf + 8) = data_len;
    }
    if (data_len) {
        u32 got = 0;
        u32 st2 = nt10_reg_query_value_raw(key, name, nbytes, NULL,
                                           (void *)(buf + off), data_len, &got);
        if (st2) return st2;
    }
    return NT_STATUS_SUCCESS;
}
static u64 sys_set_value_key(u64 handle, u64 name_ustr, u64 title,
                             u64 type, u64 data_ptr, u64 data_len)
{
    WCHAR name[256];
    u32 nbytes = 0;
    NT10_REG_KEY *key;
    u64 st;
    (void)title;
    key = nt10_reg_handle_key(handle, NULL);
    if (!key) return NT_STATUS_INVALID_HANDLE;
    st = sys_read_unicode(name_ustr, name, sizeof(name) - 2, &nbytes);
    if (st) return st;
    if (data_len && !user_ptr_ok(data_ptr, data_len)) return NT_STATUS_ACCESS_VIOLATION;
    if (data_len > 0x10000) return NT_STATUS_INVALID_PARAMETER;
    return nt10_reg_set_value(key, name, nbytes, (u32)type, (const void *)data_ptr, (u32)data_len);
}
static u64 sys_write_key_info(NT10_REG_KEY *key, u64 info_class, u64 buf, u64 len, u64 retlen_ptr)
{
    WCHAR path[300];
    NT10_REG_STATS stats;
    u32 hdr, path_bytes = 0, required;
    if (!key) return NT_STATUS_INVALID_HANDLE;
    nt10_reg_key_stats(key, &stats);
    if (nt10_reg_key_full_path(key, path, sizeof(path), &path_bytes))
        path_bytes = 0;
    if (info_class == 0) hdr = 16;          /* KEY_BASIC_INFORMATION */
    else if (info_class == 1) hdr = 24;     /* KEY_NODE_INFORMATION */
    else hdr = 44;                          /* KEY_FULL_INFORMATION */
    required = hdr + path_bytes;
    if (retlen_ptr) {
        if (!user_ptr_ok(retlen_ptr, 4)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u32 *)retlen_ptr = required;
    }
    if (!buf || len < required) {
        if (buf && len && !user_ptr_ok(buf, len)) return NT_STATUS_ACCESS_VIOLATION;
        return NT_STATUS_BUFFER_TOO_SMALL;
    }
    if (!user_ptr_ok(buf, required)) return NT_STATUS_ACCESS_VIOLATION;
    memset((void *)buf, 0, hdr);
    *(volatile u64 *)(buf + 0) = (u64)stats.last_write;
    if (info_class == 0) {
        *(volatile u32 *)(buf + 8) = 0;
        *(volatile u32 *)(buf + 12) = path_bytes;
    } else if (info_class == 1) {
        *(volatile u32 *)(buf + 8) = 0;     /* TitleIndex */
        *(volatile u32 *)(buf + 12) = 0;    /* ClassOffset */
        *(volatile u32 *)(buf + 16) = 0;    /* ClassLength */
        *(volatile u32 *)(buf + 20) = path_bytes;
    } else {
        *(volatile u32 *)(buf + 8) = 0;     /* TitleIndex */
        *(volatile u32 *)(buf + 12) = stats.subkeys;
        *(volatile u32 *)(buf + 16) = stats.max_name_len;
        *(volatile u32 *)(buf + 20) = stats.max_class_len;
        *(volatile u32 *)(buf + 24) = stats.values;
        *(volatile u32 *)(buf + 28) = stats.max_value_name_len;
        *(volatile u32 *)(buf + 32) = stats.max_value_data_len;
        *(volatile u32 *)(buf + 36) = 0;    /* ClassLength */
        *(volatile u32 *)(buf + 40) = path_bytes;
    }
    if (path_bytes) memcpy((void *)(buf + hdr), path, path_bytes);
    return NT_STATUS_SUCCESS;
}
static u64 sys_query_key(u64 handle, u64 info_class, u64 buf, u64 len, u64 retlen_ptr)
{
    NT10_REG_KEY *key = nt10_reg_handle_key(handle, NULL);
    u64 qst;
    if (!key) return NT_STATUS_INVALID_HANDLE;
    if (info_class == 7) { /* KeyHandleTagsInformation: KEY_HANDLE_TAGS_INFORMATION (ULONG HandleTags) */
        if (retlen_ptr) {
            if (!user_ptr_ok(retlen_ptr, 4)) return NT_STATUS_ACCESS_VIOLATION;
            *(volatile u32 *)retlen_ptr = 4;
        }
        if (!buf || len < 4) return NT_STATUS_BUFFER_TOO_SMALL;
        if (!user_ptr_ok(buf, 4)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u32 *)buf = 0;
        return NT_STATUS_SUCCESS;
    }
    if (info_class > 2) return NT_STATUS_INVALID_INFO_CLASS;
    qst = sys_write_key_info(key, info_class, buf, len, retlen_ptr);
    return qst;
}
static u64 sys_enum_key(u64 handle, u64 index, u64 info_class, u64 buf, u64 len, u64 retlen_ptr)
{
    NT10_REG_KEY *key = nt10_reg_handle_key(handle, NULL), *child;
    WCHAR nbuf[300];
    u32 nbytes = 0, hdr, required, path_bytes = 0;
    i64 lw = 0;
    u64 st;
    if (!key) return NT_STATUS_INVALID_HANDLE;
    st = nt10_reg_enum_key(key, (u32)index, nbuf, 299, &nbytes, &lw);
    if (st) return st;
    hdr = (info_class == 0) ? 16 : (info_class == 1 ? 24 : 44);
    required = hdr + nbytes;
    if (retlen_ptr) {
        if (!user_ptr_ok(retlen_ptr, 4)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u32 *)retlen_ptr = required;
    }
    if (!buf || len < required) {
        if (buf && len && !user_ptr_ok(buf, len)) return NT_STATUS_ACCESS_VIOLATION;
        return NT_STATUS_BUFFER_TOO_SMALL;
    }
    if (!user_ptr_ok(buf, required)) return NT_STATUS_ACCESS_VIOLATION;
    /* Resolve the child to report its own full-path key name (Windows enumeration
     * returns the child's full path in KEY_*_INFORMATION.NameLength). */
    child = nt10_reg_lookup(key, nbuf, nbytes, 1);
    if (child) {
        st = sys_write_key_info(child, info_class, buf, len, NULL);
        if (st == NT_STATUS_SUCCESS) {
            if (retlen_ptr) *(volatile u32 *)retlen_ptr = required;
            return NT_STATUS_SUCCESS;
        }
    }
    memset((void *)buf, 0, hdr);
    *(volatile u64 *)(buf + 0) = (u64)lw;
    *(volatile u32 *)(buf + hdr - 4) = nbytes;
    if (nbytes) memcpy((void *)(buf + hdr), nbuf, nbytes);
    (void)path_bytes;
    return NT_STATUS_SUCCESS;
}
static u64 sys_enum_value_key(u64 handle, u64 index, u64 info_class, u64 buf, u64 len)
{
    NT10_REG_KEY *key = nt10_reg_handle_key(handle, NULL);
    WCHAR nbuf[256];
    u32 nbytes = 0, type = 0, data_len = 0, hdr, off, required;
    const u8 *data = NULL;
    u64 st;
    if (!key) return NT_STATUS_INVALID_HANDLE;
    st = nt10_reg_enum_value(key, (u32)index, nbuf, 255, &nbytes, &type, &data, &data_len);
    if (st) return st;
    if (info_class == 0) { required = 12 + nbytes; off = 12; hdr = 12; }
    else if (info_class == 1 || info_class == 3) { required = 20 + nbytes + data_len; off = 20 + nbytes; hdr = 20; }
    else { required = 12 + data_len; off = 12; hdr = 12; }
    if (!buf || len < required) {
        if (buf && len && !user_ptr_ok(buf, len)) return NT_STATUS_ACCESS_VIOLATION;
        return NT_STATUS_BUFFER_TOO_SMALL;
    }
    if (!user_ptr_ok(buf, required)) return NT_STATUS_ACCESS_VIOLATION;
    memset((void *)buf, 0, hdr);
    if (info_class == 0) {
        *(volatile u32 *)(buf + 0) = 0;
        *(volatile u32 *)(buf + 4) = type;
        *(volatile u32 *)(buf + 8) = nbytes;
        if (nbytes) memcpy((void *)(buf + 12), nbuf, nbytes);
        return NT_STATUS_SUCCESS;
    }
    if (info_class == 1 || info_class == 3) {
        *(volatile u32 *)(buf + 0) = 0;
        *(volatile u32 *)(buf + 4) = type;
        *(volatile u32 *)(buf + 8) = off;
        *(volatile u32 *)(buf + 12) = data_len;
        *(volatile u32 *)(buf + 16) = nbytes;
        if (nbytes) memcpy((void *)(buf + 20), nbuf, nbytes);
    } else {
        *(volatile u32 *)(buf + 0) = 0;
        *(volatile u32 *)(buf + 4) = type;
        *(volatile u32 *)(buf + 8) = data_len;
    }
    if (data_len && data) memcpy((void *)(buf + off), data, data_len);
    return NT_STATUS_SUCCESS;
}
static u64 sys_delete_key(u64 handle)
{
    NT10_REG_KEY *key = nt10_reg_handle_key(handle, NULL);
    u32 st;
    if (!key) return NT_STATUS_INVALID_HANDLE;
    st = nt10_reg_delete_key(key, 0);
    if (st == NT_STATUS_SUCCESS) nt10_reg_handle_close(handle);
    return st;
}
static u64 sys_delete_value_key(u64 handle, u64 name_ustr)
{
    NT10_REG_KEY *key = nt10_reg_handle_key(handle, NULL);
    WCHAR name[256];
    u32 nbytes = 0;
    u64 st;
    if (!key) return NT_STATUS_INVALID_HANDLE;
    st = sys_read_unicode(name_ustr, name, sizeof(name) - 2, &nbytes);
    if (st) return st;
    return nt10_reg_delete_value(key, name, nbytes);
}
static u64 sys_flush_key(u64 handle)
{
    NT10_REG_KEY *key = nt10_reg_handle_key(handle, NULL);
    if (!key) return NT_STATUS_INVALID_HANDLE;
    /* Serialize the registry as NTH1 and persist it into RAMFS; no block
     * device exists yet, so this survives only within the current boot. */
    u64 need = 0;
    u32 st = nt10_reg_hive_save(NULL, 0, &need);
    if (st) return st;
    if (!need || need > 64ULL * 1024 * 1024) return NT_STATUS_INSUFFICIENT_RESOURCES;
    u8 *buf = (u8 *)kmalloc(need);
    if (!buf) return NT_STATUS_INSUFFICIENT_RESOURCES;
    u64 out = 0;
    st = nt10_reg_hive_save(buf, need, &out);
    if (st == 0) {
        if (nt10_ramfs_write_file("nt10_hive.sav", buf, out)) {
            kprintf("[reg] NtFlushKey: wrote nt10_hive.sav bytes=%llu keys=%u values=%u\n",
                    out, nt10_reg_count_keys(), nt10_reg_count_values());
        } else {
            kprintf("[reg] NtFlushKey: RAMFS write nt10_hive.sav FAILED\n");
            st = STATUS_ACCESS_DENIED;
        }
    }
    kfree(buf);
    return st;
}

/* NtQueryInformationToken(TokenHandle, TokenInformationClass, TokenInformation, TokenInformationLength, ReturnLength*) - 0x21 */
static u64 sys_query_information_token(u64 tok, u64 cls, u64 buf, u64 len, u64 retlen) {
    (void)tok;
    if (len && buf && user_ptr_ok(buf, len)) {
        u64 i;
        for (i = 0; i < len; i++) ((volatile u8 *)buf)[i] = 0;
    }
    if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = (u32)len;
    kprintf("[syscall] NtQueryInformationToken (#0x21) class=0x%llx len=0x%llx -> zeroed SUCCESS\n", cls, len);
    return NT_STATUS_SUCCESS;
}
/* NtCreateSection(SectionHandle*, DesiredAccess, ObjectAttributes*, MaxSize*, SectionPageProtection, AllocationAttributes, FileHandle) - 0x4a */
static u64 sys_create_section(u64 out_ptr, u64 access, u64 oa, u64 maxsize, u64 prot, u64 alloc) {
    (void)access; (void)oa; (void)maxsize; (void)prot; (void)alloc;
    if (out_ptr && user_ptr_ok(out_ptr, 8)) *(volatile u64 *)out_ptr = fake_handle_new();
    return NT_STATUS_SUCCESS;
}

static u64 sys_initialize_nls_files(u64 base_out, u64 locale_out, u64 casing_out, u64 ver_out) {
    if (!g_nls_locale_va || !g_nls_locale_size)
        return NT_STATUS_NOT_IMPLEMENTED;
    if (!user_ptr_ok(base_out, 8) || !user_ptr_ok(locale_out, 4))
        return NT_STATUS_ACCESS_VIOLATION;
    *(volatile u64 *)base_out = g_nls_locale_va;
    *(volatile u32 *)locale_out = 0x409;
    if (casing_out && user_ptr_ok(casing_out, 8)) *(volatile u64 *)casing_out = 0;
    if (ver_out && user_ptr_ok(ver_out, 4)) *(volatile u32 *)ver_out = 0;
    kprintf("[syscall] NtInitializeNlsFiles (#0x100) -> base=0x%llx locale=0x409 size=0x%llx\n",
            g_nls_locale_va, g_nls_locale_size);
    return NT_STATUS_SUCCESS;
}

static u64 sys_open_section(u64 handle_ptr, u64 access, u64 oa_ptr) {
    (void)access; (void)oa_ptr;
    kprintf("[syscall] NtOpenSection (#0x37) handle_ptr=0x%llx access=0x%llx -> fake handle 0x100\n",
            handle_ptr, access);
    if (user_ptr_ok(handle_ptr, 8)) *(volatile u64 *)handle_ptr = 0x100;
    return NT_STATUS_SUCCESS;
}

static u64 sys_delay_execution(u64 alertable, u64 interval_ptr) {
    i64 delta;
    u64 ms, ticks;
    (void)alertable;
    if (!user_ptr_ok(interval_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    delta = *(volatile i64 *)interval_ptr;
    if (delta >= 0) return NT_STATUS_SUCCESS;
    ms = ((u64)(-delta) + 9999ULL) / 10000ULL;
    ticks = (ms + (1000ULL / g_timer_hz) - 1ULL) / (1000ULL / g_timer_hz);
    if (ticks == 0) ticks = 1;
    if (ticks > 1000) ticks = 1000;
    /* Real blocking wait: the thread sleeps in THREAD_SLEEPING and other
     * threads run; the PIT scheduler tick wakes it at wake_tick. */
    thread_sleep(ticks);
    return NT_STATUS_SUCCESS;
}

static void print_user_stack_trace(void) {
    u64 rsp = g_syscall_user_rsp;
    int printed = 0;
    kprintf("  user stack trace (from rsp=0x%llx):\n", rsp);
    for (u64 off = 0; off < 0x300 && printed < 14; off += 8) {
        u64 v;
        if (!user_ptr_ok(rsp + off, 8)) break;
        v = *(volatile u64 *)(rsp + off);
        if (g_python_mode) kprintf("    [raw rsp+0x%llx] 0x%llx\n", off, v);
        if (v < 0x180000000ULL || v >= 0x202000000ULL) continue;
        for (u32 i = 0; i < pe_module_count(); i++) {
            const char *nm = 0; u64 base = 0, sz = 0, ent = 0;
            if (!pe_module_get(i, &nm, &base, &sz, &ent)) continue;
            if (v >= base && v < base + sz) {
                kprintf("    [rsp+0x%llx] %s+0x%llx (0x%llx)\n", off, nm, v - base, v);
                printed++;
                break;
            }
        }
    }
}

static void sys_terminate_process(u64 handle, u64 exit_status) {
    u64 ticks_during_ring3 = g_ticks - g_r3_entry_ticks;
    (void)nt10_kobj_abandon_thread((u32)sched_current_tid());
    if (g_python_mode) {
        kprintf("[python] original python.exe called NtTerminateProcess: handle=0x%llx exit_status=%llu, ticks_while_CPL3=%llu user_rip=0x%llx\n",
                handle, exit_status, ticks_during_ring3, g_syscall_user_rip);
        {
            u64 *rv = (u64 *)0x70030800ULL;
            kprintf("  dllmain ret: kb=%llx ucrt=%llx bcrypt=%llx vcrt=%llx vcrt1=%llx py=%llx\n",
                    rv[0], rv[1], rv[2], rv[3], rv[4], rv[5]);
        }
        print_user_stack_trace();
        kprintf("PYTHON_ATTEMPT_EXIT status=%llu\n", exit_status);
        qemu_exit(0);
    }
    kprintf("[syscall] NtTerminateProcess (#0x2C): handle=0x%llx exit_status=%llu, r3 DisplayString calls=%llu, PIT ticks while CPL3=%llu\n",
            handle, exit_status, g_r3_display_count, ticks_during_ring3);
    kprintf("[syscall] ring3 memory syscalls: alloc=%llu protect=%llu query=%llu free=%llu\n",
            g_r3_mem_alloc_count, g_r3_mem_protect_count,
            g_r3_mem_query_count, g_r3_mem_free_count);
    if ((exit_status & 0xFF) == 0 && g_r3_display_count > 0 && ticks_during_ring3 > 0 &&
        g_r3_mem_alloc_count > 0 && g_r3_mem_protect_count > 0 &&
        g_r3_mem_query_count > 0 && g_r3_mem_free_count > 0) {
        kprintf("NT10_R3_SYSCALL_PASS\n");
        kprintf("NT10_SELFTEST_PASS\n");
        qemu_exit(0);
    }
    kprintf("NT10_R3_SYSCALL_FAIL\n");
    qemu_exit(3);
}

/* NtTerminateThread(ThreadHandle, ExitStatus) - 0x53.
 * Ring3 worker threads really exit via thread_exit (their exit event is
 * signaled and other threads keep running); terminating the main thread keeps
 * the historical process-exit behavior (Windows exits a process when its last
 * thread terminates). */
static u64 sys_terminate_thread(u64 handle, u64 exit_status) {
    u32 cur = (u32)sched_current_tid();
    u32 tid = cur;
    nt10_thread_entry_t ent;
    if (handle == 0 || handle == (u64)-1 || handle == (u64)-2) {
        tid = cur;
    } else if (resolve_thread_handle(handle, &ent)) {
        tid = ent.tid;
    }
    if (tid == cur) {
        u32 ab = nt10_kobj_abandon_thread(tid);
        kprintf("[syscall] NtTerminateThread (#0x53): handle=0x%llx exit_status=%llu tid=%u abandoned=%u\n",
                handle, exit_status, (u64)tid, (u64)ab);
        if (cur == 0) {
            sys_terminate_process(0, exit_status);
            return NT_STATUS_SUCCESS;
        }
        sched_exit_current_thread(exit_status);
        return NT_STATUS_SUCCESS;
    }
    kprintf("[syscall] NtTerminateThread (#0x53): remote handle=0x%llx exit_status=%llu tid=%u (current=%u)\n",
            handle, exit_status, (u64)tid, (u64)cur);
    (void)nt10_kobj_abandon_thread(tid);
    (void)sched_terminate_thread_by_tid(tid, exit_status);
    return NT_STATUS_SUCCESS;
}

static u64 sys_close(u64 handle) {
    fs_entry_t *e = fs_handle_get(handle);
    if (io_handle_is_new(handle)) {
        (void)nt10_kobj_iocp_unbind_file(handle);
        int ist = nt10_io_close_handle(handle);
        kprintf("[fs/io] Close handle=0x%llx -> status=0x%x\n", handle, (u32)ist);
        return (u64)(u32)ist;
    }
    if (e) {
        kprintf("[fs] Close handle=0x%llx (%s)%s\n", handle, e->name,
                e->permanent ? " (permanent object kept)" : "");
        if (!e->permanent) {
            if (e->is_vfat && e->delete_pending) {
                u32 dst = nt10_vfat_delete(&g_vfat_vol, e->wvpath, e->wvpath_len);
                kprintf("[vfat] Close delete-pending \"%s\" -> status=0x%x\n", e->vpath, dst);
            }
            if (e->heap_data) kfree(e->heap_data);
            memset(e, 0, sizeof(*e));
        }
        return NT_STATUS_SUCCESS;
    }
    if (nt10_reg_handle_close(handle)) {
        kprintf("[reg] Close key handle=0x%llx\n", handle);
    }
    {
        int cr = nt10_kobj_close_checked(handle);
        if (cr == 2) {
            kprintf("[kobj] Close handle=0x%llx refused: protected from close\n", handle);
            return 0xC0000235ULL; /* STATUS_HANDLE_NOT_CLOSABLE */
        }
        if (cr == 1) {
            kprintf("[kobj] Close event handle=0x%llx\n", handle);
            return NT_STATUS_SUCCESS;
        }
    }
    return NT_STATUS_SUCCESS;
}

/* ---- Atom table (NtAddAtom / NtFindAtom / NtDeleteAtom / NtQueryInformationAtom) ---- */
#define ATOM_SLOT_MAX 64
#define ATOM_VALUE_BASE 0xC001U
typedef struct {
    u16 used;
    u16 refs;
    u16 flags;
    u16 len;
    u16 name[256];
} atom_slot_t;
static atom_slot_t g_atoms[ATOM_SLOT_MAX];

static u16 atom_upper(u16 c) {
    if (c >= 'a' && c <= 'z') return (u16)(c - 'a' + 'A');
    return c;
}
static int atom_name_valid(u64 ptr, u64 len) {
    if (len == 0 || len > 512 || (len & 1)) return NT_STATUS_INVALID_PARAMETER;
    if (!user_ptr_ok(ptr, len)) return NT_STATUS_ACCESS_VIOLATION;
    return 0;
}
static int atom_find_slot(u64 ptr, u64 len) {
    u32 n = (u32)(len / 2);
    for (u32 i = 0; i < ATOM_SLOT_MAX; i++) {
        atom_slot_t *a = &g_atoms[i];
        if (!a->used || a->len != (u16)len) continue;
        u32 k = 0;
        for (; k < n; k++) {
            u16 c1 = atom_upper(a->name[k]);
            u16 c2 = atom_upper(*(volatile u16 *)(ptr + (u64)k * 2));
            if (c1 != c2) break;
        }
        if (k == n) return (int)i;
    }
    return -1;
}
static u64 sys_add_atom(u64 name_ptr, u64 len, u64 out_atom) {
    int st = atom_name_valid(name_ptr, len);
    kprintf("[atom] add ptr=0x%llx len=%llu out=0x%llx st=0x%x\n", name_ptr, len, out_atom, (u32)st);
    int idx;
    u64 atom;
    if (st) return (u64)st;
    if (out_atom && !user_ptr_ok(out_atom, 2)) return NT_STATUS_ACCESS_VIOLATION;
    idx = atom_find_slot(name_ptr, len);
    if (idx >= 0) {
        if (g_atoms[idx].refs != 0xFFFF) g_atoms[idx].refs++;
    } else {
        for (u32 i = 0; i < ATOM_SLOT_MAX; i++) {
            if (!g_atoms[i].used) { idx = (int)i; break; }
        }
        if (idx < 0) return NT_STATUS_NO_MEMORY;
        g_atoms[idx].used = 1;
        g_atoms[idx].refs = 1;
        g_atoms[idx].flags = 0;
        g_atoms[idx].len = (u16)len;
        for (u32 k = 0; k < (u32)(len / 2); k++)
            g_atoms[idx].name[k] = *(volatile u16 *)(name_ptr + (u64)k * 2);
    }
    atom = ATOM_VALUE_BASE + (u64)idx;
    if (out_atom) *(volatile u16 *)out_atom = (u16)atom;
    return NT_STATUS_SUCCESS;
}
static u64 sys_find_atom(u64 name_ptr, u64 len, u64 out_atom) {
    int st = atom_name_valid(name_ptr, len);
    kprintf("[atom] find ptr=0x%llx len=%llu out=0x%llx st=0x%x\n", name_ptr, len, out_atom, (u32)st);
    int idx;
    if (st) return (u64)st;
    if (out_atom && !user_ptr_ok(out_atom, 2)) return NT_STATUS_ACCESS_VIOLATION;
    idx = atom_find_slot(name_ptr, len);
    if (idx < 0) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    if (out_atom) *(volatile u16 *)out_atom = (u16)(ATOM_VALUE_BASE + (u64)idx);
    return NT_STATUS_SUCCESS;
}
static u64 sys_delete_atom(u64 atom) {
    u64 idx = atom - ATOM_VALUE_BASE;
    kprintf("[atom] delete atom=0x%llx idx=%llu used=%u\n", atom, idx, idx < ATOM_SLOT_MAX ? g_atoms[idx].used : 99);
    if (atom > 0xFFFF || idx >= ATOM_SLOT_MAX || !g_atoms[idx].used) return NT_STATUS_INVALID_PARAMETER;
    if (g_atoms[idx].refs > 1) {
        g_atoms[idx].refs--;
    } else {
        memset(&g_atoms[idx], 0, sizeof(g_atoms[idx]));
    }
    return NT_STATUS_SUCCESS;
}
static u64 sys_query_information_atom(u64 atom, u64 cls, u64 buf, u64 len, u64 retlen) {
    u64 idx = atom - ATOM_VALUE_BASE;
    kprintf("[atom] query atom=0x%llx cls=%llu buf=0x%llx len=%llu ret=0x%llx\n", atom, cls, buf, len, retlen);
    if (atom > 0xFFFF || idx >= ATOM_SLOT_MAX || !g_atoms[idx].used) return NT_STATUS_INVALID_PARAMETER;
    if (retlen && !user_ptr_ok(retlen, 4)) return NT_STATUS_ACCESS_VIOLATION;
    if (cls == 0) {
        atom_slot_t *a = &g_atoms[idx];
        u64 need = 6 + a->len;
        if (retlen) *(volatile u32 *)retlen = (u32)need;
        if (len < need) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!buf || !user_ptr_ok(buf, need)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u16 *)(buf + 0) = a->refs;
        *(volatile u16 *)(buf + 2) = a->flags;
        *(volatile u16 *)(buf + 4) = a->len;
        for (u32 k = 0; k < (u32)(a->len / 2); k++)
            *(volatile u16 *)(buf + 6 + (u64)k * 2) = a->name[k];
        return NT_STATUS_SUCCESS;
    }
    if (cls == 1) {
        u32 count = 0;
        for (u32 i = 0; i < ATOM_SLOT_MAX; i++) if (g_atoms[i].used) count++;
        u64 need = 4 + (u64)count * 2;
        if (retlen) *(volatile u32 *)retlen = (u32)need;
        if (len < need) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!buf || !user_ptr_ok(buf, need)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u32 *)buf = count;
        u32 out = 0;
        for (u32 i = 0; i < ATOM_SLOT_MAX; i++) {
            if (g_atoms[i].used) {
                *(volatile u16 *)(buf + 4 + (u64)out * 2) = (u16)(ATOM_VALUE_BASE + i);
                out++;
            }
        }
        return NT_STATUS_SUCCESS;
    }
    return NT_STATUS_INVALID_INFO_CLASS;
}

/* ---- NtAllocateUuids ---- */
static u64 g_uuid_state = 0x9E3779B97F4A7C15ULL;
static u64 uuid_next(void) {
    u64 x = g_uuid_state;
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    g_uuid_state = x;
    return x;
}
static u64 sys_allocate_uuids(u64 time_ptr, u64 range_ptr, u64 seq_ptr, u64 seed_ptr) {
    u64 x;
    kprintf("[uuid] alloc t=0x%llx r=0x%llx s=0x%llx seed=0x%llx\n", time_ptr, range_ptr, seq_ptr, seed_ptr);
    if (!user_ptr_ok(time_ptr, 8) || !user_ptr_ok(range_ptr, 4) ||
        !user_ptr_ok(seq_ptr, 4) || !user_ptr_ok(seed_ptr, 6))
        return NT_STATUS_ACCESS_VIOLATION;
    x = uuid_next();
    *(volatile u64 *)time_ptr = (u64)g_ticks * 100000ULL + 0x01D0000000000000ULL;
    *(volatile u32 *)range_ptr = (u32)((x >> 32) & 0x7FFFFFFFU);
    *(volatile u32 *)seq_ptr = (u32)x;
    /* 6-byte seed, matching the 19045 layout: DWORD at +0, WORD at +4 */
    *(volatile u32 *)(seed_ptr + 0) = (u32)(x >> 17);
    *(volatile u16 *)(seed_ptr + 4) = (u16)(x >> 49);
    return NT_STATUS_SUCCESS;
}

/* ---- NtCompareSigningLevels ---- */
static u64 sys_compare_signing_levels(u64 first, u64 second) {
    kprintf("[sign] compare %llu vs %llu\n", first, second);
    /* Higher/equal signing level satisfies the comparison; no CI policy present. */
    return (first >= second) ? NT_STATUS_SUCCESS : NT_STATUS_INVALID_IMAGE_HASH;
}

/* ---- NtShutdownSystem ---- */
static inline void sys_outb(u16 port, u8 val) {
    __asm__ __volatile__("outb %0, %1" : : "a"(val), "Nd"(port));
}
static inline void sys_outw(u16 port, u16 val) {
    __asm__ __volatile__("outw %0, %1" : : "a"(val), "Nd"(port));
}
static u64 sys_shutdown_system(u64 action) {
    if (action == 0 || action == 2) {          /* ShutdownNoReboot / ShutdownPowerOff */
        kprintf("[syscall] NtShutdownSystem action=%llu -> ACPI S5 poweroff\n", action);
        sys_outw(0x604, 0x2000);               /* QEMU q35 PIIX4 ACPI S5 */
        sys_outw(0xB004, 0x2000);              /* older QEMU/Bochs fallback */
        for (;;) __asm__ __volatile__("cli; hlt");
    }
    if (action == 1) {                         /* ShutdownReboot */
        kprintf("[syscall] NtShutdownSystem action=1 -> reboot\n");
        sys_outb(0xCF9, 0x06);                 /* reset control */
        sys_outb(0x64, 0xFE);                  /* 8042 keyboard reset fallback */
        for (;;) __asm__ __volatile__("cli; hlt");
    }
    return NT_STATUS_INVALID_PARAMETER;
}

/* ---- NtMakePermanentObject ---- */
static u64 sys_make_permanent_object(u64 handle) {
    fs_entry_t *e = fs_handle_get(handle);
    if (!e) return NT_STATUS_INVALID_HANDLE;
    e->permanent = 1;
    return NT_STATUS_SUCCESS;
}


/* ---- Round 12: kernel-assisted dynamic loader (ring3 LoadLibrary/GetProcAddress) ----
 * Custom NT10 syscalls 0x1F0..0x1F7, reached from the 12-byte trampolines that
 * pe_bind_imports_impl installs in place of KERNEL32/KernelBase loader exports. */
static int sys_read_wide_ascii(u64 ptr, char *out, unsigned cap) {
    unsigned n = 0;
    if (!ptr || !out || cap < 2) return 0;
    while (n + 1 < cap) {
        u16 c;
        if (!user_ptr_ok(ptr + (u64)n * 2, 2)) break;
        c = *(volatile u16 *)(ptr + (u64)n * 2);
        if (!c) break;
        out[n++] = (c < 128) ? (char)c : '?';
    }
    out[n] = 0;
    return (int)n;
}
static int sys_read_cstr(u64 ptr, char *out, unsigned cap) {
    unsigned n = 0;
    if (!ptr || !out || cap < 2) return 0;
    while (n + 1 < cap) {
        u8 c;
        if (!user_ptr_ok(ptr + n, 1)) break;
        c = *(volatile u8 *)(ptr + n);
        if (!c) break;
        out[n++] = (char)c;
    }
    out[n] = 0;
    return (int)n;
}
static u64 sys_dyn_load_library_wide(u64 path_ptr) {
    char path[512];
    u64 base = 0;
    if (!sys_read_wide_ascii(path_ptr, path, sizeof(path))) return 0;
    kprintf("[dynload] LoadLibraryW(\"%s\")\n", path);
    if (pe_load_dynamic_module(path, &base) != 0) {
        kprintf("[dynload] LoadLibraryW(\"%s\") FAILED\n", path);
        return 0;
    }
    kprintf("[dynload] LoadLibraryW(\"%s\") -> 0x%llx\n", path, base);
    return base;
}
static u64 sys_dyn_load_library_ansi(u64 path_ptr) {
    char path[512];
    u64 base = 0;
    if (!sys_read_cstr(path_ptr, path, sizeof(path))) return 0;
    kprintf("[dynload] LoadLibraryA(\"%s\")\n", path);
    if (pe_load_dynamic_module(path, &base) != 0) return 0;
    kprintf("[dynload] LoadLibraryA(\"%s\") -> 0x%llx\n", path, base);
    return base;
}
static u64 sys_dyn_get_proc_address(u64 hmod, u64 name_ptr) {
    u64 va = 0;
    int ok = 0;
    if (!hmod) return 0;
    if (name_ptr && name_ptr < 0x10000ULL) {
        ok = pe_lookup_export_ordinal(hmod, (u32)name_ptr, &va);
        kprintf("[dynload] GetProcAddress(0x%llx, ord=%llu) -> 0x%llx %s\n",
                hmod, name_ptr, va, ok ? "OK" : "MISS");
    } else {
        char fn[256];
        if (!sys_read_cstr(name_ptr, fn, sizeof(fn))) return 0;
        ok = pe_lookup_export(hmod, fn, &va);
        kprintf("[dynload] GetProcAddress(0x%llx, \"%s\") -> 0x%llx %s\n",
                hmod, fn, va, ok ? "OK" : "MISS");
    }
    return ok ? va : 0;
}
static u64 sys_dyn_get_module_handle(u64 name_ptr) {
    char name[256];
    u64 base;
    if (!name_ptr) return pe_find_module("python.exe");
    if (!sys_read_wide_ascii(name_ptr, name, sizeof(name))) return 0;
    base = pe_find_module(name);
    kprintf("[dynload] GetModuleHandleW(\"%s\") -> 0x%llx\n", name, base);
    return base;
}
/* Round 12: GetModuleHandleExW(flags, name_or_addr, phModule) -> BOOL.
 * Needed by OpenSSL's ossl_init_load_crypto_nodelete(): it calls
 * GetModuleHandleExW(FROM_ADDRESS|PIN, &own_symbol, &h) on libcrypto-3.dll.
 * Dynamic rootfs modules are not in the static PEB LDR list, so the original
 * kernel32 implementation returns FALSE/ERROR_MOD_NOT_FOUND; resolve through
 * NT10's PE module table instead. */
static u64 sys_dyn_get_module_handle_ex(u64 flags, u64 name_or_addr, u64 out_ptr) {
    u64 base = 0;
    u32 i, n = pe_module_count();
    const char *mname = 0;
    u64 mb = 0, ms = 0, me = 0;
    if (flags & 4ULL) { /* GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS */
        for (i = 0; i < n; i++) {
            if (!pe_module_get(i, &mname, &mb, &ms, &me)) break;
            if (name_or_addr >= mb && name_or_addr < mb + ms) { base = mb; break; }
        }
        kprintf("[dynload] GetModuleHandleExW(flags=0x%llx, addr=0x%llx) -> 0x%llx %s\n",
                flags, name_or_addr, base, base ? "OK" : "MISS");
    } else if (!name_or_addr) {
        base = pe_find_module("python.exe");
    } else {
        char name[256];
        if (sys_read_wide_ascii(name_or_addr, name, sizeof(name))) {
            base = pe_find_module(name);
            kprintf("[dynload] GetModuleHandleExW(flags=0x%llx, \"%s\") -> 0x%llx %s\n",
                    flags, name, base, base ? "OK" : "MISS");
        }
    }
    if (base && out_ptr && user_ptr_ok(out_ptr, 8)) *(volatile u64 *)out_ptr = base;
    else if (!base && out_ptr && user_ptr_ok(out_ptr, 8)) *(volatile u64 *)out_ptr = 0;
    return base ? 1 : 0;
}
static u64 sys_dyn_get_module_filename(u64 hmod, u64 buf_ptr, u64 size_chars) {
    const char *mname = 0;
    u32 i, n = pe_module_count();
    u64 base = 0, msize = 0, entry = 0;
    char full[160];
    unsigned k = 0, total, j;
    if (!buf_ptr || size_chars < 2) return 0;
    /* Windows GetModuleFileNameW(NULL) resolves to the main executable;
     * Chromium PathService::Get(FILE_EXE) depends on this. */
    if (!hmod) hmod = pe_find_module("python.exe");
    for (i = 0; i < n; i++) {
        if (!pe_module_get(i, &mname, &base, &msize, &entry)) break;
        if (base == hmod) break;
        mname = 0;
    }
    if (!mname) return 0;
    {
        int python_side = 0;
        const char *p = mname;
        if ((p[0]=='p'||p[0]=='P') && (p[1]=='y'||p[1]=='Y')) python_side = 1;
        for (const char *q = mname; *q; q++) {
            if ((*q=='v'||*q=='V') && (q[1]=='c'||q[1]=='C')) python_side = 1;
            if ((*q=='.') && (q[1]=='p'||q[1]=='P') && (q[2]=='y'||q[2]=='Y') && (q[3]=='d'||q[3]=='D')) python_side = 1;
        }
        const char *prefix = python_side ? "C:\\Python312\\" : "C:\\Windows\\System32\\";
        while (prefix[k] && k + 1 < sizeof(full)) { full[k] = prefix[k]; k++; }
        for (j = 0; mname[j] && k + 1 < sizeof(full); j++) full[k++] = mname[j];
        full[k] = 0;
    }
    total = 0; while (full[total]) total++;
    if (total + 1 > size_chars) total = (unsigned)size_chars - 1;
    if (!user_ptr_ok(buf_ptr, (u64)(total + 1) * 2)) return 0;
    for (j = 0; j < total; j++) *(volatile u16 *)(buf_ptr + (u64)j * 2) = (u16)(u8)full[j];
    *(volatile u16 *)(buf_ptr + (u64)total * 2) = 0;
    kprintf("[dynload] GetModuleFileNameW(0x%llx) -> \"%s\" (%u chars)\n", hmod, full, total);
    return total;
}

static u64 sys_raise_exception(u64 rec_ptr, u64 ctx_ptr, u64 first_chance)
{
    EXCEPTION_RECORD rec;
    CONTEXT ctx;
    u64 rip = 0, rsp = 0;
    nt10_uctx_t *u;
    if (!rec_ptr || !ctx_ptr ||
        !user_ptr_ok(rec_ptr, sizeof(rec)) || !user_ptr_ok(ctx_ptr, sizeof(ctx)))
        return NT_STATUS_INVALID_PARAMETER;
    memcpy(&rec, (const void *)rec_ptr, sizeof(rec));
    memcpy(&ctx, (const void *)ctx_ptr, sizeof(ctx));
    kprintf("[exc] NtRaiseException code=0x%x flags=0x%x addr=0x%llx rip=0x%llx rsp=0x%llx first=%llu\n",
            (u32)rec.ExceptionCode, rec.ExceptionFlags, (u64)rec.ExceptionAddress,
            ctx.Rip, ctx.Rsp, first_chance);
    if (!first_chance) {
        kprintf("[exc] second chance unhandled code=0x%x rip=0x%llx -> terminate process\n",
                (u32)rec.ExceptionCode, ctx.Rip);
        qemu_exit(0xE0u | ((u32)rec.ExceptionCode & 0xFu));
        return 0;
    }
    if (!nt10_user_build_exception_frame(&rec, &ctx, &rip, &rsp)) {
        kprintf("[exc] failed to build user exception frame (stack=0x%llx)\n", ctx.Rsp);
        return NT_STATUS_ACCESS_VIOLATION;
    }
    u = g_syscall_ctx_cur;
    if (!u) return 0xC0000001ULL;
    u->user_rip = rip;
    u->user_rsp = rsp;
    u->user_rflags = 0x202;
    memset(u->saved_regs, 0, sizeof(u->saved_regs));
    kprintf("[exc] -> KiUserExceptionDispatcher=0x%llx frame_rsp=0x%llx\n", rip, rsp);
    return NT_STATUS_SUCCESS;
}
u64 g_user_ret_pending;
u8 g_user_ret_ctx[0x4d0] __attribute__((aligned(16)));
static u64 sys_continue_context(u64 ctx_ptr, u64 arg2, u64 arg3)
{
    CONTEXT ctx;
    (void)arg2; (void)arg3;
    if (!ctx_ptr || !user_ptr_ok(ctx_ptr, sizeof(ctx))) return NT_STATUS_INVALID_PARAMETER;
    memcpy(&ctx, (const void *)ctx_ptr, sizeof(ctx));
    kprintf("[exc] NtContinue -> rip=0x%llx rsp=0x%llx eflags=0x%x rax=0x%llx rdx=0x%llx\n",
            ctx.Rip, ctx.Rsp, ctx.EFlags, ctx.Rax, ctx.Rdx);
    /* Sanitize user-controlled selectors/flags: force ring3 CS/SS and IF=1
     * while preserving arithmetic/condition flags. */
    ctx.SegCs = 0x23;
    ctx.SegSs = 0x1B;
    ctx.EFlags = (ctx.EFlags & 0x3F7FDu) | 0x202u;
    if (ctx.Rsp < 0x10000ULL || !user_ptr_ok(ctx.Rsp, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if (ctx.Rip < 0x10000ULL) return NT_STATUS_ACCESS_VIOLATION;
    memcpy(g_user_ret_ctx, &ctx, sizeof(ctx));
    __atomic_store_n(&g_user_ret_pending, 1ULL, __ATOMIC_RELEASE);
    return NT_STATUS_SUCCESS;
}

__declspec(dllexport) u64 KiSystemService(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) {
    if (g_python_mode) kprintf("[sys-trace] nr=0x%llx stage=%llu\n", nr, *(volatile u64 *)0x70030848ULL);
    /* Win32k USER/GDI service range: desktop adapter gate (not installed). */
    if (nr >= 0x1000 && nr < 0x2000)
        return reactos_desktop_syscall(nr, a1, a2, a3, a4, a5, a6);
    switch (nr) {
    case 0x33: return sys_open_file(a1, a2, a3, a4, (u32)a5, (u32)a6);
    case 0x39: return sys_fs_control_file(a1, a2, a3, a4, a5, a6); /* NtFsControlFile */
    case 0x1f0: return sys_dyn_load_library_wide(a1);
    case 0x1f1: return sys_dyn_get_proc_address(a1, a2);
    case 0x1f2: { kprintf("[dynload] FreeLibrary(0x%llx) -> 1 (modules retained)\n", a1); return 1; }
    case 0x1f5: return sys_dyn_get_module_handle(a1);
    case 0x1f6: return sys_dyn_get_module_filename(a1, a2, a3);
    case 0x1f7: return sys_dyn_load_library_ansi(a1);
    case 0x1f8: return sys_dyn_get_module_handle_ex(a1, a2, a3);
    case 0x1f9: return sys_dll_get_handle_a(a1);
    case 0x5c: /* NtSetInformationObject: real handle flag changes for kobj handles */
        return sys_set_information_object(a1, a2, a3, (u32)a4);
    case 0x121: /* NtOpenKeyEx */ return sys_open_key(a1, a2, a3, a4);
    case 0x154: /* NtQueryLicenseValue */ return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    case 0x104: /* NtIsUILanguageComitted */ return 0;
    case 0x151: /* NtQueryInstallUILanguage */ if (a1 && user_ptr_ok(a1, 2)) *(volatile u16 *)a1 = 0x0409; return NT_STATUS_SUCCESS;
    case 0x09: return sys_remove_io_completion(a1, a2, a3, a4, a5); /* NtRemoveIoCompletion */
    case 0xad: return sys_create_io_completion(a1, a2, a3, a4); /* NtCreateIoCompletion */
    case 0x11f: return sys_open_io_completion(a1, a2, a3); /* NtOpenIoCompletion */
    case 0x153: return sys_query_io_completion(a1, a2, a3, (u32)a4, a5); /* NtQueryIoCompletion */
    /* NOTE: real Win10 19045 ntdll stubs use 0x171 for NtRemoveIoCompletionEx
     * and 0x1a2/0x1a3 for NtSetIoCompletion/Ex (the CSV analysis table is
     * shifted by one in this range); dispatch uses the IDs observed in the
     * extracted ntdll stubs. */
    case 0x171: return sys_remove_io_completion_ex(a1, a2, (u32)a3, a4, a5, a6); /* NtRemoveIoCompletionEx */
    case 0x1a2: return sys_set_io_completion(a1, a2, a3, a4, a5); /* NtSetIoCompletion */
    case 0x1a3: /* NtSetIoCompletionEx(handle, packet_handle, key, apc, status, info) */
        if (!a2 || !nt10_io_handle_valid(a2)) return NT_STATUS_INVALID_HANDLE;
        return sys_set_io_completion(a1, a3, a4, a5, a6);
    case 0x55: return sys_create_file(a1, a2, a3, a4, a5, a6);
    case 0x10: return sys_query_object(a1, a2, a3, (u32)a4, a5);
    case 0x11: return sys_query_information_file(a1, a2, a3, a4, a5);
    case 0x27: return sys_set_information_file(a1, a2, a3, a4, a5);
    case 0x147: return sys_query_full_attributes_file(a1, a2);
    case 0x4b: return NT_STATUS_SUCCESS; /* NtFlushBuffersFile */
    case 0x07: return sys_device_io_control(a1, a2, a3, a4, a5, a6);
    case 0x04: return sys_wait_single(a1, a2, a3); /* NtWaitForSingleObject */
    case 0xc2: return sys_create_thread_ex(a1, a2, a3, a4, a5, a6, g_syscall_arg7); /* NtCreateThreadEx */
    case 0x52: return sys_resume_thread(a1, a2); /* NtResumeThread */
    case 0x1bd: return sys_suspend_thread(a1, a2); /* NtSuspendThread */
    case 0x70: return sys_alert_thread_by_thread_id(a1); /* NtAlertThreadByThreadId */
    case 0x1d1: return sys_wait_for_alert_by_thread_id(a1, a2); /* NtWaitForAlertByThreadId */
    case 0x06: return sys_read_file(a1, a2, a3, a4, a5, a6);
    case 0x08: return sys_write_file(a1, a2, a3, a4, a5, a6);
    case 0x3d: return sys_query_attributes_file(a1, a2);
    case 0x49: return sys_query_volume_information_file(a1, a2, a3, a4, a5);
    case 0x25: return sys_query_information_thread(a1, a2, a3, a4, a5);
    case 0x142: kprintf("[NtQueryDebugFilterState] comp=0x%llx level=%llu -> 0\n", a1, a2); return 0;
    case 0x0E: return sys_set_event(a1, a2); /* NtSetEvent */
    case 0x5b: return sys_wait_multiple(a1, a2, a3, a4, a5); /* NtWaitForMultipleObjects */
    case 0x3e: return sys_clear_event(a1); /* NtClearEvent */
    case 0x40: return sys_open_event(a1, a2, a3); /* NtOpenEvent */
    case 0x13e: return sys_pulse_event(a1, a2); /* NtPulseEvent */
    case 0xc3: return sys_create_timer(a1, a2, a3, a4); /* NtCreateTimer */
    case 0x62: return sys_set_timer(a1, a2, a3, a4, a5, a6, g_syscall_arg7); /* NtSetTimer */
    case 0x61: return sys_cancel_timer(a1, a2); /* NtCancelTimer */
    case 0x38: return sys_query_timer(a1, a2, a3, a4, a5); /* NtQueryTimer */
    case 0x1b0: return sys_set_timer_ex(a1, a2, a3, a4); /* NtSetTimerEx */
    case 0x179: return sys_reset_event(a1, a2); /* NtResetEvent */
    case 0x0F: return sys_close(a1);
    case 0x12: return sys_open_key(a1, a2, a3, 0);
    case 0x1d: return sys_create_key(a1, a2, a3, a4, a5, a6);
    case 0x17: return sys_query_value_key(a1, a2, a3, a4, a5, a6);
    case 0x60: return sys_set_value_key(a1, a2, a3, a4, a5, a6);
    case 0x16: return sys_query_key(a1, a2, a3, a4, a5);
    case 0x32: return sys_enum_key(a1, a2, a3, a4, a5, a6);
    case 0x13: return sys_enum_value_key(a1, a2, a3, a4, a5);
    case 0xd4: return sys_delete_key(a1);
    case 0xd7: return sys_delete_value_key(a1, a2);
    case 0xea: return sys_flush_key(a1);
    case 0x21: return sys_query_information_token(a1, a2, a3, a4, a5);
    case 0x48: return sys_create_event(a1, a2, a3, a4, a5);
    case 0x4A: return sys_create_section(a1, a2, a3, a4, a5, a6);
    case 0xC0: return sys_create_semaphore(a1, a2, a3, a4, a5);
    case 0x0a: return sys_release_semaphore(a1, a2, a3); /* NtReleaseSemaphore */
    case 0x12c: return sys_open_semaphore(a1, a2, a3); /* NtOpenSemaphore */
    case 0x15e: return sys_query_semaphore(a1, a2, a3, (u32)a4, a5); /* NtQuerySemaphore */
    case 0xb4: return sys_create_mutant(a1, a2, a3, a4); /* NtCreateMutant */
    case 0x125: return sys_open_mutant(a1, a2, a3); /* NtOpenMutant */
    case 0x20: return sys_release_mutant(a1, a2); /* NtReleaseMutant */
    case 0x156: return sys_query_mutant(a1, a2, a3, (u32)a4, a5); /* NtQueryMutant */
    case 0x0D:
        if (a2 == 0x0A) { kprintf("[syscall] NtSetInformationThread(ThreadHideFromDebugger) -> ok\n"); return NT_STATUS_SUCCESS; }
        kprintf("[syscall] NtSetInformationThread class=0x%llx -> STATUS_SUCCESS\n", a2);
        return NT_STATUS_SUCCESS;
    case 0x18: return sys_allocate_virtual_memory(a1, a2, a3, a4, a5, a6);
    case 0x19: {
        u64 r = sys_query_information_process(a1, a2, a3, a4, a5);
        kprintf("[qip] class=0x%llx len=0x%llx -> %llx (stage=%llu)\n", a2, a4, r, *(volatile u64 *)0x70030848ULL);
        return r;
    }
    case 0x1E: return sys_free_virtual_memory(a1, a2, a3, a4);
    case 0x23: {
        if (g_python_mode) kprintf("[qvm] rip=0x%llx proc=0x%llx base=0x%llx cls=0x%llx buf=0x%llx len=0x%llx\n",
                                   g_syscall_user_rip, a1, a2, a3, a4, a5, a6);
        return sys_query_virtual_memory(a1, a2, a3, a4, a5, a6);
    }
    case 0x50: return sys_protect_virtual_memory(a1, a2, a3, a4, a5);
    case 0x5A: return sys_query_system_time(a1);
    case 0x31: return sys_query_performance_counter(a1, a2);
    case 0x36: return sys_query_system_information(a1, a2, a3, a4);
    case 0x37: return sys_open_section(a1, a2, a3);
    case 0x35: { /* NtQueryDirectoryFile (arg7..arg11 from user stack) */
        u64 ursp = g_syscall_user_rsp;
        u64 length = (u32)*(volatile u64 *)(ursp + 0x38);
        u64 cls = (u32)*(volatile u64 *)(ursp + 0x40);
        u64 single = (u8)*(volatile u64 *)(ursp + 0x48);
        u64 fname = *(volatile u64 *)(ursp + 0x50);
        u64 restart = (u8)*(volatile u64 *)(ursp + 0x58);
        return sys_query_directory_file(a1, a5, a6, length, cls, single, fname, restart);
    }
    case 0x143: { /* NtQueryDirectoryFileEx(handle,event,apc,ctx,iosb,info,len,class,flags,fname) */
        u64 ursp = g_syscall_user_rsp;
        u64 length = (u32)*(volatile u64 *)(ursp + 0x38);
        u64 cls = (u32)*(volatile u64 *)(ursp + 0x40);
        u64 flags = (u32)*(volatile u64 *)(ursp + 0x48);
        u64 fname = *(volatile u64 *)(ursp + 0x50);
        return sys_query_directory_file(a1, a5, a6, length, cls, (flags & 2) ? 1 : 0, fname, (flags & 1) ? 1 : 0);
    }
    case 0x100: return sys_initialize_nls_files(a1, a2, a3, a4);
    case 0x34: return sys_delay_execution(a1, a2);
    case 0xDC: return sys_display_string(a1);
    case 0x2C: sys_terminate_process(a1, a2); return NT_STATUS_SUCCESS;
    case 0x53: return sys_terminate_thread(a1, a2); /* NtTerminateThread */
    case 0x3c: return sys_duplicate_object(a1, a2, a3, a4, a5, a6);
    case 0x47: return sys_add_atom(a1, a2, a3);
    case 0x14: return sys_find_atom(a1, a2, a3);
    case 0xd0: return sys_delete_atom(a1);
    case 0x148: return sys_query_information_atom(a1, a2, a3, a4, a5);
    case 0x75: return sys_allocate_uuids(a1, a2, a3, a4);
    case 0x9c: return sys_compare_signing_levels(a1, a2);
    case 0x1b5: return sys_shutdown_system(a1);
    case 0x10f: return sys_make_permanent_object(a1);
    case 0x92: { /* NtCancelIoFileEx(handle, ov, iosb) */
        u64 st = 0;
        if (a1 >= 1 && a1 <= 64) {
            extern u32 reactos_ws2_cancel_ov(unsigned int h, u64 ov);
            st = (u64)reactos_ws2_cancel_ov((unsigned int)a1, a2);
        } else st = 0xC0000008ULL;
        if (a3) fs_iosb(a3, st, 0);
        return st;
    }
    case 0x5d: { /* NtCancelIoFile(handle, iosb) */
        u64 st = 0;
        if (a1 >= 1 && a1 <= 64) {
            extern u32 reactos_ws2_cancel_ov(unsigned int h, u64 ov);
            st = (u64)reactos_ws2_cancel_ov((unsigned int)a1, 0);
        } else st = 0xC0000008ULL;
        if (a2) fs_iosb(a2, st, 0);
        return st;
    }
    case 0x1e0: { /* NT10 custom: ws2_32 -> AFD bridge */
        u64 wargs[8];
        int wi;
        if (!a2 || !user_ptr_ok(a2, sizeof(wargs))) return (u64)-1;
        for (wi = 0; wi < 8; wi++) wargs[wi] = *(volatile u64 *)(a2 + (u64)wi * 8);
        return reactos_ws2_dispatch((unsigned int)a1, wargs);
    }
    case 0x1e1: { /* NT10 custom: ole32/combase/winrt -> kernel COM bridge */
        u64 wargs[8];
        int wi;
        if (!a2 || !user_ptr_ok(a2, sizeof(wargs))) return (u64)(u32)COM_E_INVALIDARG;
        for (wi = 0; wi < 8; wi++) wargs[wi] = *(volatile u64 *)(a2 + (u64)wi * 8);
        return sys_com_user((unsigned int)a1, wargs);
    }
    case 0x167: return sys_raise_exception(a1, a2, a3); /* NtRaiseException */
    case 0x43: return sys_continue_context(a1, a2, a3); /* NtContinue */
    case 0x44: return sys_continue_context(a1, a2, a3); /* NtContinueEx */
    case 0x1d0: /* NtVdmControl */ return NT_STATUS_NOT_IMPLEMENTED;
    case 0xf0: /* NtFreezeTransactions */ return NT_STATUS_NOT_IMPLEMENTED;
    case 0x1c3: /* NtThawTransactions */ return NT_STATUS_NOT_IMPLEMENTED;
    default: break;
    }
    kprintf("[syscall] unhandled nr=0x%llx args=0x%llx,0x%llx,0x%llx,0x%llx,0x%llx,0x%llx -> STATUS_NOT_IMPLEMENTED\n",
            nr, a1, a2, a3, a4, a5, a6);
    return NT_STATUS_NOT_IMPLEMENTED;
}

/* 原版 ntoskrnl.exe 在 19045 仍导出这两个内核内部入口；其首条门控检查
 * 特性状态（原版数据初值非 2），未启用时直接返回 STATUS_NOT_IMPLEMENTED。
 * NT10 对应特性保持关闭，这里给出同样的真实控制流与返回值。 */
__declspec(dllexport) u64 NtGetEnvironmentVariableEx(u64 name, u64 value, u64 length, u64 flags, u64 extra) {
    (void)name; (void)value; (void)length; (void)flags; (void)extra;
    return NT_STATUS_NOT_IMPLEMENTED;
}
__declspec(dllexport) u64 NtQueryEnvironmentVariableInfoEx(u64 cls, u64 name, u64 info, u64 length) {
    (void)cls; (void)name; (void)info; (void)length;
    return NT_STATUS_NOT_IMPLEMENTED;
}

/* Map the flat ring3 test image at 0x40000000 and enter CPL3.
 * Returns 0 on setup failure; on success it enters ring3 and never returns
 * here (NtTerminateProcess ends the QEMU run). */
int ring3_selftest(void) {
    u64 sz = (u64)(g_umtest_bin_end - g_umtest_bin_start);
    u64 stack_pa, i;
    struct { u64 base, entry, image_size, relocs, preferred, sections; } r;
    if (sz == 0 || sz > 1024 * 1024) {
        kprintf("[r3] invalid test PE size=%llu\n", sz);
        return 0;
    }
    memset(&r, 0, sizeof(r));
    if (pe_load_image(g_umtest_bin_start, sz, 0x60000000ULL, &r) != 0) {
        kprintf("[r3] PE loader failed for ring3 test (%llu bytes)\n", sz);
        return 0;
    }
    stack_pa = pmm_alloc_pages(5);
    if (!stack_pa) {
        kprintf("[r3] user stack allocation failed\n");
        return 0;
    }
    for (i = 0; i < 5; i++) {
        if (!vmm_map_user_page(0x40002000ULL + i * 0x1000ULL, stack_pa + i * 0x1000ULL, 0x7ULL | NX_BIT))
            return 0;
    }
    kprintf("[r3] PE64 test mapped @0x%llx entry=0x%llx image=0x%llx sections=%llu relocs=%llu (preferred=0x%llx)\n",
            r.base, r.entry, r.image_size, r.sections, r.relocs, r.preferred);
    kprintf("[r3] user stack 0x40002000..0x40007000 (U=1), RSP=0x40006000\n");
    ps_init_user_environment(r.base, 0x40007000ULL, 0x40002000ULL);
    if (!ps_get_teb()) {
        kprintf("[r3] user environment setup failed\n");
        return 0;
    }
    kprintf("[r3] entering CPL3: CS=0x23 SS=0x1B RSP=0x40006000, IF=1; timer IRQ may preempt ring3\n");
    g_r3_entry_ticks = g_ticks;
    nt10_enter_ring3(r.entry, 0x40006000ULL, ps_get_teb());
    for (;;) __asm__ __volatile__("cli; hlt");
    return 0;
}

/* M4: first real attempt to enter the original stock python.exe entry point.
 * Called only when the ESP contains \compat\python_mode.flag.
 * Builds a tiny ring3 bootstrap stub that calls DllMain(DLL_PROCESS_ATTACH) of the
 * mapped original DLLs in dependency order and then jumps to python.exe entry. */
void python_attempt(void) {
    static const char *init_mods[] = {
        "KernelBase.dll", "ucrtbase.dll", "bcrypt.dll", "VCRUNTIME140.dll", "VCRUNTIME140_1.dll", "python312.dll"
    };
    u64 base = pe_find_module("python.exe");
    u64 entry, stack_pa, code_pa, i, p;
    const u64 stack_lo = 0x70000000ULL, stack_hi = 0x70020000ULL, user_rsp = 0x7001FF00ULL;
    const u64 code_va = 0x70030000ULL;
    u8 *code;
    if (!base) {
        kprintf("[python] python.exe module not mapped\n");
        qemu_exit(0x71);
    }
    entry = pe_entry_point(base);
    if (!entry) { kprintf("[python] bad python.exe entry\n"); qemu_exit(0x72); }
    stack_pa = pmm_alloc_pages((stack_hi - stack_lo) >> 12);
    if (!stack_pa) { kprintf("[python] stack alloc failed\n"); qemu_exit(0x73); }
    for (i = 0; i < (stack_hi - stack_lo) >> 12; i++) {
        if (!vmm_map_user_page(stack_lo + i * 0x1000ULL, stack_pa + i * 0x1000ULL, 0x7ULL | (1ULL << 63))) {
            kprintf("[python] stack map failed\n"); qemu_exit(0x74);
        }
    }
    code_pa = pmm_alloc_page();
    if (!code_pa || !vmm_map_user_page(code_va, code_pa, 0x7ULL)) {
        kprintf("[python] stub map failed\n"); qemu_exit(0x76);
    }
    code = (u8 *)code_va;
    p = 0;
    /* Create the process heap with ntdll's real RtlCreateHeap and store it at PEB+0x30. */
    {
        u64 ntdll = pe_find_module("ntdll.dll");
        u64 create_heap = 0;
        if (ntdll && pe_lookup_export(ntdll, "RtlCreateHeap", &create_heap) && create_heap) {
            kprintf("[python] calling ntdll RtlCreateHeap @ 0x%llx\n", create_heap);
            /* sub rsp,0x30; mov ecx,2; xor edx,edx; xor r8d,r8d; xor r9d,r9d;
             * mov qword [rsp+0x20],0; mov qword [rsp+0x28],0;
             * mov rax,create_heap; call rax;
             * mov r11,0x7ffc0030; mov [r11],rax; add rsp,0x30 */
            code[p++] = 0x48; code[p++] = 0x83; code[p++] = 0xEC; code[p++] = 0x30;
            code[p++] = 0xB9; *(u32 *)(code + p) = 2; p += 4;
            code[p++] = 0x31; code[p++] = 0xD2;       /* xor edx,edx */
            code[p++] = 0x45; code[p++] = 0x31; code[p++] = 0xC0; /* xor r8d,r8d */
            code[p++] = 0x45; code[p++] = 0x31; code[p++] = 0xC9; /* xor r9d,r9d */
            code[p++] = 0x48; code[p++] = 0xC7; code[p++] = 0x44; code[p++] = 0x24; code[p++] = 0x20;
            *(u32 *)(code + p) = 0; p += 4;           /* mov qword [rsp+0x20],0 */
            code[p++] = 0x48; code[p++] = 0xC7; code[p++] = 0x44; code[p++] = 0x24; code[p++] = 0x28;
            *(u32 *)(code + p) = 0; p += 4;           /* mov qword [rsp+0x28],0 */
            code[p++] = 0x48; code[p++] = 0xB8; *(u64 *)(code + p) = create_heap; p += 8;
            code[p++] = 0xFF; code[p++] = 0xD0;       /* call rax */
            code[p++] = 0x49; code[p++] = 0xBB; *(u64 *)(code + p) = 0x7FFC0030ULL; p += 8;
            code[p++] = 0x49; code[p++] = 0x89; code[p++] = 0x03; /* mov [r11],rax */
            code[p++] = 0x49; code[p++] = 0xBB; *(u64 *)(code + p) = 0x70030850ULL; p += 8;
            code[p++] = 0x49; code[p++] = 0x89; code[p++] = 0x03; /* debug scratch heap handle */
            /* LdrpInitializeProcess stores the process heap at ntdll+0x16c520 (LdrpHeap). */
            code[p++] = 0x49; code[p++] = 0xBB; *(u64 *)(code + p) = ntdll + 0x16c520ULL; p += 8;
            code[p++] = 0x49; code[p++] = 0x89; code[p++] = 0x03;
            /* Seed ntdll CsrPortHeap global so CsrAllocateCaptureBuffer works
             * without a real CSRSS connection; clear CsrPortHeap flags field. */
            code[p++] = 0x49; code[p++] = 0xBB; *(u64 *)(code + p) = ntdll + 0x16cc50ULL; p += 8;
            code[p++] = 0x49; code[p++] = 0x89; code[p++] = 0x03;
            code[p++] = 0x41; code[p++] = 0xC7; code[p++] = 0x03; *(u32 *)(code + p) = 0; p += 4; /* mov dword [r11],0 */
            code[p++] = 0x49; code[p++] = 0xBB; *(u64 *)(code + p) = ntdll + 0x16cc58ULL; p += 8;
            code[p++] = 0x41; code[p++] = 0xC7; code[p++] = 0x03; *(u32 *)(code + p) = 0; p += 4;
            code[p++] = 0x48; code[p++] = 0x83; code[p++] = 0xC4; code[p++] = 0x30;
            kprintf("[python] RtlCreateHeap stub bytes=%llu\n", p);
        } else {
            kprintf("[python] RtlCreateHeap not resolved\n");
        }
    }
    /* Round 40: move ProcessParameters->Environment into a real process-heap
     * block.  ps.c placed the environment inside the static ProcessParameters
     * page; RtlSetEnvironmentVariable calls RtlSizeHeap(ProcessHeap, 0, Env)
     * and RtlReAllocateHeap, which treats a non-heap pointer as heap corruption
     * (STATUS_HEAP_CORRUPTION 0xC0000374) on SetEnvironmentVariableW. */
    {
        u64 ntdll = pe_find_module("ntdll.dll");
        u64 alloc_heap = 0;
        if (ntdll && pe_lookup_export(ntdll, "RtlAllocateHeap", &alloc_heap) && alloc_heap) {
            code[p++] = 0x53;                               /* push rbx */
            code[p++] = 0x56;                               /* push rsi */
            code[p++] = 0x57;                               /* push rdi */
            code[p++] = 0xFC;                               /* cld */
            code[p++] = 0x48; code[p++] = 0xB8; *(u64 *)(code + p) = 0x7FFC0030ULL; p += 8; /* mov rax,PEB+0x30 */
            code[p++] = 0x48; code[p++] = 0x8B; code[p++] = 0x08; /* mov rcx,[rax] = Heap */
            code[p++] = 0x49; code[p++] = 0xBB; *(u64 *)(code + p) = 0x7FF90000ULL; p += 8; /* mov r11,PP */
            code[p++] = 0x49; code[p++] = 0x8B; code[p++] = 0xB3; *(u32 *)(code + p) = 0x80; p += 4; /* mov rsi,[r11+0x80] old env */
            code[p++] = 0x41; code[p++] = 0x8B; code[p++] = 0x9B; *(u32 *)(code + p) = 0x3F0; p += 4; /* mov ebx,[r11+0x3F0] */
            code[p++] = 0x31; code[p++] = 0xD2;             /* xor edx,edx */
            code[p++] = 0x41; code[p++] = 0x89; code[p++] = 0xD8; /* mov r8d,ebx */
            code[p++] = 0x48; code[p++] = 0xB8; *(u64 *)(code + p) = alloc_heap; p += 8;
            code[p++] = 0xFF; code[p++] = 0xD0;             /* call rax */
            code[p++] = 0x48; code[p++] = 0x85; code[p++] = 0xC0; /* test rax,rax */
            u32 jeslot = p; code[p++] = 0x74; code[p++] = 0; /* je skip */
            code[p++] = 0x48; code[p++] = 0x89; code[p++] = 0xC7; /* mov rdi,rax */
            code[p++] = 0x89; code[p++] = 0xD9;             /* mov ecx,ebx */
            code[p++] = 0xF3; code[p++] = 0xA4;             /* rep movsb */
            code[p++] = 0x49; code[p++] = 0xBB; *(u64 *)(code + p) = 0x7FF90000ULL; p += 8;
            code[p++] = 0x49; code[p++] = 0x89; code[p++] = 0x83; *(u32 *)(code + p) = 0x80; p += 4; /* mov [r11+0x80],rax */
            code[jeslot + 1] = (u8)(p - (jeslot + 2));
            code[p++] = 0x5F;                               /* pop rdi */
            code[p++] = 0x5E;                               /* pop rsi */
            code[p++] = 0x5B;                               /* pop rbx */
        }
    }
    /* NLS bootstrap: PEB Ansi/Oem NLS pointers are not loaded yet; select UTF-8
     * code page (65001) so KernelBase converts strings via RtlUnicodeToUTF8N. */
    {
        u64 kb = pe_find_module("KernelBase.dll");
        if (kb) {
            *(volatile u32 *)(kb + 0x2b9240ULL) = 65001; /* gAnsiCodePage */
            *(volatile u32 *)(kb + 0x2b9244ULL) = 65001; /* gOemCodePage */
            kprintf("[python] seeded KernelBase gAnsiCodePage/gOemCodePage = 65001\n");
        }
    }
    /* ntdll FLS bookkeeping: on a normal Windows process ntdll's loader init has
     * already formed the empty FlsListHead list (self-linked at +0x16d338/+0x16d340).
     * Because NT10 maps ntdll from a pack without running its DllMain, RtlFlsSetValue
     * dereferenced a NULL list head (cr2=0) when msedge_elf.dll's DllMain ran. */
    {
        u64 ntdll = pe_find_module("ntdll.dll");
        if (ntdll) {
            *(volatile u64 *)(ntdll + 0x16d338ULL) = ntdll + 0x16d338ULL;
            *(volatile u64 *)(ntdll + 0x16d340ULL) = ntdll + 0x16d338ULL;
            kprintf("[python] seeded ntdll FLS list head @0x%llx\n", ntdll + 0x16d338ULL);
        }
    }
    /* E8-style: for each DLL with non-zero entry, call DllMain(base, 1, 0). */
    for (i = 0; i < sizeof(init_mods) / sizeof(init_mods[0]); i++) {
        u64 mbase = pe_find_module(init_mods[i]);
        u64 m_entry = mbase ? pe_entry_point(mbase) : 0;
        if (!mbase) { kprintf("[python] init module missing: %s\n", init_mods[i]); continue; }
        if (!m_entry) {
            kprintf("[python] init %s: no entry point (skipped)\n", init_mods[i]);
            continue;
        }
        kprintf("[python] init %s: DllMain @ 0x%llx (base 0x%llx)\n", init_mods[i], m_entry, mbase);
        /* stage = i (written to 0x70030848) so a ring3 fault dump shows which init we died in */
        code[p++] = 0x49; code[p++] = 0xBB;
        *(u64 *)(code + p) = 0x70030848ULL; p += 8;
        code[p++] = 0x41; code[p++] = 0xC7; code[p++] = 0x03;
        *(u32 *)(code + p) = (u32)i; p += 4;
        /* mov rcx, imm64; mov edx,1; xor r8d,r8d; mov rax,imm64; call rax */
        code[p++] = 0x48; code[p++] = 0xB9;
        *(u64 *)(code + p) = mbase; p += 8;
        code[p++] = 0xBA; *(u32 *)(code + p) = 1; p += 4;
        code[p++] = 0x45; code[p++] = 0x31; code[p++] = 0xC0;
        code[p++] = 0x48; code[p++] = 0xB8;
        *(u64 *)(code + p) = m_entry; p += 8;
        code[p++] = 0xFF; code[p++] = 0xD0;
        /* mov r11, imm64; mov [r11], rax  -- record DllMain return value */
        code[p++] = 0x49; code[p++] = 0xBB;
        *(u64 *)(code + p) = 0x70030800ULL + i * 8ULL; p += 8;
        code[p++] = 0x49; code[p++] = 0x89; code[p++] = 0x03;
    }
    /* Re-seed ntdll CsrPortHeap after all DllMain calls: CsrClientConnectToServer
     * failure paths clobber it to 0. KernelBase NLS helpers (CsrBasepNlsGetUserInfo)
     * need a valid capture-buffer heap even though no real CSR port exists. */
    {
        u64 ntdll = pe_find_module("ntdll.dll");
        if (ntdll) {
            code[p++] = 0x48; code[p++] = 0xB8; *(u64 *)(code + p) = 0x7FFC0030ULL; p += 8;
            code[p++] = 0x48; code[p++] = 0x8B; code[p++] = 0x00; /* mov rax,[0x7ffc0030] */
            code[p++] = 0x49; code[p++] = 0xBB; *(u64 *)(code + p) = ntdll + 0x16cc50ULL; p += 8;
            code[p++] = 0x49; code[p++] = 0x89; code[p++] = 0x03;
            code[p++] = 0x49; code[p++] = 0xBB; *(u64 *)(code + p) = ntdll + 0x16cc58ULL; p += 8;
            code[p++] = 0x41; code[p++] = 0xC7; code[p++] = 0x03; *(u32 *)(code + p) = 0; p += 4;
        }
    }
    /* Run CRT/DllMain(PROCESS_ATTACH) for the preloaded extension/CRT modules.
     * Our LoadLibraryExW hook returns already-mapped images; Windows would have
     * invoked each dependency's DllMain during LoadLibrary. In particular
     * libcrypto/libssl/pyd modules initialize their __scrt_onexit_table there,
     * which OpenSSL atexit registration requires. Dependency-safe order. */
    {
        static const char *post_init_mods[] = {
            "sqlite3.dll", "libcrypto-3.dll", "libssl-3.dll",
            "_socket.pyd", "select.pyd", "_ssl.pyd", "_hashlib.pyd",
            "_sqlite3.pyd", "_bz2.pyd", "pyexpat.pyd", "unicodedata.pyd",
            "libffi-8.dll", "_ctypes.pyd", "msedge_elf.dll"
        };
        for (i = 0; i < sizeof(post_init_mods) / sizeof(post_init_mods[0]); i++) {
            u64 mbase = pe_find_module(post_init_mods[i]);
            u64 m_entry = mbase ? pe_entry_point(mbase) : 0;
            /* Only invoke msedge_elf's DllMain in the Edge probe (where the
             * Python runtime module is absent).  In Python mode the Edge DLL is
             * merely mapped by the loader selftest and its DllMain crashes on
             * missing Win32k/COM/WinRT; Python must keep running cleanly. */
            if (strcmp(post_init_mods[i], "msedge_elf.dll") == 0 &&
                pe_find_module("python312.dll")) continue;
            if (!mbase || !m_entry) continue;
            kprintf("[python] post-init %s: DllMain @ 0x%llx (base 0x%llx)\n",
                    post_init_mods[i], m_entry, mbase);
            code[p++] = 0x49; code[p++] = 0xBB;
            *(u64 *)(code + p) = 0x70030848ULL; p += 8;
            code[p++] = 0x41; code[p++] = 0xC7; code[p++] = 0x03;
            *(u32 *)(code + p) = (u32)(16 + i); p += 4;
            code[p++] = 0x48; code[p++] = 0xB9;
            *(u64 *)(code + p) = mbase; p += 8;
            code[p++] = 0xBA; *(u32 *)(code + p) = 1; p += 4;
            code[p++] = 0x45; code[p++] = 0x31; code[p++] = 0xC0;
            code[p++] = 0x48; code[p++] = 0xB8;
            *(u64 *)(code + p) = m_entry; p += 8;
            code[p++] = 0xFF; code[p++] = 0xD0;
            code[p++] = 0x49; code[p++] = 0xBB;
            *(u64 *)(code + p) = 0x70030800ULL + (16ULL + i) * 8ULL; p += 8;
            code[p++] = 0x49; code[p++] = 0x89; code[p++] = 0x03;
        }
    }
    /* KernelBase DllMain aborts early at CsrClientConnectToServer (no CSRSS yet),
     * so its NLS/locale initialization was skipped. Invoke it directly now that
     * PEB NLS stubs and locale.nls mapping are ready. */
    {
        u64 kb = pe_find_module("KernelBase.dll");
        if (kb) {
            u64 nls_init = kb + 0x17c1cULL; /* BaseNlsDllInitialize(0, 1, KUSER_SHARED_DATA) */
            code[p++] = 0x31; code[p++] = 0xC9;                   /* xor ecx,ecx */
            code[p++] = 0xBA; *(u32 *)(code + p) = 1; p += 4;     /* mov edx,1 */
            code[p++] = 0x49; code[p++] = 0xC7; code[p++] = 0xC0;
            *(u32 *)(code + p) = 0x7FFE0000U; p += 4;             /* mov r8,0x7FFE0000 */
            code[p++] = 0x48; code[p++] = 0xB8;
            *(u64 *)(code + p) = nls_init; p += 8;
            code[p++] = 0xFF; code[p++] = 0xD0;                   /* call rax */
            code[p++] = 0x49; code[p++] = 0xBB;
            *(u64 *)(code + p) = 0x70030840ULL; p += 8;
            code[p++] = 0x49; code[p++] = 0x89; code[p++] = 0x03; /* record rax */
        }
    }
    /* Debug: wrap ucrtbase's C initializer table (__xi_a..__xi_z at RVA 0xb52c0)
     * so each initializer's return value is recorded at 0x70030880 + i*8. */
    {
        u64 ucrt = pe_find_module("ucrtbase.dll");
        if (ucrt) {
            u32 i;
            for (i = 0; i < 16; i++) {
                volatile u64 *slot = (volatile u64 *)(ucrt + 0xb52c0ULL + (u64)i * 16ULL);
                u64 orig = *slot;
                u8 *w = (u8 *)(code_va + 0xa00ULL + (u64)i * 0x40ULL);
                u64 logva = 0x70030880ULL + (u64)i * 8ULL;
                u32 q = 0;
                if (!orig) continue;
                w[q++] = 0x48; w[q++] = 0x83; w[q++] = 0xEC; w[q++] = 0x28; /* sub rsp,0x28 */
                w[q++] = 0x48; w[q++] = 0xB8; *(u64 *)(w + q) = orig; q += 8;   /* mov rax,orig */
                w[q++] = 0xFF; w[q++] = 0xD0;                                  /* call rax */
                w[q++] = 0x49; w[q++] = 0xBB; *(u64 *)(w + q) = logva; q += 8;  /* mov r11,log */
                w[q++] = 0x49; w[q++] = 0x89; w[q++] = 0x03;                   /* mov [r11],rax */
                w[q++] = 0x48; w[q++] = 0x83; w[q++] = 0xC4; w[q++] = 0x28;    /* add rsp,0x28 */
                w[q++] = 0xC3;                                                  /* ret */
                *slot = code_va + 0xa00ULL + (u64)i * 0x40ULL;
            }
        }
    }

    /* Kernel-provided RNG service: python312!BCryptGenRandom currently cannot
     * complete real bcrypt KsecDD response parsing with the current fake
     * \Device\KsecDD data, so bind its IAT slot to a ring3 XorShift64 stub
     * (caller buffer rdx, length r8d; returns NTSTATUS=0). */
    {
        static const u8 rng_stub[] = {
            0x49,0x89,0xd2,0x45,0x89,0xc1,0x0f,0x31,0x48,0xc1,0xe2,0x20,
            0x48,0x09,0xd0,0x49,0x89,0xc3,0x4d,0x85,0xdb,0x75,0x03,0x49,
            0xff,0xc3,0x45,0x85,0xc9,0x74,0x29,0x4c,0x89,0xd8,0x48,0xc1,
            0xe0,0x0d,0x49,0x31,0xc3,0x4c,0x89,0xd8,0x48,0xc1,0xe8,0x07,
            0x49,0x31,0xc3,0x4c,0x89,0xd8,0x48,0xc1,0xe0,0x11,0x49,0x31,
            0xc3,0x45,0x88,0x1a,0x49,0xff,0xc2,0x41,0xff,0xc9,0x75,0xd7,
            0x31,0xc0,0xc3
        };
        u64 stub_va = code_va + 0xe00ULL;
        u32 si;
        g_nt10_rng_stub_va = stub_va;
        for (si = 0; si < sizeof(rng_stub); si++) *(volatile u8 *)(stub_va + si) = rng_stub[si];
        {
            int rngp = nt10_dll_patch_iat_function("bcrypt.dll", "BCryptGenRandom", stub_va);
            kprintf("[python] patched BCryptGenRandom IAT -> RNG stub @0x%llx (slots=%d)\n", stub_va, rngp);
        }
    }
    /* Match Windows x64 entry ABI: RSP % 16 == 8 on entry to the PE entry point. */
    code[p++] = 0x48; code[p++] = 0x83; code[p++] = 0xEC; code[p++] = 0x08; /* sub rsp,8 */
    /* mov rax, imm64; jmp rax */
    code[p++] = 0x48; code[p++] = 0xB8;
    *(u64 *)(code + p) = entry; p += 8;
    code[p++] = 0xFF; code[p++] = 0xE0;

    *(volatile u64 *)(user_rsp - 8) = 0; /* dummy return address at entry RSP */
    *(volatile u64 *)(user_rsp) = 0;
    ps_init_user_environment(base, stack_hi, stack_lo);
    if (!ps_get_teb()) { kprintf("[python] ps env failed\n"); qemu_exit(0x75); }
    g_python_mode = 1;
    g_r3_entry_ticks = g_ticks;
    kprintf("[python] entering ORIGINAL bootstrap stub at 0x%llx (stack rsp=0x%llx), then python.exe entry=0x%llx\n",
            code_va, user_rsp, entry);
    nt10_enter_ring3(code_va, user_rsp, ps_get_teb());
    for (;;) __asm__ __volatile__("cli; hlt");
}
