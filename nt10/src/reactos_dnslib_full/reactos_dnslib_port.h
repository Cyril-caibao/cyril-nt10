/* reactos_dnslib_port.h — kernel-side compatibility shim for the unmodified
 * ReactOS sdk/lib/dnslib DNS helper library (Batch 2 migration). */
#ifndef REACTOS_DNSLIB_PORT_H
#define REACTOS_DNSLIB_PORT_H

#include "nt10.h"

typedef unsigned char UCHAR, BYTE, BOOLEAN;
typedef unsigned char *PUCHAR, *PBYTE, *LPBYTE;
typedef unsigned short WORD, USHORT, WCHAR;
typedef unsigned short *PWORD, *PUSHORT, *PWCHAR;
typedef unsigned int DWORD, ULONG, UINT, DNS_STATUS, IP4_ADDRESS;
typedef ULONG *PDWORD, *PULONG, *PUINT;
typedef int INT, LONG, BOOL, NTSTATUS;
typedef LONG *PLONG, *PINT;
typedef long long LONGLONG;
typedef unsigned long long ULONGLONG, ULONG_PTR, SIZE_T, DWORD_PTR;
typedef ULONG_PTR *PULONG_PTR;
typedef SIZE_T *PSIZE_T;
typedef void VOID;
typedef void *PVOID, *LPVOID, *HANDLE, *PVOID64;
typedef const void *PCVOID;
typedef char CHAR, *PCHAR, *LPSTR, *PSTR;
typedef const char *PCSTR, *LPCSTR, *PCCHAR;
typedef WCHAR *PWSTR, *LPWSTR, *PWCHAR;
typedef const WCHAR *PCWSTR, *LPCWSTR, *PCWCHAR;
typedef HANDLE *PHANDLE;
typedef BOOL *PBOOL;
typedef WORD *LPWORD;
typedef DWORD *LPDWORD;
typedef INT *LPINT;

#define WINAPI
#define NTAPI
#define IN
#define OUT
#define INOUT
#define INOUT_OPT
#define OPTIONAL
#define DECLSPEC_NORETURN __attribute__((noreturn))
#define FAR
#define CONST const
#define CALLBACK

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
#ifndef C_ASSERT
#define C_ASSERT(expr) typedef char nt10_dnslib_c_assert_[(expr) ? 1 : -1]
#endif
#ifndef FIELD_OFFSET
#define FIELD_OFFSET(type, field) ((LONG)(ULONG_PTR)&(((type *)0)->field))
#endif
#ifndef CONTAINING_RECORD
#define CONTAINING_RECORD(ptr, type, field) \
    ((type *)((PUCHAR)(ptr) - FIELD_OFFSET(type, field)))
#endif
#ifndef ARRAYSIZE
#define ARRAYSIZE(x) (sizeof(x) / sizeof((x)[0]))
#endif
#ifndef UNREFERENCED_PARAMETER
#define UNREFERENCED_PARAMETER(P) ((void)(P))
#endif

#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((LONG)(Status)) >= 0)
#endif
#define STATUS_SUCCESS 0
#define STATUS_INVALID_PARAMETER ((LONG)0xC000000D)
#define STATUS_BUFFER_TOO_SMALL ((LONG)0xC0000023)

#define NO_ERROR 0
#define ERROR_SUCCESS 0
#define CP_ACP 0
#define ERROR_INVALID_PARAMETER 87
#define ERROR_INVALID_DATA 13
#define ERROR_MORE_DATA 234
#define ERROR_BUFFER_OVERFLOW 111
#define ERROR_OUTOFMEMORY 14
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_INVALID_NAME 123
#define RPC_S_SERVER_UNAVAILABLE 1722
#define WSATRY_AGAIN 11002
#define WSA_INVALID_PARAMETER 10022

#define AF_UNSPEC 0
#define AF_INET 2
#define AF_ATM 22
#define AF_INET6 23
#define PF_INET AF_INET
#define PF_INET6 AF_INET6
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define INET_ADDRSTRLEN 22
#define INET6_ADDRSTRLEN 65
#define DNS_ATMA_MAX_ADDR_LENGTH 20
#define DNS_ADDR_MAX_SOCKADDR_LENGTH 32

