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


/* Round 26: 仅当模块 image 足够大（真正的 Win10 user32.dll 才有 RVA 0xb1020 的
 * gSharedHeap）才写入，避免撞到桌面线自研的小体积 nt10_user32.dll 造成内核缺页。 */
static int nt10_mod_has_rva(u64 base, u32 rva) {
    if (!base) return 0;
    u32 lfanew = *(volatile u32 *)(base + 0x3c);
    if (lfanew < 0x40 || lfanew > 0x2000) return 0;
    if (*(volatile u32 *)(base + lfanew) != 0x00004550u) return 0;
    u32 size_img = *(volatile u32 *)(base + lfanew + 0x50);
    return size_img > rva + 8;
}

static int user_ptr_ok(u64 addr, u64 len) {
    u64 va, last;
    /* Round 25: Edge's PartitionAlloc heap lives in 32 GiB cages placed at
     * 47-bit random hints (e.g. 0x7dbc00000000); accept the whole 47-bit
     * canonical user range, matching vmm_user_reserve/VirtualAlloc. */
    if (addr < 0x10000ULL || addr >= (1ULL << 47)) return 0;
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
extern u64 g_syscall_user_rsp;

/* SystemLogicalProcessorInformationEx (class 0x6b): build one
 * SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX record per requested relation.
 * Edge parses these records and advances by the Size field at +4; a zeroed
 * buffer has Size=0 and sends its EfficiencyClass scan into an unbounded
 * push_back loop (observed 1MB->2GB vector growth ending in OOM_CRASH). */
static u32 lpi_write_one(u8 *b, u32 pos, u32 rel) {
    u32 sz = (rel == 2) ? 56 : (rel == 4) ? 80 : 48;
    u32 i;
    for (i = 0; i < sz; i++) b[pos + i] = 0;
    *(volatile u32 *)(b + pos + 0) = rel;
    *(volatile u32 *)(b + pos + 4) = sz;
    if (rel == 4) {
        *(volatile u16 *)(b + pos + 8) = 1;   /* MaximumGroupCount */
        *(volatile u16 *)(b + pos + 10) = 1;  /* ActiveGroupCount */
        b[pos + 32] = 1;                      /* MaximumProcessorCount */
        b[pos + 33] = 1;                      /* ActiveProcessorCount */
        *(volatile u64 *)(b + pos + 72) = 1ULL; /* ActiveProcessorMask */
    } else if (rel == 2) {
        b[pos + 8] = 1;                       /* Level L1 */
        b[pos + 9] = 8;                       /* Associativity */
        *(volatile u16 *)(b + pos + 10) = 64; /* LineSize */
        *(volatile u32 *)(b + pos + 12) = 0x8000; /* CacheSize */
        *(volatile u32 *)(b + pos + 16) = 0;  /* CacheUnified */
        *(volatile u16 *)(b + pos + 38) = 1;  /* GroupCount */
        *(volatile u64 *)(b + pos + 40) = 1ULL; /* GroupMask[0].Mask */
    } else if (rel == 1) {
        *(volatile u32 *)(b + pos + 8) = 0;   /* NodeNumber */
        *(volatile u16 *)(b + pos + 30) = 1;  /* GroupCount */
        *(volatile u64 *)(b + pos + 32) = 1ULL; /* GroupMask[0].Mask */
    } else {
        /* Processor core/package/die/module: Flags, EfficiencyClass,
         * Reserved[20], GroupCount, GROUP_AFFINITY GroupMask[1]. */
        b[pos + 8] = 0;                       /* Flags */
        b[pos + 9] = 0;                       /* EfficiencyClass */
        *(volatile u16 *)(b + pos + 30) = 1;  /* GroupCount */
        *(volatile u64 *)(b + pos + 32) = 1ULL; /* GroupMask[0].Mask */
    }
    return pos + sz;
}

static u64 sys_query_logical_processor_ex(u64 query, u64 qlen, u64 out, u64 olen, u64 retlen) {
    u32 rel = 0xffff, pos = 0, need = 0, i;
    u8 *b;
    if (qlen >= 4 && query && user_ptr_ok(query, 4)) rel = *(volatile u32 *)query;
    if (rel == 0xffff) need = 48 + 48 + 56 + 48 + 80;
    else if (rel <= 7) need = (rel == 2) ? 56 : (rel == 4) ? 80 : 48;
    else need = 48;
    if (!out || olen < need) {
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = need;
        kprintf("[lpi] rel=0x%x olen=0x%llx -> INFO_LENGTH_MISMATCH need=%u\n", rel, olen, need);
        return NT_STATUS_INFO_LENGTH_MISMATCH;
    }
    if (!user_ptr_ok(out, olen)) return NT_STATUS_ACCESS_VIOLATION;
    b = (u8 *)out;
    if (rel == 0xffff) {
        static const u32 all[5] = {0, 1, 2, 3, 4};
        for (i = 0; i < 5; i++) pos = lpi_write_one(b, pos, all[i]);
    } else {
        pos = lpi_write_one(b, pos, (rel <= 7) ? rel : 0);
    }
    for (i = pos; i < (u32)olen && i < pos + 64; i++) b[i] = 0;
    if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = pos;
    kprintf("[lpi] rel=0x%x olen=0x%llx -> %u bytes\n", rel, olen, pos);
    return NT_STATUS_SUCCESS;
}

static u64 sys_allocate_virtual_memory(u64 process, u64 base_ptr, u64 zero_bits,
                                       u64 size_ptr, u64 alloc_type, u64 protect) {
    u64 base, size, aligned_size, flags, va;
    (void)zero_bits;
    /* KernelBase forwards the DWORD AllocationType/Protect arguments without
     * guaranteeing an upper-32-bit zero extension in our Win32 shim.  The
     * native API treats them as ULONG, so mask here before logging/branching. */
    alloc_type &= 0xFFFFFFFFULL;
    protect &= 0xFFFFFFFFULL;
    if (process != ~0ULL && process != 0xFFFFFFFFULL) return NT_STATUS_INVALID_HANDLE;
    if (!user_ptr_ok(base_ptr, 8) || !user_ptr_ok(size_ptr, 8))
        return NT_STATUS_ACCESS_VIOLATION;
    base = *(volatile u64 *)base_ptr;
    size = *(volatile u64 *)size_ptr;
    if (size == 0) return NT_STATUS_INVALID_PARAMETER;
    aligned_size = (size + 0xFFFULL) & ~0xFFFULL;
    if (aligned_size < size || aligned_size == 0) return NT_STATUS_NO_MEMORY;
    flags = protect_to_pte(protect);
    if (flags == 0) flags = 0x7ULL;
    /* MEM_RESET (0x80000): the caller tells the OS the pages' contents are no
     * longer of interest but keeps the range committed.  It must return the
     * base address without remapping; treating it as a fresh fixed allocation
     * made PartitionAlloc's DiscardSystemPages path fail with
     * STATUS_CONFLICTING_ADDRESSES and trap at msedge+0x8dccd52. */
    if ((alloc_type & 0x80000ULL) && !(alloc_type & ~0x80000ULL)) {
        u64 hint = base & ~0xFFFULL;
        if (!hint) return NT_STATUS_INVALID_PARAMETER;
        if (!vmm_user_is_mapped(hint)) return NT_STATUS_CONFLICTING_ADDRESSES;
        *(volatile u64 *)base_ptr = hint;
        *(volatile u64 *)size_ptr = aligned_size;
        kprintf("[syscall] NtAllocateVirtualMemory (#0x18): MEM_RESET base=0x%llx size=0x%llx -> ok\n", hint, aligned_size);
        return NT_STATUS_SUCCESS;
    }
    if ((alloc_type & 0x2000ULL) && !(alloc_type & 0x1000ULL)) {
        u64 hint = base & ~0xFFFULL;
        /* Edge/PartitionAlloc reserves a 32 GiB address-space cage with
         * VirtualAlloc(hint, 32 GiB, MEM_RESERVE, PAGE_NOACCESS).  A pure
         * reservation consumes no physical pages, so allow the full 47-bit
         * user address space here; only MEM_COMMIT allocates physical pages. */
        if (aligned_size > (1ULL << 47)) {
            kprintf("[syscall] NtAllocateVirtualMemory reserve REJECT type=0x%llx prot=0x%llx base=0x%llx size=0x%llx\n",
                    alloc_type, protect, hint, aligned_size);
            return NT_STATUS_NO_MEMORY;
        }
        va = vmm_user_reserve(hint, aligned_size);
        if (!va) {
            kprintf("[syscall] NtAllocateVirtualMemory reserve FAIL type=0x%llx prot=0x%llx base=0x%llx size=0x%llx\n",
                    alloc_type, protect, hint, aligned_size);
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
    if ((alloc_type & 0x1000ULL) && !(alloc_type & 0x2000ULL)) {
        u64 hint = base & ~0xFFFULL;
        /* Edge's PartitionAlloc grows its super-page pool in power-of-two
         * chunks up to 256 MiB; the old 256 MiB cap rejected the 256 MiB
         * commit (0x10000000+page) with NO_MEMORY and sent startup into an
         * exception loop.  Allow up to 1 GiB here and let the physical
         * allocator decide; vmm_user_commit rolls back on exhaustion. */
        if (aligned_size > 0x80000000ULL) {
            kprintf("[syscall] NtAllocateVirtualMemory commit REJECT base=0x%llx size=0x%llx free=%llu pages\n", hint, aligned_size, pmm_free_page_count());
            return NT_STATUS_NO_MEMORY;
        }
        if (!hint) return NT_STATUS_INVALID_PARAMETER;
        if (!vmm_user_commit(hint, aligned_size, flags)) {
            kprintf("[syscall] NtAllocateVirtualMemory commit FAIL base=0x%llx size=0x%llx pte=0x%llx mapped=%d\n",
                    hint, aligned_size, vmm_user_get_pte(hint), vmm_user_is_mapped(hint));
            return NT_STATUS_CONFLICTING_ADDRESSES;
        }
        *(volatile u64 *)base_ptr = hint;
        *(volatile u64 *)size_ptr = aligned_size;
        g_r3_mem_alloc_count++;
        kprintf("[syscall] NtAllocateVirtualMemory (#0x18): type=0x%llx prot=0x%llx -> commit base=0x%llx size=0x%llx ret=0x%llx\n",
                alloc_type, protect, hint, aligned_size,
                (g_syscall_user_rsp && user_ptr_ok(g_syscall_user_rsp, 8)) ? *(volatile u64 *)g_syscall_user_rsp : 0ULL);
        if (aligned_size >= 0x100000 && g_syscall_user_rsp && user_ptr_ok(g_syscall_user_rsp + 0x40, 16))
            kprintf("[alloc-big] caller=0x%llx caller2=0x%llx\n",
                    *(volatile u64 *)(g_syscall_user_rsp + 0x40), *(volatile u64 *)(g_syscall_user_rsp + 0x48));
        return NT_STATUS_SUCCESS;
    }
    if (aligned_size > 0x40000000ULL) return NT_STATUS_NO_MEMORY;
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

/* NtReadVirtualMemory / NtWriteVirtualMemory (0x3f / 0x3a): self-process
 * copies; page-granular partial copy on faults like Windows. */
static u64 sys_copy_virtual_memory(u64 process, u64 base, u64 buf, u64 size,
                                   u64 done_ptr, int is_write) {
    u64 done = 0, off;
    if (process != ~0ULL && process != 0xFFFFFFFFULL) return NT_STATUS_INVALID_HANDLE;
    if (done_ptr && !user_ptr_ok(done_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if (done_ptr) *(volatile u64 *)done_ptr = 0;
    if (size == 0) return NT_STATUS_SUCCESS;
    if (base + size < base) return NT_STATUS_ACCESS_VIOLATION;
    while (done < size) {
        u64 chunk = 0x1000ULL - ((base + done) & 0xFFFULL);
        if (chunk > size - done) chunk = size - done;
        if (!user_ptr_ok(base + done, chunk) || !user_ptr_ok(buf + done, chunk)) {
            if (done_ptr) *(volatile u64 *)done_ptr = done;
            return done ? 0x8000000DULL /*STATUS_PARTIAL_COPY*/ : NT_STATUS_ACCESS_VIOLATION;
        }
        if (is_write) memcpy((void *)(base + done), (void *)(buf + done), chunk);
        else memcpy((void *)(buf + done), (void *)(base + done), chunk);
        done += chunk;
    }
    if (done_ptr) *(volatile u64 *)done_ptr = done;
    kprintf("[syscall] Nt%sVirtualMemory: base=0x%llx buf=0x%llx size=0x%llx\n",
            is_write ? "Write" : "Read", base, buf, size);
    return NT_STATUS_SUCCESS;
}

static u64 sys_query_performance_counter(u64 counter_ptr, u64 freq_ptr) {
    u64 ticks, counter;
    if (!counter_ptr && !freq_ptr) return NT_STATUS_INVALID_PARAMETER;
    if (counter_ptr && !user_ptr_ok(counter_ptr, 8)) {
        kprintf("[qpc] counter_ptr=0x%llx NOT MAPPED (ticks=%llu)\n", counter_ptr, g_ticks);
        return NT_STATUS_ACCESS_VIOLATION;
    }
    if (freq_ptr && !user_ptr_ok(freq_ptr, 8)) {
        kprintf("[qpc] freq_ptr=0x%llx NOT MAPPED\n", freq_ptr);
        return NT_STATUS_ACCESS_VIOLATION;
    }
    ticks = g_ticks ? g_ticks : 1; /* never report 0 at early boot: Chromium treats TimeTicks==0 as a CHECK failure */
    counter = ticks * 100000ULL; /* 100 Hz PIT ticks -> 100 ns units */
    if (counter_ptr) *(volatile u64 *)counter_ptr = counter;
    if (freq_ptr) *(volatile u64 *)freq_ptr = 10000000ULL;
    kprintf("[qpc] ptr=0x%llx freq=0x%llx ticks=%llu -> %llu\n", counter_ptr, freq_ptr, ticks, counter);
    return NT_STATUS_SUCCESS;
}

static u64 sys_query_system_time(u64 out_ptr) {
    if (!user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    *(volatile u64 *)out_ptr = 134428032000000000ULL + (u64)(g_ticks ? g_ticks : 1) * 100000ULL; /* 2027-01-02 UTC + uptime */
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
    if (cls == 1) { /* SystemProcessorInformation (0x0c bytes) */
        u8 *b;
        if (len < 0xc) {
            if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0xc;
            return NT_STATUS_INFO_LENGTH_MISMATCH;
        }
        if (!user_ptr_ok(buf, 0xc)) return NT_STATUS_ACCESS_VIOLATION;
        b = (u8 *)buf;
        *(volatile u16 *)(b + 0) = 9;       /* PROCESSOR_ARCHITECTURE_AMD64 */
        *(volatile u16 *)(b + 2) = 6;       /* ProcessorLevel */
        *(volatile u16 *)(b + 4) = 0x3c03;  /* ProcessorRevision */
        *(volatile u16 *)(b + 6) = 1;       /* MaximumProcesses */
        *(volatile u32 *)(b + 8) = 0;       /* ProcessorFeatureBits */
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0xc;
        return NT_STATUS_SUCCESS;
    }
    if (cls == 0xb6) { /* SystemMemoryUsageInformation (GlobalMemoryStatusEx) */
        u64 total, avail;
        if (len < 0x38) {
            if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0x38;
            return NT_STATUS_INFO_LENGTH_MISMATCH;
        }
        if (!buf || !user_ptr_ok(buf, 0x38)) return NT_STATUS_ACCESS_VIOLATION;
        total = (u64)pmm_total_pages() * 4096ULL;
        avail = total * 3ULL / 5ULL;
        *(volatile u64 *)(buf + 0x00) = total;      /* TotalPhysicalBytes */
        *(volatile u64 *)(buf + 0x08) = avail;      /* AvailableBytes */
        *(volatile u64 *)(buf + 0x10) = avail;      /* ResidentAvailableBytes */
        *(volatile u64 *)(buf + 0x18) = 0;          /* CommittedBytes */
        *(volatile u64 *)(buf + 0x20) = total * 2;  /* CommitLimitBytes */
        *(volatile u64 *)(buf + 0x28) = 0;          /* ChargeCommitmentBytes */
        *(volatile u64 *)(buf + 0x30) = 0;          /* flags/low */
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 0x38;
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
extern u64 g_syscall_user_rsp;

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
    u64 dir_index;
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

static int fs_lookup(const char *low, fs_lookup_t *r) {
    const char *base = low;
    for (const char *p = low; *p; p++) if (*p == '\\' || *p == '/') base = p + 1;
    unsigned bn = 0; while (base[bn] && bn < 47) bn++;
    memset(r, 0, sizeof(*r)); r->attrs = FILE_ATTRIBUTE_NORMAL;
    for (unsigned i = 0; i < bn; i++) r->name[i] = base[i];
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

static u64 fs_handle_new(const fs_lookup_t *r) {
    for (u32 i = 0; i < FS_MAX; i++) {
        if (!g_fs_entries[i].used) {
            g_fs_entries[i].used = 1;
            g_fs_entries[i].data = r->data;
            g_fs_entries[i].size = r->size;
            g_fs_entries[i].pos = 0;
            g_fs_entries[i].dir_index = 0;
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
    /* Round 12: allow opening our RAM/rootfs files and directories (needed by
     * KernelBase FindFirstFileExW/FindNextFileW directory enumeration).  Try
     * the ReactOS-derived I/O manager (RAMFS) first, then fall back to the
     * boot-time fs/tree/rootfs registry. */
    {
        char low[200]; fs_lookup_t r;
        unsigned n;
        fs_oa_lower(oa, low, sizeof(low));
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
        if (fs_lookup(low, &r)) {
            u64 h = fs_handle_new(&r);
            if (!h) return NT_STATUS_NO_MEMORY;
            *(volatile u64 *)out_ptr = h;
            fs_iosb(iosb, NT_STATUS_SUCCESS, 1);
            kprintf("[NtOpenFile] fs path -> handle=0x%llx attrs=0x%x size=%llu\n", h, r.attrs, r.size);
            return NT_STATUS_SUCCESS;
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
static u64 sys_query_directory_file_fs(u64 handle, u64 iosb, u64 info_buf, u64 length,
                                       u64 cls64, u64 single_entry, u64 fname_ustr, u64 restart) {
    static const char *fixed_names[] = {
        "python.exe", "python312.dll", "python3.dll", "python312.zip", "python312._pth",
        "vcruntime140.dll", "vcruntime140_1.dll"
    };
    fs_entry_t *e = fs_handle_get(handle);
    u32 cls = (u32)cls64;
    char pat[128];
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
    pat[0] = 0;
    if (fname_ustr) fs_read_ustr_ascii(fname_ustr, pat, sizeof(pat));
    kprintf("[fs] QueryDirectoryFile handle=0x%llx name=%s cls=%u len=%llu single=%llu restart=%llu pat=\"%s\" idx=%llu\n",
            handle, e->name, cls, length, single_entry, restart, pat, e->dir_index);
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
    return NT_STATUS_SUCCESS; /* in-memory hive: all values already coherent */
}

/* NtQueryInformationToken(TokenHandle, TokenInformationClass, TokenInformation, TokenInformationLength, ReturnLength*) - 0x21 */
static u32 token_sid_bytes(u8 *p, u8 count, u64 auth, const u32 *subs) {
    u32 i;
    p[0] = 1; p[1] = count;
    for (i = 0; i < 6; i++) p[2 + i] = (u8)(auth >> (8 * (5 - i)));
    for (i = 0; i < count; i++) {
        u32 v = subs[i];
        p[8 + i*4] = (u8)v; p[9 + i*4] = (u8)(v >> 8);
        p[10 + i*4] = (u8)(v >> 16); p[11 + i*4] = (u8)(v >> 24);
    }
    return 8 + count * 4;
}
static u64 sys_query_information_token(u64 tok, u64 cls, u64 buf, u64 len, u64 retlen) {
    u64 need = 0;
    int is_sid_pair = 0, is_il = 0, fixed4 = -1, fixed8_zero = 0;
    (void)tok;
    switch (cls) {
    case 1: /* TokenUser */
    case 4: /* TokenOwner */
    case 5: /* TokenPrimaryGroup */
        need = 16 + 12; is_sid_pair = 1; break;
    case 2: /* TokenGroups */
    case 11: /* TokenRestrictedSids */
        need = 8 + 16 + 12; break;
    case 3: need = 4 + 8 * 24; break; /* TokenPrivileges: count 4 + 3*LUID_AND_ATTRIBUTES */
    case 6: need = 8 + 12; break; /* TokenDefaultDacl (ACL minimal) */
    case 7: need = 40; break; /* TokenSource */
    case 8: need = 4; fixed4 = 1; break; /* TokenType = TokenPrimary */
    case 9: need = 4; fixed4 = 1; break; /* TokenImpersonationLevel */
    case 10: need = 56; break; /* TokenStatistics */
    case 12: need = 4; fixed4 = 1; break; /* TokenSessionId */
    case 13: need = 4 + 8 * 24; break;
    case 14: need = 4; fixed4 = 0; break;
    case 15: need = 4; fixed4 = 0; break;
    case 16: need = 8 + 24; break;
    case 17: need = 8; break;
    case 18: need = 4; fixed4 = 1; break; /* TokenElevationType = Default */
    case 19: need = 0; break; /* TokenLinkedToken unsupported */
    case 20: need = 4; fixed4 = 0; break; /* TokenElevation */
    case 21: need = 4; fixed4 = 0; break; /* TokenHasRestrictions */
    case 22: need = 24; break; /* TokenAccessInformation */
    case 23: need = 4; fixed4 = 0; break;
    case 24: need = 4; fixed4 = 0; break;
    case 25: need = 16 + 12; is_il = 1; break; /* TokenIntegrityLevel */
    case 26: need = 4; fixed4 = 0; break;
    case 27: /* TokenMandatoryPolicy */
        need = 4;
        if (len >= 4 && buf && user_ptr_ok(buf, 4)) {
            if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 4;
            *(volatile u32 *)buf = 1;
            kprintf("[token] NtQueryInformationToken class=0x27 -> MandatoryPolicy SUCCESS\n");
            return NT_STATUS_SUCCESS;
        }
        if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = 4;
        return (len < 4) ? 0xC0000004ULL : 0xC0000005ULL;

    case 39: need = 16; break; /* TokenSecurityAttributes: V1 header, 0 attrs */
    case 40: need = 4; fixed4 = 0; break; /* TokenIsRestricted */
    case 28: need = 16 + 12; is_sid_pair = 1; break;
    case 29: need = 4; fixed4 = 0; break; /* TokenIsAppContainer */
    case 30: need = 8; break; /* TokenCapabilities (0 groups) */
    case 31: need = 8; break; /* TokenAppContainerSid = NULL */
    case 32: need = 4; fixed4 = 0; break;
    case 41: need = 4; fixed4 = 0; break; /* TokenProcessTrustLevel */
    case 42: need = 4; fixed4 = 0; break; /* TokenPrivateNameSpace */
    case 43: need = 4; fixed4 = 0; break; /* TokenSingletonAttributes */
    case 44: need = 4; fixed4 = 0; break; /* TokenBnoIsolation */
    case 45: need = 4; fixed4 = 0; break; /* TokenChildProcessFlags */
    case 46: need = 4; fixed4 = 0; break; /* TokenIsLessPrivilegedAppContainer */
    case 47: need = 4; fixed4 = 0; break; /* TokenIsSandboxed */
    case 48: need = 4; fixed4 = 0; break; /* TokenIsAppSilo */
    default: need = 0; break;
    }
    if (retlen && user_ptr_ok(retlen, 4)) *(volatile u32 *)retlen = (u32)need;
    if (need == 0 && cls >= 32) {
        kprintf("[token] NtQueryInformationToken class=0x%llx -> INVALID_INFO_CLASS\n", cls);
        return 0xC0000003ULL; /* STATUS_INVALID_INFO_CLASS */
    }
    if (len < need || !buf) {
        kprintf("[token] NtQueryInformationToken class=0x%llx len=0x%llx need=0x%llx -> INFO_LENGTH_MISMATCH\n",
                cls, len, need);
        return 0xC0000004ULL; /* STATUS_INFO_LENGTH_MISMATCH */
    }
    if (!user_ptr_ok(buf, len)) return 0xC0000005ULL;
    { u64 i; for (i = 0; i < len; i++) ((volatile u8 *)buf)[i] = 0; }
    if (is_sid_pair) {
        u32 subs[1]; subs[0] = 18; /* S-1-5-18 LocalSystem */
        *(volatile u64 *)buf = buf + 16;
        token_sid_bytes((u8 *)(buf + 16), 1, 5, subs);
    } else if (is_il) {
        u32 subs[1]; subs[0] = 0x2000; /* S-1-16-8192 Medium mandatory level */
        *(volatile u64 *)buf = buf + 16;
        *(volatile u32 *)(buf + 8) = 0;
        token_sid_bytes((u8 *)(buf + 16), 1, 0x10, subs);
    } else if (cls == 2 || cls == 11) {
        u32 subs[1]; subs[0] = 0;
        *(volatile u32 *)buf = 1; /* GroupCount */
        *(volatile u64 *)(buf + 8) = buf + 24;
        *(volatile u32 *)(buf + 16) = 4; /* SE_GROUP_ENABLED */
        token_sid_bytes((u8 *)(buf + 24), 1, 1, subs); /* S-1-1-0 Everyone */
    } else if (cls == 10) {
        *(volatile u32 *)(buf + 48) = 1; /* TokenType = TokenPrimary */
        *(volatile u32 *)(buf + 52) = 1; /* ImpersonationLevel = SecurityAnonymous */
    } else if (fixed4 >= 0) {
        *(volatile u32 *)buf = (u32)fixed4;
    } else if (cls == 39) {
        /* TOKEN_SECURITY_ATTRIBUTES_INFORMATION V1: Version=1, AttributeCount=0 */
        *(volatile u16 *)buf = 1;
        *(volatile u16 *)(buf + 2) = 0;
        *(volatile u32 *)(buf + 4) = 0;
        *(volatile u64 *)(buf + 8) = 0;
    } else if (cls == 8) {
        *(volatile u32 *)buf = 1;
    }
    kprintf("[token] NtQueryInformationToken class=0x%llx len=0x%llx need=0x%llx -> filled SUCCESS\n",
            cls, len, need);
    return NT_STATUS_SUCCESS;
}
/* NtCreateSection(SectionHandle*, DesiredAccess, ObjectAttributes*, MaxSize*,
 * SectionPageProtection, AllocationAttributes, FileHandle) - 0x4a
 * File-backed read-only sections for Chromium's MemoryMappedFile (ICU data,
 * resource paks).  The backing store is the NT10FS handle table entry. */
#define SEC_MAX 512
#define SEC_HANDLE_BASE 0x900000ULL
static struct { u8 used; u64 file_handle; const u8 *data; u64 size; } g_sections[SEC_MAX];
static u64 sys_create_section(u64 out_ptr, u64 access, u64 oa, u64 maxsize, u64 prot, u64 alloc) {
    u64 file_handle = 0, i;
    fs_entry_t *e;
    (void)access; (void)oa;
    if (g_syscall_user_rsp) file_handle = *(volatile u64 *)(g_syscall_user_rsp + 0x38);
    e = fs_handle_get(file_handle);
    kprintf("[section] CreateSection out=0x%llx max=0x%llx prot=0x%llx alloc=0x%llx file=0x%llx -> %s size=0x%llx\n",
            out_ptr, maxsize, prot, alloc, file_handle, e ? "FILE" : "NOFILE", e ? e->size : 0);
    if (!out_ptr || !user_ptr_ok(out_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    for (i = 0; i < SEC_MAX; i++) if (!g_sections[i].used) break;
    if (i == SEC_MAX) return NT_STATUS_NO_MEMORY;
    g_sections[i].used = 1;
    g_sections[i].file_handle = file_handle;
    if (e) {
        g_sections[i].data = e->data;
        g_sections[i].size = e->size;
    } else {
        u64 sz = 0x10000ULL;
        if (maxsize && user_ptr_ok(maxsize, 8)) {
            u64 v = *(volatile u64 *)maxsize;
            if (v) sz = v;
        }
        g_sections[i].data = 0;
        g_sections[i].size = sz;
    }
    *(volatile u64 *)out_ptr = SEC_HANDLE_BASE + i * 4;
    return NT_STATUS_SUCCESS;
}
static u64 sys_map_view_of_section(u64 sec_handle, u64 process, u64 base_ptr, u64 zero_bits,
                                   u64 commit, u64 offset_ptr) {
    u64 view_ptr = g_syscall_user_rsp ? *(volatile u64 *)(g_syscall_user_rsp + 0x38) : 0;
    u64 prot = (g_syscall_user_rsp && user_ptr_ok(g_syscall_user_rsp + 0x50, 8)) ? *(volatile u64 *)(g_syscall_user_rsp + 0x50) : 2;
    u64 idx, off = 0, want, bytes, pages, va, pflags, i;
    (void)process; (void)zero_bits; (void)commit;
    if (sec_handle < SEC_HANDLE_BASE || ((sec_handle - SEC_HANDLE_BASE) & 3)) return NT_STATUS_INVALID_HANDLE;
    idx = (sec_handle - SEC_HANDLE_BASE) / 4;
    if (idx >= SEC_MAX || !g_sections[idx].used) return NT_STATUS_INVALID_HANDLE;
    if (!base_ptr || !user_ptr_ok(base_ptr, 8)) return NT_STATUS_ACCESS_VIOLATION;
    if (offset_ptr && user_ptr_ok(offset_ptr, 8)) off = *(volatile u64 *)offset_ptr;
    if (off >= g_sections[idx].size) return NT_STATUS_INVALID_PARAMETER;
    want = g_sections[idx].size - off;
    if (view_ptr && user_ptr_ok(view_ptr, 8)) {
        u64 rq = *(volatile u64 *)view_ptr;
        if (rq && rq < want) want = rq;
    }
    bytes = want;
    pages = (bytes + 0xFFFULL) >> 12;
    if (pages == 0) pages = 1;
    pflags = 0x7ULL | NX_BIT;
    va = vmm_user_alloc_pages((pages > 0x800) ? 0x80000000ULL : 0, pages, pflags);
    if (!va && pages > 0x800)
        va = vmm_user_alloc_pages(0, pages, pflags); /* fixed hint 0x80000000 already in use */
    if (!va) { kprintf("[section] MapView alloc FAIL pages=0x%llx\n", pages); return NT_STATUS_NO_MEMORY; }
    for (i = 0; i < bytes; i++) ((volatile u8 *)va)[i] = g_sections[idx].data ? g_sections[idx].data[off + i] : 0;
    {
        u64 fp = protect_to_pte(prot);
        if (fp) vmm_user_set_flags(va, fp);
    }
    *(volatile u64 *)base_ptr = va;
    if (view_ptr && user_ptr_ok(view_ptr, 8)) *(volatile u64 *)view_ptr = pages << 12;
    kprintf("[section] MapView sec=0x%llx off=0x%llx size=0x%llx -> base=0x%llx prot=0x%llx anon=%d\n",
            sec_handle, off, pages << 12, va, prot, g_sections[idx].data == 0);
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
    if (rsp) { kprintf("  raw rsp[0..31]:"); for (u64 o = 0; o < 0x100; o += 8) kprintf(" %llx", *(volatile u64 *)(rsp + o)); kprintf("\n"); }
    for (u64 off = 0; off < 0x8000 && printed < 70; off += 8) {
        u64 v;
        if (!user_ptr_ok(rsp + off, 8)) break;
        v = *(volatile u64 *)(rsp + off);
        if (v < 0x180000000ULL || v >= 0x240000000ULL) continue;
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
        kprintf("[python] original python.exe called NtTerminateProcess: handle=0x%llx exit_status=%llu, ticks_while_CPL3=%llu rip=0x%llx ret=0x%llx\n",
                handle, exit_status, ticks_during_ring3, g_syscall_user_rip,
                (g_syscall_user_rsp && user_ptr_ok(g_syscall_user_rsp, 8)) ? *(volatile u64 *)g_syscall_user_rsp : 0ULL);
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
static struct { u64 base; char path[160]; } g_dyn_mod_paths[24];
static int g_dyn_mod_path_count;
static void dyn_record_module_path(u64 base, const char *path) {
    int i;
    if (!base || !path || !path[0]) return;
    for (i = 0; i < g_dyn_mod_path_count; i++)
        if (g_dyn_mod_paths[i].base == base) {
            unsigned j = 0; while (path[j] && j + 1 < sizeof(g_dyn_mod_paths[i].path)) { g_dyn_mod_paths[i].path[j] = path[j]; j++; }
            g_dyn_mod_paths[i].path[j] = 0; return;
        }
    if (g_dyn_mod_path_count >= (int)(sizeof(g_dyn_mod_paths)/sizeof(g_dyn_mod_paths[0]))) return;
    g_dyn_mod_paths[g_dyn_mod_path_count].base = base;
    { unsigned j = 0; while (path[j] && j + 1 < sizeof(g_dyn_mod_paths[0].path)) { g_dyn_mod_paths[g_dyn_mod_path_count].path[j] = path[j]; j++; }
      g_dyn_mod_paths[g_dyn_mod_path_count].path[j] = 0; }
    g_dyn_mod_path_count++;
}
static const char *dyn_lookup_module_path(u64 base) {
    int i;
    for (i = 0; i < g_dyn_mod_path_count; i++) if (g_dyn_mod_paths[i].base == base) return g_dyn_mod_paths[i].path;
    return 0;
}
static int path_is_msedge_dll(const char *p) {
    const char *n = "msedge.dll";
    for (; *p; p++) {
        const char *q = n; const char *r = p;
        while (*q && *r == *q) { r++; q++; }
        if (!*q) return 1;
    }
    return 0;
}
static u64 sys_dyn_load_library_wide(u64 path_ptr) {
    char path[512];
    u64 base = 0;
    if (!sys_read_wide_ascii(path_ptr, path, sizeof(path))) {
        kprintf("[dynload] LoadLibraryW ptr=0x%llx UNREADABLE rip=0x%llx\n", path_ptr, g_syscall_user_rip);
        return 0;
    }
    {
        char shortp[81]; int si; u16 *wp = (u16 *)path_ptr;
        for (si = 0; si < 80 && path[si]; si++) shortp[si] = path[si];
        shortp[si] = 0;
        kprintf("[dynload] LoadLibraryW(\"%s\") ptr=0x%llx rip=0x%llx ret=0x%llx\n", shortp, path_ptr,
                g_syscall_user_rip,
                (g_syscall_user_rsp && user_ptr_ok(g_syscall_user_rsp, 8)) ? *(volatile u64 *)g_syscall_user_rsp : 0);
        if (path_ptr && user_ptr_ok(path_ptr, 16))
            kprintf("[dynload] wraw=%x,%x,%x,%x,%x,%x,%x,%x\n", wp[0], wp[1], wp[2], wp[3], wp[4], wp[5], wp[6], wp[7]);
    }
    if (pe_load_dynamic_module(path, &base) != 0) {
        kprintf("[dynload] LoadLibraryW(\"%s\") FAILED\n", path);
        return 0;
    }
    dyn_record_module_path(base, path);
    if (path_is_msedge_dll(path)) {
        /* Our RTL_USER_PROCESS_PARAMETERS / environment block lives in a static
         * mmap region, not in ntdll's ProcessHeap.  RtlSetEnvironmentVar calls
         * RtlSizeHeap(*Environment) and flags heap corruption on that pointer.
         * Stub it to STATUS_SUCCESS so SetEnvironmentVariable is a no-op until
         * ProcessParameters is backed by the real ProcessHeap. */
        u64 cr0_save = 0;
        static const u8 env_stub[6] = { 0xB8, 0x00, 0x00, 0x00, 0x00, 0xC3 };
        __asm__ __volatile__("mov %%cr0,%0" : "=r"(cr0_save));
        __asm__ __volatile__("mov %0,%%cr0" :: "r"(cr0_save & ~(1ULL << 16)) : "memory");
        for (int i = 0; i < 6; i++) ((volatile u8 *)0x20004e160ULL)[i] = env_stub[i];
        __asm__ __volatile__("mov %0,%%cr0" :: "r"(cr0_save) : "memory");
        kprintf("[heapdbg] stubbed ntdll!RtlSetEnvironmentVar (RVA 0x4e160)\n");
        /* Seed USER32.dll's gSharedHeap global (RVA 0xb1020).  User32's
         * UserClientDllInitialize (win32u/winsrv dependent) has not run, so
         * the global is still NULL; its class/ATOM helper calls
         * RtlAllocateHeap(gSharedHeap,...) and would fault on a NULL handle. */
        {
            u64 ub = pe_find_module("user32.dll");
            if (nt10_mod_has_rva(ub, 0xb1020)) {
                *(volatile u64 *)(ub + 0xb1020) = 0x501d0000ULL;
                kprintf("[heapdbg] seeded user32 gSharedHeap -> 0x501d0000 (slot=%llx)\n",
                        *(volatile u64 *)(ub + 0xb1020));
            } else if (ub) {
                kprintf("[heapdbg] skip gSharedHeap seed: user32 @0x%llx is compact (non-Win10 layout)\n", ub);
            }
        }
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
/* Round 25 r118: GetModuleHandleExW(PIN, L"C:\\Windows\\System32\\user32.dll", &h)
 * arrives with a full path; pe_find_module matches only module base names, so
 * strip any directory components and a leading \\??\\ device prefix first. */
static const char *sys_mod_basename(const char *name) {
    const char *p = name, *last = name;
    if (!name) return name;
    if (p[0] == '\\' && p[1] == '\\' && p[2] == '?' && p[3] == '\\') p += 4;
    for (const char *q = p; *q; q++) {
        if (*q == '\\' || *q == '/') last = q + 1;
    }
    return last;
}
static u64 sys_dyn_get_module_handle(u64 name_ptr) {
    char name[256];
    u64 base;
    if (!name_ptr) return pe_find_module("python.exe");
    if (!sys_read_wide_ascii(name_ptr, name, sizeof(name))) return 0;
    base = pe_find_module(name);
    if (!base) base = pe_find_module(sys_mod_basename(name));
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
            if (!base) base = pe_find_module(sys_mod_basename(name));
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
    /* GetModuleFileNameW(NULL, ...) means the main image; our module list has
     * no base==0 entry, so resolve NULL to the main executable explicitly. */
    if (hmod == 0) hmod = pe_find_module("python.exe");
    if (!hmod) return 0;
    for (i = 0; i < n; i++) {
        if (!pe_module_get(i, &mname, &base, &msize, &entry)) break;
        if (base == hmod) break;
        mname = 0;
    }
    if (!mname) return 0;
    {
        const char *dp = dyn_lookup_module_path(hmod);
        if (dp && dp[0] && hmod != pe_find_module("python.exe")) {
            for (j = 0; dp[j] && k + 1 < sizeof(full); j++) full[k++] = dp[j];
            full[k] = 0;
            total = k;
            goto gmf_have_full;
        }
        const char *ov = ps_get_image_path_override();
        if (hmod == pe_find_module("python.exe") && ov && ov[0]) {
            for (j = 0; ov[j] && k + 1 < sizeof(full); j++) full[k++] = ov[j];
            full[k] = 0;
            total = k;
            goto gmf_have_full;
        }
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
gmf_have_full:
    if (total + 1 > size_chars) total = (unsigned)size_chars - 1;
    if (!user_ptr_ok(buf_ptr, (u64)(total + 1) * 2)) return 0;
    for (j = 0; j < total; j++) *(volatile u16 *)(buf_ptr + (u64)j * 2) = (u16)(u8)full[j];
    *(volatile u16 *)(buf_ptr + (u64)total * 2) = 0;
    kprintf("[dynload] GetModuleFileNameW(0x%llx) -> \"%s\" (%u chars)\n", hmod, full, total);
    return total;
}

static u64 sys_open_directory_object(u64 out, u64 access, u64 oa) {
    char nm[160]; nm[0] = 0;
    sys_get_oa_name(oa, nm, sizeof(nm));
    u64 h = fake_handle_new();
    if (out && user_ptr_ok(out, 8)) *(volatile u64 *)out = h;
    kprintf("[obj] NtOpenDirectoryObject \"%s\" access=0x%llx -> handle=0x%llx\n", nm, access, h);
    return NT_STATUS_SUCCESS;
}

/* Round 25 r138: ApiSetQueryApiSetPresence(PCUNICODE_STRING, PBOOLEAN).
 * gdi32.dll's CreateFontIndirectW first asks whether the full GDI host
 * API set "ext-ms-win-gdi-internal-desktop-l1-1-0" is present (see
 * gdi32!0xaf8c -> 0xb5b0 -> IAT api-ms-win-core-apiquery-l1-1-0.dll).
 * That api-ms DLL resolves to KernelBase.dll which does not export the
 * symbol, so the previous generic zero stub made gdi32 latch state=2
 * ("GDI not available") and return NULL fonts forever.  Answer truthfully
 * for the API sets that NT10 actually hosts (gdi32full.dll / ucrtbase /
 * kernelbase) instead. */
static int nt10_prefix_ci(const char *s, const char *pfx) {
    while (*pfx) {
        char a = *s++, b = *pfx++;
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return 0;
    }
    return 1;
}

static u64 sys_apiset_query_presence(u64 name_ptr, u64 present_ptr) {
    u16 len = 0;
    u64 buf = 0;
    char nm[128];
    u32 i, n;
    int present = 0;
    if (!name_ptr || !user_ptr_ok(name_ptr, 16)) return 0xC000000DULL;
    len = *(volatile u16 *)name_ptr;
    buf = *(volatile u64 *)(name_ptr + 8);
    if (len > 126) len = 126;
    if (!buf || !user_ptr_ok(buf, len)) return 0xC000000DULL;
    n = (u32)(len / 2);
    for (i = 0; i < n; i++) {
        u16 ch = *(volatile u16 *)(buf + (u64)i * 2);
        nm[i] = (ch && ch < 128) ? (char)ch : '?';
    }
    nm[n] = 0;
    if (nt10_prefix_ci(nm, "ext-ms-win-gdi-") ||
        nt10_prefix_ci(nm, "ext-ms-win-rtcore-gdi-") ||
        nt10_prefix_ci(nm, "api-ms-win-core-") ||
        nt10_prefix_ci(nm, "api-ms-win-crt-"))
        present = 1;
    if (present_ptr && user_ptr_ok(present_ptr, 1))
        *(volatile u8 *)present_ptr = present ? 1 : 0;
    kprintf("[apiset] QueryPresence(\"%s\") -> present=%d\n", nm, present);
    return 0;
}

__declspec(dllexport) u64 KiSystemService(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) {
    if (g_python_mode) kprintf("[sys-trace] nr=0x%llx stage=%llu\n", nr, *(volatile u64 *)0x70030848ULL);
    /* Win32k USER/GDI service range: desktop adapter gate (not installed). */
    if (nr >= 0x1000 && nr < 0x2000)
        return reactos_desktop_syscall(nr, a1, a2, a3, a4, a5, a6);
    switch (nr) {
    case 0x05: return 0xC0000002ULL; /* NtCallbackReturn: win32k callback return not installed */
    case 0x33: return sys_open_file(a1, a2, a3, a4, a5, a6);
    case 0x1f0: return sys_dyn_load_library_wide(a1);
    case 0x1f1: return sys_dyn_get_proc_address(a1, a2);
    case 0x58: return sys_open_directory_object(a1, a2, a3);
    case 0x10b: { /* NtLockFile */
        if (a5 && user_ptr_ok(a5, 16)) { *(volatile u64 *)a5 = 0; *(volatile u64 *)(a5 + 8) = 0; }
        kprintf("[lock] NtLockFile handle=0x%llx -> SUCCESS\n", a1);
        return NT_STATUS_SUCCESS;
    }
    case 0xb5: { /* NtCreateNamedPipeFile: fake handle + IO_STATUS_BLOCK */
        char nm[160]; nm[0] = 0;
        sys_get_oa_name(a3, nm, sizeof(nm));
        u64 h = fake_handle_new();
        if (a1 && user_ptr_ok(a1, 8)) *(volatile u64 *)a1 = h;
        if (a4 && user_ptr_ok(a4, 16)) { *(volatile u64 *)a4 = 0; *(volatile u64 *)(a4 + 8) = 0; }
        kprintf("[pipe] NtCreateNamedPipeFile \"%s\" access=0x%llx -> handle=0x%llx\n", nm, a2, h);
        return NT_STATUS_SUCCESS;
    }
    case 0x164: /* NtQueryWnfStateData */ return 0xC0000225ULL; /* STATUS_NOT_FOUND */
    case 0x20: { /* NtReleaseMutant(Handle, PreviousCount*) */
        if (a2 && user_ptr_ok(a2, 4)) *(volatile u32 *)a2 = 0;
        return NT_STATUS_SUCCESS;
    }
    case 0x1f2: { kprintf("[dynload] FreeLibrary(0x%llx) -> 1 (modules retained)\n", a1); return 1; }
    case 0x1f5: return sys_dyn_get_module_handle(a1);
    case 0x1f6: return sys_dyn_get_module_filename(a1, a2, a3);
    case 0x1f7: return sys_dyn_load_library_ansi(a1);
    case 0x1f8: return sys_dyn_get_module_handle_ex(a1, a2, a3);
    case 0x1f9: return sys_dll_get_handle_a(a1);
    case 0x1fa: return sys_apiset_query_presence(a1, a2);
    case 0x1fb: /* debug utrace (retaddr, arg) */
        kprintf("[utrace] ret=0x%llx arg=0x%llx\n", a1, a2);
        return 0;
    case 0x5c: /* NtSetInformationObject: accept handle flag changes (inherit/protect) */
        return NT_STATUS_SUCCESS;
    case 0x121: /* NtOpenKeyEx */ return sys_open_key(a1, a2, a3, a4);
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
    case 0x3f: return sys_copy_virtual_memory(a1, a2, a3, a4, a5, 0); /* NtReadVirtualMemory */
    case 0x3a: return sys_copy_virtual_memory(a1, a2, a3, a4, a5, 1); /* NtWriteVirtualMemory */
    case 0x49: return sys_query_volume_information_file(a1, a2, a3, a4, a5);
    case 0x25: return sys_query_information_thread(a1, a2, a3, a4, a5);
    case 0x142: kprintf("[NtQueryDebugFilterState] comp=0x%llx level=%llu -> 0\n", a1, a2); return 0;
    case 0x0E: return NT_STATUS_SUCCESS; /* NtSetEvent */
    case 0x0F: return sys_close(a1);
    case 0x12: return sys_open_key(a1, a2, a3, 0);
    case 0x1d: return sys_create_key(a1, a2, a3, a4, a5, a6);
    case 0x17: return sys_query_value_key(a1, a2, a3, a4, a5, a6);
    case 0x167: {
        u32 code = 0; u64 addr = 0;
        if (a1 && user_ptr_ok(a1, 0x18)) {
            code = *(volatile u32 *)a1;
            addr = *(volatile u64 *)(a1 + 0x10);
        }
        kprintf("[raise] NtRaiseException code=0x%x addr=0x%llx first=%llu ctx=0x%llx\n",
                code, addr, a3, a2);
        if (a1 && user_ptr_ok(a1, 0x60)) {
            u64 np = *(volatile u64 *)(a1 + 0x18);
            kprintf("[raise] numparams=%llu args=%llx,%llx,%llx raw=%llx,%llx,%llx,%llx\n",
                    np, *(volatile u64 *)(a1 + 0x20), *(volatile u64 *)(a1 + 0x28), *(volatile u64 *)(a1 + 0x30),
                    *(volatile u64 *)(a1), *(volatile u64 *)(a1 + 8), *(volatile u64 *)(a1 + 0x10), *(volatile u64 *)(a1 + 0x18));
        }
        if (a2 && user_ptr_ok(a2, 0x100)) {
            u64 ursp = *(volatile u64 *)(a2 + 0x98);
            int ri;
            kprintf("[raise] ctx.rip=0x%llx ctx.rsp=0x%llx ctx.rbp=0x%llx\n",
                    *(volatile u64 *)(a2 + 0xf8), ursp, *(volatile u64 *)(a2 + 0xa0));
            if (ursp && user_ptr_ok(ursp, 0x100)) {
                kprintf("[raise] ctxraw:");
                for (ri = 0; ri < 40; ri++) kprintf(" %llx", *(volatile u64 *)(ursp + (u64)ri * 8));
                kprintf("\n");
                kprintf("[raise] msedge-ret:");
                for (ri = 0; ri < 500; ri++) {
                    u64 v = *(volatile u64 *)(ursp + (u64)ri * 8);
                    if (v >= 0x202701000ULL && v < 0x20440bf2eULL)
                        kprintf(" [%d]%llx", ri, v);
                }
                kprintf("\n");
            }
        }
        extern u64 g_syscall_user_rsp;
        if (g_syscall_user_rsp && user_ptr_ok(g_syscall_user_rsp, 0x400)) {
            int ri;
            kprintf("[raise] mstack:");
            for (ri = 0; ri < 160; ri++) {
                u64 v = *(volatile u64 *)(g_syscall_user_rsp + (u64)ri * 8);
                if ((v >= 0x202700000ULL && v < 0x220000000ULL) ||
                    (v >= 0x200300000ULL && v < 0x200600000ULL) ||
                    (v >= 0x180000000ULL && v < 0x181000000ULL))
                    kprintf(" %llx", v);
            }
            kprintf("\n");
        }
        return NT_STATUS_NOT_IMPLEMENTED;
    }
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
    case 0x129: { /* NtOpenProcessToken(ProcessHandle, DesiredAccess, TokenHandle*) */
        u64 h = fake_handle_new();
        if (a3 && user_ptr_ok(a3, 8)) *(volatile u64 *)a3 = h;
        kprintf("[token] NtOpenProcessToken proc=0x%llx access=0x%llx -> handle=0x%llx\n", a1, a2, h);
        return NT_STATUS_SUCCESS;
    }
    case 0x2f: { /* NtOpenThreadTokenEx(ThreadHandle, DesiredAccess, OpenAsSelf, TokenHandle*, ...) */
        u64 h = fake_handle_new();
        if (a4 && user_ptr_ok(a4, 8)) *(volatile u64 *)a4 = h;
        kprintf("[token] NtOpenThreadTokenEx thread=0x%llx access=0x%llx -> handle=0x%llx\n", a1, a2, h);
        return NT_STATUS_SUCCESS;
    }
    case 0xb4: { /* NtCreateMutant(MutantHandle*, DesiredAccess, ObjectAttributes*, InitialOwner) */
        u64 h = fake_handle_new();
        if (a1 && user_ptr_ok(a1, 8)) *(volatile u64 *)a1 = h;
        kprintf("[sync] NtCreateMutant access=0x%llx init=0x%llx -> handle=0x%llx\n", a2, a4, h);
        return NT_STATUS_SUCCESS;
    }
    case 0xf5: /* NtGetCurrentProcessorNumberEx(ProcNumber*) */
        if (a1 && user_ptr_ok(a1, 4)) *(volatile u32 *)a1 = 0;
        return NT_STATUS_SUCCESS;
    case 0xad: { /* NtCreateIoCompletion(IoCompletionHandle*, DesiredAccess, ObjectAttributes*, Count) */
        u64 h = fake_handle_new();
        if (a1 && user_ptr_ok(a1, 8)) *(volatile u64 *)a1 = h;
        kprintf("[iocp] NtCreateIoCompletion access=0x%llx count=0x%llx -> handle=0x%llx\n", a2, a4, h);
        return NT_STATUS_SUCCESS;
    }
    case 0xc2: { /* NtCreateThreadEx(ThreadHandle*, DesiredAccess, OA*, Process, Start, Arg, Flags,...) */
        u64 h = fake_handle_new();
        if (a1 && user_ptr_ok(a1, 8)) *(volatile u64 *)a1 = h;
        { u64 ursp = g_syscall_user_rsp;
          kprintf("[thread] NtCreateThreadEx start=0x%llx arg=0x%llx flags=0x%llx -> handle=0x%llx (stub, thread not scheduled) ret=0x%llx rsp28=%llx rsp30=%llx rsp38=%llx\n",
                a5, a6, (u64)(*(volatile u64 *)(ursp + 0x38)), h,
                (u64)(*(volatile u64 *)ursp), (u64)(*(volatile u64 *)(ursp + 0x28)),
                (u64)(*(volatile u64 *)(ursp + 0x30)), (u64)(*(volatile u64 *)(ursp + 0x38))); }
        return NT_STATUS_SUCCESS;
    }
    case 0x162: /* NtQuerySystemInformationEx(class, query, qlen, out, olen, retlen*) */
        if (a1 == 0 || a1 == 1 || a1 == 0x32)
            return sys_query_system_information(a1, a4, a5, a6);
        if (a1 == 0x6b)
            return sys_query_logical_processor_ex(a2, a3, a4, a5, a6);
        if (a4 && a5 && user_ptr_ok(a4, a5)) { for (u64 i = 0; i < a5; i++) ((volatile u8 *)a4)[i] = 0; }
        if (a6 && user_ptr_ok(a6, 4)) *(volatile u32 *)a6 = (u32)a5;
        kprintf("[sysinfo] NtQuerySystemInformationEx class=0x%llx qlen=0x%llx olen=0x%llx -> zeroed SUCCESS\n", a1, a3, a5);
        return NT_STATUS_SUCCESS;
    case 0x28: return sys_map_view_of_section(a1, a2, a3, a4, a5, a6);
    case 0x2A: return NT_STATUS_SUCCESS; /* NtUnmapViewOfSection */
    case 0xC0: return sys_create_semaphore(a1, a2, a3, a4, a5);
    case 0x0D:
        if (a2 == 0x0A) { kprintf("[syscall] NtSetInformationThread(ThreadHideFromDebugger) -> ok\n"); return NT_STATUS_SUCCESS; }
        kprintf("[syscall] NtSetInformationThread class=0x%llx -> STATUS_SUCCESS\n", a2);
        return NT_STATUS_SUCCESS;
    case 0x18: {
        u64 r = sys_allocate_virtual_memory(a1, a2, a3, a4, a5, a6);
        if (g_python_mode) kprintf("[a18] args=%llx,%llx,%llx,%llx,%llx,%llx -> 0x%llx rip=0x%llx\n",
                                   a1, a2, a3, a4, a5, a6, r, g_syscall_user_rip);
        return r;
    }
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
        u64 length = *(volatile u64 *)(ursp + 0x38);
        u64 cls = *(volatile u64 *)(ursp + 0x40);
        u64 single = *(volatile u64 *)(ursp + 0x48);
        u64 fname = *(volatile u64 *)(ursp + 0x50);
        u64 restart = *(volatile u64 *)(ursp + 0x58);
        return sys_query_directory_file(a1, a5, a6, length, cls, single, fname, restart);
    }
    case 0x143: { /* NtQueryDirectoryFileEx(handle,event,apc,ctx,iosb,info,len,class,flags,fname) */
        u64 ursp = g_syscall_user_rsp;
        u64 length = *(volatile u64 *)(ursp + 0x38);
        u64 cls = *(volatile u64 *)(ursp + 0x40);
        u64 flags = *(volatile u64 *)(ursp + 0x48);
        u64 fname = *(volatile u64 *)(ursp + 0x50);
        return sys_query_directory_file(a1, a5, a6, length, cls, (flags & 2) ? 1 : 0, fname, (flags & 1) ? 1 : 0);
    }
    case 0x100: return sys_initialize_nls_files(a1, a2, a3, a4);
    case 0x34: return sys_delay_execution(a1, a2);
    case 0xDC: return sys_display_string(a1);
    case 0x2C: sys_terminate_process(a1, a2); return NT_STATUS_SUCCESS;
    case 0x3c: return sys_duplicate_object(a1, a2, a3, a4, a5, a6);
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
    if (nr == 0x40 && a3 && user_ptr_ok(a3, 0x30)) {
        u64 us = *(volatile u64 *)(a3 + 0x10);
        if (us && user_ptr_ok(us, 16)) {
            u16 ln = *(volatile u16 *)(us + 0);
            u64 bp = *(volatile u64 *)(us + 8);
            char nb[128]; u32 i = 0, n = ln / 2;
            if (n > 100) n = 100;
            if (bp && user_ptr_ok(bp, (u64)n * 2)) {
                for (i = 0; i < n; i++) { u16 c = *(volatile u16 *)(bp + (u64)i * 2); nb[i] = (c < 128) ? (char)c : '?'; }
            }
            nb[i] = 0;
            kprintf("[open-event-dbg] OA len=0x%x root=0x%llx name_len=%u \"%s\"\n",
                    (u32)*(volatile u32 *)(a3 + 0), *(volatile u64 *)(a3 + 8), (u32)ln, nb);
        }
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
    /* Probe: trap ntdll RtlpHeapReportCorruptionOnce so the exception dump
     * shows which heap operation detected corruption. */
    {
        u64 nd = pe_find_module("ntdll.dll");
        if (nd) {
            u64 cr0;
            __asm__ __volatile__("mov %%cr0,%0" : "=r"(cr0));
            __asm__ __volatile__("mov %0,%%cr0" :: "r"(cr0 & ~(1ULL << 16)) : "memory");
            *(volatile u8 *)(nd + 0x108180ULL) = 0xCC;
            __asm__ __volatile__("mov %0,%%cr0" :: "r"(cr0) : "memory");
        }
    }
    /* Seed USER32's gSharedHeap global before its UserClientDllInitialize runs. */
    {
        u64 ub = pe_find_module("user32.dll");
        if (nt10_mod_has_rva(ub, 0xb1020)) {
            u64 cr0;
            __asm__ __volatile__("mov %%cr0,%0" : "=r"(cr0));
            __asm__ __volatile__("mov %0,%%cr0" :: "r"(cr0 & ~(1ULL << 16)) : "memory");
            *(volatile u64 *)(ub + 0xb1020) = 0x501d0000ULL;

            __asm__ __volatile__("mov %0,%%cr0" :: "r"(cr0) : "memory");
        } else if (ub) {
            kprintf("[heapdbg] skip gSharedHeap seed (compact user32 @0x%llx)\n", ub);
        }
    }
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
            "libffi-8.dll", "_ctypes.pyd", "rpcrt4.dll", "sechost.dll", "ADVAPI32.dll", "gdi32full.dll", "gdi32.dll", "USER32.dll",
            "msedge_elf.dll", "msedge.dll"
        };
        for (i = 0; i < sizeof(post_init_mods) / sizeof(post_init_mods[0]); i++) {
            u64 mbase = pe_find_module(post_init_mods[i]);
            u64 m_entry = mbase ? pe_entry_point(mbase) : 0;
            /* Only invoke msedge_elf's DllMain in the Edge probe (where the
             * Python runtime module is absent).  In Python mode the Edge DLL is
             * merely mapped by the loader selftest and its DllMain crashes on
             * missing Win32k/COM/WinRT; Python must keep running cleanly. */
            if ((strcmp(post_init_mods[i], "msedge_elf.dll") == 0 ||
                 strcmp(post_init_mods[i], "msedge.dll") == 0) &&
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
    /* Edge probe: msedge.exe is mapped at the loader's fixed \compat\python.exe
     * slot, but Edge verifies its module base name is msedge.exe (exit 13 at
     * msedge.exe!0x1400617a0 otherwise). Present the true launch image name. */
    if (!pe_find_module("python312.dll")) {
        if (pe_find_module("msedge.dll"))
            ps_set_image_path_override("C:\\compat\\msedge.exe");
        else
            ps_set_image_path_override("C:\\compat\\python.exe"); /* Round 26: PowerShell apphost 按自身路径找 hostfxr，必须指向 rootfs 里真实存在的文件 */
    }
    ps_init_user_environment(base, stack_hi, stack_lo);
    if (!ps_get_teb()) { kprintf("[python] ps env failed\n"); qemu_exit(0x75); }
    /* Populate USER32 handle table after ps_init_user_environment maps 0x7ff70000. */
    {
        u64 ub = pe_find_module("user32.dll");
        if (nt10_mod_has_rva(ub, 0xb1268)) {
        /* USER32 aliases gSharedInfo (pointer at +0xb1268) and the handle
         * table base/stride globals (+0xb1038/+0xb1040).  Build a minimal
         * SHAREDINFO + one handle-table entry for w32k_create_window's fake
         * HWND 0x30100 so USER32's IsWindow/GetWindowThreadProcessId accept it. */
        u64 sh = 0x7ff70000ULL;
        *(volatile u64 *)(ub + 0xb1268) = sh;          /* SHAREDINFO */
        *(volatile u64 *)(ub + 0xb1038) = sh + 0x400;  /* handle table base */
        *(volatile u32 *)(ub + 0xb1040) = 8;           /* handle entry stride */
        *(volatile u64 *)(sh + 0x8ULL) = 0x4000ULL;    /* HandleCount */
        *(volatile u64 *)(sh + 0xc08ULL) = 0x104ULL;   /* entry+0x08: owner thread id */
        *(volatile u64 *)(sh + 0xc10ULL) = 0x100ULL;   /* entry+0x10: owner process id */
        *(volatile u8 *)(sh + 0xc18ULL) = 1;           /* entry+0x18: TYPE_WINDOW */
        *(volatile u8 *)(sh + 0xc19ULL) = 0;           /* entry+0x19: not free */
        *(volatile u16 *)(sh + 0xc1aULL) = 3;          /* entry+0x1a: hwnd high word */
        kprintf("[heapdbg] fake gSharedInfo @0x%llx table @0x%llx\n", sh, sh + 0x400);
        }
    }
    g_python_mode = 1;
    g_r3_entry_ticks = g_ticks;
    kprintf("[python] entering ORIGINAL bootstrap stub at 0x%llx (stack rsp=0x%llx), then python.exe entry=0x%llx\n",
            code_va, user_rsp, entry);
    nt10_enter_ring3(code_va, user_rsp, ps_get_teb());
    for (;;) __asm__ __volatile__("cli; hlt");
}
