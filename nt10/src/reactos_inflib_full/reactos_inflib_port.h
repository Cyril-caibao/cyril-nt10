/* reactos_inflib_port.h — NT10 kernel-side compatibility shim for the
 * unmodified ReactOS sdk/lib/inflib .inf parser library (Batch 3 migration).
 * The parser/get/put/ros-generator sources are copied verbatim; only the
 * build-dep header, a local <debug.h> and the NT file-call surface are
 * redirected here (to NT10 RTL and the NT10 I/O manager bridge). */
#ifndef REACTOS_INFLIB_PORT_H
#define REACTOS_INFLIB_PORT_H

#include "nt10.h"

typedef unsigned short USHORT, WORD, WCHAR, LANGID;
typedef const WCHAR *PCWSTR, *LPCWSTR, *PCWCHAR;
typedef WCHAR *PWSTR, *LPWSTR, *PWCHAR;
typedef char CHAR, *PCHAR;
typedef const char *PCSTR;
typedef unsigned char UCHAR, BYTE, BOOLEAN;
typedef unsigned char *PUCHAR;
typedef unsigned int ULONG, UINT, DWORD;
typedef int LONG, INT, BOOL, NTSTATUS, INFSTATUS;
typedef unsigned long long ULONG_PTR, SIZE_T, ULONGLONG, DWORD64;
typedef long long LONGLONG, LONG64, ptrdiff_t;
typedef void VOID;
typedef void *PVOID, *LPVOID, *HANDLE;
typedef HANDLE *PHANDLE;
typedef const void *PCVOID;
typedef ULONG *PULONG, *PUINT;
typedef INT *PINT;
typedef HANDLE *PHANDLE_t;

#define WINAPI
#define NTAPI
#define IN
#define OUT
#define INOUT
#define OPTIONAL
#define TRUE 1
#define FALSE 0
#ifndef NULL
#define NULL ((void *)0)
#endif
#ifndef MAXUSHORT
#define MAXUSHORT 0xFFFFu
#endif
#ifndef MAXULONG
#define MAXULONG 0xFFFFFFFFu
#endif
#define UNREFERENCED_PARAMETER(P) ((void)(P))

#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS ((NTSTATUS)0)
#endif
#ifndef STATUS_NO_MEMORY
#define STATUS_NO_MEMORY ((NTSTATUS)0xC0000017)
#endif
#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif
#ifndef STATUS_INVALID_HANDLE
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xC0000008)
#endif
#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000D)
#endif
#ifndef STATUS_NOT_FOUND
#define STATUS_NOT_FOUND ((NTSTATUS)0xC0000225)
#endif
#ifndef STATUS_BUFFER_OVERFLOW
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005)
#endif
#ifndef STATUS_INSUFFICIENT_RESOURCES
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#endif
#ifndef INF_STATUS_SUCCESS
#define INF_STATUS_SUCCESS STATUS_SUCCESS
#endif
#ifndef INF_STATUS_NO_MEMORY
#define INF_STATUS_NO_MEMORY STATUS_NO_MEMORY
#endif
#ifndef INF_STATUS_INVALID_PARAMETER
#define INF_STATUS_INVALID_PARAMETER STATUS_INVALID_PARAMETER
#endif
#ifndef INF_STATUS_NOT_FOUND
#define INF_STATUS_NOT_FOUND STATUS_NOT_FOUND
#endif
#ifndef INF_STATUS_BUFFER_OVERFLOW
#define INF_STATUS_BUFFER_OVERFLOW STATUS_BUFFER_OVERFLOW
#endif
#ifndef INF_SUCCESS
#define INF_SUCCESS(x) (0 <= (x))
#endif
#define STRFMT "%S"

#define HEAP_GROWABLE 2
#define FILE_SHARE_READ 0x00000001u
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define SYNCHRONIZE 0x00100000u
#define FILE_SYNCHRONOUS_IO_NONALERT 0x00000020u
#define FILE_NON_DIRECTORY_FILE 0x00000040u

