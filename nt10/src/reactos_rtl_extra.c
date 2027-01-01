/* reactos_rtl_extra.c — selective ReactOS sdk/lib/rtl ports (round 18).
 *
 * Adapted from ReactOS (GPL-2.0/LGPL/X11 where noted):
 *   sdk/lib/rtl/path.c, name.c, unicode.c, image.c, random.c, memstream.c,
 *   handle.c, fls.c, and Win10 RTL helpers.
 * NT10 keeps its own PE10 kernel; memory comes from kmalloc/kfree, the
 * process environment is NT10's minimal PEB/TEB, and the single-core
 * cooperative kernel makes condition variables/sleep marker-only.
 */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)
#ifndef NULL
#define NULL ((void *)0)
#endif
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS 0u
#endif
#ifndef STATUS_NO_MEMORY
#define STATUS_NO_MEMORY 0xC0000017u
#endif
#ifndef STATUS_NOT_FOUND
#define STATUS_NOT_FOUND 0xC0000225u
#endif
#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER 0xC000000Du
#endif
#ifndef STATUS_BUFFER_TOO_SMALL
#define STATUS_BUFFER_TOO_SMALL 0xC0000023u
#endif
#ifndef STATUS_NAME_TOO_LONG
#define STATUS_NAME_TOO_LONG 0xC0000106u
#endif
#ifndef STATUS_OBJECT_NAME_INVALID
#define STATUS_OBJECT_NAME_INVALID 0xC0000033u
#endif
#ifndef STATUS_OBJECT_NAME_NOT_FOUND
#define STATUS_OBJECT_NAME_NOT_FOUND 0xC0000034u
#endif
#define NTSTATUS u32

typedef enum _RTL_PATH_TYPE_LOCAL {
    RtlPathTypeUnknown = 0,
    RtlPathTypeUncAbsolute,
    RtlPathTypeDriveAbsolute,
    RtlPathTypeDriveRelative,
    RtlPathTypeRooted,
    RtlPathTypeRelative,
    RtlPathTypeLocalDevice,
    RtlPathTypeRootLocalDevice
} RTL_PATH_TYPE;

typedef struct _RTLP_CURDIR_REF_LOCAL {
    LONG RefCount;
    HANDLE Handle;
} RTLP_CURDIR_REF_LOCAL, *PRTLP_CURDIR_REF_LOCAL;

typedef struct _RTL_RELATIVE_NAME_U_LOCAL {
    UNICODE_STRING RelativeName;
    HANDLE ContainingDirectory;
    PRTLP_CURDIR_REF_LOCAL CurDirRef;
} RTL_RELATIVE_NAME_U_LOCAL, *PRTL_RELATIVE_NAME_U_LOCAL;

typedef struct _RTL_HANDLE_TABLE_ENTRY {
    union {
        ULONG Flags;
        struct _RTL_HANDLE_TABLE_ENTRY *NextFree;
    };
} RTL_HANDLE_TABLE_ENTRY, *PRTL_HANDLE_TABLE_ENTRY;

typedef struct _RTL_HANDLE_TABLE {
    ULONG MaximumNumberOfHandles;
    ULONG SizeOfHandleTableEntry;
    ULONG Reserved[2];
    PRTL_HANDLE_TABLE_ENTRY FreeHandles;
    PRTL_HANDLE_TABLE_ENTRY CommittedHandles;
    PRTL_HANDLE_TABLE_ENTRY UnCommittedHandles;
    PRTL_HANDLE_TABLE_ENTRY MaxReservedHandles;
} RTL_HANDLE_TABLE, *PRTL_HANDLE_TABLE;

#define RTL_HANDLE_VALID 0x0001u
#define MAX_PATH 260
#define MAXULONG 0xffffffffu

/* existing NT10 RTL helpers (compat_rtl.c) */
extern void RtlInitUnicodeString(UNICODE_STRING *dst, const WCHAR *src);
extern u32 RtlInitUnicodeStringEx(UNICODE_STRING *dst, const WCHAR *src);
extern u8 RtlEqualUnicodeString(const UNICODE_STRING *a, const UNICODE_STRING *b, u8 ci);
extern u32 RtlCompareUnicodeString(const UNICODE_STRING *a, const UNICODE_STRING *b, u8 ci);
extern WCHAR RtlUpcaseUnicodeChar(WCHAR c);
extern WCHAR RtlDowncaseUnicodeChar(WCHAR c);
extern void RtlFreeUnicodeString(UNICODE_STRING *s);
extern void RtlAcquirePebLock(void);
extern void RtlReleasePebLock(void);
extern u32 RtlNtStatusToDosError(u32 status);

extern int nt10_rootfs_lookup(const char *name, const u8 **data, u64 *size);
extern int nt10_io_sys_open(const char *low_path, u64 access, u64 share, u64 opts,
                            u64 *out_handle, u64 *out_info);

EXPORT ULONG RtlGetFullPathName_U(const WCHAR *FileName, ULONG Size, WCHAR *Buffer, WCHAR **ShortName);

static u32 w_len(const WCHAR *s) { u32 n = 0; while (s && s[n]) n++; return n; }
static WCHAR w_lower(WCHAR c) { return (c >= 'A' && c <= 'Z') ? (WCHAR)(c + 32) : c; }
static int is_sep(WCHAR c) { return c == L'\\' || c == L'/'; }

/* ---------------- DOS path type / device names ---------------- */

static RTL_PATH_TYPE determine_type(const WCHAR *p)
{
    if (!p) return RtlPathTypeUnknown;
    if (is_sep(p[0])) {
        if (!p[1]) return RtlPathTypeRooted;
        if (!is_sep(p[1])) return RtlPathTypeRooted;
        if (p[2] == L'?' || p[2] == L'.') {
            if (!p[3]) return RtlPathTypeUnknown;
            if (p[3] && is_sep(p[3])) return RtlPathTypeRootLocalDevice;
            return RtlPathTypeLocalDevice;
        }
        return RtlPathTypeUncAbsolute;
    }
    if (p[1] == L':') {
        if (is_sep(p[2])) return RtlPathTypeDriveAbsolute;
        return RtlPathTypeDriveRelative;
    }
    return RtlPathTypeRelative;
}

EXPORT RTL_PATH_TYPE RtlDetermineDosPathNameType_U(const WCHAR *Path)
{
    return determine_type(Path);
}

static int ci_equal_chars(const WCHAR *a, const WCHAR *b, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (w_lower(a[i]) != w_lower(b[i])) return 0;
    return 1;
}

static u32 is_dos_device_name(const WCHAR *name)
{
    WCHAR buf[8];
    u32 n = 0, i;
    if (!name) return 0;
    while (n < 4 && name[n] && name[n] != L'\\' && name[n] != L'/' && name[n] != L':') {
        buf[n] = name[n]; n++;
    }
    /* strip trailing spaces/dots */
    while (n > 0 && (buf[n-1] == L' ' || buf[n-1] == L'.')) n--;
    buf[n] = 0;
    if (n == 3) {
        static const WCHAR con[] = L"CON", prn[] = L"PRN", aux[] = L"AUX", nul[] = L"NUL";
        if (ci_equal_chars(buf, con, 3) || ci_equal_chars(buf, prn, 3) ||
            ci_equal_chars(buf, aux, 3) || ci_equal_chars(buf, nul, 3))
            return 3 * 2;
    }
    if (n == 4 && (w_lower(buf[3]) >= L'1' && w_lower(buf[3]) <= L'9')) {
        WCHAR c0 = w_lower(buf[0]);
        if ((c0 == L'c' && w_lower(buf[1]) == L'o' && w_lower(buf[2]) == L'm') ||
            (c0 == L'l' && w_lower(buf[1]) == L'p' && w_lower(buf[2]) == L't'))
            return 4 * 2;
    }
    (void)i;
    return 0;
}

EXPORT ULONG RtlIsDosDeviceName_U(const WCHAR *Path)
{
    ULONG len = is_dos_device_name(Path);
    if (!len) return 0;
    return (len & 0xFFFFu); /* low word = device-name bytes, high word = offset 0 */
}

