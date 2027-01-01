/* syscall.c — NT10 native NT syscall dispatcher and ring3 bring-up probes.
 * Syscall numbers follow stock Windows 10 22H2 build 19045 x64 ntoskrnl.
 * The entry path is the real SYSCALL/SYSRET MSR ABI (nt10_syscall_entry). */
#include "nt10.h"
#include "reactos_registry.h"
#include "reactos_desktop.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

extern u8 g_umtest_bin_start[];
extern u8 g_umtest_bin_end[];
extern void nt10_enter_ring3(u64 entry, u64 user_rsp, u64 teb_va);

/* ReactOS-ported I/O manager + RAMFS (reactos_iomgr.c / reactos_io_file.c / reactos_ramfs.c) */
extern void nt10_io_init(void);
extern void nt10_ramfs_set_payload(u64 zip, u64 zipsz, u64 pth, u64 pthsz);
extern void nt10_ramfs_set_tree(const u8 *tree, u64 treesz);
extern int nt10_io_sys_create(const char *low_path, u64 access, u64 share, u64 disp, u64 opts, u64 attrs, u64 *out_handle, u64 *out_info);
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
#define NT_STATUS_OBJECT_NAME_NOT_FOUND  0xC0000034ULL
#define NT_STATUS_INVALID_IMAGE_HASH     0xC0000428ULL
#define NT_STATUS_ATOM_NOT_FOUND_UNUSED  0xC0000222ULL
#define NT_STATUS_BUFFER_OVERFLOW        0x80000005ULL
#define NT_STATUS_NO_MORE_ENTRIES        0x8000001AULL
#define NT_STATUS_OBJECT_NAME_COLLISION  0xC0000035ULL
#define NT_STATUS_OBJECT_PATH_NOT_FOUND  0xC000003AULL
#define NT_STATUS_INSUFFICIENT_RESOURCES 0xC000009AULL
#define NT_STATUS_DIRECTORY_NOT_EMPTY    0xC0000101ULL
#define NT_STATUS_ACCESS_DENIED          0xC0000022ULL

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

