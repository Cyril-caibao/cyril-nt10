/* reactos_cmlib_port.h — kernel-side compatibility shim for the unmodified
 * ReactOS sdk/lib/cmlib configuration-manager library (Batch 1 migration).
 *
 * This header supplies only the NT type/macro surface that cmlib expects from
 * <ntdef.h>/<ntifs.h>/<wine/unicode.h>/<debug.h>, bound to NT10's own
 * kmalloc/kfree and RTL implementations.  No cmlib algorithm is altered.
 */
#ifndef REACTOS_CMLIB_PORT_H
#define REACTOS_CMLIB_PORT_H

#include "nt10.h"

/* Basic NT types */
typedef unsigned char UCHAR, BOOLEAN, BYTE;
typedef unsigned char *PUCHAR, *PBOOLEAN, *PBYTE;
typedef unsigned short USHORT, WORD, WCHAR;
typedef unsigned short *PUSHORT, *PWORD, *PWCHAR;
typedef const WCHAR *PCWCHAR;
typedef WCHAR *PWSTR, *LPWSTR;
typedef const WCHAR *LPCWSTR;
typedef const WCHAR *PCWSTR;
typedef unsigned int ULONG, UINT, DWORD, HCELL_INDEX, UINT32;
typedef unsigned short UINT16;
typedef unsigned long long UINT64;
typedef int INT32, INT16;
typedef long long INT64;
typedef ULONG *PULONG, *PUINT, *PDWORD, *PHCELL_INDEX;
typedef int LONG, NTSTATUS, INT;
typedef char CCHAR;
typedef LONG *PLONG, *PNTSTATUS, *PINT;
typedef long long LONGLONG, *PLONGLONG;
typedef unsigned long long ULONGLONG, ULONG_PTR, ULONG64, SIZE_T, DWORD_PTR;
typedef ULONGLONG *PULONGLONG, *PULONG_PTR, *PULONG64, *PSIZE_T;
typedef char CHAR, *PCHAR, *PSTR;
typedef const char *PCCHAR, *PCSTR;
typedef void *PVOID, *HANDLE;
typedef const void *PCVOID;
typedef PVOID *PPVOID;
typedef HANDLE *PHANDLE;

/* ReactOS cmlib uses these kernel pointers only as opaque CMHIVE fields. */
typedef PVOID PKTHREAD;
typedef PVOID PKGUARDED_MUTEX;
typedef PVOID PERESOURCE;
typedef PVOID PFILE_OBJECT;
typedef PVOID PKEVENT;
typedef PVOID PWORK_QUEUE_ITEM;
typedef ULONG_PTR EX_PUSH_LOCK;
typedef ULONG_PTR *PEX_PUSH_LOCK;
typedef ULONG_PTR KAFFINITY;

#define NTAPI
#define VOID void
#define IN
#define OUT
#define OPTIONAL
#define DECLSPEC_NORETURN __attribute__((noreturn))
#define ANYSIZE_ARRAY 1
#define UNREFERENCED_PARAMETER(P) ((void)(P))
#define _In_
#define _Out_
#define _Inout_
#define _In_opt_
#define _Out_opt_
#define _Inout_opt_
#define _In_range_(a,b)
#define _Out_range_(a,b)
#define _Ret_maybenull_
#define _Post_writable_byte_size_(x)
#define _Must_inspect_result_
#define _Success_(x)
#define PAGED_CODE() do { } while (0)
#define PAGE_SIZE 0x1000

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef NULL
#define NULL ((void *)0)
#endif
#ifndef MAXUSHORT
#define MAXUSHORT 0xFFFFu
#endif
#ifndef USHORT_MAX
#define USHORT_MAX 0xFFFFu
#endif
#ifndef ULONG_MAX
#define ULONG_MAX 0xFFFFFFFFu
#endif
#ifndef MAXULONG
#define MAXULONG 0xFFFFFFFFu
#endif
#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif
#ifndef C_ASSERT
#define C_ASSERT(expr) typedef char nt10_cmlib_c_assert_[(expr) ? 1 : -1]
#endif
#ifndef FIELD_OFFSET
#define FIELD_OFFSET(type, field) ((LONG)(ULONG_PTR)&(((type *)0)->field))
#endif
#ifndef CONTAINING_RECORD
#define CONTAINING_RECORD(ptr, type, field) \
    ((type *)((PUCHAR)(ptr) - FIELD_OFFSET(type, field)))
#endif
#ifndef min
#define min(a, b) (((a) < (b)) ? (a) : (b))
#endif
#ifndef max
#define max(a, b) (((a) > (b)) ? (a) : (b))
#endif
#ifndef abs
#define abs(x) ((x) < 0 ? -(x) : (x))
#endif
#ifndef RTL_NUMBER_OF
#define RTL_NUMBER_OF(x) (sizeof(x) / sizeof((x)[0]))
#endif
#ifndef ARRAYSIZE
#define ARRAYSIZE(x) RTL_NUMBER_OF(x)
#endif

/* ReactOS version gates used by cmlib: target the WS03SP4 API set used by
 * ReactOS's own kernel build (NTDDI_VERSION == NTDDI_WS03SP4). */
#define NTDDI_WIN2K     0x05000000
#define NTDDI_WINXP     0x05010000
#define NTDDI_WS03      0x05020000
#define NTDDI_WS03SP1   0x05020100
#define NTDDI_WS03SP2   0x05020200
#define NTDDI_WS03SP3   0x05020300
#define NTDDI_WS03SP4   0x05020400
#define NTDDI_WIN6      0x06000000
#define NTDDI_LONGHORN  NTDDI_WIN6
#define NTDDI_VISTA     NTDDI_WIN6
#define NTDDI_WIN7      0x06010000
#define NTDDI_VERSION   NTDDI_WS03SP4