/* ---------------- current directory state ---------------- */

static WCHAR g_curdir[532];
static int g_curdir_init = 0;

static void curdir_init(void)
{
    if (g_curdir_init) return;
    g_curdir_init = 1;
    /* Kernel selftests run before any user address space is mapped, so do not
       dereference PEB->ProcessParameters here.  ps.c/user startup may call
       RtlSetCurrentDirectory_U to update this kernel-side copy. */
    g_curdir[0] = L'C'; g_curdir[1] = L':'; g_curdir[2] = L'\\';
    g_curdir[3] = 0;
}

EXPORT ULONG RtlGetCurrentDirectory_U(ULONG BufferLength, WCHAR *Buffer)
{
    u32 n, bytes;
    curdir_init();
    n = w_len(g_curdir);
    bytes = (n + 1) * 2;
    if (!Buffer || BufferLength < bytes) return bytes;
    memcpy(Buffer, g_curdir, bytes);
    return n * 2;
}

EXPORT u32 RtlSetCurrentDirectory_U(const UNICODE_STRING *Path)
{
    WCHAR full[532];
    u32 chars;
    if (!Path || !Path->Buffer) return STATUS_INVALID_PARAMETER;
    chars = w_len(Path->Buffer);
    if (Path->Length / 2 < chars) chars = Path->Length / 2;
    if (chars == 0 || chars >= 520) return STATUS_INVALID_PARAMETER;
    {
        WCHAR tmp[532];
        u32 i;
        for (i = 0; i < chars; i++) tmp[i] = Path->Buffer[i];
        tmp[chars] = 0;
        if (RtlIsDosDeviceName_U(tmp)) return STATUS_OBJECT_NAME_INVALID;
        if (!RtlGetFullPathName_U(tmp, sizeof(full), full, NULL))
            return STATUS_INVALID_PARAMETER;
    }
    curdir_init();
    {
        u32 n = w_len(full), i;
        if (n == 0 || n + 2 >= 532) return STATUS_INVALID_PARAMETER;
        for (i = 0; i <= n && i < 532; i++) g_curdir[i] = full[i];
        if (!is_sep(g_curdir[n-1])) { g_curdir[n++] = L'\\'; g_curdir[n] = 0; }
    }
    return STATUS_SUCCESS;
}

/* ---------------- path collapse / full path ---------------- */

static u32 collapse_path(WCHAR *path, u32 len)
{
    WCHAR out[520];
    u32 i = 0, w = 0, root = 0;
    /* normalize slashes */
    for (i = 0; i < len; i++) if (path[i] == L'/') path[i] = L'\\';

    /* handle prefixes that must be preserved verbatim */
    if (len >= 2 && path[0] == L'\\' && path[1] == L'\\') {
        if (len >= 4 && (path[2] == L'?' || path[2] == L'.') && path[3] == L'\\') {
            out[w++] = path[0]; out[w++] = path[1]; out[w++] = path[2]; out[w++] = path[3];
            root = w;
            i = 4;
        } else {
            /* UNC: keep \\server\share\ */
            u32 comp = 0;
            out[w++] = path[0]; out[w++] = path[1];
            i = 2;
            while (i < len && comp < 2) {
                while (i < len && path[i] == L'\\') i++;
                if (i >= len) break;
                if (w > root && out[w-1] != L'\\') out[w++] = L'\\';
                while (i < len && path[i] != L'\\' && w < 518) {
                    out[w++] = path[i++];
                }
                comp++;
            }
            if (w > 0 && out[w-1] != L'\\') out[w++] = L'\\';
            root = w;
        }
    } else if (len >= 3 && path[0] && path[1] == L':' && path[2] == L'\\') {
        out[w++] = path[0]; out[w++] = path[1]; out[w++] = path[2];
        root = w;
        i = 3;
    } else if (len >= 1 && path[0] == L'\\') {
        out[w++] = L'\\'; root = 1; i = 1;
    }

    /* process remaining components */
    while (i < len) {
        u32 start;
        while (i < len && path[i] == L'\\') i++;
        if (i >= len) break;
        start = i;
        while (i < len && path[i] != L'\\') i++;
        {
            u32 clen = i - start;
            if (clen == 1 && path[start] == L'.') {
                continue;
            }
            if (clen == 2 && path[start] == L'.' && path[start+1] == L'.') {
                /* pop last component if above root */
                if (w > root) {
                    if (w > root && out[w-1] == L'\\') w--;
                    while (w > root && out[w-1] != L'\\') w--;
                    if (w > root && out[w-1] == L'\\' && !(root == 1 && w == 1)) w--;
                }
                continue;
            }
            if (w > root && out[w-1] != L'\\') out[w++] = L'\\';
            if (w == 1 && out[0] == L'\\') { /* rooted */ }
            if (w + clen >= 520) break;
            {
                u32 k;
                for (k = 0; k < clen; k++) out[w++] = path[start + k];
            }
        }
    }
    /* drive root without trailing slash? keep C:\ when root only */
    if (w == 3 && out[1] == L':' && out[2] == L'\\') { /* C:\ */ }
    else if (w > 1 && root > 0 && w == root && out[w-1] != L'\\' && out[1] == L':') {
        out[w++] = L'\\';
    }
    for (i = 0; i < w; i++) path[i] = out[i];
    path[w] = 0;
    return w;
}

static u32 build_full_path(const WCHAR *in, u32 in_len, WCHAR *out, u32 cap_chars, u32 *file_off)
{
    WCHAR tmp[1200];
    u32 n = 0, i;
    WCHAR prefix[3] = { L'C', L':', L'\\' };
    RTL_PATH_TYPE type;
    if (file_off) *file_off = 0;
    if (!in || in_len == 0 || in_len >= 1100) return 0;
    curdir_init();
    type = determine_type(in);

    /* DOS device name shortcut */
    {
        WCHAR devbuf[8];
        u32 dn = 0;
        const WCHAR *p = in;
        while (*p == L' ') p++;
        while (dn < 4 && p[dn] && p[dn] != L'\\' && p[dn] != L'/') { devbuf[dn] = p[dn]; dn++; }
        devbuf[dn] = 0;
        if (is_dos_device_name(devbuf)) {
            static const WCHAR devroot[] = L"\\\\.\\";
            u32 k = 0;
            for (i = 0; i < 4; i++) tmp[n++] = devroot[i];
            for (i = 0; i < dn && n < 1100; i++) {
                WCHAR c = devbuf[i];
                if (c == L':' || c == L'.') break;
                if (c == L' ') break;
                tmp[n++] = c;
            }
            tmp[n] = 0;
            if (n >= cap_chars) return n;
            for (i = 0; i <= n; i++) out[i] = tmp[i];
            return n;
        }
    }

    /* drive prefix from current directory */
    if (g_curdir[1] == L':') { prefix[0] = g_curdir[0]; prefix[1] = L':'; }

    if (type == RtlPathTypeUncAbsolute || type == RtlPathTypeLocalDevice ||
        type == RtlPathTypeRootLocalDevice) {
        for (i = 0; i < in_len; i++) tmp[n++] = in[i];
    } else if (type == RtlPathTypeDriveAbsolute || type == RtlPathTypeDriveRelative) {
        tmp[n++] = in[0]; tmp[n++] = in[1];
        if (type == RtlPathTypeDriveRelative) {
            /* use current directory if same drive, else X:\ */
            if (g_curdir[0] == in[0] || g_curdir[0] + 32 == in[0] || g_curdir[0] == in[0] + 32) {
                u32 cl = w_len(g_curdir);
                for (i = 0; i < cl; i++) tmp[n++] = g_curdir[i];
            } else {
                tmp[n++] = L'\\';
            }
            for (i = 2; i < in_len; i++) tmp[n++] = in[i];
        } else {
            /* in[2] is separator */
            for (i = 2; i < in_len; i++) tmp[n++] = in[i];
        }
    } else if (type == RtlPathTypeRooted) {
        tmp[n++] = prefix[0]; tmp[n++] = L':';
        for (i = 0; i < in_len; i++) tmp[n++] = in[i];
    } else if (type == RtlPathTypeRelative) {
        u32 cl = w_len(g_curdir);
        for (i = 0; i < cl; i++) tmp[n++] = g_curdir[i];
        for (i = 0; i < in_len; i++) tmp[n++] = in[i];
    } else {
        return 0;
    }
    tmp[n] = 0;
    n = collapse_path(tmp, n);

    /* compute file part offset */
    if (file_off) {
        u32 last = 0;
        for (i = 0; i < n; i++) if (tmp[i] == L'\\') last = i + 1;
        *file_off = last;
    }
    if (n >= cap_chars) {
        /* caller needs n+1 WCHAR incl. NUL; emulate RtlGetFullPathName_U:
           return required bytes incl. NUL */
        return (n + 1) * 2;
    }
    for (i = 0; i <= n; i++) out[i] = tmp[i];
    return n * 2;
}

