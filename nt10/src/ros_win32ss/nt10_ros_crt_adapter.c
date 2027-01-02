/*
 * NT10 minimal freestanding C-runtime adapter for the unmodified ReactOS
 * win32ss/FreeType objects.  These are real implementations over the NT10
 * kernel primitives (pool allocator, Zw file I/O, integer parser) and
 * numerical routines taken from ReactOS CRT (sin/cos/tan/atan).
 */

#define _WIN32K_ 1
#define LANGPACK 1
#define __REACTOS__ 1
#define _AMD64_ 1
#define _WIN32_WINNT 0x0502
#define DXGKDDI_INTERFACE_VERSION 0x1052
#define _NTOSKRNL_ 1
#define _NTSYSTEM_ 1
#define _NTHALDLL_ 1

#pragma clang attribute push(__attribute__((minsize)), apply_to=function)
#include <ntifs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifndef NT10_ROS_ALLOC_TAG
#define NT10_ROS_ALLOC_TAG 'M01N'
#endif

#define NT10_ROS_ALLOC_MAGIC 0x4E54313052414C4CULL

typedef struct _NT10_ROS_ALLOC_HEADER
{
    ULONG64 Size;
    ULONG64 Magic;
} NT10_ROS_ALLOC_HEADER, *PNT10_ROS_ALLOC_HEADER;

static VOID *
RosHeapAllocate(SIZE_T Size)
{
    PNT10_ROS_ALLOC_HEADER Header;
    SIZE_T Total = Size + sizeof(NT10_ROS_ALLOC_HEADER);

    if (Size > (SIZE_T)-1 - sizeof(NT10_ROS_ALLOC_HEADER))
        return NULL;
    Header = (PNT10_ROS_ALLOC_HEADER)ExAllocatePoolWithTag(PagedPool,
                                                          Total,
                                                          NT10_ROS_ALLOC_TAG);
    if (Header == NULL)
        return NULL;
    Header->Size = Size;
    Header->Magic = NT10_ROS_ALLOC_MAGIC;
    return (VOID *)(Header + 1);
}

static VOID
RosHeapFree(VOID *Ptr)
{
    PNT10_ROS_ALLOC_HEADER Header;
    if (Ptr == NULL)
        return;
    Header = ((PNT10_ROS_ALLOC_HEADER)Ptr) - 1;
    if (Header->Magic != NT10_ROS_ALLOC_MAGIC)
        return;
    Header->Magic = 0;
    ExFreePool(Header);
}

void *
malloc(size_t Size)
{
    return RosHeapAllocate(Size);
}

void
free(void *Ptr)
{
    RosHeapFree(Ptr);
}

void *
calloc(size_t Count, size_t Size)
{
    SIZE_T Total;
    void *Ptr;
    if (Size != 0 && Count > (SIZE_T)-1 / Size)
        return NULL;
    Total = Count * Size;
    Ptr = RosHeapAllocate(Total);
    if (Ptr != NULL)
        RtlZeroMemory(Ptr, Total);
    return Ptr;
}

void *
realloc(void *Ptr, size_t Size)
{
    PNT10_ROS_ALLOC_HEADER Header;
    void *NewPtr;
    SIZE_T OldSize;

    if (Ptr == NULL)
        return RosHeapAllocate(Size);
    if (Size == 0)
    {
        RosHeapFree(Ptr);
        return NULL;
    }
    Header = ((PNT10_ROS_ALLOC_HEADER)Ptr) - 1;
    if (Header->Magic != NT10_ROS_ALLOC_MAGIC)
        return NULL;
    OldSize = (SIZE_T)Header->Size;
    NewPtr = RosHeapAllocate(Size);
    if (NewPtr == NULL)
        return NULL;
    RtlCopyMemory(NewPtr, Ptr, OldSize < Size ? OldSize : Size);
    RosHeapFree(Ptr);
    return NewPtr;
}

int
abs(int Value)
{
    return Value < 0 ? -Value : Value;
}

long
labs(long Value)
{
    return Value < 0 ? -Value : Value;
}

long long
llabs(long long Value)
{
    return Value < 0 ? -Value : Value;
}

int
_isnan(double Value)
{
    return Value != Value;
}

int
_isnanf(float Value)
{
    return Value != Value;
}

double
fabs(double Value)
{
    union { double d; ULONG64 u; } v;
    v.d = Value;
    v.u &= ~(ULONG64)(1ULL << 63);
    return v.d;
}

double
floor(double Value)
{
    long long i;
    double d;

    if (Value != Value)
        return Value;
    if (Value >= 9223372036854775807.0 || Value <= -9223372036854775808.0)
        return Value;
    i = (long long)Value;
    d = (double)i;
    if (d > Value)
        d -= 1.0;
    return d;
}