/* NTSTATUS codes used by cmlib */
#define STATUS_SUCCESS                   ((NTSTATUS)0x00000000)
#define STATUS_NOT_IMPLEMENTED           ((NTSTATUS)0xC0000002)
#define STATUS_NO_MEMORY                 ((NTSTATUS)0xC0000017)
#define STATUS_INSUFFICIENT_RESOURCES    ((NTSTATUS)0xC000009A)
#define STATUS_INVALID_PARAMETER         ((NTSTATUS)0xC000000D)
#define STATUS_REGISTRY_CORRUPT          ((NTSTATUS)0xC000014C)
#define STATUS_REGISTRY_IO_FAILED        ((NTSTATUS)0xC000014D)
#define STATUS_NOT_REGISTRY_FILE         ((NTSTATUS)0xC000015C)
#define STATUS_REGISTRY_RECOVERED        ((NTSTATUS)0x40000009)
#define STATUS_BUFFER_TOO_SMALL          ((NTSTATUS)0xC0000023)
#define STATUS_OBJECT_NAME_NOT_FOUND     ((NTSTATUS)0xC0000034)
#define REGISTRY_ERROR                   ((ULONG)0x00000051L)

#define REG_OPTION_VOLATILE              1
#define REG_OPTION_NON_VOLATILE          0
#define OBJ_CASE_INSENSITIVE             0x00000040L
#define OBJ_NAME_PATH_SEPARATOR          ((WCHAR)L'\\')
#define UNICODE_NULL                     ((WCHAR)0)

/* Structures (Windows/ReactOS x64 ABI layouts) */
typedef union _LARGE_INTEGER {
    struct {
        ULONG LowPart;
        LONG HighPart;
    };
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;

typedef struct _UNICODE_STRING {
    USHORT Length;
    USHORT MaximumLength;
    ULONG _pad;
    PWSTR Buffer;
} UNICODE_STRING, *PUNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;

typedef struct _LIST_ENTRY {
    struct _LIST_ENTRY *Flink;
    struct _LIST_ENTRY *Blink;
} LIST_ENTRY, *PLIST_ENTRY;

typedef struct _RTL_BITMAP {
    ULONG SizeOfBitMap;
    ULONG _pad;
    PULONG Buffer;
} RTL_BITMAP, *PRTL_BITMAP;

typedef ULONG SECURITY_DESCRIPTOR_CONTROL, *PSECURITY_DESCRIPTOR_CONTROL;
typedef struct _SECURITY_DESCRIPTOR_RELATIVE {
    UCHAR Revision;
    UCHAR Sbz1;
    SECURITY_DESCRIPTOR_CONTROL Control;
    ULONG Owner;
    ULONG Group;
    ULONG Sacl;
    ULONG Dacl;
} SECURITY_DESCRIPTOR_RELATIVE, *PISECURITY_DESCRIPTOR_RELATIVE;

/* Debugging / tracing: cmlib's traces compile out in the kernel build. */
#define DbgPrint(...) ((void)0)
#define DPRINT(...) ((void)0)
#define DPRINT1(...) ((void)0)
#define ASSERT(x) ((void)0)
#define UNIMPLEMENTED_ONCE do { } while (0)
#define ASSERTMSG(msg, expr) ((void)0)

/* NT10 RTL / kernel primitives linked by this shim. */
extern void RtlInitUnicodeString(PUNICODE_STRING DestinationString, PCWSTR SourceString);
extern LONG RtlCompareUnicodeString(PCUNICODE_STRING String1, PCUNICODE_STRING String2, BOOLEAN CaseInSensitive);
extern WCHAR RtlUpcaseUnicodeChar(WCHAR Source);
extern void RtlInitializeBitMap(RTL_BITMAP *BitMapHeader, PULONG BitMapBuffer, ULONG SizeOfBitMap);
extern ULONG RtlFindSetBits(RTL_BITMAP *BitMapHeader, ULONG NumberToFind, ULONG HintIndex);
extern void RtlSetBits(RTL_BITMAP *BitMapHeader, ULONG StartingIndex, ULONG NumberToSet);
extern void RtlSetAllBits(RTL_BITMAP *BitMapHeader);
extern void RtlClearAllBits(RTL_BITMAP *BitMapHeader);

static inline void RtlMoveMemory(void *dst, const void *src, SIZE_T len)
{
    if (len) memmove(dst, src, len);
}
static inline void RtlCopyMemory(void *dst, const void *src, SIZE_T len)
{
    if (len) memcpy(dst, src, len);
}
static inline void RtlZeroMemory(void *dst, SIZE_T len)
{
    if (len) memset(dst, 0, len);
}

extern void KeQuerySystemTime(PLARGE_INTEGER CurrentTime);
extern void KeBugCheckEx(ULONG BugCheckCode, ULONG_PTR BugCheckParameter1,
                         ULONG_PTR BugCheckParameter2, ULONG_PTR BugCheckParameter3,
                         ULONG_PTR BugCheckParameter4);
extern BOOLEAN IoSetThreadHardErrorMode(BOOLEAN Enable);

/* RtlCheckBit is provided by <ntifs.h> in ReactOS; mirror its bit test on
 * our NT10 RTL_BITMAP layout. */
#define RtlCheckBit(BMH, BP) (((((PLONG)(BMH)->Buffer)[(BP) / 32]) >> ((BP) % 32)) & 0x1)

/* CmpAllocate/CmpFree are documented "implemented by the user of this library"
 * hooks (declared at the end of cmlib.h); implemented in reactos_cmlib_adapter.c. */

#endif /* REACTOS_CMLIB_PORT_H */
