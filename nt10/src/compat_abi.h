/* compat_abi.h — clean-room NT ABI types used by NT10 compatibility exports */
#ifndef NT10_COMPAT_ABI_H
#define NT10_COMPAT_ABI_H
#include "nt10.h"

typedef unsigned short USHORT;
typedef unsigned int ULONG;
typedef int LONG;
typedef int i32;
typedef unsigned char BOOLEAN;
typedef unsigned long long ULONGLONG;
typedef long long LONGLONG;
typedef unsigned long long ULONG_PTR;
typedef unsigned int UINT;
typedef unsigned int DWORD;
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef unsigned short WCHAR;
typedef WCHAR *PWSTR;
typedef char *PSTR;
typedef void *HANDLE;
typedef long long LARGE_INTEGER;
typedef unsigned long long ULARGE_INTEGER;

#define NT_SUCCESS(s) (((long long)(s)) >= 0)
#define STATUS_SUCCESS           0x00000000u
#define STATUS_NOT_IMPLEMENTED   0xC0000002u
#define STATUS_INVALID_INFO_CLASS 0xC0000003u
#define STATUS_INVALID_PARAMETER 0xC000000Du
#define STATUS_PENDING           0x00000103u
#define STATUS_INVALID_HANDLE    0xC0000008u
#define STATUS_BUFFER_TOO_SMALL  0xC0000023u
#define STATUS_INFO_LENGTH_MISMATCH 0xC0000004u
#define STATUS_NOT_FOUND         0xC0000225u
#define STATUS_NOT_SUPPORTED     0xC00000BBu
#define STATUS_ACCESS_DENIED     0xC0000022u
#define STATUS_INSUFFICIENT_RESOURCES 0xC000009Au
#define STATUS_UNSUCCESSFUL      0xC0000001u

typedef struct { USHORT Length; USHORT MaximumLength; ULONG _pad; WCHAR *Buffer; } UNICODE_STRING;
typedef struct { USHORT Length; USHORT MaximumLength; ULONG _pad; char *Buffer; } ANSI_STRING;
typedef ANSI_STRING STRING;
typedef struct { USHORT Length; USHORT MaximumLength; ULONG _pad; char *Buffer; } UTF8_STRING;

typedef struct { ULONG LowPart; LONG HighPart; } LUID;
typedef struct { LUID LowPart; LUID HighPart; } LUID_AND_ATTRIBUTES;
typedef struct { ULONG Data1; USHORT Data2; USHORT Data3; BYTE Data4[8]; } GUID;
typedef struct { short Year, Month, Day, Hour, Minute, Second, Milliseconds, Weekday; } TIME_FIELDS;
typedef struct { int dummy; } RTL_BITMAP;
typedef struct { ULONG SizeOfBitMap; ULONG _pad; ULONG *Buffer; } TN10_BITMAP;

typedef struct { BYTE Revision; BYTE SubAuthorityCount; BYTE IdentifierAuthority[6]; ULONG SubAuthority[1]; } SID;
typedef struct { BYTE AceType; BYTE AceFlags; USHORT AceSize; } ACE_HEADER;
typedef struct { BYTE AclRevision; BYTE Sbz1; USHORT AclSize; USHORT AceCount; USHORT Sbz2; } ACL;
typedef struct { BYTE Revision; BYTE Sbz1; USHORT Control; void *Owner; void *Group; void *Sacl; void *Dacl; } SECURITY_DESCRIPTOR;

static inline u16 t_rd16(const void *p) { return *(const volatile u16 *)p; }
static inline u32 t_rd32(const void *p) { return *(const volatile u32 *)p; }
static inline u64 t_rd64(const void *p) { return *(const volatile u64 *)p; }
static inline void t_wr16(void *p, u16 v) { *(volatile u16 *)p = v; }
static inline void t_wr32(void *p, u32 v) { *(volatile u32 *)p = v; }
static inline void t_wr64(void *p, u64 v) { *(volatile u64 *)p = v; }

static inline u32 t_ascii_lower(u32 c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static inline u32 t_unicode_lower(u32 c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static inline u32 t_unicode_upper(u32 c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }

static inline void t_unicode_init(UNICODE_STRING *s, const WCHAR *buf)
{
    u64 n = 0;
    if (!s) return;
    if (buf) while (buf[n]) n++;
    s->Length = (USHORT)(n * 2);
    s->MaximumLength = (USHORT)((n + 1) * 2);
    s->_pad = 0;
    s->Buffer = (WCHAR *)buf;
}

static inline void t_ansi_init(ANSI_STRING *s, const char *buf)
{
    u64 n = 0;
    if (!s) return;
    if (buf) while (buf[n]) n++;
    s->Length = (USHORT)n;
    s->MaximumLength = (USHORT)(n + 1);
    s->_pad = 0;
    s->Buffer = (char *)buf;
}

static inline int t_wcslen16(const WCHAR *s)
{
    int n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

#endif