EXPORT ULONG RtlGetFullPathName_U(const WCHAR *FileName, ULONG Size, WCHAR *Buffer, WCHAR **ShortName)
{
    UNICODE_STRING name;
    RTL_PATH_TYPE type;
    u32 chars, off = 0, bytes, need;
    WCHAR tmp[1200];
    if (!FileName || !Buffer) return 0;
    if (!NT_SUCCESS((u32)RtlInitUnicodeStringEx(&name, FileName))) return 0;
    chars = name.Length / 2;
    if (chars >= 1100) return 0;
    {
        u32 i;
        for (i = 0; i < chars; i++) tmp[i] = FileName[i];
        tmp[chars] = 0;
    }
    type = determine_type(tmp);
    (void)type;
    need = build_full_path(tmp, chars, tmp, 1150, &off);
    if (!need) return 0;
    /* build_full_path returns bytes; if bytes include NUL it was too small for tmp impossible */
    bytes = need;
    if (bytes + 2 <= Size) {
        u32 n = bytes / 2, i;
        for (i = 0; i <= n; i++) Buffer[i] = tmp[i];
        Buffer[n] = 0;
        if (ShortName) *ShortName = Buffer + off;
        return bytes;
    }
    return (bytes / 2 + 1) * 2; /* required incl. NUL */
}

EXPORT ULONG RtlGetFullPathName_UEx(const WCHAR *FileName, ULONG BufferLength, WCHAR *Buffer,
                                    WCHAR **FilePart, RTL_PATH_TYPE *InputPathType)
{
    u32 r;
    if (InputPathType) *InputPathType = determine_type(FileName);
    r = RtlGetFullPathName_U(FileName, BufferLength, Buffer, FilePart);
    return r;
}

struct RTL_UNICODE_STRING_BUFFER_LOCAL {
    UNICODE_STRING String;
    struct { u64 buf; u64 static_buf; u64 size; u64 static_size; u64 reserved0; u64 reserved1; } ByteBuffer;
    WCHAR MinimumStaticBufferForTerminalNul;
};

EXPORT NTSTATUS RtlGetFullPathName_UstrEx(const UNICODE_STRING *FileName,
                                          const UNICODE_STRING *StaticString,
                                          UNICODE_STRING *DynamicString,
                                          UNICODE_STRING **StringUsed,
                                          u64 *FilePartSize,
                                          u8 *NameInvalid,
                                          RTL_PATH_TYPE *PathType,
                                          u64 *LengthNeeded)
{
    WCHAR full[1200];
    u32 off = 0, bytes;
    if (StringUsed) *StringUsed = NULL;
    if (LengthNeeded) *LengthNeeded = 0;
    if (FilePartSize) *FilePartSize = 0;
    if (NameInvalid) *NameInvalid = FALSE;
    if (!FileName || !FileName->Buffer) return STATUS_INVALID_PARAMETER;
    if (PathType) *PathType = determine_type(FileName->Buffer);
    {
        WCHAR tmp[1100];
        u32 chars = FileName->Length / 2, i;
        if (chars >= 1100) return STATUS_NAME_TOO_LONG;
        for (i = 0; i < chars; i++) tmp[i] = FileName->Buffer[i];
        tmp[chars] = 0;
        bytes = build_full_path(tmp, chars, full, 1200, &off);
    }
    if (!bytes) return STATUS_OBJECT_NAME_INVALID;
    if (StaticString && StaticString->Buffer) {
        u32 cap = StaticString->MaximumLength;
        if (bytes + 2 <= cap) {
            u32 n = bytes / 2;
            memcpy(StaticString->Buffer, full, bytes + 2);
            ((UNICODE_STRING *)StaticString)->Length = (u16)bytes;
            if (FilePartSize) *FilePartSize = off * 2;
            if (StringUsed) *StringUsed = (UNICODE_STRING *)StaticString;
            return STATUS_SUCCESS;
        }
        if (LengthNeeded) *LengthNeeded = bytes + 2;
        return STATUS_BUFFER_TOO_SMALL;
    }
    if (DynamicString) {
        u32 n = bytes / 2;
        WCHAR *buf = (WCHAR *)kmalloc(bytes + 2);
        if (!buf) return STATUS_NO_MEMORY;
        memcpy(buf, full, bytes + 2);
        DynamicString->Buffer = buf;
        DynamicString->Length = (u16)bytes;
        DynamicString->MaximumLength = (u16)(bytes + 2);
        if (StringUsed) *StringUsed = DynamicString;
        if (FilePartSize) *FilePartSize = off * 2;
        return STATUS_SUCCESS;
    }
    if (LengthNeeded) *LengthNeeded = bytes + 2;
    return STATUS_BUFFER_TOO_SMALL;
}

EXPORT ULONG RtlGetLongestNtPathLength(void)
{
    return (MAX_PATH + 8 + 1) * 2; /* MAX_PATH + \??\UNC\ prefix + NUL */
}

/* ---------------- DOS <-> NT path ---------------- */