#define MAKELANGID(p, s) ((((WORD)(s)) << 10) | (WORD)(p))
#define PRIMARYLANGID(l) ((WORD)((l) & 0x3ff))
#define SUBLANG_NEUTRAL 0
#define LANG_NEUTRAL 0
#define LANG_ENGLISH 9

typedef union _LARGE_INTEGER {
    LONGLONG QuadPart;
    struct { ULONG LowPart; LONG HighPart; } u;
} LARGE_INTEGER, *PLARGE_INTEGER;

typedef struct _UNICODE_STRING {
    USHORT Length;
    USHORT MaximumLength;
    ULONG _pad;
    WCHAR *Buffer;
} UNICODE_STRING, *PUNICODE_STRING, *LPUNICODE_STRING;

typedef struct _IO_STATUS_BLOCK {
    union { NTSTATUS Status; PVOID Pointer; };
    ULONG_PTR Information;
} IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;

typedef struct _OBJECT_ATTRIBUTES {
    ULONG Length;
    ULONG _pad0;
    void *RootDirectory;
    UNICODE_STRING *ObjectName;
    ULONG Attributes;
    ULONG _pad1;
    void *SecurityDescriptor;
    void *SecurityQualityOfService;
} OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;

typedef struct _FILE_STANDARD_INFORMATION {
    LARGE_INTEGER AllocationSize;
    LARGE_INTEGER EndOfFile;
    ULONG NumberOfLinks;
    BOOLEAN DeletePending;
    BOOLEAN Directory;
} FILE_STANDARD_INFORMATION, *PFILE_STANDARD_INFORMATION;

#define FileStandardInformation 5

/* RTL primitives already exported by NT10's kernel */
extern void *RtlAllocateHeap(void *heap, u32 flags, u64 size);
extern u8 RtlFreeHeap(void *heap, u32 flags, void *ptr);
extern void *RtlCreateHeap(u32 flags, void *base, u64 reserve, u64 commit, void *lock, void *params);
extern u64 RtlDestroyHeap(void *heap);
extern BOOLEAN RtlIsTextUnicode(const void *buf, INT len, INT *pf);
extern u32 RtlMultiByteToUnicodeN(WCHAR *dst, u32 dst_bytes, u32 *written, const char *src, u32 src_bytes);
static inline void RtlZeroMemory(void *dst, SIZE_T len) { if (len) memset(dst, 0, (u64)len); }
static inline void RtlCopyMemory(void *dst, const void *src, SIZE_T len) { if (len) memcpy(dst, src, (u64)len); }
static inline void RtlMoveMemory(void *dst, const void *src, SIZE_T len) { if (len) memmove(dst, src, (u64)len); }

#define IS_TEXT_UNICODE_ASCII16 1
#define IS_TEXT_UNICODE_REVERSE_ASCII16 16
#define IS_TEXT_UNICODE_STATISTICS 2
#define IS_TEXT_UNICODE_REVERSE_STATISTICS 32
#define IS_TEXT_UNICODE_CONTROLS 4
#define IS_TEXT_UNICODE_REVERSE_CONTROLS 64
#define IS_TEXT_UNICODE_SIGNATURE 8
#define IS_TEXT_UNICODE_REVERSE_SIGNATURE 128
#define IS_TEXT_UNICODE_ILLEGAL_CHARS 256
#define IS_TEXT_UNICODE_ODD_LENGTH 512
#define IS_TEXT_UNICODE_NULL_BYTES 4096
#define IS_TEXT_UNICODE_UNICODE_MASK 15
#define IS_TEXT_UNICODE_REVERSE_MASK 240
#define IS_TEXT_UNICODE_NOT_UNICODE_MASK 3840
#define IS_TEXT_UNICODE_NOT_ASCII_MASK 61440