#define DNS_TYPE_A 0x0001
#define DNS_TYPE_NS 0x0002
#define DNS_TYPE_CNAME 0x0005
#define DNS_TYPE_PTR 0x000c
#define DNS_TYPE_AAAA 0x001c
#define DNS_TYPE_ATMA 0x0022
#define DNSREC_ANSWER 1
#define DNSREC_AUTHORITY 2
#define DNSREC_ADDITIONAL 3
#define DNS_INFO_NO_RECORDS 0x0000232D
#define DNS_ERROR_RCODE_NAME_ERROR 0x0000232B

#define IpV4Address 3

#define LMEM_FIXED 0x0000
#define LMEM_ZEROINIT 0x0040
#define LPTR (LMEM_FIXED | LMEM_ZEROINIT)

/* Basic Win32 error/TLS shim */
DWORD GetLastError(void);
VOID SetLastError(DWORD dwErrCode);

/* Windows socket address structures (x64 ABI layout) */
typedef struct in_addr {
    union {
        struct { UCHAR s_b1, s_b2, s_b3, s_b4; } S_un_b;
        struct { USHORT s_w1, s_w2; } S_un_w;
        ULONG S_addr;
    } S_un;
} IN_ADDR, *PIN_ADDR, *LPIN_ADDR;

typedef struct in6_addr {
    union {
        UCHAR Byte[16];
        USHORT Word[8];
    } u;
} IN6_ADDR, *PIN6_ADDR, *LPIN6_ADDR, IP6_ADDRESS, *PIP6_ADDRESS;

typedef struct sockaddr {
    USHORT sa_family;
    CHAR sa_data[14];
} SOCKADDR, *PSOCKADDR;

typedef struct sockaddr_in {
    USHORT sin_family;
    USHORT sin_port;
    IN_ADDR sin_addr;
    CHAR sin_zero[8];
} SOCKADDR_IN, *PSOCKADDR_IN, *LPSOCKADDR_IN;

typedef struct sockaddr_in6 {
    USHORT sin6_family;
    USHORT sin6_port;
    ULONG sin6_flowinfo;
    IN6_ADDR sin6_addr;
    ULONG sin6_scope_id;
} SOCKADDR_IN6, *PSOCKADDR_IN6, *LPSOCKADDR_IN6;

#define ATM_ADDR_SIZE 20
typedef struct {
    DWORD AddressType;
    DWORD NumofDigits;
    UCHAR Addr[ATM_ADDR_SIZE];
} ATM_ADDRESS;

typedef struct sockaddr_atm {
    USHORT satm_family;
    ATM_ADDRESS satm_number;
    UCHAR _satm_pad[144];
} SOCKADDR_ATM, *PSOCKADDR_ATM;

typedef struct hostent {
    CHAR *h_name;
    CHAR **h_aliases;
    short h_addrtype;
    short h_length;
    CHAR **h_addr_list;
} HOSTENT, *PHOSTENT, *LPHOSTENT;

typedef struct wsabuf {
    ULONG len;
    CHAR *buf;
} WSABUF, *LPWSABUF;

typedef struct _DNS_RECORD_FLAGS {
    DWORD Section:2;
    DWORD Delete:1;
    DWORD CharSet:2;
    DWORD Unused:3;
    DWORD Reserved:24;
} DNS_RECORD_FLAGS;

typedef struct { DWORD IpAddress; } DNS_A_DATA, *PDNS_A_DATA;
typedef struct { IP6_ADDRESS Ip6Address; } DNS_AAAA_DATA, *PDNS_AAAA_DATA;
typedef struct { BYTE AddressType; BYTE Address[DNS_ATMA_MAX_ADDR_LENGTH]; } DNS_ATMA_DATA, *PDNS_ATMA_DATA;

typedef struct _DnsRecordW {
    struct _DnsRecordW *pNext;
    LPWSTR pName;
    WORD wType;
    WORD wDataLength;
    union {
        DWORD DW;
        DNS_RECORD_FLAGS S;
    } Flags;
    DWORD dwTtl;
    DWORD dwReserved;
    union {
        DNS_A_DATA A;
        DNS_AAAA_DATA AAAA, Aaaa;
        DNS_ATMA_DATA ATMA, Atma;
    } Data;
} DNS_RECORDW, *PDNS_RECORDW;
#define DNS_RECORD DNS_RECORDW
#define PDNS_RECORD PDNS_RECORDW

