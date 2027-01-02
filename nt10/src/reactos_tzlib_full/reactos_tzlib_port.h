/* reactos_tzlib_port.h — NT10 kernel-side compatibility shim for the
 * unmodified ReactOS sdk/lib/tzlib time-zone utility library (Batch 4). */
#ifndef REACTOS_TZLIB_PORT_H
#define REACTOS_TZLIB_PORT_H

#include "nt10.h"

typedef unsigned char BYTE;
typedef BYTE *LPBYTE;
typedef unsigned char BOOLEAN;
typedef unsigned short WORD, USHORT, WCHAR;
typedef unsigned short *PWORD, *LPWORD;
typedef unsigned int DWORD, ULONG, UINT;
typedef DWORD *PDWORD, *LPDWORD, *PULONG;
typedef int LONG, INT, BOOL;
typedef LONG *PLONG;
typedef unsigned long long ULONG_PTR, SIZE_T;
typedef long long LONGLONG;
typedef void VOID;
typedef void *PVOID, *LPVOID, *HANDLE;
typedef void *HKEY;
typedef HKEY *PHKEY;
typedef WCHAR *LPWSTR, *PWSTR, *PWCHAR;
typedef const WCHAR *LPCWSTR, *PCWSTR;

typedef struct _SYSTEMTIME {
    WORD wYear;
    WORD wMonth;
    WORD wDayOfWeek;
    WORD wDay;
    WORD wHour;
    WORD wMinute;
    WORD wSecond;
    WORD wMilliseconds;
} SYSTEMTIME, *PSYSTEMTIME;

typedef struct _FILETIME {
    DWORD dwLowDateTime;
    DWORD dwHighDateTime;
} FILETIME, *PFILETIME, *LPFILETIME;

#ifndef NULL
#define NULL ((void *)0)
#endif
#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef WINAPI
#define WINAPI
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
#ifndef OPTIONAL
#define OPTIONAL
#endif
#ifndef UNREFERENCED_PARAMETER
#define UNREFERENCED_PARAMETER(P) ((void)(P))
#endif

/* Win32 registry root pseudo-handles. */
#define HKEY_CLASSES_ROOT     ((HKEY)(ULONG_PTR)0x80000000ULL)
#define HKEY_CURRENT_USER     ((HKEY)(ULONG_PTR)0x80000001ULL)
#define HKEY_LOCAL_MACHINE    ((HKEY)(ULONG_PTR)0x80000002ULL)
#define HKEY_USERS            ((HKEY)(ULONG_PTR)0x80000003ULL)
#define HKEY_PERFORMANCE_DATA ((HKEY)(ULONG_PTR)0x80000004ULL)
#define HKEY_CURRENT_CONFIG   ((HKEY)(ULONG_PTR)0x80000005ULL)

/* Registry access masks. */
#define KEY_QUERY_VALUE        0x0001u
#define KEY_SET_VALUE          0x0002u
#define KEY_CREATE_SUB_KEY     0x0004u
#define KEY_ENUMERATE_SUB_KEYS 0x0008u
#define KEY_NOTIFY             0x0010u
#define KEY_CREATE_LINK        0x0020u

/* Registry value types and error codes. */
#define REG_NONE                0u
#define REG_SZ                  1u
#define REG_EXPAND_SZ           2u
#define REG_BINARY              3u
#define REG_DWORD               4u
#define REG_DWORD_BIG_ENDIAN    5u
#define REG_LINK                6u
#define REG_MULTI_SZ            7u

#define ERROR_SUCCESS           0
#define ERROR_FILE_NOT_FOUND    2
#define ERROR_ACCESS_DENIED     5
#define ERROR_INVALID_HANDLE    6
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_INVALID_PARAMETER 87
#define ERROR_MORE_DATA         234
#define ERROR_NO_MORE_ITEMS     259

#define HEAP_ZERO_MEMORY 0x00000008u

HANDLE GetProcessHeap(VOID);
LPVOID HeapAlloc(HANDLE hHeap, DWORD dwFlags, SIZE_T dwBytes);
BOOL HeapFree(HANDLE hHeap, DWORD dwFlags, LPVOID lpMem);

LONG RegOpenKeyExW(HKEY hKey, LPCWSTR lpSubKey, DWORD ulOptions,
                   DWORD samDesired, PHKEY phkResult);
LONG RegQueryValueExW(HKEY hKey, LPCWSTR lpValueName, LPDWORD lpReserved,
                      LPDWORD lpType, LPBYTE lpData, LPDWORD lpcbData);
LONG RegEnumKeyExW(HKEY hKey, DWORD dwIndex, LPWSTR lpName, LPDWORD lpcchName,
                   LPDWORD lpReserved, LPWSTR lpClass, LPDWORD lpcchClass,
                   LPFILETIME lpftLastWriteTime);
LONG RegSetValueExW(HKEY hKey, LPCWSTR lpValueName, DWORD Reserved,
                    DWORD dwType, const BYTE *lpData, DWORD cbData);
LONG RegCloseKey(HKEY hKey);

extern u64 wcslen(const WCHAR *s);
extern unsigned long wcstoul(const WCHAR *s, WCHAR **end, int radix);

#endif
