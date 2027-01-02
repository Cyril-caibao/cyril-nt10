/* reactos_fslib_port.h — NT10 kernel-side compatibility shim for the
 * unmodified ReactOS sdk/lib/fslib filesystem helper libraries (Batch 6).
 * Provides the NDK/FMIFS/DDK type surface and routes the NT file APIs used
 * by cdfslib/vfatxlib to the NT10 kernel I/O manager bridge. */
#ifndef REACTOS_FSLIB_PORT_H
#define REACTOS_FSLIB_PORT_H

#include "nt10.h"

typedef unsigned char UCHAR, BYTE, BOOLEAN;
typedef unsigned char *PUCHAR, *PBYTE, *LPBYTE;
typedef unsigned short USHORT, WORD, WCHAR;
typedef unsigned short *PUSHORT, *PWORD, *PWCHAR;
typedef unsigned int ULONG, UINT, DWORD;
typedef unsigned int *PULONG, *PUINT, *PDWORD, *LPDWORD;
typedef int INT, LONG, BOOL, NTSTATUS;
typedef LONG *PLONG, *PINT;
typedef long long LONGLONG, LONG64, INT64;
typedef unsigned long long ULONGLONG, ULONG64, ULONG_PTR, SIZE_T;
typedef unsigned long long size_t, uint64_t, DWORD64, ULONG64_t;
typedef long long ssize_t, off_t, int64_t, time_t;
typedef unsigned char uint8_t;
typedef signed char int8_t;
typedef unsigned short uint16_t;
typedef short int16_t;
typedef unsigned int uint32_t;
typedef int int32_t;
typedef __builtin_va_list va_list;
typedef unsigned short wchar_t;
#define va_start(ap, last) __builtin_va_start(ap, last)
#define va_end(ap) __builtin_va_end(ap)
#ifndef __RELFILE__
#define __RELFILE__ "reactos_fslib"
#endif
#ifndef ALIGN_UP_BY
#define ALIGN_UP_BY(x, a) (((x) + ((a) - 1)) & ~((a) - 1))
#endif
#ifndef FIELD_OFFSET
#define FIELD_OFFSET(type, field) ((ULONG)__builtin_offsetof(type, field))
#endif
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
typedef void VOID;
typedef void *HMODULE;
#ifndef CONTAINING_RECORD
#define CONTAINING_RECORD(address, type, field) \
    ((type *)((unsigned char *)(address) - __builtin_offsetof(type, field)))
#endif
typedef struct _LIST_ENTRY {
    struct _LIST_ENTRY *Flink;
    struct _LIST_ENTRY *Blink;
} LIST_ENTRY, *PLIST_ENTRY;
static inline void InitializeListHead(PLIST_ENTRY Head) {
    Head->Flink = Head;
    Head->Blink = Head;
}
static inline unsigned char IsListEmpty(const LIST_ENTRY *Head) {
    return (unsigned char)(Head->Flink == Head);
}
static inline void InsertTailList(PLIST_ENTRY Head, PLIST_ENTRY Entry) {
    PLIST_ENTRY Blink = Head->Blink;
    Entry->Flink = Head;
    Entry->Blink = Blink;
    Blink->Flink = Entry;
    Head->Blink = Entry;
}
static inline void InsertHeadList(PLIST_ENTRY Head, PLIST_ENTRY Entry) {
    PLIST_ENTRY Flink = Head->Flink;
    Entry->Flink = Flink;
    Entry->Blink = Head;
    Flink->Blink = Entry;
    Head->Flink = Entry;
}
static inline void RemoveEntryList(PLIST_ENTRY Entry) {
    PLIST_ENTRY Blink = Entry->Blink;
    PLIST_ENTRY Flink = Entry->Flink;
    Flink->Blink = Blink;
    Blink->Flink = Flink;
}
typedef void *PVOID, *LPVOID, *HANDLE;
typedef HANDLE *PHANDLE;
typedef const void *PCVOID;
typedef char CHAR, *PCHAR, *LPSTR, *PSTR;
typedef const char *PCCH;
typedef const char *PCSTR, *LPCSTR;
typedef WCHAR *PWSTR, *LPWSTR, *PWCHAR;
typedef const WCHAR *PCWSTR, *LPCWSTR;

