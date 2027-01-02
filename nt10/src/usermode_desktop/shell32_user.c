/* shell32_user.c — NT10 ring3 SHELL32.DLL implementation (Agent-DesktopUser).
 *
 * Freestanding x64, no CRT, no external DLL imports.  Replaces the tiny
 * build/compat/stubs/shell32.dll for the Edge/PowerShell launch probes and
 * provides real string/path behavior where the NT10 user-mode kernel has the
 * necessary services.  Process launch/association (ShellExecute*) is not
 * available in NT10 yet and fails honestly instead of pretending success. */
typedef unsigned char u8;
typedef unsigned int u32;
typedef int i32;
typedef unsigned long long u64;
typedef long long i64;
typedef unsigned short u16;

#define S_OK 0
#define E_INVALIDARG 0x80070057u
#define E_NOTIMPL 0x80004001u

static u32 sh_wlen(const u16 *s)
{
    u32 n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static void sh_copy_w(u16 *dst, const u16 *src, u32 cap)
{
    u32 i = 0;
    if (!dst || !cap) return;
    if (src) {
        while (src[i] && i + 1 < cap) { dst[i] = src[i]; i++; }
    }
    dst[i] = 0;
}

static void sh_copy_a(char *dst, const char *src, u32 cap)
{
    u32 i = 0;
    if (!dst || !cap) return;
    if (src) {
        while (src[i] && i + 1 < cap) { dst[i] = src[i]; i++; }
    }
    dst[i] = 0;
}

static int sh_eq_w(const u16 *a, const u16 *b)
{
    u32 i = 0;
    if (!a || !b) return 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return a[i] == b[i];
}

static u16 sh_ascii_char(u8 c) { return (u16)c; }

/* Map a CSIDL to the NT10 single-user profile layout.  The returned path is
 * copied into the caller's MAX_PATH buffer with a NUL terminator. */
static const char *sh_csidl_path(i32 csidl)
{
    csidl &= 0xff; /* strip CSIDL_FLAG_CREATE / CSIDL_FLAG_DONT_VERIFY */
    switch (csidl) {
    case 0x00: return "C:\\Users\\User\\Desktop";
    case 0x02: return "C:\\ProgramData\\Microsoft\\Windows\\Start Menu\\Programs";
    case 0x05: return "C:\\Users\\User\\Documents";
    case 0x06: return "C:\\Users\\User\\Favorites";
    case 0x07: return "C:\\Users\\User\\AppData\\Roaming\\Microsoft\\Windows\\Start Menu\\Programs\\Startup";
    case 0x08: return "C:\\Users\\User\\AppData\\Roaming\\Microsoft\\Windows\\Recent";
    case 0x09: return "C:\\Users\\User\\AppData\\Roaming\\Microsoft\\Windows\\SendTo";
    case 0x0b: return "C:\\Users\\User\\AppData\\Roaming\\Microsoft\\Windows\\Start Menu";
    case 0x0d: return "C:\\Users\\User\\Music";
    case 0x0e: return "C:\\Users\\User\\Videos";
    case 0x10: return "C:\\Users\\User\\Desktop";
    case 0x13: return "C:\\Users\\User\\NetHood";
    case 0x14: return "C:\\Users\\User\\PrintHood";
    case 0x16: return "C:\\Users\\User\\AppData\\Roaming\\Microsoft\\Windows\\Templates";
    case 0x1a: return "C:\\Users\\User\\AppData\\Roaming";
    case 0x1c: return "C:\\Users\\User\\AppData\\Local";
    case 0x1e: return "C:\\Users\\User\\AppData\\Local\\Temp";
    case 0x24: return "C:\\Windows";
    case 0x25: return "C:\\Windows\\System32";
    case 0x26: return "C:\\Program Files";
    case 0x27: return "C:\\Users\\User\\Pictures";
    case 0x28: return "C:\\Users\\User";
    case 0x2b: return "C:\\Program Files\\Common Files";
    case 0x2c: return "C:\\Program Files\\Common Files\\System";
    case 0x2d: return "C:\\Program Files\\Common Files\\Services";
    case 0x2f: return "C:\\Program Files\\Common Files\\Microsoft Shared";
    case 0x35: return "C:\\ProgramData";
    case 0x38: return "C:\\Windows\\Resources";
    case 0x3d: return "C:\\Users\\User\\AppData\\Local\\Microsoft\\Windows\\Temporary Internet Files";
    case 0x3e: return "C:\\Users\\User\\Cookies";
    case 0x3f: return "C:\\Users\\User\\AppData\\Local\\History";
    default: return 0;
    }
}

i32 __stdcall SHGetFolderPathW(u64 hwnd, i32 csidl, u64 token, u32 flags,
                               u16 *path)
{
    const char *p;
    u32 i;
    (void)hwnd; (void)token; (void)flags;
    if (!path) return (i32)E_INVALIDARG;
    p = sh_csidl_path(csidl);
    if (!p) return (i32)E_INVALIDARG;
    for (i = 0; p[i] && i < 259; i++) path[i] = sh_ascii_char((u8)p[i]);
    path[i] = 0;
    return S_OK;
}

i32 __stdcall SHGetFolderPathA(u64 hwnd, i32 csidl, u64 token, u32 flags,
                               char *path)
{
    const char *p;
    (void)hwnd; (void)token; (void)flags;
    if (!path) return (i32)E_INVALIDARG;
    p = sh_csidl_path(csidl);
    if (!p) return (i32)E_INVALIDARG;
    sh_copy_a(path, p, 260);
    return S_OK;
}

/* SHGetKnownFolderPath needs a CoTaskMemAlloc-compatible buffer that callers
 * free through ole32!CoTaskMemFree.  NT10 has no shared process heap bridge
 * yet, so return E_NOTIMPL rather than handing back a buffer that cannot be
 * freed through the published contract. */
i32 __stdcall SHGetKnownFolderPath(const void *rfid, u32 flags, u64 token,
                                   u16 **ppszPath)
{
    (void)rfid; (void)flags; (void)token;
    if (ppszPath) *ppszPath = 0;
    return (i32)E_NOTIMPL;
}

int __stdcall SHGetSpecialFolderPathW(u64 hwnd, u16 *path, i32 csidl, int create)
{
    (void)hwnd; (void)create;
    return SHGetFolderPathW(0, csidl, 0, 0, path) == 0;
}

int __stdcall SHGetSpecialFolderPathA(u64 hwnd, char *path, i32 csidl, int create)
{
    (void)hwnd; (void)create;
    return SHGetFolderPathA(0, csidl, 0, 0, path) == 0;
}

static int sh_execute_common(u64 hwnd, const u16 *op, const u16 *file,
                             const u16 *params, const u16 *dir, i32 show)
{
    (void)hwnd; (void)op; (void)params; (void)dir; (void)show;
    /* NT10's kernel does not expose CreateProcess to ring3 yet.  Windows
     * ShellExecute returns an error code <= 32 on failure; 2 = SE_ERR_FNF. */
    if (!file || !file[0]) return 2;
    return 2;
}

u64 __stdcall ShellExecuteW(u64 hwnd, const u16 *op, const u16 *file,
                            const u16 *params, const u16 *dir, i32 show)
{
    return (u64)(u32)sh_execute_common(hwnd, op, file, params, dir, show);
}

u64 __stdcall ShellExecuteA(u64 hwnd, const char *op, const char *file,
                            const char *params, const char *dir, i32 show)
{
    (void)hwnd; (void)op; (void)params; (void)dir; (void)show;
    if (!file || !file[0]) return 2;
    return 2;
}

int __stdcall ShellExecuteExW(void *sei)
{
    if (!sei) return 0;
    /* hInstApp is the 4th pointer-sized field of SHELLEXECUTEINFOW on x64:
     * cbSize(0), fMask(4), hwnd(8), lpVerb(16), lpFile(24), lpParameters(32),
     * lpDirectory(40), nShow(48), hInstApp(56).  Only clear hInstApp; callers
     * rely on the other input fields being preserved. */
    *(u64 *)((u8 *)sei + 56) = 0;
    return 0;
}

/* CommandLineToArgvW: parse the process command line from
 * PEB->ProcessParameters.CommandLine using the standard Windows quoting and
 * backslash rules, then return a heap block laid out as
 *   [argv pointer array][UTF-16 argument strings]
 * allocated from PEB->ProcessHeap with ntdll!RtlAllocateHeap so that callers
 * can free it with LocalFree/HeapFree without corrupting the process heap. */
extern void *__stdcall RtlAllocateHeap(void *heap, u32 flags, u64 size);

#define SH_CL_MAX_ARGS 64
static u16 g_sh_cl_buf[4096];
static u32 g_sh_cl_off[SH_CL_MAX_ARGS + 1];

void *__stdcall CommandLineToArgvW(const u16 *cmd, i32 *argc)
{
    const u16 *s;
    u8 *peb, *pp;
    u32 out = 0, nargs = 0, i, total;
    u8 *blk;
    u16 **argv;
    if (!cmd) {
        __asm__ __volatile__("mov %%gs:0x60,%0" : "=r"(peb));
        if (!peb) { if (argc) *argc = 0; return 0; }
        pp = *(u8 **)(peb + 0x20);
        if (!pp) { if (argc) *argc = 0; return 0; }
        cmd = *(u16 **)(pp + 0x78); /* CommandLine.Buffer */
        if (!cmd) { if (argc) *argc = 0; return 0; }
    }
    __asm__ __volatile__("mov %%gs:0x60,%0" : "=r"(peb));
    if (!peb) { if (argc) *argc = 0; return 0; }
    s = cmd;
    for (;;) {
        int in_quotes = 0;
        while (*s == ' ' || *s == '\t') s++;
        if (!*s || nargs >= SH_CL_MAX_ARGS) break;
        g_sh_cl_off[nargs++] = out;
        while (*s) {
            if (!in_quotes && (*s == ' ' || *s == '\t')) break;
            if (*s == '\\') {
                u32 bs = 0, j;
                while (*s == '\\') { bs++; s++; }
                if (*s == '"') {
                    for (j = 0; j < bs / 2; j++) { if (out + 1 < 4096) g_sh_cl_buf[out++] = '\\'; }
                    if (bs & 1u) {
                        if (out + 1 < 4096) g_sh_cl_buf[out++] = '"';
                        s++;
                    } else {
                        in_quotes = !in_quotes;
                        s++;
                    }
                } else {
                    for (j = 0; j < bs; j++) { if (out + 1 < 4096) g_sh_cl_buf[out++] = '\\'; }
                }
            } else if (*s == '"') {
                in_quotes = !in_quotes;
                s++;
            } else {
                if (out + 1 < 4096) g_sh_cl_buf[out++] = *s;
                s++;
            }
        }
        if (out < 4096) g_sh_cl_buf[out++] = 0;
        if (out >= 4095) break;
    }
    g_sh_cl_off[nargs] = out;
    total = (nargs + 1u) * 8u + (out + 1u) * 2u;
    blk = (u8 *)RtlAllocateHeap(*(void **)(peb + 0x30), 0, total);
    if (!blk) { if (argc) *argc = 0; return 0; }
    argv = (u16 **)blk;
    for (i = 0; i <= nargs; i++) argv[i] = (i < nargs) ? (u16 *)(blk + (nargs + 1u) * 8u + g_sh_cl_off[i] * 2u) : 0;
    for (i = 0; i < out; i++) {
        u32 a;
        for (a = 0; a < nargs; a++) {
            if (i >= g_sh_cl_off[a] && i < g_sh_cl_off[a + 1]) break;
        }
        argv[a][i - g_sh_cl_off[a]] = g_sh_cl_buf[i];
    }
    if (argc) *argc = (i32)nargs;
    return argv;
}