typedef enum {
    DnsConfigPrimaryDomainName_W,
    DnsConfigPrimaryDomainName_A,
    DnsConfigPrimaryDomainName_UTF8,
    DnsConfigAdapterDomainName_W,
    DnsConfigAdapterDomainName_A,
    DnsConfigAdapterDomainName_UTF8,
    DnsConfigDnsServerList,
    DnsConfigSearchList,
    DnsConfigAdapterInfo,
    DnsConfigPrimaryHostNameRegistrationEnabled,
    DnsConfigAdapterHostNameRegistrationEnabled,
    DnsConfigAddressRegistrationMaxCount,
    DnsConfigHostName_W,
    DnsConfigHostName_A,
    DnsConfigHostName_UTF8,
    DnsConfigFullHostName_W,
    DnsConfigFullHostName_A,
    DnsConfigFullHostName_UTF8
} DNS_CONFIG_TYPE;

typedef enum {
    DnsFreeFlat = 0,
    DnsFreeRecordList,
    DnsFreeParsedMessageFields
} DNS_FREE_TYPE;

typedef enum {
    DNS_QUERY_STANDARD = 0,
    DNS_QUERY_BYPASS_CACHE = 0x8,
    DNS_QUERY_WIRE_ONLY = 0x100,
    DNS_QUERY_NO_WIRE_QUERY = 0x4000,
    DNS_QUERY_NO_HOSTS_FILE = 0x4000000
} DNS_QUERY_OPTIONS;

/* CRT/ntdll primitives available in NT10 kernel */
extern u64 wcslen(const WCHAR *s);
extern u64 strlen(const char *s);
extern int strcmp(const char *a, const char *b);
extern void *memcpy(void *d, const void *s, u64 n);
extern void *memmove(void *d, const void *s, u64 n);
extern void *memset(void *d, int c, u64 n);
extern int memcmp(const void *a, const void *b, u64 n);
static inline void RtlZeroMemory(void *dst, SIZE_T len) { if (len) memset(dst, 0, len); }
static inline void RtlCopyMemory(void *dst, const void *src, SIZE_T len) { if (len) memcpy(dst, src, len); }
static inline void RtlMoveMemory(void *dst, const void *src, SIZE_T len) { if (len) memmove(dst, src, len); }

extern PVOID LocalAlloc(UINT uFlags, SIZE_T uBytes);
extern PVOID LocalFree(PVOID hMem);
extern ULONG inet_addr(const char *cp);
extern LONG wsprintfW(WCHAR *buf, const WCHAR *fmt, ...);
extern LONG wsprintfA(char *buf, const char *fmt, ...);
extern BOOL DnsNameCompare_W(PCWSTR name1, PCWSTR name2);
extern BOOLEAN Dns_Ip4StringToAddress_A(PIN_ADDR Address, LPSTR Name);
extern BOOLEAN Dns_Ip4StringToAddress_W(PIN_ADDR Address, LPWSTR Name);
extern BOOLEAN Dns_Ip6StringToAddress_A(PIN6_ADDR Address, LPSTR Name);
extern BOOLEAN Dns_Ip6StringToAddress_W(PIN6_ADDR Address, LPWSTR Name);

extern INT WideCharToMultiByte(UINT CodePage, DWORD dwFlags, const WCHAR *lpWideCharStr, INT cchWideChar, CHAR *lpMultiByteStr, INT cbMultiByte, const CHAR *lpDefaultChar, BOOL *lpUsedDefaultChar);
extern INT MultiByteToWideChar(UINT CodePage, DWORD dwFlags, const CHAR *lpMultiByteStr, INT cbMultiByte, WCHAR *lpWideCharStr, INT cchWideChar);
extern LONG DnsQuery_W(PCWSTR pszName, WORD wType, DWORD options, PVOID pExtra,
                       PDNS_RECORD *ppQueryResults, PVOID *pReserved);
extern VOID DnsRecordListFree(PDNS_RECORD pRecord, DNS_FREE_TYPE freeType);

extern LONG RtlIpv6StringToAddressA(PCSTR String, PCSTR *Terminator, IN6_ADDR *Address);
extern LONG RtlIpv6StringToAddressW(PCWSTR String, PCWSTR *Terminator, IN6_ADDR *Address);
extern LONG RtlIpv6StringToAddressExA(PCSTR String, IN6_ADDR *Address, PULONG ScopeId, PUSHORT Port);
extern LONG RtlIpv6StringToAddressExW(PCWSTR String, IN6_ADDR *Address, PULONG ScopeId, PUSHORT Port);

#endif /* REACTOS_DNSLIB_PORT_H */