#ifndef NULL
#define NULL ((void *)0)
#endif
#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef IN
#define IN
#endif
#ifndef OUT
#define OUT
#endif
#ifndef INOUT
#define INOUT
#endif
#ifndef _In_
#define _In_
#endif
#ifndef _In_opt_
#define _In_opt_
#endif
#ifndef _In_reads_bytes_
#define _In_reads_bytes_(x)
#endif
#ifndef _Out_writes_bytes_
#define _Out_writes_bytes_(x)
#endif
#ifndef _Out_
#define _Out_
#endif
#ifndef DECLSPEC_NORETURN
#define DECLSPEC_NORETURN __attribute__((noreturn))
#endif
#ifndef assert
#define assert(x) ((void)0)
#endif
#ifndef OPTIONAL
#define OPTIONAL
#endif
#ifndef NTAPI
#define NTAPI
#endif
#ifndef WINAPI
#define WINAPI
#endif
#ifndef NTOS_MODE_USER
#define NTOS_MODE_USER
#endif
#ifndef UNREFERENCED_PARAMETER
#define UNREFERENCED_PARAMETER(P) ((void)(P))
#endif
#ifndef UNIMPLEMENTED
#define UNIMPLEMENTED ((void)0)
#endif
#ifndef DPRINT
#define DPRINT(...) ((void)0)
#endif
#ifndef DPRINT1
#define DPRINT1(...) ((void)0)
#endif

#ifndef INT_MAX
#define INT_MAX 0x7fffffff
#endif

#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif
#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS ((NTSTATUS)0)
#endif
#ifndef STATUS_INVALID_HANDLE
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xC0000008)
#endif
#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000D)
#endif
#ifndef STATUS_INVALID_DEVICE_REQUEST
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xC0000010)
#endif
#ifndef STATUS_INSUFFICIENT_RESOURCES
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#endif
#ifndef STATUS_BUFFER_TOO_SMALL
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023)
#endif
#ifndef STATUS_NOT_SUPPORTED
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BB)
#endif
#ifndef STATUS_UNSUCCESSFUL
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xC0000001)
#endif
#ifndef STATUS_OBJECT_NAME_NOT_FOUND
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034)
#endif
#ifndef STATUS_ACCESS_DENIED
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022)
#endif
#ifndef STATUS_DISK_CORRUPT_ERROR
#define STATUS_DISK_CORRUPT_ERROR ((NTSTATUS)0xC0000032)
#endif
#ifndef STATUS_DISK_FULL
#define STATUS_DISK_FULL ((NTSTATUS)0xC000007F)
#endif
#ifndef STATUS_END_OF_FILE
#define STATUS_END_OF_FILE ((NTSTATUS)0xC0000011)
#endif
#ifndef FILE_OPENED
#define FILE_OPENED 1
#define FILE_CREATED 2
#define FILE_OVERWRITTEN 3
#define FILE_SUPERSEDED 4
#endif

/* FILE access/share/open constants. */
#define FILE_READ_DATA        0x0001u
#define FILE_WRITE_DATA       0x0002u
#define FILE_APPEND_DATA      0x0004u
#define FILE_READ_EA          0x0008u
#define FILE_WRITE_EA         0x0010u
#define FILE_EXECUTE          0x0020u
#define FILE_READ_ATTRIBUTES  0x0080u
#define FILE_WRITE_ATTRIBUTES 0x0100u
#define SYNCHRONIZE           0x00100000u
#define FILE_GENERIC_READ     (0x00120089u)
#define FILE_GENERIC_WRITE    (0x00120116u)
#define FILE_GENERIC_EXECUTE  (0x001200A0u)
#define GENERIC_READ          0x80000000u
#define GENERIC_WRITE         0x40000000u
#define FILE_SHARE_READ       0x00000001u
#define FILE_SHARE_WRITE      0x00000002u
#define FILE_SHARE_DELETE     0x00000004u
#define FILE_SYNCHRONOUS_IO_ALERT 0x00000010u
#define FILE_OPEN             1u
#define FILE_CREATE           2u
#define FILE_OPEN_IF          3u
#define FILE_OVERWRITE        4u
#define FILE_OVERWRITE_IF     5u
#define FILE_ATTRIBUTE_NORMAL 0x00000080u
#define OBJ_CASE_INSENSITIVE  0x00000040u
#define FILE_SYNCHRONOUS_IO_NONALERT 0x00000020u