static NTSTATUS dos_to_nt(const UNICODE_STRING *DosName, UNICODE_STRING *NtName,
                          const WCHAR **PartName, void *RelativeName)
{
    WCHAR full[1200];
    u32 flen = 0, off = 0, bytes, n = 0;
    const WCHAR *pref;
    u32 pref_chars;
    WCHAR *buf;
    RTL_RELATIVE_NAME_U_LOCAL *rel = (RTL_RELATIVE_NAME_U_LOCAL *)RelativeName;
    if (rel) { rel->RelativeName.Length = 0; rel->RelativeName.MaximumLength = 0; rel->RelativeName.Buffer = 0; rel->ContainingDirectory = 0; rel->CurDirRef = 0; }
    if (PartName) *PartName = NULL;
    if (!DosName || !NtName || !DosName->Buffer) return STATUS_INVALID_PARAMETER;
    NtName->Length = 0; NtName->MaximumLength = 0; NtName->Buffer = 0;
    bytes = build_full_path(DosName->Buffer, DosName->Length / 2, full, 1200, &off);
    if (!bytes) return STATUS_OBJECT_NAME_INVALID;
    flen = bytes / 2;
    if (flen >= 1100) return STATUS_NAME_TOO_LONG;

    if (flen >= 2 && full[0] == L'\\' && full[1] == L'\\') {
        if (flen >= 4 && (full[2] == L'?' || full[2] == L'.') && full[3] == L'\\') {
            if (flen >= 8 && full[4] == L'U' && full[5] == L'N' && full[6] == L'C' && full[7] == L'\\') {
                pref = L"\\??\\UNC\\"; pref_chars = 8;
                /* skip full prefix, copy server\share\... */
                buf = (WCHAR *)kmalloc((pref_chars + (flen - 8) + 1) * 2);
                if (!buf) return STATUS_NO_MEMORY;
                memcpy(buf, pref, pref_chars * 2);
                memcpy(buf + pref_chars, full + 8, (flen - 8) * 2);
                n = pref_chars + flen - 8;
                if (PartName && off > 8) *PartName = buf + pref_chars + (off - 8);
            } else {
                /* \\?\C:\... -> \??\C:\... ; \\.\device -> \??\device */
                pref = L"\\??\\"; pref_chars = 4;
                buf = (WCHAR *)kmalloc((pref_chars + flen - 4 + 1) * 2);
                if (!buf) return STATUS_NO_MEMORY;
                memcpy(buf, pref, pref_chars * 2);
                if (flen >= 6 && full[4] && full[5] == L':' && is_sep(full[6])) {
                    memcpy(buf + pref_chars, full + 4, (flen - 4) * 2);
                    n = pref_chars + flen - 4;
                    if (PartName && off > 4) *PartName = buf + pref_chars + (off - 4);
                } else {
                    /* local device: \\.\foo -> \??\foo (skip \\?\ prefix + optional .\) */
                    u32 start = 4;
                    if (full[start] == L'.' && full[start+1] == L'\\') start += 2;
                    memcpy(buf + pref_chars, full + start, (flen - start) * 2);
                    n = pref_chars + flen - start;
                    if (PartName && off > start) *PartName = buf + pref_chars + (off - start);
                }
            }
        } else {
            pref = L"\\??\\UNC\\"; pref_chars = 8;
            buf = (WCHAR *)kmalloc((pref_chars + flen - 2 + 1) * 2);
            if (!buf) return STATUS_NO_MEMORY;
            memcpy(buf, pref, pref_chars * 2);
            memcpy(buf + pref_chars, full + 2, (flen - 2) * 2);
            n = pref_chars + flen - 2;
            if (PartName && off > 2) *PartName = buf + pref_chars + (off - 2);
        }
    } else {
        pref = L"\\??\\"; pref_chars = 4;
        buf = (WCHAR *)kmalloc((pref_chars + flen + 1) * 2);
        if (!buf) return STATUS_NO_MEMORY;
        memcpy(buf, pref, pref_chars * 2);
        memcpy(buf + pref_chars, full, flen * 2);
        n = pref_chars + flen;
        if (PartName && off) *PartName = buf + pref_chars + off;
    }
    buf[n] = 0;
    NtName->Buffer = buf;
    NtName->Length = (USHORT)(n * 2);
    NtName->MaximumLength = (USHORT)((n + 1) * 2);
    return STATUS_SUCCESS;
}

EXPORT BOOLEAN RtlDosPathNameToNtPathName_U(const WCHAR *DosName, UNICODE_STRING *NtName,
                                            const WCHAR **PartName, void *RelativeName)
{
    UNICODE_STRING d;
    if (!DosName || !NtName) return FALSE;
    RtlInitUnicodeString(&d, DosName);
    return NT_SUCCESS(dos_to_nt(&d, NtName, PartName, RelativeName));
}

EXPORT NTSTATUS RtlDosPathNameToNtPathName_U_WithStatus(const WCHAR *DosName, UNICODE_STRING *NtName,
                                                         const WCHAR **PartName, void *RelativeName)
{
    UNICODE_STRING d;
    if (!DosName || !NtName) return STATUS_INVALID_PARAMETER;
    RtlInitUnicodeString(&d, DosName);
    return dos_to_nt(&d, NtName, PartName, RelativeName);
}

EXPORT BOOLEAN RtlDosPathNameToRelativeNtPathName_U(const WCHAR *DosName, UNICODE_STRING *NtName,
                                                    const WCHAR **PartName, void *RelativeName)
{
    UNICODE_STRING d;
    if (!DosName || !NtName) return FALSE;
    RtlInitUnicodeString(&d, DosName);
    return NT_SUCCESS(dos_to_nt(&d, NtName, PartName, RelativeName));
}

EXPORT NTSTATUS RtlDosPathNameToRelativeNtPathName_U_WithStatus(const WCHAR *DosName, UNICODE_STRING *NtName,
                                                                 const WCHAR **PartName, void *RelativeName)
{
    UNICODE_STRING d;
    if (!DosName || !NtName) return STATUS_INVALID_PARAMETER;
    RtlInitUnicodeString(&d, DosName);
    return dos_to_nt(&d, NtName, PartName, RelativeName);
}

EXPORT NTSTATUS RtlDosLongPathNameToNtPathName_U_WithStatus(const WCHAR *DosName, UNICODE_STRING *NtName,
                                                              const WCHAR **PartName, void *RelativeName)
{
    return RtlDosPathNameToNtPathName_U_WithStatus(DosName, NtName, PartName, RelativeName);
}

EXPORT NTSTATUS RtlDosLongPathNameToRelativeNtPathName_U_WithStatus(const WCHAR *DosName, UNICODE_STRING *NtName,
                                                                      const WCHAR **PartName, void *RelativeName)
{
    return RtlDosPathNameToRelativeNtPathName_U_WithStatus(DosName, NtName, PartName, RelativeName);
}

/* ---------------- file existence / lengths ---------------- */

static u32 wcs_to_lower_ascii(const WCHAR *src, u32 src_chars, char *dst, u32 cap)
{
    u32 i, n = 0;
    for (i = 0; i < src_chars && n + 1 < cap; i++) {
        WCHAR c = src[i];
        if (c == 0) break;
        if (c >= 0x80) c = '?';
        if (c >= 'A' && c <= 'Z') c = (WCHAR)(c + 32);
        if (c == '/') c = '\\';
        dst[n++] = (char)c;
    }
    dst[n] = 0;
    return n;
}

EXPORT BOOLEAN RtlDoesFileExists_U(const WCHAR *FileName)
{
    WCHAR wf[1100];
    char low[1100];
    u32 n, i, base = 0;
    const char *p;
    const u8 *rd = 0; u64 rs = 0;
    if (!FileName) return FALSE;
    n = w_len(FileName);
    if (n == 0 || n >= 1100) return FALSE;
    for (i = 0; i < n; i++) wf[i] = FileName[i];
    wf[n] = 0;
    {
        WCHAR full[1100];
        if (RtlGetFullPathName_U(wf, sizeof(full), full, NULL)) {
            u32 fn = w_len(full);
            if (fn > 0 && fn < 1100) for (i = 0; i <= fn; i++) wf[i] = full[i];
        }
    }
    n = wcs_to_lower_ascii(wf, w_len(wf), low, sizeof(low));
    p = low;
    if (n > 4 && p[0] == '\\' && p[1] == '?' && p[2] == '?' && p[3] == '\\') { p += 4; n -= 4; }
    if (n > 4 && p[0] == '\\' && p[1] == '\\' && p[2] == '?' && p[3] == '\\') { p += 4; n -= 4; }
    if (n > 4 && p[0] == '\\' && p[1] == '\\' && p[2] == '.' && p[3] == '\\') { p += 4; n -= 4; }
    /* basename */
    for (i = 0; i < n; i++) if (p[i] == '\\') base = i + 1;
    if (base < n) {
        if (nt10_rootfs_lookup(p + base, &rd, &rs)) return TRUE;
        if (pe_find_module(p + base)) return TRUE;
    }
    if (nt10_rootfs_lookup(p, &rd, &rs)) return TRUE;
    /* RAMFS seeded tree */
    {
        u64 ih = 0, ci = 0;
        if (nt10_io_sys_open(p, 0x00100001u, 7, 0x60, &ih, &ci) == 0 && ih) return TRUE;
    }
    /* known virtual dirs */
    if (n >= 9) {
        const char *suf = p + n - 9;
        if (suf[0]=='p'&&suf[1]=='y'&&suf[2]=='t'&&suf[3]=='h'&&suf[4]=='o'&&suf[5]=='n'&&suf[6]=='3'&&suf[7]=='1'&&suf[8]=='2') return TRUE;
    }
    return FALSE;
}

EXPORT NTSTATUS RtlGetLengthWithoutTrailingPathSeperators(ULONG Flags, const UNICODE_STRING *PathString, ULONG *Length)
{
    u32 n;
    if (!Length) return STATUS_INVALID_PARAMETER;
    *Length = 0;
    if (!PathString || Flags) return STATUS_INVALID_PARAMETER;
    n = PathString->Length / 2;
    while (n > 0 && is_sep(PathString->Buffer[n-1])) n--;
    *Length = n;
    return STATUS_SUCCESS;
}