/* wine/unicode.h helpers used by infcore.c */
static inline ULONG strlenW(const WCHAR *s) { ULONG n = 0; while (s && s[n]) n++; return n; }
static inline WCHAR *strcpyW(WCHAR *d, const WCHAR *s) { WCHAR *r = d; while ((*d++ = *s++) != 0) { } return r; }
static inline int strcmpiW(const WCHAR *a, const WCHAR *b) { for (;; a++, b++) { WCHAR x = *a, y = *b; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y || !x) return (int)x - (int)y; } }
static inline const WCHAR *strchrW(const WCHAR *s, WCHAR c) { if (!s) return NULL; while (*s) { if (*s == c) return s; s++; } return c ? NULL : s; }
static inline int isspaceW(WCHAR c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }
static inline LONGLONG inflib_wcstoll(const WCHAR *s, WCHAR **end, int base)
{
    const WCHAR *p = s; int neg = 0, any = 0; LONGLONG v = 0;
    if (!p) { if (end) *end = NULL; return 0; }
    while (isspaceW(*p)) p++;
    if (*p == '-') { neg = 1; p++; } else if (*p == '+') p++;
    if (base == 0) {
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { base = 16; p += 2; }
        else if (p[0] == '0') base = 8;
        else base = 10;
    } else if (base == 16 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
    for (;; p++) {
        WCHAR c = *p; int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * base + d; any = 1;
    }
    if (end) *end = (WCHAR *)(any ? p : s);
    return neg ? -v : v;
}
static inline ULONG strtoulW(const WCHAR *s, WCHAR **end, int base) { return (ULONG)inflib_wcstoll(s, end, base); }
static inline LONG strtolW(const WCHAR *s, WCHAR **end, int base) { return (LONG)inflib_wcstoll(s, end, base); }

extern PVOID InfpHeap;
#define MALLOC(Size) RtlAllocateHeap(InfpHeap, 0, (u64)(Size))
#define FREE(Area) RtlFreeHeap(InfpHeap, 0, (Area))
#define ZEROMEMORY(Area, Size) RtlZeroMemory((Area), (Size))
#define MEMCPY(Dest, Src, Size) RtlCopyMemory((Dest), (Src), (Size))

/* Kernel-safe bridges replacing the ROS-side Nt file calls inside the copied
 * infrosgen.c / infrosput.c (implemented in reactos_inflib_adapter.c). */
extern NTSTATUS nt10_inflib_NtOpenFile(PHANDLE FileHandle, ULONG DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
                                       PIO_STATUS_BLOCK IoStatusBlock, ULONG ShareAccess, ULONG OpenOptions);
extern NTSTATUS nt10_inflib_NtQueryInformationFile(HANDLE FileHandle, PIO_STATUS_BLOCK IoStatusBlock,
                                                   PVOID FileInformation, ULONG Length, ULONG FileInformationClass);
extern NTSTATUS nt10_inflib_NtReadFile(HANDLE FileHandle, HANDLE Event, PVOID ApcRoutine, PVOID ApcContext,
                                       PIO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
                                       PLARGE_INTEGER ByteOffset, PVOID Key);
extern NTSTATUS nt10_inflib_NtWriteFile(HANDLE FileHandle, HANDLE Event, PVOID ApcRoutine, PVOID ApcContext,
                                        PIO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
                                        PLARGE_INTEGER ByteOffset, PVOID Key);
extern NTSTATUS nt10_inflib_NtClose(HANDLE Handle);
extern void nt10_inflib_InitializeObjectAttributes(POBJECT_ATTRIBUTES oa, UNICODE_STRING *name, ULONG attrs, void *root, void *sd);

#define NtOpenFile nt10_inflib_NtOpenFile
#define NtQueryInformationFile nt10_inflib_NtQueryInformationFile
#define NtReadFile nt10_inflib_NtReadFile
#define NtWriteFile nt10_inflib_NtWriteFile
#define NtClose nt10_inflib_NtClose
#define InitializeObjectAttributes nt10_inflib_InitializeObjectAttributes

#endif /* REACTOS_INFLIB_PORT_H */