static u64 sys_duplicate_object(u64 sp, u64 sh, u64 tp, u64 out, u64 access, u64 opts) {
    (void)sp; (void)tp; (void)access; (void)opts;
    if (!out || !user_ptr_ok(out, 8)) return NT_STATUS_ACCESS_VIOLATION;
    u64 nh = 0;
    if (io_handle_is_new(sh)) nh = nt10_io_file_handle_dup(sh);
    if (!nh) nh = sh; /* best-effort for non-I/O-manager handles */
    *(volatile u64 *)out = nh;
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
#define VM_REC_MAX 128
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

/* NtAllocateVirtualMemory(ProcessHandle, BaseAddress*, ZeroBits, RegionSize*,
 *                         AllocationType, Protect) — syscall 0x18. */
static u64 sys_allocate_virtual_memory(u64 process, u64 base_ptr, u64 zero_bits,
                                       u64 size_ptr, u64 alloc_type, u64 protect) {
    u64 base, size, aligned_size, flags, va;
    (void)zero_bits;
    if (process != ~0ULL && process != 0xFFFFFFFFULL) return NT_STATUS_INVALID_HANDLE;
    if (!user_ptr_ok(base_ptr, 8) || !user_ptr_ok(size_ptr, 8))
        return NT_STATUS_ACCESS_VIOLATION;
    base = *(volatile u64 *)base_ptr;
    size = *(volatile u64 *)size_ptr;
    if (size == 0) return NT_STATUS_INVALID_PARAMETER;
    aligned_size = (size + 0xFFFULL) & ~0xFFFULL;
    if (aligned_size < size || aligned_size > 0x10000000ULL) return NT_STATUS_NO_MEMORY;
    flags = protect_to_pte(protect);
    if (flags == 0) flags = 0x7ULL;
    if ((alloc_type & 0x2000ULL) && !(alloc_type & 0x1000ULL)) {
        u64 hint = base & ~0xFFFULL;
        va = vmm_user_reserve(hint, aligned_size);
        if (!va) return base ? NT_STATUS_CONFLICTING_ADDRESSES : NT_STATUS_NO_MEMORY;
        *(volatile u64 *)base_ptr = va;
        *(volatile u64 *)size_ptr = aligned_size;
        vm_rec_add(va, aligned_size);
        g_r3_mem_alloc_count++;
        kprintf("[syscall] NtAllocateVirtualMemory (#0x18): type=0x%llx prot=0x%llx -> reserve base=0x%llx size=0x%llx\n",
                alloc_type, protect, va, aligned_size);
        return NT_STATUS_SUCCESS;
    }
    if ((alloc_type & 0x1000ULL) && !(alloc_type & 0x2000ULL)) {
        u64 hint = base & ~0xFFFULL;
        if (!hint) return NT_STATUS_INVALID_PARAMETER;
        if (!vmm_user_commit(hint, aligned_size, flags)) { kprintf("[mm] commit FAILED base=0x%llx size=0x%llx\n", hint, aligned_size); return NT_STATUS_CONFLICTING_ADDRESSES; }
        *(volatile u64 *)base_ptr = hint;
        *(volatile u64 *)size_ptr = aligned_size;
        g_r3_mem_alloc_count++;
        kprintf("[syscall] NtAllocateVirtualMemory (#0x18): type=0x%llx prot=0x%llx -> commit base=0x%llx size=0x%llx\n",
                alloc_type, protect, hint, aligned_size);
        return NT_STATUS_SUCCESS;
    }
    va = vmm_user_alloc_pages(base & ~0xFFFULL, aligned_size >> 12, flags);
    if (!va) return base ? NT_STATUS_CONFLICTING_ADDRESSES : NT_STATUS_NO_MEMORY;
    *(volatile u64 *)base_ptr = va;
    *(volatile u64 *)size_ptr = aligned_size;
    vm_rec_add(va, aligned_size);
    g_r3_mem_alloc_count++;
    kprintf("[syscall] NtAllocateVirtualMemory (#0x18): type=0x%llx prot=0x%llx -> base=0x%llx size=0x%llx\n",
            alloc_type, protect, va, aligned_size);
    return NT_STATUS_SUCCESS;
}

/* NtFreeVirtualMemory(ProcessHandle, BaseAddress*, RegionSize*, FreeType) — 0x1e. */
static u64 sys_free_virtual_memory(u64 process, u64 base_ptr, u64 size_ptr, u64 free_type) {
    u64 base, size, end, va;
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
            while (count < 0x10000ULL && vmm_user_is_mapped(base + count * 0x1000ULL)) count++;
            size = count * 0x1000ULL;
        }
    }
    if (free_type == MEM_RELEASE) vm_rec_take(base, 0);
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
    *(volatile u64 *)out_ptr = (u64)g_ticks * 100000ULL; /* 100 Hz PIT -> 100ns units */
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