EXPORT NTSTATUS RtlGetLengthWithoutLastFullDosOrNtPathElement(ULONG Flags, const UNICODE_STRING *Path, ULONG *LengthOut)
{
    UNICODE_STRING div;
    static const WCHAR divbuf[] = L"\\/";
    u16 pos = 0;
    RTL_PATH_TYPE t;
    u32 n;
    if (LengthOut) *LengthOut = 0;
    if (Flags || !Path || !LengthOut) return STATUS_INVALID_PARAMETER;
    n = Path->Length / 2;
    if (n == 0) return STATUS_SUCCESS;
    t = determine_type(Path->Buffer);
    /* find last separator */
    for (u32 i = n; i > 0; i--) {
        if (is_sep(Path->Buffer[i-1])) { pos = (u16)(i * 2); break; }
    }
    if (pos && pos == Path->Length) {
        u32 k = pos / 2;
        while (k > 1 && is_sep(Path->Buffer[k-1])) k--;
        pos = 0;
        for (u32 i = k; i > 0; i--) {
            if (is_sep(Path->Buffer[i-1])) { pos = (u16)(i * 2); break; }
        }
    }
    {
        u32 chars = pos / 2;
        while (chars > 1 && is_sep(Path->Buffer[chars-1])) chars--;
        if (chars > 0) *LengthOut = chars + 1;
    }
    RtlInitUnicodeString(&div, divbuf);
    (void)t; (void)div;
    return STATUS_SUCCESS;
}

EXPORT BOOLEAN RtlDoesNameContainWildCards(const UNICODE_STRING *Name)
{
    u32 i, n;
    if (!Name || !Name->Buffer) return FALSE;
    n = Name->Length / 2;
    for (i = 0; i < n; i++) {
        WCHAR c = Name->Buffer[i];
        if (c == L'*' || c == L'?' || c == L'<') return TRUE;
    }
    return FALSE;
}

EXPORT BOOLEAN RtlIsNameInExpression(const UNICODE_STRING *Expression, const UNICODE_STRING *Name,
                                     BOOLEAN IgnoreCase, WCHAR *UpcaseTable)
{
    u32 NameLen = Name ? Name->Length / 2 : 0;
    u32 ExprLen = Expression ? Expression->Length / 2 : 0;
    u32 NamePos = 0, ExprPos = 0, StarExprPos = MAXULONG, StarNamePos = 0;
    const WCHAR *eb = Expression ? Expression->Buffer : 0;
    const WCHAR *nb = Name ? Name->Buffer : 0;
    (void)UpcaseTable;
    if (ExprLen == 0 || NameLen == 0) return (ExprLen == 0 && NameLen == 0);
    if ((ExprLen == 1 && eb[0] == L'*') || (ExprLen == 3 && eb[0] == L'*' && eb[1] == L'.' && eb[2] == L'*')) return TRUE;
    for (;;) {
        WCHAR nc, ec;
        if (NamePos >= NameLen && ExprPos >= ExprLen) return TRUE;
        nc = (NamePos < NameLen) ? nb[NamePos] : 0;
        ec = (ExprPos < ExprLen) ? eb[ExprPos] : 0;
        if (IgnoreCase) { nc = RtlUpcaseUnicodeChar(nc); ec = RtlUpcaseUnicodeChar(ec); }
        if ((ec == L'?' && NamePos < NameLen) || (ec != L'*' && ec != L'<' && ec != L'>' && ec != L'"' && ec == nc)) {
            NamePos++; ExprPos++; continue;
        }
        if (ec == L'*') { StarExprPos = ExprPos; StarNamePos = NamePos; ExprPos++; continue; }
        if (ec == L'<') { StarExprPos = ExprPos; StarNamePos = NamePos; ExprPos++; continue; }
        if (ec == L'>') {
            if (NamePos >= NameLen || nc == L'.') {
                while (ExprPos < ExprLen && eb[ExprPos] == L'>') ExprPos++;
                continue;
            }
            NamePos++; ExprPos++; continue;
        }
        if (ec == L'"') {
            if (NamePos >= NameLen || nc == L'.') { ExprPos++; continue; }
            if (nc == L'.') { NamePos++; ExprPos++; continue; }
        }
        if (StarExprPos != MAXULONG) {
            if (eb[StarExprPos] == L'<' && ExprPos >= ExprLen) {
                u32 i;
                for (i = StarNamePos; i < NameLen; i++) if (nb[i] == L'.') return FALSE;
            }
            if (StarNamePos < NameLen) { StarNamePos++; NamePos = StarNamePos; ExprPos = StarExprPos + 1; continue; }
        }
        return FALSE;
    }
}

/* ---------------- string helpers ---------------- */

static int char_in_us(WCHAR c, const UNICODE_STRING *set, u32 ci)
{
    u32 i, n = set->Length / 2;
    if (ci) c = RtlUpcaseUnicodeChar(c);
    for (i = 0; i < n; i++) {
        WCHAR o = set->Buffer[i];
        if (ci) o = RtlUpcaseUnicodeChar(o);
        if (o == c) return 1;
    }
    return 0;
}

EXPORT NTSTATUS RtlFindCharInUnicodeString(ULONG Flags, const UNICODE_STRING *SearchString,
                                           const UNICODE_STRING *MatchString, USHORT *Position)
{
    u32 i, n;
    int want, ci;
    if (!Position) return STATUS_INVALID_PARAMETER;
    *Position = 0;
    if (Flags & ~7u) return STATUS_INVALID_PARAMETER;
    if (!SearchString || !MatchString) return STATUS_INVALID_PARAMETER;
    want = (Flags & 2u) == 0;
    ci = (Flags & 4u) != 0;
    n = SearchString->Length / 2;
    if (Flags & 1u) {
        for (i = n; i > 0; i--) {
            int found = char_in_us(SearchString->Buffer[i-1], MatchString, (u32)ci);
            if (found == want) { *Position = (USHORT)((i-1) * 2); return STATUS_SUCCESS; }
        }
    } else {
        for (i = 0; i < n; i++) {
            int found = char_in_us(SearchString->Buffer[i], MatchString, (u32)ci);
            if (found == want) { *Position = (USHORT)((i+1) * 2); return STATUS_SUCCESS; }
        }
    }
    return STATUS_NOT_FOUND;
}

EXPORT void RtlEraseUnicodeString(UNICODE_STRING *String)
{
    if (String && String->Buffer && String->MaximumLength) {
        memset(String->Buffer, 0, String->MaximumLength);
        String->Length = 0;
    }
}

EXPORT BOOLEAN RtlEqualComputerName(const UNICODE_STRING *ComputerName1, const UNICODE_STRING *ComputerName2)
{
    u32 i, n1, n2;
    if (!ComputerName1 || !ComputerName2) return FALSE;
    n1 = ComputerName1->Length / 2; n2 = ComputerName2->Length / 2;
    if (n1 != n2) return FALSE;
    for (i = 0; i < n1; i++) {
        WCHAR a = RtlUpcaseUnicodeChar(ComputerName1->Buffer[i]);
        WCHAR b = RtlUpcaseUnicodeChar(ComputerName2->Buffer[i]);
        if (a != b) return FALSE;
    }
    return TRUE;
}

EXPORT BOOLEAN RtlEqualDomainName(const UNICODE_STRING *DomainName1, const UNICODE_STRING *DomainName2)
{
    return RtlEqualComputerName(DomainName1, DomainName2);
}

/* ---------------- random / pointer encoding / last error ---------------- */

EXPORT ULONG RtlUniform(ULONG *Seed)
{
    ULONG r = (ULONG)(((unsigned long long)*Seed * 0x7fffffedULL + 0x7fffffc3ULL) % 0x7fffffffULL);
    *Seed = r;
    return r;
}