#define FILE_DEVICE_FILE_SYSTEM 0x00000009u
#define FSCTL_LOCK_VOLUME     CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 6, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define FSCTL_UNLOCK_VOLUME     CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 7, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define FSCTL_DISMOUNT_VOLUME     CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 8, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define FSCTL_IS_VOLUME_DIRTY     CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 30, METHOD_BUFFERED, FILE_ANY_ACCESS)

/* IOCTL disk codes (CTL_CODE(FILE_DEVICE_DISK, ...)). */
#define FILE_DEVICE_DISK      0x00000007u
#define METHOD_BUFFERED       0u
#define FILE_ANY_ACCESS       0u
#define FILE_READ_ACCESS      1u
#define CTL_CODE(dev, func, meth, acc) \
    (((dev) << 16) | ((acc) << 14) | ((func) << 2) | (meth))
#define IOCTL_DISK_GET_DRIVE_GEOMETRY \
    CTL_CODE(FILE_DEVICE_DISK, 0x0000, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_DISK_GET_PARTITION_INFO \
    CTL_CODE(FILE_DEVICE_DISK, 0x0001, METHOD_BUFFERED, FILE_READ_ACCESS)
#define IOCTL_DISK_GET_PARTITION_INFO_EX \
    CTL_CODE(FILE_DEVICE_DISK, 0x0012, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_DISK_GET_LENGTH_INFO \
    CTL_CODE(FILE_DEVICE_DISK, 0x0017, METHOD_BUFFERED, FILE_READ_ACCESS)

#define PARTITION_ENTRY_UNUSED 0x00
#define PARTITION_FAT_12 0x01
#define PARTITION_FAT_16 0x04
#define PARTITION_EXTENDED 0x05
#define PARTITION_HUGE 0x06
#define PARTITION_IFS 0x07
#define PARTITION_FAT32 0x0B
#define PARTITION_FAT32_XINT13 0x0C
#define PARTITION_XINT13 0x0E

/* ---- NDK/rtl type surface: all names are prefixed/registered here ---- */
typedef union _LARGE_INTEGER {
    struct { ULONG LowPart; LONG HighPart; };
    struct { ULONG LowPart; LONG HighPart; } u;
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;
typedef union _ULARGE_INTEGER {
    struct { ULONG LowPart; ULONG HighPart; };
    struct { ULONG LowPart; ULONG HighPart; } u;
    ULONGLONG QuadPart;
} ULARGE_INTEGER, *PULARGE_INTEGER;
typedef struct _FILETIME { ULONG dwLowDateTime; ULONG dwHighDateTime; } FILETIME, *PFILETIME, *LPFILETIME;
typedef unsigned int DWORD32;
typedef unsigned long long UINT64;
typedef ULONGLONG *PULONGLONG;
#ifndef ULLONG_MAX
#define ULLONG_MAX (~0ULL)
#endif
#ifndef _byteswap_ulong
#define _byteswap_ulong(x) __builtin_bswap32((unsigned int)(x))
#define _byteswap_ulonglong(x) __builtin_bswap64((unsigned long long)(x))
#define _byteswap_uint64(x) __builtin_bswap64((unsigned long long)(x))
#define _byteswap_ushort(x) __builtin_bswap16((unsigned short)(x))
#endif
typedef LARGE_INTEGER *PLARGE_INTEGER_t;

typedef struct _GUID {
    ULONG Data1;
    USHORT Data2;
    USHORT Data3;
    UCHAR Data4[8];
} GUID, *PGUID;
#define GUID_DEFINED
typedef GUID UUID;
#define UUID_DEFINED

typedef struct _TIME_FIELDS {
    short Year;
    short Month;
    short Day;
    short Hour;
    short Minute;
    short Second;
    short Milliseconds;
    short Weekday;
} TIME_FIELDS, *PTIME_FIELDS;

typedef struct _UNICODE_STRING {
    USHORT Length;
    USHORT MaximumLength;
    ULONG _pad;
    WCHAR *Buffer;
} UNICODE_STRING, *PUNICODE_STRING;

typedef struct _ANSI_STRING {
    USHORT Length;
    USHORT MaximumLength;
    ULONG _pad;
    char *Buffer;
} ANSI_STRING, *PANSI_STRING;
typedef ANSI_STRING STRING, *PSTRING;
typedef ANSI_STRING OEM_STRING, *POEM_STRING;

typedef struct _OBJECT_ATTRIBUTES {
    ULONG Length;
    ULONG _pad0;
    HANDLE RootDirectory;
    UNICODE_STRING *ObjectName;
    ULONG Attributes;
    ULONG _pad1;
    PVOID SecurityDescriptor;
    PVOID SecurityQualityOfService;
} OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;

typedef struct _IO_STATUS_BLOCK {
    NTSTATUS Status;
    ULONG_PTR Information;
} IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;

typedef enum _MEDIA_TYPE {
    Unknown,
    F5_1Pt2_512, F3_1Pt44_512, F3_2Pt88_512, F3_20Pt8_512,
    F3_720_512, F5_360_512, F5_320_512, F5_320_1024,
    F5_180_512, F5_160_512, RemovableMedia, FixedMedia,
    F3_120M_512, F3_640_512, F5_640_512, F5_720_512,
    F3_1Pt2_512, F3_1Pt23_1024, F5_1Pt23_1024,
    F3_128Mb_512, F3_230Mb_512, F8_256_128,
    F3_200Mb_512, F3_240M_512, F3_32M_512
} MEDIA_TYPE, *PMEDIA_TYPE;

typedef struct _GET_LENGTH_INFORMATION {
    LARGE_INTEGER Length;
} GET_LENGTH_INFORMATION, *PGET_LENGTH_INFORMATION;

typedef struct _DISK_GEOMETRY {
    LARGE_INTEGER Cylinders;
    MEDIA_TYPE MediaType;
    DWORD TracksPerCylinder;
    DWORD SectorsPerTrack;
    DWORD BytesPerSector;
} DISK_GEOMETRY, *PDISK_GEOMETRY;

typedef struct _PARTITION_INFORMATION {
    LARGE_INTEGER StartingOffset;
    LARGE_INTEGER PartitionLength;
    DWORD HiddenSectors;
    DWORD PartitionNumber;
    BYTE PartitionType;
    BOOLEAN BootIndicator;
    BOOLEAN RecognizedPartition;
    BOOLEAN RewritePartition;
} PARTITION_INFORMATION, *PPARTITION_INFORMATION;

typedef enum _PARTITION_STYLE {
    PARTITION_STYLE_MBR,
    PARTITION_STYLE_GPT,
    PARTITION_STYLE_RAW
} PARTITION_STYLE;

typedef struct _PARTITION_INFORMATION_MBR {
    BYTE PartitionType;
    BOOLEAN BootIndicator;
    BOOLEAN RecognizedPartition;
    DWORD HiddenSectors;
} PARTITION_INFORMATION_MBR, *PPARTITION_INFORMATION_MBR;

typedef struct _PARTITION_INFORMATION_GPT {
    GUID PartitionType;
    GUID PartitionId;
    DWORD64 Attributes;
    WCHAR Name[36];
} PARTITION_INFORMATION_GPT, *PPARTITION_INFORMATION_GPT;

typedef struct _PARTITION_INFORMATION_EX {
    PARTITION_STYLE PartitionStyle;
    LARGE_INTEGER StartingOffset;
    LARGE_INTEGER PartitionLength;
    DWORD PartitionNumber;
    BOOLEAN RewritePartition;
    union {
        PARTITION_INFORMATION_MBR Mbr;
        PARTITION_INFORMATION_GPT Gpt;
    };
} PARTITION_INFORMATION_EX, *PPARTITION_INFORMATION_EX;

typedef struct _TEXTOUTPUT {
    ULONG Lines;
    PCHAR Output;
} TEXTOUTPUT, *PTEXTOUTPUT;

typedef struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
} tm_t;

/* ---- FMIFS types used by cdfslib / vfatxlib ---- */
typedef enum {
    PROGRESS,
    DONEWITHSTRUCTURE,
    UNKNOWN2, UNKNOWN3, UNKNOWN4, UNKNOWN5,
    INSUFFICIENTRIGHTS,
    FSNOTSUPPORTED,
    VOLUMEINUSE,
    UNKNOWN9, UNKNOWNA, DONE, UNKNOWNC, UNKNOWND,
    OUTPUT, STRUCTUREPROGRESS, CLUSTERSIZETOOSMALL
} CALLBACKCOMMAND;

typedef enum {
    FMIFS_UNKNOWN0, FMIFS_UNKNOWN1, FMIFS_UNKNOWN2, FMIFS_UNKNOWN3,
    FMIFS_UNKNOWN4, FMIFS_UNKNOWN5, FMIFS_UNKNOWN6, FMIFS_UNKNOWN7,
    FMIFS_FLOPPY, FMIFS_UNKNOWN9, FMIFS_UNKNOWN10, FMIFS_REMOVABLE,
    FMIFS_HARDDISK, FMIFS_UNKNOWN13, FMIFS_UNKNOWN14, FMIFS_UNKNOWN15,
    FMIFS_UNKNOWN16, FMIFS_UNKNOWN17, FMIFS_UNKNOWN18, FMIFS_UNKNOWN19,
    FMIFS_UNKNOWN20, FMIFS_UNKNOWN21, FMIFS_UNKNOWN22, FMIFS_UNKNOWN23
} FMIFS_MEDIA_FLAG;

typedef BOOLEAN (NTAPI *PFMIFSCALLBACK)(IN CALLBACKCOMMAND Command,
                                        IN ULONG SubAction,
                                        IN PVOID ActionInfo);

/* ---- btrfslib / WinBtrfs format library NDK surface ---- */
#ifndef FILE_DEVICE_UNKNOWN
#define FILE_DEVICE_UNKNOWN 0x00000022u
#endif
#ifndef FILE_DEVICE_CONTROLLER
#define FILE_DEVICE_CONTROLLER 0x00000004u
#endif
#ifndef FILE_DEVICE_MASS_STORAGE
#define FILE_DEVICE_MASS_STORAGE 0x0000002du
#endif
#ifndef METHOD_IN_DIRECT
#define METHOD_IN_DIRECT 1u
#define METHOD_OUT_DIRECT 2u
#define METHOD_NEITHER 3u
#endif
#ifndef FILE_WRITE_ACCESS
#define FILE_WRITE_ACCESS 2u
#endif
#ifndef POINTER_32
#define POINTER_32
#endif
#ifndef STATUS_BUFFER_OVERFLOW
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005)
#endif
#ifndef STATUS_INVALID_VOLUME_LABEL
#define STATUS_INVALID_VOLUME_LABEL ((NTSTATUS)0xC0000086)
#endif
#ifndef STATUS_INTERNAL_ERROR
#define STATUS_INTERNAL_ERROR ((NTSTATUS)0xC00000E5)
#endif
#ifndef STATUS_PRIVILEGE_NOT_HELD
#define STATUS_PRIVILEGE_NOT_HELD ((NTSTATUS)0xC0000061)
#endif

typedef struct _MOUNTDEV_NAME {
    USHORT NameLength;
    WCHAR Name[1];
} MOUNTDEV_NAME, *PMOUNTDEV_NAME;

#ifndef ATA_FLAGS_DATA_IN
#define ATA_FLAGS_DATA_IN 0x02
#define ATA_FLAGS_DATA_OUT 0x04
#define IDE_COMMAND_IDENTIFY 0xEC
#endif
typedef struct _ATA_PASS_THROUGH_EX {
    USHORT Length;
    USHORT AtaFlags;
    UCHAR PathId;
    UCHAR TargetId;
    UCHAR Lun;
    UCHAR ReservedAsUchar;
    ULONG DataTransferLength;
    ULONG TimeOutValue;
    ULONG ReservedAsUlong;
    ULONG_PTR DataBufferOffset;
    UCHAR PreviousTaskFile[8];
    UCHAR CurrentTaskFile[8];
} ATA_PASS_THROUGH_EX, *PATA_PASS_THROUGH_EX;
typedef struct _IDENTIFY_DEVICE_DATA {
    UCHAR Reserved[434];
    USHORT NominalMediaRotationRate;
    UCHAR Reserved2[76];
} IDENTIFY_DEVICE_DATA, *PIDENTIFY_DEVICE_DATA;
#ifndef IOCTL_ATA_PASS_THROUGH
#define IOCTL_ATA_PASS_THROUGH \
    CTL_CODE(FILE_DEVICE_CONTROLLER, 0x040B, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)
#endif
typedef struct _DEVICE_MANAGE_DATA_SET_ATTRIBUTES {
    ULONG Size;
    ULONG Action;
    ULONG Flags;
    ULONG ParameterBlockOffset;
    ULONG ParameterBlockLength;
    ULONG DataSetRangesOffset;
    ULONG DataSetRangesLength;
} DEVICE_MANAGE_DATA_SET_ATTRIBUTES, *PDEVICE_MANAGE_DATA_SET_ATTRIBUTES;
#ifndef DeviceDsmAction_Trim
#define DeviceDsmAction_Trim 9
#endif
#ifndef DEVICE_DSM_FLAG_ENTIRE_DATA_SET_RANGE
#define DEVICE_DSM_FLAG_ENTIRE_DATA_SET_RANGE 0x00000001u
#endif
#ifndef DEVICE_DSM_FLAG_TRIM_NOT_FS_ALLOCATED
#define DEVICE_DSM_FLAG_TRIM_NOT_FS_ALLOCATED 0x80000000u
#endif
#ifndef IOCTL_STORAGE_MANAGE_DATA_SET_ATTRIBUTES
#define IOCTL_STORAGE_MANAGE_DATA_SET_ATTRIBUTES \
    CTL_CODE(FILE_DEVICE_MASS_STORAGE, 0x0501, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)
#endif
extern u32 RtlRandom(u32 *seed);
extern u32 RtlCompareMemory(const void *a, const void *b, u64 len);
extern u64 wcslen(const WCHAR *s);

/* ---- CRT / RTL prototypes ---- */
extern void *memset(void *d, int c, u64 n);
extern void *memcpy(void *d, const void *s, u64 n);
extern int memcmp(const void *a, const void *b, u64 n);
extern void *RtlAllocateHeap(void *heap, u32 flags, u64 size);
extern u8 RtlFreeHeap(void *heap, u32 flags, void *ptr);
extern void RtlTimeToTimeFields(const void *time, TIME_FIELDS *tf);
extern u64 KeQuerySystemTime(u64 *out);
extern u64 KeQueryPerformanceCounter(u64 *freq);
#define RtlGetProcessHeap() ((void *)(ULONG_PTR)1)
#ifndef HEAP_ZERO_MEMORY
#define HEAP_ZERO_MEMORY 0x00000008u
#endif
extern void RtlZeroMemory(void *dst, u64 len);
extern void RtlCopyMemory(void *dst, const void *src, u64 len);
extern u32 RtlUnicodeStringToAnsiString(ANSI_STRING *dst, const UNICODE_STRING *src, u8 alloc);
extern u8 RtlTimeToSecondsSince1970(const void *time, u32 *secs);
extern u32 UuidCreate(UUID *uuid);
extern u64 strlen(const char *s);
extern int strcmp(const char *a, const char *b);
extern void *memmove(void *d, const void *s, u64 n);
extern char *strcpy(char *d, const char *s);
extern char *strncpy(char *d, const char *s, u64 n);
extern char *strcat(char *d, const char *s);
extern char *strchr(const char *s, int c);
extern char *strrchr(const char *s, int c);
extern int strncmp(const char *a, const char *b, u64 n);
extern int sprintf(char *buf, const char *fmt, ...);
extern int _snprintf(char *buf, u64 n, const char *fmt, ...);
extern int _vsnprintf(char *buf, u64 n, const char *fmt, __builtin_va_list ap);
extern int toupper(int c);
extern int tolower(int c);
extern int islower(int c);
extern int isupper(int c);
extern int isdigit(int c);
extern int isspace(int c);
extern int min(int a, int b);
extern void exit(int code) __attribute__((noreturn));
extern size_t wcstombs(char *dest, const wchar_t *src, size_t n);
extern void *RtlFillMemory(void *dst, u64 len, u8 fill);
extern void RtlFreeOemString(ANSI_STRING *s);
extern u32 RtlUnicodeStringToOemString(ANSI_STRING *dst, const UNICODE_STRING *src, u8 alloc);
extern u32 RtlStringCbPrintfA(char *buf, u64 cb, const char *fmt, ...);
extern void RtlSecondsSince1970ToTime(u32 secs, LARGE_INTEGER *time);
extern time_t time(time_t *t);
extern struct tm *localtime(const time_t *t);
#ifndef ASSERT
#define ASSERT(x) ((void)0)
#endif

/* ---- NT file API redirects to NT10 kernel I/O bridge ---- */
NTSTATUS nt10_fslib_InitializeObjectAttributes(POBJECT_ATTRIBUTES oa,
                                               UNICODE_STRING *name,
                                               ULONG attrs, HANDLE root,
                                               PVOID sd);
NTSTATUS nt10_fslib_NtOpenFile(PHANDLE FileHandle, ULONG DesiredAccess,
                               POBJECT_ATTRIBUTES ObjectAttributes,
                               PIO_STATUS_BLOCK IoStatusBlock,
                               ULONG ShareAccess, ULONG OpenOptions);
NTSTATUS nt10_fslib_NtCreateFile(PHANDLE FileHandle, ULONG DesiredAccess,
                                 POBJECT_ATTRIBUTES ObjectAttributes,
                                 PIO_STATUS_BLOCK IoStatusBlock,
                                 void *AllocationSize, ULONG FileAttributes,
                                 ULONG ShareAccess, ULONG CreateDisposition,
                                 ULONG CreateOptions, PVOID EaBuffer,
                                 ULONG EaLength);
NTSTATUS nt10_fslib_NtReadFile(HANDLE FileHandle, HANDLE Event,
                               PVOID ApcRoutine, PVOID ApcContext,
                               PIO_STATUS_BLOCK IoStatusBlock, PVOID Buffer,
                               ULONG Length, PLARGE_INTEGER ByteOffset,
                               PVOID Key);
NTSTATUS nt10_fslib_NtDeviceIoControlFile(HANDLE FileHandle, HANDLE Event,
                                          PVOID ApcRoutine, PVOID ApcContext,
                                          PIO_STATUS_BLOCK IoStatusBlock,
                                          ULONG IoControlCode, PVOID InputBuffer,
                                          ULONG InputBufferLength,
                                          PVOID OutputBuffer,
                                          ULONG OutputBufferLength);
NTSTATUS nt10_fslib_NtWriteFile(HANDLE FileHandle, HANDLE Event,
                                PVOID ApcRoutine, PVOID ApcContext,
                                PIO_STATUS_BLOCK IoStatusBlock, PVOID Buffer,
                                ULONG Length, PLARGE_INTEGER ByteOffset,
                                PVOID Key);
NTSTATUS nt10_fslib_NtFsControlFile(HANDLE FileHandle, HANDLE Event,
                                    PVOID ApcRoutine, PVOID ApcContext,
                                    PIO_STATUS_BLOCK IoStatusBlock,
                                    ULONG FsControlCode, PVOID InputBuffer,
                                    ULONG InputBufferLength, PVOID OutputBuffer,
                                    ULONG OutputBufferLength);
NTSTATUS nt10_fslib_NtClose(HANDLE Handle);
NTSTATUS nt10_fslib_NtQuerySystemTime(PLARGE_INTEGER SystemTime);
ULONG nt10_fslib_NtGetTickCount(void);
#define NtGetTickCount nt10_fslib_NtGetTickCount
NTSTATUS nt10_fslib_NtTerminateProcess(HANDLE ProcessHandle, ULONG ExitStatus);
#define NtCurrentProcess() ((HANDLE)(ULONG_PTR)-1)
#define NtTerminateProcess nt10_fslib_NtTerminateProcess

#define InitializeObjectAttributes nt10_fslib_InitializeObjectAttributes
#define NtOpenFile nt10_fslib_NtOpenFile
#define NtCreateFile nt10_fslib_NtCreateFile
#define NtReadFile nt10_fslib_NtReadFile
#define NtWriteFile nt10_fslib_NtWriteFile
#define NtDeviceIoControlFile nt10_fslib_NtDeviceIoControlFile
#define NtFsControlFile nt10_fslib_NtFsControlFile
#define NtClose nt10_fslib_NtClose
#define NtQuerySystemTime nt10_fslib_NtQuerySystemTime

#endif
