/*
 * uefi_loader.c — 最小 UEFI 加载器（PE10 内核验证轮）
 *
 * 编译为 EFI Application (Subsystem 10)：
 *   x86_64-w64-mingw32-gcc -ffreestanding -nostdlib -Wl,--subsystem,10 \
 *       -Wl,--entry,efi_main -o BOOTX64.EFI src/uefi_loader.c
 *
 * 职责：从 ESP 根目录读取 nt10krnl.exe (PE32+/Native/10.0)，校验头部，
 * 按节表映射到 AllocatePages 内存，应用 .reloc，调用 AddressOfEntryPoint，
 * 打印返回值后关机。它不依赖任何固件 PE 加载器对 Native 子系统的支持。
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef short i16;
typedef int i32;
typedef long long i64;

typedef void *EFI_HANDLE;
typedef u64 EFI_STATUS;
typedef u16 CHAR16;
typedef u64 EFI_PHYSICAL_ADDRESS;

#define EFIAPI __attribute__((ms_abi))
#define EFI_SUCCESS 0ULL
#define EFI_ERROR_BIT (1ULL << 63)
#define COM1 0x3F8

typedef struct {
    u32 Data1;
    u16 Data2;
    u16 Data3;
    u8 Data4[8];
} EFI_GUID;

typedef struct {
    u64 Signature;
    u32 Revision;
    u32 HeaderSize;
    u32 CRC32;
    u32 Reserved;
} EFI_TABLE_HEADER;

typedef struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;
struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
    EFI_STATUS (EFIAPI *Reset)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, u8 ExtendedVerification);
    EFI_STATUS (EFIAPI *OutputString)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, CHAR16 *String);
};

typedef struct {
    EFI_TABLE_HEADER Hdr;
    CHAR16 *FirmwareVendor;
    u32 FirmwareRevision;
    u32 _pad_rev;
    EFI_HANDLE ConsoleInHandle;
    void *ConIn;
    EFI_HANDLE ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut;
    EFI_HANDLE StandardErrorHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *StdErr;
    void *RuntimeServices;
    void *BootServices;
    u64 NumberOfTableEntries;
    void *ConfigurationTable;
} EFI_SYSTEM_TABLE;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    void *RaiseTPL;
    void *RestoreTPL;
    EFI_STATUS (EFIAPI *AllocatePages)(u32 Type, u32 MemoryType, u64 Pages, u64 *Memory);
    EFI_STATUS (EFIAPI *FreePages)(u64 Memory, u64 Pages);
    EFI_STATUS (EFIAPI *GetMemoryMap)(u64 *MemoryMapSize, void *MemoryMap,
                                     u64 *MapKey, u64 *DescriptorSize, u32 *DescriptorVersion);
    EFI_STATUS (EFIAPI *AllocatePool)(u32 PoolType, u64 Size, void **Buffer);
    EFI_STATUS (EFIAPI *FreePool)(void *Buffer);
    void *CreateEvent;
    void *SetTimer;
    void *WaitForEvent;
    void *SignalEvent;
    void *CloseEvent;
    void *CheckEvent;
    void *InstallProtocolInterface;
    void *ReinstallProtocolInterface;
    void *UninstallProtocolInterface;
    EFI_STATUS (EFIAPI *HandleProtocol)(EFI_HANDLE Handle, EFI_GUID *Protocol, void **Interface);
    void *Reserved;
    void *RegisterProtocolNotify;
    void *LocateHandle;
    void *LocateDevicePath;
    void *InstallConfigurationTable;
    void *LoadImage;
    void *StartImage;
    void *Exit;
    void *UnloadImage;
    EFI_STATUS (EFIAPI *ExitBootServices)(EFI_HANDLE ImageHandle, u64 MapKey);
    void *GetNextMonotonicCount;
    EFI_STATUS (EFIAPI *Stall)(u64 Microseconds);
    EFI_STATUS (EFIAPI *SetWatchdogTimer)(u64 Timeout, u64 WatchdogCode, u64 DataSize, CHAR16 *WatchdogData);
} EFI_BOOT_SERVICES;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    void *GetTime;
    void *SetTime;
    void *GetWakeupTime;
    void *SetWakeupTime;
    void *SetVirtualAddressMap;
    void *ConvertPointer;
    void *GetVariable;
    void *GetNextVariableName;
    void *SetVariable;
    void *GetNextHighMonotonicCount;
    EFI_STATUS (EFIAPI *ResetSystem)(u32 ResetType, EFI_STATUS ResetStatus, u64 DataSize, void *ResetData);
} EFI_RUNTIME_SERVICES;

typedef struct {
    u32 Revision;
    u32 _pad;
    EFI_HANDLE ParentHandle;
    EFI_SYSTEM_TABLE *SystemTable;
    EFI_HANDLE DeviceHandle;
    void *FilePath;
    void *Reserved;
    u32 LoadOptionsSize;
    u32 _pad2;
    void *LoadOptions;
    void *ImageBase;
    u64 ImageSize;
    u32 ImageCodeType;
    u32 ImageDataType;
    void *Unload;
} EFI_LOADED_IMAGE_PROTOCOL;

typedef struct _EFI_FILE_PROTOCOL EFI_FILE_PROTOCOL;
struct _EFI_FILE_PROTOCOL {
    u64 Revision;
    EFI_STATUS (EFIAPI *Open)(EFI_FILE_PROTOCOL *This, EFI_FILE_PROTOCOL **NewHandle,
                              CHAR16 *FileName, u64 OpenMode, u64 Attributes);
    EFI_STATUS (EFIAPI *Close)(EFI_FILE_PROTOCOL *This);
    EFI_STATUS (EFIAPI *Delete)(EFI_FILE_PROTOCOL *This);
    EFI_STATUS (EFIAPI *Read)(EFI_FILE_PROTOCOL *This, u64 *BufferSize, void *Buffer);
    EFI_STATUS (EFIAPI *Write)(EFI_FILE_PROTOCOL *This, u64 *BufferSize, void *Buffer);
    EFI_STATUS (EFIAPI *GetPosition)(EFI_FILE_PROTOCOL *This, u64 *Position);
    EFI_STATUS (EFIAPI *SetPosition)(EFI_FILE_PROTOCOL *This, u64 Position);
    EFI_STATUS (EFIAPI *GetInfo)(EFI_FILE_PROTOCOL *This, EFI_GUID *InformationType,
                                 u64 *BufferSize, void *Buffer);
    EFI_STATUS (EFIAPI *SetInfo)(EFI_FILE_PROTOCOL *This, EFI_GUID *InformationType,
                                 u64 BufferSize, void *Buffer);
    EFI_STATUS (EFIAPI *Flush)(EFI_FILE_PROTOCOL *This);
};

typedef struct {
    u64 Revision;
    EFI_STATUS (EFIAPI *OpenVolume)(void *This, EFI_FILE_PROTOCOL **Root);
} EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;

/* ABI 偏移静态断言，防止结构体布局漂移 */
_Static_assert(__builtin_offsetof(EFI_SYSTEM_TABLE, ConOut) == 0x40, "ConOut offset");
_Static_assert(__builtin_offsetof(EFI_SYSTEM_TABLE, RuntimeServices) == 0x58, "RuntimeServices offset");
_Static_assert(__builtin_offsetof(EFI_SYSTEM_TABLE, BootServices) == 0x60, "BootServices offset");
_Static_assert(__builtin_offsetof(EFI_BOOT_SERVICES, AllocatePages) == 0x28, "AllocatePages offset");
_Static_assert(__builtin_offsetof(EFI_BOOT_SERVICES, GetMemoryMap) == 0x38, "GetMemoryMap offset");
_Static_assert(__builtin_offsetof(EFI_BOOT_SERVICES, ExitBootServices) == 0xE8, "ExitBootServices offset");
_Static_assert(__builtin_offsetof(EFI_BOOT_SERVICES, HandleProtocol) == 0x98, "HandleProtocol offset");
_Static_assert(__builtin_offsetof(EFI_BOOT_SERVICES, SetWatchdogTimer) == 0x100, "SetWatchdogTimer offset");
_Static_assert(__builtin_offsetof(EFI_RUNTIME_SERVICES, ResetSystem) == 0x68, "ResetSystem offset");
_Static_assert(__builtin_offsetof(EFI_LOADED_IMAGE_PROTOCOL, DeviceHandle) == 0x18, "DeviceHandle offset");
_Static_assert(__builtin_offsetof(EFI_FILE_PROTOCOL, Open) == 0x8, "File.Open offset");
_Static_assert(__builtin_offsetof(EFI_FILE_PROTOCOL, Read) == 0x20, "File.Read offset");
_Static_assert(sizeof(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL) == 0x10, "ConOut vtable prefix");