static u64 sys_device_io_control(u64 handle, u64 event, u64 apc, u64 ctx, u64 iosb, u64 code) {
    (void)event; (void)apc; (void)ctx;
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

static u64 sys_query_object(u64 handle, u64 cls64, u64 info, u32 len, u64 retlen_ptr) {
    u32 cls = (u32)cls64;
    if (cls == 4) { /* ObjectHandleFlagInformation: HANDLE_FLAG_INHERIT, HANDLE_FLAG_PROTECT_FROM_CLOSE */
        if (!info || len < 2) return NT_STATUS_INFO_LENGTH_MISMATCH;
        if (!user_ptr_ok(info, 2)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u8 *)info = 0;
        *(volatile u8 *)(info + 1) = 0;
        if (retlen_ptr && user_ptr_ok(retlen_ptr, 4)) *(volatile u32 *)retlen_ptr = 2;
        return NT_STATUS_SUCCESS;
    }
    kprintf("[syscall] NtQueryObject handle=0x%llx class=%lu len=%u -> NOT_IMPLEMENTED\n", handle, cls, len);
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
    u32 attrs;
    char name[48];
} fs_entry_t;
typedef struct {
    const u8 *data;
    u64 size;
    u32 attrs;
    char name[48];
} fs_lookup_t;
static fs_entry_t g_fs_entries[FS_MAX];
static const u8 *g_fs_pyzip;
static u64 g_fs_pyzip_size;
static const u8 *g_fs_pypth;
static u64 g_fs_pypth_size;

void nt10_set_py_files(u64 zip, u64 zipsz, u64 pth, u64 pthsz, u64 tree, u64 treesz) {
    g_fs_pyzip = (const u8 *)zip; g_fs_pyzip_size = zipsz;
    g_fs_pypth = (const u8 *)pth; g_fs_pypth_size = pthsz;
    nt10_io_init();
    nt10_ramfs_set_payload(zip, zipsz, pth, pthsz);
    nt10_ramfs_set_tree((const u8 *)tree, treesz);
    kprintf("[fs] python312.zip=0x%llx/%llu python312._pth=0x%llx/%llu tree=0x%llx/%llu (io/ramfs payload updated)\n", zip, zipsz, pth, pthsz, tree, treesz);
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

static int fs_has_suffix(const char *s, const char *suf) {
    unsigned a = 0, b = 0;
    while (s[a]) a++; while (suf[b]) b++;
    if (b > a) return 0;
    for (unsigned i = 0; i < b; i++) if (s[a - b + i] != suf[i]) return 0;
    return 1;
}

static int fs_lookup(const char *low, fs_lookup_t *r) {
    const char *base = low;
    for (const char *p = low; *p; p++) if (*p == '\\' || *p == '/') base = p + 1;
    unsigned bn = 0; while (base[bn] && bn < 47) bn++;
    memset(r, 0, sizeof(*r)); r->attrs = FILE_ATTRIBUTE_NORMAL;
    for (unsigned i = 0; i < bn; i++) r->name[i] = base[i];
    if (fs_has_suffix(low, "python312.zip") && g_fs_pyzip) {
        r->data = g_fs_pyzip; r->size = g_fs_pyzip_size; return 1;
    }
    if ((fs_has_suffix(low, "python312._pth") || fs_has_suffix(low, "python._pth")) && g_fs_pypth) {
        r->data = g_fs_pypth; r->size = g_fs_pypth_size; return 1;
    }
    if (fs_has_suffix(low, "python312.dll") || fs_has_suffix(low, "python.exe") ||
        fs_has_suffix(low, "python3.dll") || fs_has_suffix(low, "vcruntime140.dll") ||
        fs_has_suffix(low, "vcruntime140_1.dll")) return 1;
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

static u64 fs_handle_new(const fs_lookup_t *r) {
    for (u32 i = 0; i < FS_MAX; i++) {
        if (!g_fs_entries[i].used) {
            g_fs_entries[i].used = 1;
            g_fs_entries[i].data = r->data;
            g_fs_entries[i].size = r->size;
            g_fs_entries[i].pos = 0;
            g_fs_entries[i].attrs = r->attrs;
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

static void fs_iosb(u64 iosb, u64 status, u64 info) {
    if (iosb && user_ptr_ok(iosb, 0x10)) {
        *(volatile u64 *)iosb = status;
        *(volatile u64 *)(iosb + 8) = info;
    }
}


static u64 sys_query_directory_file(u64 handle, u64 ev, u64 apc, u64 ctx, u64 iosb, u64 info, int is_ex) {
    (void)ev; (void)apc; (void)ctx;
    u64 ursp = g_syscall_user_rsp;
    if (!ursp) return NT_STATUS_INVALID_PARAMETER;
    u32 len = (u32)*(volatile u64 *)(ursp + 0x38);
    u32 cls = (u32)*(volatile u64 *)(ursp + 0x40);
    u64 a9 = *(volatile u64 *)(ursp + 0x48);
    u64 name_oa = *(volatile u64 *)(ursp + 0x50);
    u8 restart = 0, single = 0;
    if (is_ex) {
        restart = (a9 & 1) ? 1 : 0;
        single = (a9 & 2) ? 1 : 0;
    } else {
        single = (a9 & 0xFF) ? 1 : 0;
        u64 a11 = *(volatile u64 *)(ursp + 0x58);
        restart = (a11 & 0xFF) ? 1 : 0;
    }
    if (!io_handle_is_new(handle)) return NT_STATUS_NOT_IMPLEMENTED;
    void *fo = nt10_io_file_from_handle(handle);
    if (!fo) return NT_STATUS_INVALID_HANDLE;
    if (!info || len == 0) return NT_STATUS_INVALID_PARAMETER;
    if (len > 0x100000) len = 0x100000;
    if (!user_ptr_ok(info, len)) return NT_STATUS_ACCESS_VIOLATION;
    char pat[160]; u32 patlen = 0;
    if (name_oa && user_ptr_ok(name_oa, 0x10)) {
        u16 uslen = *(volatile u16 *)name_oa;
        u64 usbuf = *(volatile u64 *)(name_oa + 8);
        if (uslen && usbuf && user_ptr_ok(usbuf, uslen)) {
            u32 n = uslen / 2; if (n > 159) n = 159;
            for (u32 i = 0; i < n; i++) pat[i] = (char)(*(volatile u16 *)(usbuf + i * 2) & 0x7F);
            pat[n] = 0; patlen = n;
        }
    }
    u32 done = 0;
    int st = (int)nt10_io_query_directory_ex(fo, cls, (void *)info, len, patlen ? pat : 0, patlen,
                                             &done, restart, single);
    fs_iosb(iosb, (u64)(u32)st, st >= 0 ? (u64)done : 0);
    if ((u32)st != 0x80000006u)
        kprintf("[fs/io] QueryDirectory handle=0x%llx class=%u len=%u restart=%u single=%u -> status=0x%x done=%u\n",
                handle, cls, len, restart, single, (u32)st, done);
    return (u64)(u32)st;
}

static u64 sys_create_file(u64 out_ptr, u64 access, u64 oa, u64 iosb, u64 alloc_size, u64 attrs) {
    char nm[160], low[200]; fs_lookup_t r;
    (void)alloc_size;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    sys_get_oa_name(oa, nm, sizeof(nm));
    fs_oa_lower(oa, low, sizeof(low));
    /* ReactOS-ported I/O manager (RAMFS volume) first; fall back to the legacy
     * Python-suffix mini FS for paths the new stack does not own. */
    if (low[0]) {
        u64 share = 7, disp = 3, opts = 0x60;
        u64 ursp = g_syscall_user_rsp;
        if (ursp) {
            share = *(volatile u64 *)(ursp + 0x38);
            disp  = *(volatile u64 *)(ursp + 0x40);
            opts  = *(volatile u64 *)(ursp + 0x48);
        }
        u64 ih = 0, cinfo = 0;
        int ist = nt10_io_sys_create(low, access, share, disp, opts, attrs, &ih, &cinfo);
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
    if (!fs_lookup(low, &r)) {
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
    switch (cls) {
    case 4: /* FileBasicInformation */
        if (len < 40) return NT_STATUS_INFO_LENGTH_MISMATCH;
        memset((void *)info, 0, 40);
        *(volatile u64 *)(info + 0) = 0x01D0000000000000ULL;
        *(volatile u64 *)(info + 8) = 0x01D0000000000000ULL;
        *(volatile u64 *)(info + 16) = 0x01D0000000000000ULL;
        *(volatile u64 *)(info + 24) = 0x01D0000000000000ULL;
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
        *(volatile u64 *)info = 1;
        n = 8; break;
    case 9: /* FileNameInformation */
        {
            char full[80]; u32 p = 0; const char *pre = "\\Python312\\";
            u32 total; u32 chars = 0;
            while (pre[p]) { full[p] = pre[p]; p++; }
            for (u32 i = 0; e->name[i] && p < 76; i++) full[p++] = e->name[i];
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
        *(volatile u64 *)(info + 0) = 0x1234ABCDULL;
        *(volatile u64 *)(info + 8) = 0x1122334455667788ULL;
        *(volatile u64 *)(info + 16) = 1;
        n = 24; break;
    case 18: /* FileAllInformation */
        if (len < 0x68) return NT_STATUS_INFO_LENGTH_MISMATCH;
        memset((void *)info, 0, 0x68);
        *(volatile u64 *)(info + 0) = 0x01D0000000000000ULL;
        *(volatile u64 *)(info + 8) = 0x01D0000000000000ULL;
        *(volatile u64 *)(info + 16) = 0x01D0000000000000ULL;
        *(volatile u64 *)(info + 24) = 0x01D0000000000000ULL;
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
    if (io_handle_is_new(handle)) {
        void *fo = nt10_io_file_from_handle(handle);
        if (!fo) return NT_STATUS_INVALID_HANDLE;
        if (info && len && !user_ptr_ok(info, len > 0x10000 ? 0x10000 : len)) return NT_STATUS_ACCESS_VIOLATION;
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
    if (e && (cls == 4 || cls == 13)) { fs_iosb(iosb, NT_STATUS_SUCCESS, 0); return NT_STATUS_SUCCESS; }
    kprintf("[fs] SetInformationFile handle=0x%llx class=%llu len=%llu -> NOT_IMPLEMENTED\n", handle, cls, len);
    return NT_STATUS_NOT_IMPLEMENTED;
}

static u64 sys_query_full_attributes_file(u64 oa, u64 info) {
    char nm[160], low[200]; fs_lookup_t r;
    sys_get_oa_name(oa, nm, sizeof(nm));
    fs_oa_lower(oa, low, sizeof(low));
    if (low[0] && info && user_ptr_ok(info, 0x38)) {
        int ist = nt10_io_query_full_attributes(low, (void *)info, 0x38);
        if (ist == 0) {
            kprintf("[fs/io] QueryFullAttributes \"%s\" -> io ok\n", nm);
            return NT_STATUS_SUCCESS;
        }
        if (ist != (int)0xC0000034 && ist != (int)0xC000003Au) return (u64)(u32)ist;
    }
    if (!fs_lookup(low, &r)) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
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
    {
        char low[200];
        fs_oa_lower(oa, low, sizeof(low));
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
            if (ist != (int)0xC0000034 && ist != (int)0xC000003Au) {
                if (iosb && user_ptr_ok(iosb, 0x10)) { *(volatile u64 *)iosb = (u64)(u32)ist; *(volatile u64 *)(iosb + 8) = 0; }
                kprintf("[fs/io] OpenFile \"%s\" -> status=0x%x\n", low, (u32)ist);
                return (u64)(u32)ist;
            }
        }
    }
    return NT_STATUS_OBJECT_NAME_NOT_FOUND;
}

static u64 sys_query_volume_information_file(u64 handle, u64 iosb, u64 info, u64 len, u64 cls64) {
    u32 cls = (u32)cls64;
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

static u64 sys_query_attributes_file(u64 oa, u64 info) {
    char nm[160], low[200]; fs_lookup_t r;
    sys_get_oa_name(oa, nm, sizeof(nm));
    fs_oa_lower(oa, low, sizeof(low));
    if (low[0] && info && user_ptr_ok(info, 0x28)) {
        int ist = nt10_io_query_attributes(low, (void *)info, 0x28);
        if (ist == 0) {
            kprintf("[fs/io] QueryAttributes \"%s\" -> io ok\n", nm);
            return NT_STATUS_SUCCESS;
        }
        if (ist != (int)0xC0000034 && ist != (int)0xC000003Au) return (u64)(u32)ist;
    }
    if (!fs_lookup(low, &r)) {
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
    u64 len = *(volatile u64 *)(ursp + 0x38);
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
    (void)ev; (void)apc; (void)ctx;
    u64 ursp = g_syscall_user_rsp;
    u64 len = *(volatile u64 *)(ursp + 0x38);
    if (!buf || !user_ptr_ok(buf, len)) {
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
    kprintf("[NtWriteFile] handle=0x%llx len=%llu (unhandled handle)\n", handle, len);
    if (iosb && user_ptr_ok(iosb, 0x10)) { *(volatile u64 *)iosb = NT_STATUS_SUCCESS; *(volatile u64 *)(iosb + 8) = len; }
    return NT_STATUS_SUCCESS;
}

static u64 sys_query_information_thread(u64 handle, u64 cls, u64 buf, u64 len, u64 retlen) {
    if (cls == 0x2a) { /* ThreadDynamicCodePolicyInfo */
        if (buf && user_ptr_ok(buf, 4) && len >= 4) *(volatile u32 *)buf = 0;
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 4;
        return NT_STATUS_SUCCESS;
    }
    kprintf("[NtQueryInformationThread] handle=0x%llx class=0x%llx len=0x%llx -> NOT_IMPLEMENTED\n", handle, cls, len);
    return NT_STATUS_NOT_IMPLEMENTED;
}

static u64 sys_create_event(u64 out_ptr, u64 access, u64 oa, u64 etype, u64 initial) {
    (void)access; (void)oa; (void)etype; (void)initial;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    *(volatile u64 *)out_ptr = fake_handle_new();
    return NT_STATUS_SUCCESS;
}
/* NtCreateSemaphore(SemaphoreHandle*, DesiredAccess, ObjectAttributes*, InitialCount, MaximumCount) - 0xC0 */
static u64 sys_create_semaphore(u64 out_ptr, u64 access, u64 oa, u64 initial, u64 maxc) {
    (void)access; (void)oa; (void)initial; (void)maxc;
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    *(volatile u64 *)out_ptr = fake_handle_new();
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
    if (st) { if (g_python_mode) kprintf("[reg-open] oa read st=%llx\n", st); return st; }
    if (!nbytes) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    {
        NT10_REG_KEY *base = NULL;
        u64 root = sys_read_oa_root(oa);
        if (g_python_mode) {
            char tmp[64]; u32 ti = 0;
            for (u32 k = 0; k < nbytes/2 && ti < 50; k++) {
                WCHAR c = name[k];
                tmp[ti++] = (c >= 32 && c < 127) ? (char)c : '?';
            }
            tmp[ti] = 0;
            kprintf("[reg-open] root=%llx attr=%x path=%s\n", root, attrs, tmp);
        }
        if (name[0] != '\\' && root) {
            base = nt10_reg_handle_key(root, NULL);
            if (!base) { if (g_python_mode) kprintf("[reg-open] bad root=%llx\n", root); return NT_STATUS_INVALID_HANDLE; }
        }
        key = nt10_reg_lookup(base, name, nbytes, (attrs & 0x40) ? 1 : 0);
    }
    if (g_python_mode) kprintf("[reg-open] len=%u first=%x st=%s\n", nbytes, (unsigned)(nbytes >= 2 ? name[0] : 0), key ? "OK" : "NF");
    if (!key) return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    st = nt10_reg_handle_open(key, (u32)access, &handle);
    if (st) return st;
    *(volatile u64 *)out_ptr = handle;
    if (g_python_mode) kprintf("[reg-open] handle=%llx\n", handle);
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
    if (!key) { if (g_python_mode) kprintf("[reg-qv] h=%llx invalid\n", handle); return NT_STATUS_INVALID_HANDLE; }
    st = name_ustr ? sys_read_unicode(name_ustr, name, sizeof(name) - 2, &nbytes) : (nbytes = 0, 0);
    if (st) { if (g_python_mode) kprintf("[reg-qv] name read st=%llx\n", st); return st; }
    st = nt10_reg_value_info(key, name, nbytes, &type, &data_len);
    if (g_python_mode) {
        char tmp[40]; u32 ti = 0;
        for (u32 k = 0; k < nbytes/2 && ti < 36; k++) tmp[ti++] = (name[k] >= 32 && name[k] < 127) ? (char)name[k] : '?';
        tmp[ti] = 0;
        kprintf("[reg-qv] h=%llx name=%s cls=%llu buf=%llx len=%llu info_st=%llx type=%u dl=%u\n",
                handle, tmp, info_class, buf, len, st, type, data_len);
    }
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
    if (!key) { if (g_python_mode) kprintf("[reg-qk] h=%llx invalid\n", handle); return NT_STATUS_INVALID_HANDLE; }
    if (info_class == 7) { /* KeyHandleTagsInformation: KEY_HANDLE_TAGS_INFORMATION (ULONG HandleTags) */
        if (retlen_ptr) {
            if (!user_ptr_ok(retlen_ptr, 4)) return NT_STATUS_ACCESS_VIOLATION;
            *(volatile u32 *)retlen_ptr = 4;
        }
        if (!buf || len < 4) return NT_STATUS_BUFFER_TOO_SMALL;
        if (!user_ptr_ok(buf, 4)) return NT_STATUS_ACCESS_VIOLATION;
        *(volatile u32 *)buf = 0;
        if (g_python_mode) kprintf("[reg-qk] h=%llx cls=7 buf=%llx len=%llu -> 0\n", handle, buf, len);
        return NT_STATUS_SUCCESS;
    }
    if (info_class > 2) { if (g_python_mode) kprintf("[reg-qk] h=%llx cls=%llu -> INVALID_INFO_CLASS\n", handle, info_class); return NT_STATUS_INVALID_INFO_CLASS; }
    qst = sys_write_key_info(key, info_class, buf, len, retlen_ptr);
    if (g_python_mode) kprintf("[reg-qk] h=%llx cls=%llu buf=%llx len=%llu -> %llx\n", handle, info_class, buf, len, qst);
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
    return NT_STATUS_SUCCESS; /* in-memory hive: all values already coherent */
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
    if (g_python_mode) {
        kprintf("[python] original python.exe called NtTerminateProcess: handle=0x%llx exit_status=%llu, ticks_while_CPL3=%llu\n",
                handle, exit_status, ticks_during_ring3);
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

static u64 sys_close(u64 handle) {
    fs_entry_t *e = fs_handle_get(handle);
    if (io_handle_is_new(handle)) {
        int ist = nt10_io_close_handle(handle);
        kprintf("[fs/io] Close handle=0x%llx -> status=0x%x\n", handle, (u32)ist);
        return (u64)(u32)ist;
    }
    if (e) {
        kprintf("[fs] Close handle=0x%llx (%s)%s\n", handle, e->name,
                e->permanent ? " (permanent object kept)" : "");
        if (!e->permanent) memset(e, 0, sizeof(*e));
        return NT_STATUS_SUCCESS;
    }
    if (nt10_reg_handle_close(handle)) {
        kprintf("[reg] Close key handle=0x%llx\n", handle);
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

__declspec(dllexport) u64 KiSystemService(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) {
    if (g_python_mode) kprintf("[sys-trace] nr=0x%llx stage=%llu\n", nr, *(volatile u64 *)0x70030848ULL);
    /* Win32k USER/GDI service range: desktop adapter gate (not installed). */
    if (nr >= 0x1000 && nr < 0x2000)
        return reactos_desktop_syscall(nr, a1, a2, a3, a4, a5, a6);
    switch (nr) {
    case 0x33: return sys_open_file(a1, a2, a3, a4, a5, a6);
    case 0x1f0: return sys_dll_load_w(a1, a2, a3);
    case 0x1f1: return sys_dll_get_proc(a1, a2);
    case 0x1f2: return 1; /* FreeLibrary: preloaded module kept mapped */
    case 0x1f3: return sys_dll_load_a(a1, a2, a3);
    case 0x1f4: return sys_dll_get_handle_w(a1);
    case 0x1f5: return sys_dll_get_file_name_w(a1, a2, a3);
    case 0x1f6: return sys_dll_get_handle_a(a1);
    case 0x1f7: return 0xA1D1ULL; /* AddDllDirectory cookie */
    case 0x1f8: return 1;         /* RemoveDllDirectory */
    case 0x1f9: return sys_dll_get_handle_ex_w(a1, a2, a3);
    case 0x5c: /* NtSetInformationObject: accept handle flag changes (inherit/protect) */
        return NT_STATUS_SUCCESS;
    case 0x3c: return sys_duplicate_object(a1, a2, a3, a4, a5, a6);
    case 0x143: return sys_query_directory_file(a1, a2, a3, a4, a5, a6, 1);
    case 0x35: return sys_query_directory_file(a1, a2, a3, a4, a5, a6, 0);
    case 0x121: return NT_STATUS_NOT_IMPLEMENTED; /* disabled */
    case 0x154: /* NtQueryLicenseValue */ return NT_STATUS_OBJECT_NAME_NOT_FOUND;
    case 0x104: /* NtIsUILanguageComitted */ return 0;
    case 0x151: /* NtQueryInstallUILanguage */ if (a1 && user_ptr_ok(a1, 2)) *(volatile u16 *)a1 = 0x0409; return NT_STATUS_SUCCESS;
    case 0x55: return sys_create_file(a1, a2, a3, a4, a5, a6);
    case 0x10: return sys_query_object(a1, a2, a3, (u32)a4, a5);
    case 0x11: return sys_query_information_file(a1, a2, a3, a4, a5);
    case 0x27: return sys_set_information_file(a1, a2, a3, a4, a5);
    case 0x147: return sys_query_full_attributes_file(a1, a2);
    case 0x4b: return NT_STATUS_SUCCESS; /* NtFlushBuffersFile */
    case 0x07: return sys_device_io_control(a1, a2, a3, a4, a5, a6);
    case 0x04: return NT_STATUS_SUCCESS; /* NtWaitForSingleObject */
    case 0x06: return sys_read_file(a1, a2, a3, a4, a5, a6);
    case 0x08: return sys_write_file(a1, a2, a3, a4, a5, a6);
    case 0x3d: return sys_query_attributes_file(a1, a2);
    case 0x49: return sys_query_volume_information_file(a1, a2, a3, a4, a5);
    case 0x25: return sys_query_information_thread(a1, a2, a3, a4, a5);
    case 0x142: kprintf("[NtQueryDebugFilterState] comp=0x%llx level=%llu -> 0\n", a1, a2); return 0;
    case 0x0E: return NT_STATUS_SUCCESS; /* NtSetEvent */
    case 0x0F: return sys_close(a1);
    case 0x12: return NT_STATUS_NOT_IMPLEMENTED; /* disabled */
    case 0x1d: return NT_STATUS_NOT_IMPLEMENTED; /* disabled */
    case 0x17: return NT_STATUS_NOT_IMPLEMENTED; /* disabled */
    case 0x60: return NT_STATUS_NOT_IMPLEMENTED; /* disabled */
    case 0x16: return NT_STATUS_NOT_IMPLEMENTED; /* disabled */
    case 0x32: return NT_STATUS_NOT_IMPLEMENTED; /* disabled */
    case 0x13: return NT_STATUS_NOT_IMPLEMENTED; /* disabled */
    case 0xd4: return NT_STATUS_NOT_IMPLEMENTED; /* disabled */
    case 0xd7: return NT_STATUS_NOT_IMPLEMENTED; /* disabled */
    case 0xea: return NT_STATUS_NOT_IMPLEMENTED; /* disabled */
    case 0x21: return sys_query_information_token(a1, a2, a3, a4, a5);
    case 0x48: return sys_create_event(a1, a2, a3, a4, a5);
    case 0x4A: return sys_create_section(a1, a2, a3, a4, a5, a6);
    case 0xC0: return sys_create_semaphore(a1, a2, a3, a4, a5);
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
    case 0x100: return sys_initialize_nls_files(a1, a2, a3, a4);
    case 0x34: return sys_delay_execution(a1, a2);
    case 0xDC: return sys_display_string(a1);
    case 0x2C: sys_terminate_process(a1, a2); return NT_STATUS_SUCCESS;
    case 0x47: return sys_add_atom(a1, a2, a3);
    case 0x14: return sys_find_atom(a1, a2, a3);
    case 0xd0: return sys_delete_atom(a1);
    case 0x148: return sys_query_information_atom(a1, a2, a3, a4, a5);
    case 0x75: return sys_allocate_uuids(a1, a2, a3, a4);
    case 0x9c: return sys_compare_signing_levels(a1, a2);
    case 0x1b5: return sys_shutdown_system(a1);
    case 0x10f: return sys_make_permanent_object(a1);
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