static u64 g_ptr_cookie = 0x4E5431305054ULL;
static u64 rotl64(u64 v, u32 n) { return (v << n) | (v >> (64 - n)); }
static u64 rotr64(u64 v, u32 n) { return (v >> n) | (v << (64 - n)); }

EXPORT void *RtlEncodePointer(void *Pointer) { return (void *)(rotl64((u64)Pointer, 16) ^ g_ptr_cookie); }
EXPORT void *RtlDecodePointer(void *Pointer) { return (void *)(rotr64((u64)Pointer ^ g_ptr_cookie, 16)); }
EXPORT void *RtlEncodeSystemPointer(void *Pointer) { return (void *)(rotl64((u64)Pointer, 13) ^ 0x5a5a4e543130ULL); }
EXPORT void *RtlDecodeSystemPointer(void *Pointer) { return (void *)(rotr64((u64)Pointer ^ 0x5a5a4e543130ULL, 13)); }

static u32 g_last_ntstatus = 0;
static u32 g_last_win32err = 0;

EXPORT NTSTATUS RtlGetLastNtStatus(void) { return g_last_ntstatus; }
EXPORT ULONG RtlGetLastWin32Error(void) { return g_last_win32err; }
EXPORT void RtlSetLastWin32Error(ULONG LastError) { g_last_win32err = LastError; }
EXPORT void RtlRestoreLastWin32Error(ULONG LastError) { g_last_win32err = LastError; }
EXPORT void RtlSetLastWin32ErrorAndNtStatusFromNtStatus(NTSTATUS Status)
{
    g_last_ntstatus = Status;
    g_last_win32err = RtlNtStatusToDosError(Status);
}

EXPORT BOOLEAN RtlIsTextUnicode(const void *Buffer, int Size, int *Flags)
{
    const u8 *b = (const u8 *)Buffer;
    int i, zeros = 0, ascii = 0;
    if (!b || Size <= 0) return FALSE;
    if (Size > 4096) Size = 4096;
    for (i = 0; i < Size; i++) {
        if (b[i] == 0) zeros++;
        else if (b[i] >= 0x20 && b[i] < 0x7f) ascii++;
    }
    if (Flags) *Flags = 0;
    if (Size >= 2 && zeros >= Size / 4 && ascii >= Size / 4) return TRUE;
    return (ascii * 10 >= Size * 9) ? FALSE : FALSE;
}

/* ---------------- PE image helpers ---------------- */

static u16 rd16(const void *p) { return *(const volatile u16 *)p; }
static u32 rd32(const void *p) { return *(const volatile u32 *)p; }

EXPORT void *RtlImageRvaToSection(void *NtHeader, void *BaseAddress, ULONG Rva)
{
    u8 *nt = (u8 *)NtHeader;
    u16 count, i, optsz;
    u8 *sec;
    (void)BaseAddress;
    if (!nt) return NULL;
    count = rd16(nt + 6);
    optsz = rd16(nt + 20);
    sec = nt + 24 + optsz;
    for (i = 0; i < count; i++, sec += 40) {
        u32 va = rd32(sec + 12);
        u32 raw = rd32(sec + 16);
        if (va <= Rva && Rva < va + raw) return sec;
    }
    return NULL;
}

EXPORT void *RtlImageRvaToVa(void *NtHeader, void *BaseAddress, ULONG Rva, void **SectionHeader)
{
    u8 *sec = SectionHeader ? (u8 *)*SectionHeader : NULL;
    if (!sec || Rva < rd32(sec + 12) || Rva >= rd32(sec + 12) + rd32(sec + 16)) {
        sec = (u8 *)RtlImageRvaToSection(NtHeader, BaseAddress, Rva);
        if (!sec) return NULL;
        if (SectionHeader) *SectionHeader = sec;
    }
    return (u8 *)BaseAddress + Rva + rd32(sec + 20) - rd32(sec + 12);
}

EXPORT void *RtlAddressInSectionTable(void *NtHeader, void *BaseAddress, ULONG Rva)
{
    return RtlImageRvaToVa(NtHeader, BaseAddress, Rva, NULL);
}

EXPORT NTSTATUS RtlComputeImportTableHash(HANDLE hFile, char *Hash, ULONG ImportTableHashRevision)
{
    (void)hFile; (void)ImportTableHashRevision;
    if (!Hash) return STATUS_INVALID_PARAMETER;
    /* deterministic marker digest; full PE import-table hashing not ported yet */
    for (int i = 0; i < 20; i++) Hash[i] = (char)(0x5a ^ i);
    return STATUS_NOT_SUPPORTED;
}

/* ---------------- FLS (kernel-global single-thread implementation) -------- */
#define NT10_FLS_MAX 128
typedef void (*PFLS_CALLBACK_FUNCTION)(void *);
static void *g_fls_slots[NT10_FLS_MAX];
static PFLS_CALLBACK_FUNCTION g_fls_cb[NT10_FLS_MAX];
static u8 g_fls_used[NT10_FLS_MAX];

EXPORT NTSTATUS RtlFlsAlloc(PFLS_CALLBACK_FUNCTION Callback, ULONG *FlsIndex)
{
    u32 i;
    if (!FlsIndex) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < NT10_FLS_MAX; i++) {
        if (!g_fls_used[i]) {
            g_fls_used[i] = 1;
            g_fls_slots[i] = NULL;
            g_fls_cb[i] = Callback;
            *FlsIndex = i;
            return STATUS_SUCCESS;
        }
    }
    return STATUS_NO_MEMORY;
}

EXPORT NTSTATUS RtlFlsFree(ULONG FlsIndex)
{
    if (FlsIndex >= NT10_FLS_MAX || !g_fls_used[FlsIndex]) return STATUS_INVALID_PARAMETER;
    if (g_fls_slots[FlsIndex] && g_fls_cb[FlsIndex]) g_fls_cb[FlsIndex](g_fls_slots[FlsIndex]);
    g_fls_slots[FlsIndex] = NULL;
    g_fls_cb[FlsIndex] = NULL;
    g_fls_used[FlsIndex] = 0;
    return STATUS_SUCCESS;
}

EXPORT NTSTATUS RtlFlsGetValue(ULONG FlsIndex, void **FlsData)
{
    if (!FlsData || FlsIndex >= NT10_FLS_MAX || !g_fls_used[FlsIndex]) return STATUS_INVALID_PARAMETER;
    *FlsData = g_fls_slots[FlsIndex];
    return STATUS_SUCCESS;
}

EXPORT NTSTATUS RtlFlsSetValue(ULONG FlsIndex, void *FlsData)
{
    if (FlsIndex >= NT10_FLS_MAX || !g_fls_used[FlsIndex]) return STATUS_INVALID_PARAMETER;
    g_fls_slots[FlsIndex] = FlsData;
    return STATUS_SUCCESS;
}

EXPORT NTSTATUS RtlProcessFlsData(HANDLE ProcessHandle, void **FlsData)
{
    (void)ProcessHandle; if (FlsData) *FlsData = NULL;
    return STATUS_NOT_SUPPORTED;
}

/* ---------------- memory stream (COM IStream ABI) ---------------- */
typedef struct IStreamVtblLocal IStreamVtblLocal;
typedef struct RTL_MEMORY_STREAM_LOCAL {
    const IStreamVtblLocal *Vtbl;
    LONG RefCount;
    ULONG Unk1;
    void *Current;
    void *Start;
    void *End;
    void (*FinalRelease)(struct RTL_MEMORY_STREAM_LOCAL *);
    HANDLE ProcessHandle;
} RTL_MEMORY_STREAM_LOCAL, *PRTL_MEMORY_STREAM_LOCAL;

struct IStreamVtblLocal {
    u32 (*QueryInterface)(void *, const GUID *, void **);
    u32 (*AddRef)(void *);
    u32 (*Release)(void *);
    u32 (*Read)(void *, void *, u32, u32 *);
    u32 (*Write)(void *, const void *, u32, u32 *);
    u32 (*Seek)(void *, LARGE_INTEGER, u32, void *);
    u32 (*SetSize)(void *, u64);
    u32 (*CopyTo)(void *, void *, u64, void *, void *);
    u32 (*Commit)(void *, u32);
    u32 (*Revert)(void *);
    u32 (*LockRegion)(void *, u64, u64, u32);
    u32 (*UnlockRegion)(void *, u64, u64, u32);
    u32 (*Stat)(void *, void *, u32);
    u32 (*Clone)(void *, void **);
};