static EFI_GUID gLoadedImageGuid = {0x5B1B31A1, 0x9562, 0x11d2,
                                     {0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static EFI_GUID gSimpleFsGuid = {0x964e5b22, 0x6459, 0x11d2,
                                 {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};
static EFI_GUID gFileInfoGuid = {0x09576e92, 0x6d3f, 0x11d2,
                                 {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}};

static EFI_BOOT_SERVICES *gBS;
static EFI_RUNTIME_SERVICES *gRT;
static EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *gConOut;

void *memset(void *dst, int c, u64 n) {
    u8 *p = (u8 *)dst;
    while (n--) *p++ = (u8)c;
    return dst;
}
void *memcpy(void *dst, const void *src, u64 n) {
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    while (n--) *d++ = *s++;
    return dst;
}

static inline void outb(u16 port, u8 v) {
    __asm__ __volatile__("outb %0, %1" : : "a"(v), "Nd"(port));
}
static inline u8 inb(u16 port) {
    u8 v;
    __asm__ __volatile__("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
static void serial_init(void) {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x01);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x0B);
}
static void ser_putc(char c) {
    if (c == '\n') {
        while (!(inb(COM1 + 5) & 0x20)) {}
        outb(COM1, '\r');
    }
    while (!(inb(COM1 + 5) & 0x20)) {}
    outb(COM1, (u8)c);
}
static void ser_puts(const char *s) {
    while (*s) ser_putc(*s++);
}
static void ser_hex(u64 v) {
    int i;
    ser_puts("0x");
    for (i = 60; i >= 0; i -= 4) {
        u8 n = (u8)((v >> i) & 0xF);
        ser_putc(n < 10 ? (char)('0' + n) : (char)('a' + n - 10));
    }
}
static void ser_dec(u64 v) {
    char b[24];
    int i = 0;
    if (v == 0) { ser_putc('0'); return; }
    while (v) { b[i++] = (char)('0' + (v % 10)); v /= 10; }
    while (i) ser_putc(b[--i]);
}

/* loader 日志只走串口；内核用 ConOut + 串口 */
static void log_line(const char *s) {
    ser_puts(s);
    ser_puts("\n");
}
static void log_kv_hex(const char *k, u64 v) {
    ser_puts(k);
    ser_hex(v);
    ser_puts("\n");
}
static void log_kv_dec(const char *k, u64 v) {
    ser_puts(k);
    ser_dec(v);
    ser_puts("\n");
}

static u16 rd16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static u32 rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static u64 rd64(const u8 *p) {
    return (u64)rd32(p) | ((u64)rd32(p + 4) << 32);
}
static void wr64(u8 *p, u64 v) {
    *p++ = (u8)v; *p++ = (u8)(v >> 8); *p++ = (u8)(v >> 16); *p++ = (u8)(v >> 24);
    *p++ = (u8)(v >> 32); *p++ = (u8)(v >> 40); *p++ = (u8)(v >> 48); *p++ = (u8)(v >> 56);
}

typedef struct {
    u64 magic;
    u64 load_base;
    u64 image_base_pe;
    u64 reloc_delta;
    u64 image_size;
    u64 memmap;
    u64 memmap_size;
    u64 memmap_desc_size;
    u64 memmap_version;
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

static u64 apply_relocations(u8 *img, u32 reloc_rva, u32 reloc_size, u64 delta, int *ok) {
    u32 off = 0;
    u64 count = 0;
    *ok = 1;
    if (reloc_rva == 0 || reloc_size == 0) return 0;
    while (off + 8 <= reloc_size) {
        u32 page = rd32(img + reloc_rva + off);
        u32 bsz = rd32(img + reloc_rva + off + 4);
        u32 i;
        if (bsz < 8 || (off + bsz) > reloc_size) { *ok = 0; break; }
        for (i = 8; i + 2 <= bsz; i += 2) {
            u16 e = rd16(img + reloc_rva + off + i);
            u32 type = e >> 12;
            u32 rva = page + (e & 0xFFF);
            if (type == 0) continue;
            if (type == 10) { /* IMAGE_REL_BASED_DIR64 */
                u64 v = rd64(img + rva);
                wr64(img + rva, v + delta);
                count++;
            } else if (type == 3) { /* IMAGE_REL_BASED_HIGHLOW */
                u32 v = rd32(img + rva);
                *(u32 *)(img + rva) = v + (u32)delta;
                count++;
            } else {
                ser_puts("loader: unsupported reloc type ");
                ser_hex(type);
                ser_puts("\n");
                *ok = 0;
                return count;
            }
        }
        off += bsz;
    }
    return count;
}


/* Read an optional compatibility-test file into EfiLoaderData pages.
 * Returns EFI_SUCCESS with *out_addr/*out_size (zero if missing or failed). */
static EFI_STATUS load_optional_file(EFI_BOOT_SERVICES *bs, EFI_FILE_PROTOCOL *root,
                                     CHAR16 *path, u64 max_bytes,
                                     u64 *out_addr, u64 *out_size) {
    EFI_FILE_PROTOCOL *file = 0;
    u8 *buf = 0;
    u8 info[1024];
    u64 pages, total = 0, fsize = 0, remaining;
    EFI_STATUS st;
    *out_addr = 0; *out_size = 0;
    st = root->Open(root, &file, path, 1, 0);
    if (st != EFI_SUCCESS || !file) return EFI_ERROR_BIT | 20;
    if (max_bytes == 0 || max_bytes > (768ULL << 20)) { file->Close(file); return EFI_ERROR_BIT | 21; }
    /* Round 25: allocate only the real file size (EFI_FILE_INFO.FileSize at
     * offset 8) instead of zeroing the whole max_bytes budget.  This lets the
     * Edge probe pack carry the 365 MiB msedge.dll without wasting RAM. */
    memset(info, 0, sizeof(info));
    {
        u64 isz = sizeof(info);
        st = file->GetInfo(file, &gFileInfoGuid, &isz, info);
        if (st != EFI_SUCCESS) { file->Close(file); return EFI_ERROR_BIT | 24; }
    }
    fsize = *(volatile u64 *)(info + 8);
    if (fsize > max_bytes) { file->Close(file); return EFI_ERROR_BIT | 21; }
    pages = (fsize + 4095) >> 12;
    if (pages == 0) pages = 1;
    {
        /* Keep every preloaded pack below 1 GiB so the kernel's low identity
         * map (0..1 GiB) can read it while the high direct map only covers
         * extra RAM; 2 GiB guests otherwise place the 399 MiB pack near the
         * top of RAM where the kernel has no identity mapping. */
        u64 max_addr = 0x3C000000ULL; /* 960 MiB - 1 */
        st = bs->AllocatePages(1, 2, pages, &max_addr); /* AllocateMaxAddress */
        buf = (u8 *)max_addr;
    }
    if (st != EFI_SUCCESS || !buf) { file->Close(file); return EFI_ERROR_BIT | 22; }
    memset(buf, 0, pages * 4096);
    remaining = fsize;
    while (remaining) {
        u64 chunk = 0x100000;
        if (chunk > remaining) chunk = remaining;
        st = file->Read(file, &chunk, buf + total);
        if (st != EFI_SUCCESS) break;
        if (chunk == 0) { st = EFI_ERROR_BIT | 23; break; }
        total += chunk;
        remaining -= chunk;
    }
    file->Close(file);
    if (st != EFI_SUCCESS) return st;
    *out_addr = (u64)buf;
    *out_size = total;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *ST) {
    EFI_STATUS st;
    EFI_BOOT_SERVICES *bs;
    EFI_LOADED_IMAGE_PROTOCOL *li = 0;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = 0;
    EFI_FILE_PROTOCOL *root = 0, *file = 0;
    u8 *fbuf = 0;
    u64 fbuf_pages = 4096; /* 16 MiB 上限 (round25: 内核合并后超 4 MiB) */
    u64 total = 0;
    u8 *pe;
    u32 lfanew, machine, nsec, size_opt;
    u32 opt, sec_off, i;
    u32 size_image, size_headers, entry_rva;
    u64 image_base;
    u32 subsys, major_os, major_img, major_sub, minor_os, minor_img, minor_sub;
    u32 dllchars, chars;
    u32 reloc_rva = 0, reloc_size = 0;
    u64 new_base = 0, delta, reloc_count;
    int reloc_ok = 1;
    NT10_BOOT_INFO bi;
    u64 ret;
    u64 (*entry)(NT10_BOOT_INFO *);
    u8 *memmap_buf = 0;
    u64 memmap_pages = 32; /* 128 KiB */
    u64 map_size = 0, map_key = 0, desc_size = 0;
    u32 desc_ver = 0;
    int exit_ok = 0, attempt;
    u64 py_exe_addr = 0, py_exe_size = 0, py_dll_addr = 0, py_dll_size = 0;
    u64 java_exe_addr = 0, java_exe_size = 0, jvm_dll_addr = 0, jvm_dll_size = 0;
    u64 compat_pack_addr = 0, compat_pack_size = 0;
    u64 pyzip_addr = 0, pyzip_size = 0, pypth_addr = 0, pypth_size = 0;
    u64 nls_locale_addr = 0, nls_locale_size = 0;
    u64 compat_flags = 0, flag_addr = 0, flag_size = 0;
    u64 tool_addr = 0, tool_size = 0, cmdline_addr = 0, cmdline_size = 0, rootfs_addr = 0, rootfs_size = 0;
    u64 tree_addr = 0, tree_size = 0;

    gConOut = ST ? ST->ConOut : 0;
    bs = ST ? (EFI_BOOT_SERVICES *)ST->BootServices : 0;
    gBS = bs;
    gRT = ST ? (EFI_RUNTIME_SERVICES *)ST->RuntimeServices : 0;
    serial_init();

    ser_puts("\n=== NT10 UEFI loader : PE10 kernel image test ===\n");
    if (!ST || !bs) {
        log_line("loader: missing system table/boot services");
        return EFI_ERROR_BIT | 1;
    }
    if (bs->SetWatchdogTimer) bs->SetWatchdogTimer(0, 0, 0, 0);

    st = bs->HandleProtocol(ImageHandle, &gLoadedImageGuid, (void **)&li);
    if (st != EFI_SUCCESS || !li) { log_kv_hex("loader: LoadedImage fail st=", st); return st; }
    st = bs->HandleProtocol(li->DeviceHandle, &gSimpleFsGuid, (void **)&fs);
    if (st != EFI_SUCCESS || !fs) { log_kv_hex("loader: SimpleFs fail st=", st); return st; }
    st = fs->OpenVolume(fs, &root);
    if (st != EFI_SUCCESS || !root) { log_kv_hex("loader: OpenVolume fail st=", st); return st; }
    st = root->Open(root, &file, L"\\nt10krnl.exe", 1, 0);
    if (st != EFI_SUCCESS || !file) { log_kv_hex("loader: open \\nt10krnl.exe fail st=", st); return st; }

    st = bs->AllocatePages(0, 2, fbuf_pages, (u64 *)&fbuf); /* AllocateAnyPages, EfiLoaderData */
    if (st != EFI_SUCCESS || !fbuf) { log_kv_hex("loader: alloc file buf fail st=", st); return st; }
    while (1) {
        u64 chunk = 0x10000;
        if (total + chunk > fbuf_pages * 4096) { log_line("loader: kernel file > 16 MiB"); return EFI_ERROR_BIT | 2; }
        st = file->Read(file, &chunk, fbuf + total);
        if (st != EFI_SUCCESS) { log_kv_hex("loader: file read fail st=", st); return st; }
        if (chunk == 0) break;
        total += chunk;
    }
    file->Close(file);
    log_kv_dec("loader: nt10krnl.exe bytes = ", total);
    if (total < 0x200) { log_line("loader: file too small"); return EFI_ERROR_BIT | 3; }

    pe = fbuf;
    if (pe[0] != 'M' || pe[1] != 'Z') { log_line("loader: not MZ"); return EFI_ERROR_BIT | 4; }
    lfanew = rd32(pe + 0x3C);
    if (lfanew + 0x100 >= total || rd32(pe + lfanew) != 0x00004550) { log_line("loader: no PE signature"); return EFI_ERROR_BIT | 5; }
    {
        u8 *fh = pe + lfanew + 4;
        machine = rd16(fh + 0);
        nsec = rd16(fh + 2);
        chars = rd16(fh + 18);
        size_opt = rd16(fh + 16);
        opt = lfanew + 24;
        if (size_opt < 0xF0) { log_line("loader: SizeOfOptionalHeader < 0xF0"); return EFI_ERROR_BIT | 6; }
        if (rd16(pe + opt) != 0x20B) { log_line("loader: not PE32+"); return EFI_ERROR_BIT | 7; }
        image_base = rd64(pe + opt + 24);
        entry_rva = rd32(pe + opt + 16);
        major_os = rd16(pe + opt + 40); minor_os = rd16(pe + opt + 42);
        major_img = rd16(pe + opt + 44); minor_img = rd16(pe + opt + 46);
        major_sub = rd16(pe + opt + 48); minor_sub = rd16(pe + opt + 50);
        size_image = rd32(pe + opt + 56);
        size_headers = rd32(pe + opt + 60);
        subsys = rd16(pe + opt + 68);
        dllchars = rd16(pe + opt + 70);
        {
            u32 secalign = rd32(pe + opt + 32), filealign = rd32(pe + opt + 36);
            log_kv_hex("loader: PE Machine          = ", machine);
            log_kv_dec("loader: NumberOfSections   = ", nsec);
            log_kv_hex("loader: Characteristics    = ", chars);
            log_kv_hex("loader: Magic              = ", rd16(pe + opt));
            log_kv_hex("loader: AddressOfEntryPoint= ", entry_rva);
            log_kv_hex("loader: ImageBase          = ", image_base);
            log_kv_hex("loader: SectionAlignment   = ", secalign);
            log_kv_hex("loader: FileAlignment      = ", filealign);
            log_kv_hex("loader: SizeOfImage        = ", size_image);
            log_kv_hex("loader: SizeOfHeaders      = ", size_headers);
            log_kv_hex("loader: Subsystem          = ", subsys);
            log_kv_hex("loader: DllCharacteristics = ", dllchars);
            log_kv_dec("loader: OS version         = ", major_os);
            log_kv_dec("loader: Image version      = ", major_img);
            log_kv_dec("loader: Subsystem version  = ", major_sub);
            if (machine != 0x8664 || subsys != 1 || major_os != 10 || major_img != 10 || major_sub != 10 ||
                minor_os != 0 || minor_img != 0 || minor_sub != 0 || secalign != 0x1000 || filealign != 0x200 ||
                size_headers != 0x800 || chars != 0x22) {
                log_line("loader: PE10 header check FAILED");
                return EFI_ERROR_BIT | 8;
            }
            log_line("loader: PE10 header check PASSED (x64/NATIVE/10.0/0x140000000)");
        }
        sec_off = opt + size_opt;
        if (sec_off + nsec * 40 > size_headers) { log_line("loader: section table overflow"); return EFI_ERROR_BIT | 9; }
        {
            u32 dd = opt + 112;
            reloc_rva = rd32(pe + dd + 5 * 8);
            reloc_size = rd32(pe + dd + 5 * 8 + 4);
            log_kv_hex("loader: .reloc RVA/size    = ", ((u64)reloc_size << 32) | reloc_rva);
        }
    }

    {
        u64 img_pages = (size_image + 0xFFF) >> 12;
        new_base = 0x3C000000ULL;
        st = bs->AllocatePages(1, 1, img_pages, &new_base); /* AllocateMaxAddress, EfiLoaderCode */
        if (st != EFI_SUCCESS || !new_base) { log_kv_hex("loader: alloc image pages fail st=", st); return st; }
        memset((void *)new_base, 0, img_pages * 4096);
        memcpy((void *)new_base, pe, size_headers);
        for (i = 0; i < nsec; i++) {
            u8 *sh = pe + sec_off + i * 40;
            u32 vs = rd32(sh + 8), va = rd32(sh + 12), rs = rd32(sh + 16), rp = rd32(sh + 20);
            u32 n = rs;
            if (n > vs && vs != 0) n = vs;
            if (n && rp + n <= total) memcpy((void *)(new_base + va), pe + rp, n);
        }
        delta = new_base - image_base;
        reloc_count = apply_relocations((u8 *)new_base, reloc_rva, reloc_size, delta, &reloc_ok);
        log_kv_hex("loader: allocated image    = ", new_base);
        log_kv_hex("loader: reloc delta        = ", delta);
        log_kv_dec("loader: relocations applied= ", reloc_count);
        if (!reloc_ok) { log_line("loader: relocation FAILED"); return EFI_ERROR_BIT | 10; }
    }

    /* Preload original-Windows compatibility probe payloads (optional). */
    if (load_optional_file(bs, root, L"\\compat\\python.exe", 16ULL << 20, &py_exe_addr, &py_exe_size) == EFI_SUCCESS)
        log_kv_dec("loader: compat python.exe bytes = ", py_exe_size);
    else
        py_exe_addr = py_exe_size = 0;
    if (load_optional_file(bs, root, L"\\compat\\python312.dll", 10ULL << 20, &py_dll_addr, &py_dll_size) == EFI_SUCCESS)
        log_kv_dec("loader: compat python312.dll bytes = ", py_dll_size);
    else
        py_dll_addr = py_dll_size = 0;
    if (load_optional_file(bs, root, L"\\compat\\java.exe", 1ULL << 20, &java_exe_addr, &java_exe_size) == EFI_SUCCESS)
        log_kv_dec("loader: compat java.exe bytes = ", java_exe_size);
    else
        java_exe_addr = java_exe_size = 0;
    if (load_optional_file(bs, root, L"\\compat\\jvm.dll", 20ULL << 20, &jvm_dll_addr, &jvm_dll_size) == EFI_SUCCESS)
        log_kv_dec("loader: compat jvm.dll bytes = ", jvm_dll_size);
    else
        jvm_dll_addr = jvm_dll_size = 0;
    if (load_optional_file(bs, root, L"\\compat\\modules.pak", 768ULL << 20, &compat_pack_addr, &compat_pack_size) == EFI_SUCCESS) {
        log_kv_dec("loader: compat modules.pak bytes = ", compat_pack_size);
        log_kv_hex("loader: compat modules.pak addr  = ", compat_pack_addr);
    } else
        compat_pack_addr = compat_pack_size = 0;
    if (load_optional_file(bs, root, L"\\compat\\rootfs.pak", 160ULL << 20, &rootfs_addr, &rootfs_size) == EFI_SUCCESS)
        log_kv_dec("loader: compat rootfs.pak bytes = ", rootfs_size);
    else
        rootfs_addr = rootfs_size = 0;
    if (load_optional_file(bs, root, L"\\compat\\cmdline.txt", 1ULL << 12, &cmdline_addr, &cmdline_size) == EFI_SUCCESS)
        log_kv_dec("loader: compat cmdline.txt bytes = ", cmdline_size);
    else
        cmdline_addr = cmdline_size = 0;
    if (load_optional_file(bs, root, L"\\compat\\python312.zip", 32ULL << 20, &pyzip_addr, &pyzip_size) == EFI_SUCCESS)
        log_kv_dec("loader: compat python312.zip bytes = ", pyzip_size);
    else
        pyzip_addr = pyzip_size = 0;
    if (load_optional_file(bs, root, L"\\compat\\python312._pth", 1ULL << 12, &pypth_addr, &pypth_size) == EFI_SUCCESS)
        log_kv_dec("loader: compat python312._pth bytes = ", pypth_size);
    else
        pypth_addr = pypth_size = 0;
    if (load_optional_file(bs, root, L"\\compat\\tree.pak", 24ULL << 20, &tree_addr, &tree_size) == EFI_SUCCESS)
        log_kv_dec("loader: compat tree.pak bytes = ", tree_size);
    else
        tree_addr = tree_size = 0;
    if (load_optional_file(bs, root, L"\\compat\\locale.nls", 4ULL << 20, &nls_locale_addr, &nls_locale_size) == EFI_SUCCESS)
        log_kv_dec("loader: compat locale.nls bytes = ", nls_locale_size);
    else
        nls_locale_addr = nls_locale_size = 0;
    if (load_optional_file(bs, root, L"\\compat\\python_mode.flag", 1ULL << 12, &flag_addr, &flag_size) == EFI_SUCCESS) {
        compat_flags = 1;
        log_kv_dec("loader: compat python_mode.flag bytes = ", flag_size);
    } else {
        compat_flags = 0;
        flag_addr = flag_size = 0;
    }
    if (load_optional_file(bs, root, L"\\compat\\tool.exe", 16ULL << 20, &tool_addr, &tool_size) == EFI_SUCCESS) {
        compat_flags |= 2;
        log_kv_dec("loader: compat tool.exe bytes = ", tool_size);
    } else {
        tool_addr = tool_size = 0;
    }
    if (load_optional_file(bs, root, L"\\compat\\cmdline.txt", 1ULL << 12, &cmdline_addr, &cmdline_size) == EFI_SUCCESS) {
        log_kv_dec("loader: compat cmdline.txt bytes = ", cmdline_size);
    } else {
        cmdline_addr = cmdline_size = 0;
    }

    /* Allocate a stable buffer for the UEFI memory map, then leave Boot Services.
     * The kernel owns physical memory from here on. */
    st = bs->AllocatePages(0, 2, memmap_pages, (u64 *)&memmap_buf);
    if (st != EFI_SUCCESS || !memmap_buf) { log_kv_hex("loader: alloc memmap buf fail st=", st); return st; }
    for (attempt = 0; attempt < 4 && !exit_ok; attempt++) {
        map_size = memmap_pages * 4096;
        st = bs->GetMemoryMap(&map_size, memmap_buf, &map_key, &desc_size, &desc_ver);
        if (st != EFI_SUCCESS) { log_kv_hex("loader: GetMemoryMap fail st=", st); return st; }
        st = bs->ExitBootServices(ImageHandle, map_key);
        if (st == EFI_SUCCESS) exit_ok = 1;
    }
    if (!exit_ok) { log_kv_hex("loader: ExitBootServices fail st=", st); return EFI_ERROR_BIT | 11; }
    ser_puts("loader: ExitBootServices OK, map_size=");
    ser_hex(map_size);
    ser_puts(" desc_size=");
    ser_hex(desc_size);
    ser_puts(" version=");
    ser_hex(desc_ver);
    ser_puts("\n");

    bi.magic = 0x4E54313050453130ULL;
    bi.load_base = new_base;
    bi.image_base_pe = image_base;
    bi.reloc_delta = delta;
    bi.image_size = size_image;
    bi.memmap = (u64)memmap_buf;
    bi.memmap_size = map_size;
    bi.memmap_desc_size = desc_size;
    bi.memmap_version = desc_ver;
    bi.compat_python_exe = py_exe_addr; bi.compat_python_exe_size = py_exe_size;
    bi.compat_python_dll = py_dll_addr; bi.compat_python_dll_size = py_dll_size;
    bi.compat_java_exe = java_exe_addr; bi.compat_java_exe_size = java_exe_size;
    bi.compat_jvm_dll = jvm_dll_addr; bi.compat_jvm_dll_size = jvm_dll_size;
    bi.compat_pack = compat_pack_addr; bi.compat_pack_size = compat_pack_size;
    bi.compat_nls_locale = nls_locale_addr; bi.compat_nls_locale_size = nls_locale_size;
    bi.compat_pyzip = pyzip_addr; bi.compat_pyzip_size = pyzip_size;
    bi.compat_pypth = pypth_addr; bi.compat_pypth_size = pypth_size;
    bi.compat_flags = compat_flags;
    bi.compat_tool_exe = tool_addr; bi.compat_tool_exe_size = tool_size;
    bi.compat_cmdline = cmdline_addr; bi.compat_cmdline_size = cmdline_size;
    bi.compat_rootfs = rootfs_addr; bi.compat_rootfs_size = rootfs_size;
    bi.compat_tree = tree_addr; bi.compat_tree_size = tree_size;

    entry = (u64 (*)(NT10_BOOT_INFO *))(new_base + entry_rva);
    ser_puts("loader: jumping to entry ");
    ser_hex((u64)entry);
    ser_puts("\n");
    ret = entry(&bi);
    ser_puts("\nloader: kernel returned ");
    ser_hex(ret);
    ser_puts("\n");
    if (ret == 0x4E543130ULL) log_line("loader: RESULT = PASS (PE10 kernel executed & returned NT10)");
    else log_line("loader: RESULT = FAIL");
    for (;;) __asm__ __volatile__("cli; hlt");
}