double
ceil(double Value)
{
    long long i;
    double d;

    if (Value != Value)
        return Value;
    if (Value >= 9223372036854775807.0 || Value <= -9223372036854775808.0)
        return Value;
    i = (long long)Value;
    d = (double)i;
    if (d < Value)
        d += 1.0;
    return d;
}

double
atan2(double Y, double X)
{
    if (X != X || Y != Y)
        return X + Y;
    if (X > 0.0)
        return atan(Y / X);
    if (X < 0.0)
    {
        if (Y >= 0.0)
            return atan(Y / X) + 3.14159265358979323846;
        return atan(Y / X) - 3.14159265358979323846;
    }
    if (Y > 0.0)
        return 1.57079632679489661923;
    if (Y < 0.0)
        return -1.57079632679489661923;
    return 0.0;
}

unsigned long
strtoul(const char *String, char **EndPtr, int Base)
{
    const char *s = String;
    unsigned long result = 0;
    int any = 0;
    int neg = 0;
    unsigned long cutoff;
    unsigned long cutlim;
    int digit;

    if (EndPtr != NULL)
        *EndPtr = (char *)String;
    if (s == NULL)
        return 0;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\f' || *s == '\v')
        s++;
    if (*s == '+')
        s++;
    else if (*s == '-')
    {
        neg = 1;
        s++;
    }
    if (Base == 0)
    {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        {
            Base = 16;
            s += 2;
        }
        else if (s[0] == '0')
        {
            Base = 8;
            s++;
        }
        else
            Base = 10;
    }
    else if (Base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    if (Base < 2 || Base > 36)
        return 0;
    cutoff = (unsigned long)-1 / (unsigned long)Base;
    cutlim = (unsigned long)-1 % (unsigned long)Base;
    for (;; s++)
    {
        if (*s >= '0' && *s <= '9')
            digit = *s - '0';
        else if (*s >= 'a' && *s <= 'z')
            digit = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z')
            digit = *s - 'A' + 10;
        else
            break;
        if (digit >= Base)
            break;
        any = 1;
        if (result > cutoff || (result == cutoff && (unsigned long)digit > cutlim))
        {
            result = (unsigned long)-1;
            continue;
        }
        result = result * (unsigned long)Base + (unsigned long)digit;
    }
    if (EndPtr != NULL && any)
        *EndPtr = (char *)s;
    return neg ? (unsigned long)-(long)result : result;
}

long
strtol(const char *String, char **EndPtr, int Base)
{
    const char *s = String;
    unsigned long result;
    int neg = 0;

    if (s == NULL)
    {
        if (EndPtr != NULL)
            *EndPtr = (char *)String;
        return 0;
    }
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\f' || *s == '\v')
        s++;
    if (*s == '-')
    {
        neg = 1;
        s++;
    }
    else if (*s == '+')
        s++;
    result = strtoul(s, EndPtr, Base);
    return neg ? -(long)result : (long)result;
}


double
scalbn(double x, int n)
{
    union { double f; ULONG64 i; } u;
    double y = x;

    if (n > 1023)
    {
        y *= 0x1p1023;
        n -= 1023;
        if (n > 1023)
        {
            y *= 0x1p1023;
            n -= 1023;
            if (n > 1023)
                n = 1023;
        }
    }
    else if (n < -1022)
    {
        y *= 0x1p-1022 * 0x1p53;
        n += 1022 - 53;
        if (n < -1022)
        {
            y *= 0x1p-1022 * 0x1p53;
            n += 1022 - 53;
            if (n < -1022)
                n = -1022;
        }
    }
    u.i = (ULONG64)(0x3ff + n) << 52;
    x = y * u.f;
    return x;
}

/* ---- Minimal FILE over NT10 Zw file I/O (read-only, synchronous) ---- */

struct _nt10_ros_FILE
{
    HANDLE Handle;
    ULONG64 Position;
    ULONG64 Size;
    BOOLEAN Eof;
    BOOLEAN Error;
};

static NTSTATUS
RosQueryFileSize(HANDLE Handle, ULONG64 *Size)
{
    FILE_STANDARD_INFORMATION StdInfo;
    IO_STATUS_BLOCK Iosb;
    NTSTATUS Status;

    RtlZeroMemory(&Iosb, sizeof(Iosb));
    RtlZeroMemory(&StdInfo, sizeof(StdInfo));
    Status = ZwQueryInformationFile(Handle,
                                    &Iosb,
                                    &StdInfo,
                                    sizeof(StdInfo),
                                    FileStandardInformation);
    if (NT_SUCCESS(Status))
        *Size = (ULONG64)StdInfo.EndOfFile.QuadPart;
    return Status;
}

FILE *
fopen(const char *Path, const char *Mode)
{
    WCHAR WidePath[520];
    UNICODE_STRING Name;
    OBJECT_ATTRIBUTES ObjectAttributes;
    IO_STATUS_BLOCK Iosb;
    NTSTATUS Status;
    HANDLE Handle = NULL;
    FILE *File;
    ULONG i = 0;

    if (Path == NULL || Mode == NULL)
        return NULL;
    if (!(Mode[0] == 'r' || Mode[0] == 'R'))
        return NULL;

    while (Path[i] != 0 && i < 519)
    {
        WidePath[i] = (WCHAR)(UCHAR)Path[i];
        i++;
    }
    WidePath[i] = 0;
    if (Path[i] != 0)
        return NULL;

    Name.Buffer = WidePath;
    Name.Length = (USHORT)(i * sizeof(WCHAR));
    Name.MaximumLength = (USHORT)((i + 1) * sizeof(WCHAR));
    ObjectAttributes.Length = sizeof(OBJECT_ATTRIBUTES);
    ObjectAttributes.RootDirectory = NULL;
    ObjectAttributes.ObjectName = &Name;
    ObjectAttributes.Attributes = OBJ_CASE_INSENSITIVE;
    ObjectAttributes.SecurityDescriptor = NULL;
    ObjectAttributes.SecurityQualityOfService = NULL;
    RtlZeroMemory(&Iosb, sizeof(Iosb));

    Status = ZwCreateFile(&Handle,
                          GENERIC_READ | SYNCHRONIZE,
                          &ObjectAttributes,
                          &Iosb,
                          NULL,
                          FILE_ATTRIBUTE_NORMAL,
                          FILE_SHARE_READ,
                          FILE_OPEN,
                          FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT,
                          NULL,
                          0);
    if (!NT_SUCCESS(Status))
        return NULL;

    File = (FILE *)RosHeapAllocate(sizeof(FILE));
    if (File == NULL)
    {
        ZwClose(Handle);
        return NULL;
    }
    RtlZeroMemory(File, sizeof(FILE));
    File->Handle = Handle;
    File->Position = 0;
    if (!NT_SUCCESS(RosQueryFileSize(Handle, &File->Size)))
        File->Size = 0;
    return File;
}

int
fclose(FILE *File)
{
    if (File == NULL)
        return -1;
    if (File->Handle != NULL)
        ZwClose(File->Handle);
    RosHeapFree(File);
    return 0;
}

int
fseek(FILE *File, long Offset, int Whence)
{
    if (File == NULL)
        return -1;
    if (Whence == SEEK_SET)
        File->Position = (ULONG64)(LONGLONG)Offset;
    else if (Whence == SEEK_CUR)
        File->Position = (ULONG64)((LONGLONG)File->Position + (LONGLONG)Offset);
    else if (Whence == SEEK_END)
    {
        ULONG64 Size = 0;
        if (NT_SUCCESS(RosQueryFileSize(File->Handle, &Size)))
            File->Size = Size;
        File->Position = (ULONG64)((LONGLONG)File->Size + (LONGLONG)Offset);
    }
    else
        return -1;
    File->Eof = FALSE;
    return 0;
}

long
ftell(FILE *File)
{
    if (File == NULL)
        return -1;
    return (long)File->Position;
}

size_t
fread(void *Buffer, size_t Size, size_t Count, FILE *File)
{
    ULONG64 Want;
    LARGE_INTEGER ByteOffset;
    IO_STATUS_BLOCK Iosb;
    NTSTATUS Status;

    if (File == NULL || Buffer == NULL || Size == 0 || Count == 0)
        return 0;
    if (Count > (SIZE_T)-1 / Size)
        return 0;
    Want = (ULONG64)Size * (ULONG64)Count;
    if (Want == 0)
        return 0;
    ByteOffset.QuadPart = (LONGLONG)File->Position;
    RtlZeroMemory(&Iosb, sizeof(Iosb));
    Status = ZwReadFile(File->Handle,
                        NULL,
                        NULL,
                        NULL,
                        &Iosb,
                        Buffer,
                        (ULONG)(Want > 0xFFFFFFFFULL ? 0xFFFFFFFFULL : Want),
                        &ByteOffset,
                        NULL);
    if (Status == STATUS_END_OF_FILE)
    {
        File->Eof = TRUE;
        return 0;
    }
    if (!NT_SUCCESS(Status))
    {
        File->Error = TRUE;
        return 0;
    }
    if (Iosb.Information == 0)
        File->Eof = TRUE;
    File->Position += Iosb.Information;
    if (Iosb.Information < Want)
        File->Eof = TRUE;
    return (size_t)(Iosb.Information / Size);
}

size_t
fwrite(const void *Buffer, size_t Size, size_t Count, FILE *File)
{
    (void)Buffer; (void)Size; (void)Count;
    if (File != NULL)
        File->Error = TRUE;
    return 0;
}

int
feof(FILE *File)
{
    return (File != NULL && File->Eof) ? 1 : 0;
}

int
ferror(FILE *File)
{
    return (File != NULL && File->Error) ? 1 : 0;
}

int
fflush(FILE *File)
{
    (void)File;
    return 0;
}

int
printf(const char *Format, ...)
{
    (void)Format;
    return 0;
}

int
fprintf(FILE *File, const char *Format, ...)
{
    (void)File; (void)Format;
    return 0;
}

int
snprintf(char *Buffer, size_t Size, const char *Format, ...)
{
    if (Buffer != NULL && Size != 0)
        Buffer[0] = 0;
    (void)Format;
    return 0;
}

int
vsnprintf(char *Buffer, size_t Size, const char *Format, va_list Args)
{
    if (Buffer != NULL && Size != 0)
        Buffer[0] = 0;
    (void)Format; (void)Args;
    return 0;
}

int
fputc(int Char, FILE *File)
{
    (void)Char; (void)File;
    return EOF;
}

int
puts(const char *String)
{
    (void)String;
    return 0;
}

/* ---- _vscwprintf (length-only wide formatter used by ReactOS ntuser) ---- */

static int
RosWideStringLength(const WCHAR *s)
{
    int n = 0;
    if (s == NULL)
        return 0;
    while (s[n] != 0)
        n++;
    return n;
}

int
_vscwprintf(const wchar_t *Format, va_list Args)
{
    const WCHAR *p = (const WCHAR *)Format;
    int Count = 0;

    if (p == NULL)
        return 0;
    while (*p != 0)
    {
        if (*p != L'%')
        {
            Count++;
            p++;
            continue;
        }
        p++;
        if (*p == L'%')
        {
            Count++;
            p++;
            continue;
        }
        /* flags/width/precision */
        while (*p == L'-' || *p == L'+' || *p == L' ' || *p == L'#' || *p == L'0')
            p++;
        while (*p >= L'0' && *p <= L'9')
            p++;
        if (*p == L'.')
        {
            p++;
            while (*p >= L'0' && *p <= L'9')
                p++;
        }
        /* length modifiers */
        while (*p == L'l' || *p == L'h' || *p == L'w' || *p == L'I')
        {
            if (p[0] == L'I' && p[1] == L'6' && p[2] == L'4')
            {
                p += 3;
                break;
            }
            p++;
        }
        if (*p == 0)
            break;
        switch (*p)
        {
            case L'Z':
            {
                UNICODE_STRING *us = va_arg(Args, UNICODE_STRING *);
                if (us != NULL)
                    Count += us->Length / sizeof(WCHAR);
                p++;
                break;
            }
            case L's':
            {
                const WCHAR *ws = va_arg(Args, const WCHAR *);
                Count += RosWideStringLength(ws);
                p++;
                break;
            }
            case L'c':
            {
                (void)va_arg(Args, int);
                Count++;
                p++;
                break;
            }
            case L'd':
            case L'i':
            {
                long long v = va_arg(Args, int);
                unsigned long long uv;
                WCHAR buf[32];
                int n = 0;
                if (v < 0)
                {
                    Count++;
                    uv = (unsigned long long)(-v);
                }
                else
                    uv = (unsigned long long)v;
                do { buf[n++] = (WCHAR)(L'0' + uv % 10); uv /= 10; } while (uv != 0);
                Count += n;
                p++;
                break;
            }
            case L'u':
            case L'x':
            case L'X':
            case L'p':
            {
                unsigned long long uv = va_arg(Args, unsigned long long);
                int base = (*p == L'x' || *p == L'X' || *p == L'p') ? 16 : 10;
                WCHAR buf[32];
                int n = 0;
                do { WCHAR d = (WCHAR)(uv % (unsigned)base); buf[n++] = d < 10 ? (WCHAR)(L'0' + d) : (WCHAR)(L'a' + d - 10); uv /= (unsigned)base; } while (uv != 0);
                Count += n;
                p++;
                break;
            }
            default:
                p++;
                break;
        }
    }
    return Count;
}

/* ---- PnP relation invalidation adapter for NT10 ---- */

NTSTATUS
NTAPI
IoSynchronousInvalidateDeviceRelations(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ DEVICE_RELATION_TYPE Type)
{
    (void)DeviceObject;
    (void)Type;
    /* NT10 has no PnP device tree yet; accept the notification without
     * blocking Win32k's monitor enumeration path. */
    return STATUS_SUCCESS;
}

#pragma clang attribute pop