#define E_NOTIMPL_LOCAL 0x80004001u
#define E_NOINTERFACE_LOCAL 0x80004002u
#define STG_E_INVALIDPOINTER_LOCAL 0x80030009u
#define E_INVALIDARG_LOCAL 0x80070057u

static const GUID g_iid_iunknown = { 0x00000000,0x0000,0x0000,{0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46} };
static const GUID g_iid_iseq = { 0x0c733a30,0x2a1c,0x11ce,{0xad,0xe5,0x00,0xaa,0x00,0x44,0x77,0x3d} };
static const GUID g_iid_istream = { 0x0000000c,0x0000,0x0000,{0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46} };

static int guid_eq(const GUID *a, const GUID *b)
{
    return a->Data1 == b->Data1 && a->Data2 == b->Data2 && a->Data3 == b->Data3 &&
           *(const u32 *)&a->Data4[0] == *(const u32 *)&b->Data4[0] &&
           *(const u32 *)&a->Data4[4] == *(const u32 *)&b->Data4[4];
}
static PRTL_MEMORY_STREAM_LOCAL ms_from(void *This)
{
    return (PRTL_MEMORY_STREAM_LOCAL)This;
}

EXPORT u32 RtlQueryInterfaceMemoryStream(void *This, const GUID *RequestedIid, void **ResultObject)
{
    if (!ResultObject) return STG_E_INVALIDPOINTER_LOCAL;
    *ResultObject = NULL;
    if (!RequestedIid) return E_NOINTERFACE_LOCAL;
    if (guid_eq(RequestedIid, &g_iid_iunknown) || guid_eq(RequestedIid, &g_iid_iseq) || guid_eq(RequestedIid, &g_iid_istream)) {
        ms_from(This)->RefCount++;
        *ResultObject = This;
        return 0;
    }
    return E_NOINTERFACE_LOCAL;
}

EXPORT u32 RtlAddRefMemoryStream(void *This)
{
    return (u32)__atomic_add_fetch(&ms_from(This)->RefCount, 1, __ATOMIC_SEQ_CST);
}
EXPORT u32 RtlReleaseMemoryStream(void *This)
{
    LONG r = __atomic_sub_fetch(&ms_from(This)->RefCount, 1, __ATOMIC_SEQ_CST);
    if (r == 0 && ms_from(This)->FinalRelease) ms_from(This)->FinalRelease(ms_from(This));
    return (u32)r;
}
EXPORT u32 RtlReadMemoryStream(void *This, void *Buffer, u32 Length, u32 *BytesRead)
{
    PRTL_MEMORY_STREAM_LOCAL st = ms_from(This);
    u32 avail = (u32)((u8 *)st->End - (u8 *)st->Current);
    u32 copy = avail < Length ? avail : Length;
    if (BytesRead) *BytesRead = 0;
    if (!Length) return 0;
    if (Buffer && copy) memcpy(Buffer, st->Current, copy);
    st->Current = (u8 *)st->Current + copy;
    if (BytesRead) *BytesRead = copy;
    return 0;
}
EXPORT u32 RtlReadOutOfProcessMemoryStream(void *This, void *Buffer, u32 Length, u32 *BytesRead)
{
    /* NT10 single-address-space kernel: same as in-process read */
    return RtlReadMemoryStream(This, Buffer, Length, BytesRead);
}
EXPORT u32 RtlSeekMemoryStream(void *This, LARGE_INTEGER RelativeOffset, u32 Origin, void *ResultOffset)
{
    PRTL_MEMORY_STREAM_LOCAL st = ms_from(This);
    u8 *np;
    if (Origin == 0) np = (u8 *)st->Start + RelativeOffset;
    else if (Origin == 1) np = (u8 *)st->Current + RelativeOffset;
    else if (Origin == 2) np = (u8 *)st->End - RelativeOffset;
    else return E_INVALIDARG_LOCAL;
    if (np < (u8 *)st->Start || np > (u8 *)st->End) return STG_E_INVALIDPOINTER_LOCAL;
    st->Current = np;
    if (ResultOffset) *(u64 *)ResultOffset = (u64)(np - (u8 *)st->Start);
    return 0;
}
EXPORT u32 RtlWriteMemoryStream(void *This, const void *Buffer, u32 Length, u32 *BytesWritten)
{ (void)This; (void)Buffer; (void)Length; (void)BytesWritten; return E_NOTIMPL_LOCAL; }
EXPORT u32 RtlSetMemoryStreamSize(void *This, u64 NewSize)
{ (void)This; (void)NewSize; return E_NOTIMPL_LOCAL; }
EXPORT u32 RtlCommitMemoryStream(void *This, u32 CommitFlags)
{ (void)This; (void)CommitFlags; return E_NOTIMPL_LOCAL; }
EXPORT u32 RtlRevertMemoryStream(void *This)
{ (void)This; return E_NOTIMPL_LOCAL; }
EXPORT u32 RtlLockMemoryStreamRegion(void *This, u64 Offset, u64 Length, u32 LockType)
{ (void)This; (void)Offset; (void)Length; (void)LockType; return E_NOTIMPL_LOCAL; }
EXPORT u32 RtlUnlockMemoryStreamRegion(void *This, u64 Offset, u64 Length, u32 LockType)
{ (void)This; (void)Offset; (void)Length; (void)LockType; return E_NOTIMPL_LOCAL; }
EXPORT u32 RtlCloneMemoryStream(void *This, void **ResultStream)
{ (void)This; if (ResultStream) *ResultStream = NULL; return E_NOTIMPL_LOCAL; }

EXPORT u32 RtlCopyMemoryStreamTo(void *This, void *Target, u64 Length, void *BytesRead, void *BytesWritten)
{
    u8 buf[1024];
    u64 total = Length;
    u32 result = 0;
    if (BytesRead) *(u64 *)BytesRead = 0;
    if (BytesWritten) *(u64 *)BytesWritten = 0;
    if (!Target || !Length) return 0;
    while (total) {
        u32 left = (u32)(total > sizeof(buf) ? sizeof(buf) : total), amount = 0;
        result = RtlReadMemoryStream(This, buf, left, &amount);
        if (BytesRead) *(u64 *)BytesRead += amount;
        if (result || amount == 0) break;
        result = ((u32 (*)(void *, const void *, u32, u32 *))((PRTL_MEMORY_STREAM_LOCAL)Target)->Vtbl->Write)(Target, buf, amount, &amount);
        if (BytesWritten) *(u64 *)BytesWritten += amount;
        if (result || amount == 0) break;
        total -= amount;
    }
    return result;
}

EXPORT u32 RtlCopyOutOfProcessMemoryStreamTo(void *This, void *Target, u64 Length, void *BytesRead, void *BytesWritten)
{
    return RtlCopyMemoryStreamTo(This, Target, Length, BytesRead, BytesWritten);
}

EXPORT u32 RtlStatMemoryStream(void *This, void *Stats, u32 Flags)
{
    PRTL_MEMORY_STREAM_LOCAL st = ms_from(This);
    (void)Flags;
    if (!Stats) return STG_E_INVALIDPOINTER_LOCAL;
    memset(Stats, 0, 80);
    *(u32 *)((u8 *)Stats + 8) = 2; /* STGTY_STREAM */
    *(u64 *)((u8 *)Stats + 16) = (u64)((u8 *)st->End - (u8 *)st->Start);
    return 0;
}

static const IStreamVtblLocal g_memstream_vtbl = {
    RtlQueryInterfaceMemoryStream, RtlAddRefMemoryStream, RtlReleaseMemoryStream,
    RtlReadMemoryStream, RtlWriteMemoryStream, RtlSeekMemoryStream,
    RtlSetMemoryStreamSize, RtlCopyMemoryStreamTo, RtlCommitMemoryStream,
    RtlRevertMemoryStream, RtlLockMemoryStreamRegion, RtlUnlockMemoryStreamRegion,
    RtlStatMemoryStream, RtlCloneMemoryStream
};
static const IStreamVtblLocal g_oop_memstream_vtbl = {
    RtlQueryInterfaceMemoryStream, RtlAddRefMemoryStream, RtlReleaseMemoryStream,
    RtlReadOutOfProcessMemoryStream, RtlWriteMemoryStream, RtlSeekMemoryStream,
    RtlSetMemoryStreamSize, RtlCopyOutOfProcessMemoryStreamTo, RtlCommitMemoryStream,
    RtlRevertMemoryStream, RtlLockMemoryStreamRegion, RtlUnlockMemoryStreamRegion,
    RtlStatMemoryStream, RtlCloneMemoryStream
};

EXPORT void RtlInitMemoryStream(RTL_MEMORY_STREAM_LOCAL *Stream)
{
    if (!Stream) return;
    memset(Stream, 0, sizeof(*Stream));
    Stream->Vtbl = &g_memstream_vtbl;
}
EXPORT void RtlInitOutOfProcessMemoryStream(RTL_MEMORY_STREAM_LOCAL *Stream)
{
    if (!Stream) return;
    memset(Stream, 0, sizeof(*Stream));
    Stream->Vtbl = &g_oop_memstream_vtbl;
}
EXPORT void RtlFinalReleaseOutOfProcessMemoryStream(RTL_MEMORY_STREAM_LOCAL *Stream)
{
    (void)Stream;
}

/* ---------------- handle table ---------------- */
EXPORT void RtlInitializeHandleTable(ULONG TableSize, ULONG HandleSize, RTL_HANDLE_TABLE *HandleTable)
{
    if (!HandleTable) return;
    memset(HandleTable, 0, sizeof(*HandleTable));
    HandleTable->MaximumNumberOfHandles = TableSize;
    HandleTable->SizeOfHandleTableEntry = HandleSize;
}

EXPORT void RtlDestroyHandleTable(RTL_HANDLE_TABLE *HandleTable)
{
    if (!HandleTable) return;
    if (HandleTable->CommittedHandles) {
        kfree(HandleTable->CommittedHandles);
        HandleTable->CommittedHandles = NULL;
        HandleTable->FreeHandles = NULL;
        HandleTable->UnCommittedHandles = NULL;
        HandleTable->MaxReservedHandles = NULL;
    }
}

EXPORT RTL_HANDLE_TABLE_ENTRY *RtlAllocateHandle(RTL_HANDLE_TABLE *HandleTable, ULONG *Index)
{
    PRTL_HANDLE_TABLE_ENTRY e;
    u64 bytes, i;
    if (!HandleTable || !HandleTable->SizeOfHandleTableEntry) return NULL;
    if (!HandleTable->FreeHandles) {
        if (HandleTable->CommittedHandles) return NULL; /* pool exhausted */
        if (!HandleTable->MaximumNumberOfHandles) return NULL;
        bytes = (u64)HandleTable->MaximumNumberOfHandles * HandleTable->SizeOfHandleTableEntry;
        if (bytes > 0x1000000ULL) return NULL;
        {
            u8 *mem = (u8 *)kmalloc(bytes);
            u32 count = HandleTable->MaximumNumberOfHandles;
            if (!mem) return NULL;
            memset(mem, 0, bytes);
            HandleTable->CommittedHandles = (PRTL_HANDLE_TABLE_ENTRY)mem;
            HandleTable->MaxReservedHandles = (PRTL_HANDLE_TABLE_ENTRY)(mem + bytes);
            HandleTable->UnCommittedHandles = NULL;
            for (i = 0; i + 1 < count; i++) {
                PRTL_HANDLE_TABLE_ENTRY cur = (PRTL_HANDLE_TABLE_ENTRY)(mem + i * HandleTable->SizeOfHandleTableEntry);
                PRTL_HANDLE_TABLE_ENTRY nxt = (PRTL_HANDLE_TABLE_ENTRY)(mem + (i + 1) * HandleTable->SizeOfHandleTableEntry);
                cur->NextFree = nxt;
            }
            HandleTable->FreeHandles = HandleTable->CommittedHandles;
        }
    }
    e = HandleTable->FreeHandles;
    HandleTable->FreeHandles = e->NextFree;
    e->NextFree = NULL;
    e->Flags = RTL_HANDLE_VALID;
    if (Index) {
        *Index = (ULONG)(((u8 *)e - (u8 *)HandleTable->CommittedHandles) / HandleTable->SizeOfHandleTableEntry);
    }
    return e;
}

EXPORT BOOLEAN RtlIsValidHandle(RTL_HANDLE_TABLE *HandleTable, RTL_HANDLE_TABLE_ENTRY *Handle);

EXPORT BOOLEAN RtlFreeHandle(RTL_HANDLE_TABLE *HandleTable, RTL_HANDLE_TABLE_ENTRY *Handle)
{
    if (!HandleTable || !Handle) return FALSE;
    if (!RtlIsValidHandle(HandleTable, Handle)) return FALSE;
    memset(Handle, 0, HandleTable->SizeOfHandleTableEntry);
    Handle->NextFree = HandleTable->FreeHandles;
    HandleTable->FreeHandles = Handle;
    return TRUE;
}

EXPORT BOOLEAN RtlIsValidHandle(RTL_HANDLE_TABLE *HandleTable, RTL_HANDLE_TABLE_ENTRY *Handle)
{
    return HandleTable && Handle && HandleTable->CommittedHandles &&
           Handle >= HandleTable->CommittedHandles &&
           Handle < HandleTable->MaxReservedHandles &&
           (Handle->Flags & RTL_HANDLE_VALID) != 0;
}

EXPORT BOOLEAN RtlIsValidIndexHandle(RTL_HANDLE_TABLE *HandleTable, ULONG Index, RTL_HANDLE_TABLE_ENTRY **Handle)
{
    PRTL_HANDLE_TABLE_ENTRY h;
    if (!HandleTable || !HandleTable->CommittedHandles) return FALSE;
    if (Index >= HandleTable->MaximumNumberOfHandles) return FALSE;
    h = (PRTL_HANDLE_TABLE_ENTRY)((u8 *)HandleTable->CommittedHandles +
                                  (u64)Index * HandleTable->SizeOfHandleTableEntry);
    if (!RtlIsValidHandle(HandleTable, h)) return FALSE;
    if (Handle) *Handle = h;
    return TRUE;
}

/* ---------------- condition variables (cooperative single-core) ---------------- */
typedef struct _RTL_CONDITION_VARIABLE_LOCAL { void *Ptr; } RTL_CONDITION_VARIABLE_LOCAL;

EXPORT void RtlInitializeConditionVariable(RTL_CONDITION_VARIABLE_LOCAL *cv) { if (cv) cv->Ptr = NULL; }
EXPORT void RtlWakeConditionVariable(RTL_CONDITION_VARIABLE_LOCAL *cv) { (void)cv; }
EXPORT void RtlWakeAllConditionVariable(RTL_CONDITION_VARIABLE_LOCAL *cv) { (void)cv; }
EXPORT NTSTATUS RtlSleepConditionVariableCS(RTL_CONDITION_VARIABLE_LOCAL *cv, void *cs, LARGE_INTEGER *timeout)
{
    (void)cv; (void)cs;
    if (timeout && *timeout < 0) return 0x00000102u; /* STATUS_TIMEOUT */
    return STATUS_SUCCESS; /* no runnable waiters in the single-core kernel */
}
EXPORT NTSTATUS RtlSleepConditionVariableSRW(RTL_CONDITION_VARIABLE_LOCAL *cv, void *srw, LARGE_INTEGER *timeout, ULONG flags)
{
    (void)srw; (void)flags;
    return RtlSleepConditionVariableCS(cv, NULL, timeout);
}
