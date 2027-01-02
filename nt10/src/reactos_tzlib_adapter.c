/* reactos_tzlib_adapter.c — NT10 kernel-side adapter + selftest for the
 * unmodified ReactOS sdk/lib/tzlib time-zone utility library (Batch 4).
 * Bridges the Win32 registry/heap helpers used by tzlib onto the NT10
 * kernel registry core (reactos_registry.c) and kernel heap. */
#include "reactos_tzlib_full/reactos_tzlib_port.h"
#include "reactos_tzlib_full/tzlib.h"
#include "reactos_registry.h"

#define TZ_HANDLE_MAGIC 0x545A4B48u

typedef struct tz_handle {
    u32 magic;
    NT10_REG_KEY *key;
    u32 access;
} tz_handle_t;

static tz_handle_t *tz_h(HKEY hKey)
{
    tz_handle_t *h;
    if ((ULONG_PTR)hKey < 0x10000ULL) return NULL;
    h = (tz_handle_t *)hKey;
    if (h->magic != TZ_HANDLE_MAGIC) return NULL;
    return h;
}

static NT10_REG_KEY *tz_root_for(HKEY hKey)
{
    NT10_REG_KEY *root = nt10_reg_root();
    NT10_REG_KEY *k;
    if (hKey == HKEY_LOCAL_MACHINE)
        return nt10_reg_lookup(root, (const WCHAR *)L"Machine", 14, 1);
    if (hKey == HKEY_CURRENT_USER)
        return nt10_reg_lookup(root, (const WCHAR *)L"User", 8, 1);
    if (hKey == HKEY_USERS)
        return root;
    k = tz_h(hKey) ? tz_h(hKey)->key : NULL;
    return k;
}

static LONG tz_from_nt(u32 st)
{
    if (st == 0) return ERROR_SUCCESS;
    if (st == 0x8000001Au) return ERROR_NO_MORE_ITEMS;
    if (st == 0x80000005u) return ERROR_MORE_DATA;
    if (st == 0xC0000034u) return ERROR_FILE_NOT_FOUND;
    if (st == 0xC0000022u) return ERROR_ACCESS_DENIED;
    if (st == 0xC0000008u) return ERROR_INVALID_HANDLE;
    if (st == 0xC000000Du) return ERROR_INVALID_PARAMETER;
    if (st == 0xC000009Au) return ERROR_NOT_ENOUGH_MEMORY;
    return ERROR_INVALID_PARAMETER;
}

HANDLE GetProcessHeap(VOID) { return (HANDLE)(ULONG_PTR)1; }

LPVOID HeapAlloc(HANDLE hHeap, DWORD dwFlags, SIZE_T dwBytes)
{
    void *p;
    (void)hHeap;
    if (dwBytes == 0) dwBytes = 1;
    p = kmalloc((u64)dwBytes);
    if (p && (dwFlags & HEAP_ZERO_MEMORY)) memset(p, 0, (u64)dwBytes);
    return p;
}

BOOL HeapFree(HANDLE hHeap, DWORD dwFlags, LPVOID lpMem)
{
    (void)hHeap; (void)dwFlags;
    if (lpMem) kfree(lpMem);
    return TRUE;
}

LONG RegOpenKeyExW(HKEY hKey, LPCWSTR lpSubKey, DWORD ulOptions,
                   DWORD samDesired, PHKEY phkResult)
{
    NT10_REG_KEY *base, *key;
    tz_handle_t *h;
    u32 bytes;
    (void)ulOptions;
    if (!phkResult) return ERROR_INVALID_PARAMETER;
    *phkResult = NULL;
    base = tz_root_for(hKey);
    if (!base) return ERROR_INVALID_HANDLE;
    if (lpSubKey && lpSubKey[0]) {
        bytes = (u32)(wcslen(lpSubKey) * sizeof(WCHAR));
        key = nt10_reg_lookup(base, lpSubKey, bytes, 1);
    } else {
        key = base;
    }
    if (!key) return ERROR_FILE_NOT_FOUND;
    h = (tz_handle_t *)kmalloc(sizeof(*h));
    if (!h) return ERROR_NOT_ENOUGH_MEMORY;
    h->magic = TZ_HANDLE_MAGIC;
    h->key = key;
    h->access = samDesired;
    *phkResult = (HKEY)h;
    return ERROR_SUCCESS;
}

LONG RegQueryValueExW(HKEY hKey, LPCWSTR lpValueName, LPDWORD lpReserved,
                      LPDWORD lpType, LPBYTE lpData, LPDWORD lpcbData)
{
    NT10_REG_KEY *key = tz_root_for(hKey);
    u32 name_bytes = 0, type = 0, out_len = 0, in_len = 0, st;
    (void)lpReserved;
    if (!key) return ERROR_INVALID_HANDLE;
    if (lpValueName) name_bytes = (u32)(wcslen(lpValueName) * sizeof(WCHAR));
    if (lpcbData) in_len = *lpcbData;
    if (!lpcbData && lpData) return ERROR_INVALID_PARAMETER;
    st = nt10_reg_query_value_raw(key, lpValueName && name_bytes ? lpValueName : NULL,
                                  name_bytes, &type, lpData, in_len, &out_len);
    if (st == 0) {
        if (lpType) *lpType = type;
        if (lpcbData) *lpcbData = out_len;
        return ERROR_SUCCESS;
    }
    if (lpType) *lpType = type;
    if (lpcbData) *lpcbData = out_len;
    return tz_from_nt(st);
}

LONG RegEnumKeyExW(HKEY hKey, DWORD dwIndex, LPWSTR lpName, LPDWORD lpcchName,
                   LPDWORD lpReserved, LPWSTR lpClass, LPDWORD lpcchClass,
                   LPFILETIME lpftLastWriteTime)
{
    NT10_REG_KEY *key = tz_root_for(hKey);
    u32 name_bytes = 0, chars = 0, st;
    i64 last_write = 0;
    (void)lpReserved; (void)lpClass; (void)lpcchClass;
    if (!key) return ERROR_INVALID_HANDLE;
    if (lpcchName) chars = *lpcchName;
    st = nt10_reg_enum_key(key, dwIndex, lpName, chars, &name_bytes, &last_write);
    if (st == 0) {
        if (lpcchName) *lpcchName = name_bytes / sizeof(WCHAR);
        if (lpftLastWriteTime) {
            lpftLastWriteTime->dwLowDateTime = (DWORD)(u64)last_write;
            lpftLastWriteTime->dwHighDateTime = (DWORD)((u64)last_write >> 32);
        }
        return ERROR_SUCCESS;
    }
    if (st == 0x80000005u) {
        if (lpcchName) *lpcchName = name_bytes / sizeof(WCHAR) + 1;
        return ERROR_MORE_DATA;
    }
    return tz_from_nt(st);
}

LONG RegSetValueExW(HKEY hKey, LPCWSTR lpValueName, DWORD Reserved,
                    DWORD dwType, const BYTE *lpData, DWORD cbData)
{
    NT10_REG_KEY *key = tz_root_for(hKey);
    u32 name_bytes;
    (void)Reserved;
    if (!key) return ERROR_INVALID_HANDLE;
    name_bytes = lpValueName ? (u32)(wcslen(lpValueName) * sizeof(WCHAR)) : 0;
    return tz_from_nt(nt10_reg_set_value(key, lpValueName && name_bytes ? lpValueName : NULL,
                                        name_bytes, dwType, lpData, cbData));
}

LONG RegCloseKey(HKEY hKey)
{
    tz_handle_t *h;
    if (hKey == HKEY_CLASSES_ROOT || hKey == HKEY_CURRENT_USER ||
        hKey == HKEY_LOCAL_MACHINE || hKey == HKEY_USERS ||
        hKey == HKEY_PERFORMANCE_DATA || hKey == HKEY_CURRENT_CONFIG)
        return ERROR_SUCCESS;
    h = tz_h(hKey);
    if (!h) return ERROR_INVALID_HANDLE;
    h->magic = 0;
    kfree(h);
    return ERROR_SUCCESS;
}

static int tz_wstr_eq(const WCHAR *a, const WCHAR *b)
{
    u32 i = 0;
    if (!a || !b) return 0;
    while (a[i] && b[i]) {
        WCHAR ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (WCHAR)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (WCHAR)(cb + 32);
        if (ca != cb) return 0;
        i++;
    }
    return a[i] == b[i];
}

static int tz_enum_seen;
static int tz_enum_cb(HKEY hZoneKey, LPCWSTR TimeZoneKeyName, PVOID Context)
{
    (void)Context;
    if (tz_wstr_eq(TimeZoneKeyName, (const WCHAR *)L"NT10 Test Zone")) {
        ULONG idx = 0;
        REG_TZI_FORMAT tzi;
        WCHAR desc[64];
        ULONG desc_size = sizeof(desc);
        memset(&tzi, 0, sizeof(tzi));
        memset(desc, 0, sizeof(desc));
        if (QueryTimeZoneData(hZoneKey, &idx, &tzi, desc, &desc_size,
                              NULL, NULL, NULL, NULL) == ERROR_SUCCESS &&
            idx == 42 && tzi.Bias == -300 &&
            tz_wstr_eq(desc, (const WCHAR *)L"NT10 Test Time"))
            tz_enum_seen++;
    }
    RegCloseKey(hZoneKey);
    return 0;
}

int reactos_tzlib_full_selftest(void)
{
    static const WCHAR zones_path[] =
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones";
    static const WCHAR zone_name[] = L"NT10 Test Zone";
    static const WCHAR lang_path[] =
        L"SYSTEM\\CurrentControlSet\\Control\\NLS\\Language";
    static const WCHAR tzi_path[] =
        L"SYSTEM\\CurrentControlSet\\Control\\TimeZoneInformation";
    static const WCHAR multi[] = L"0409\0" L"42\0";
    NT10_REG_KEY *mach, *zones, *zk, *key;
    REG_TZI_FORMAT tzi;
    ULONG idx, lang;
    HKEY hZone = NULL;
    WCHAR desc[64], std[64], dlt[64];
    ULONG dsz = sizeof(desc), ssz = sizeof(std), lsz = sizeof(dlt);
    u32 dword = 0;
    int ok = 1;

    nt10_reg_init();
    mach = nt10_reg_lookup(nt10_reg_root(), (const WCHAR *)L"Machine", 14, 1);
    if (!mach) return 1;

    zones = nt10_reg_create(mach, zones_path,
                            (u32)(wcslen(zones_path) * sizeof(WCHAR)), 1, NULL);
    zk = nt10_reg_create(zones, zone_name,
                         (u32)(wcslen(zone_name) * sizeof(WCHAR)), 1, NULL);
    key = nt10_reg_create(mach, lang_path,
                          (u32)(wcslen(lang_path) * sizeof(WCHAR)), 1, NULL);
    if (!zones || !zk || !key) return 1;

    idx = 42;
    nt10_reg_set_value(zk, (const WCHAR *)L"Index", 10, REG_DWORD, &idx, sizeof(idx));
    memset(&tzi, 0, sizeof(tzi));
    tzi.Bias = -300;
    tzi.DaylightBias = -60;
    tzi.StandardDate.wMonth = 10;
    tzi.DaylightDate.wMonth = 3;
    nt10_reg_set_value(zk, (const WCHAR *)L"TZI", 6, REG_BINARY, &tzi, sizeof(tzi));
    nt10_reg_set_value(zk, (const WCHAR *)L"Display", 14, REG_SZ,
                       (const WCHAR *)L"NT10 Test Time", 29);
    nt10_reg_set_value(zk, (const WCHAR *)L"Std", 6, REG_SZ,
                       (const WCHAR *)L"NT10 Standard", 27);
    nt10_reg_set_value(zk, (const WCHAR *)L"Dlt", 6, REG_SZ,
                       (const WCHAR *)L"NT10 Daylight", 27);
    nt10_reg_set_value(zones, (const WCHAR *)L"IndexMapping", 24, REG_MULTI_SZ,
                       multi, sizeof(multi));

    nt10_reg_set_value(key, (const WCHAR *)L"Default", 14, REG_SZ,
                       (const WCHAR *)L"00000409", 18);

    key = nt10_reg_create(mach, tzi_path,
                          (u32)(wcslen(tzi_path) * sizeof(WCHAR)), 1, NULL);
    if (!key) return 1;
    dword = 0;
    nt10_reg_set_value(key, (const WCHAR *)L"DynamicDaylightTimeDisabled", 54,
                       REG_DWORD, &dword, sizeof(dword));

    idx = (ULONG)-1;
    if (!GetTimeZoneListIndex(&idx) || idx != 42) ok = 0;
    lang = 0x0409;
    if (!GetTimeZoneListIndex(&lang) || lang != 42) ok = 0;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Time Zones\\NT10 Test Zone",
                      0, KEY_QUERY_VALUE, &hZone) != ERROR_SUCCESS) {
        ok = 0;
    } else {
        ULONG qidx = 0;
        REG_TZI_FORMAT qtz;
        memset(&qtz, 0, sizeof(qtz));
        memset(desc, 0, sizeof(desc));
        memset(std, 0, sizeof(std));
        memset(dlt, 0, sizeof(dlt));
        if (QueryTimeZoneData(hZone, &qidx, &qtz, desc, &dsz, std, &ssz,
                              dlt, &lsz) != ERROR_SUCCESS ||
            qidx != 42 || qtz.Bias != -300 ||
            !tz_wstr_eq(desc, (const WCHAR *)L"NT10 Test Time") ||
            !tz_wstr_eq(std, (const WCHAR *)L"NT10 Standard") ||
            !tz_wstr_eq(dlt, (const WCHAR *)L"NT10 Daylight"))
            ok = 0;
        RegCloseKey(hZone);
    }

    tz_enum_seen = 0;
    EnumerateTimeZoneList(tz_enum_cb, NULL);
    if (!tz_enum_seen) ok = 0;

    if (!GetAutoDaylight()) ok = 0;
    SetAutoDaylight(FALSE);
    if (GetAutoDaylight()) ok = 0;

    if (ok)
        kprintf("[tzlib-full] PASS full ReactOS sdk/lib/tzlib: index mapping, QueryTimeZoneData, enumerate, AutoDaylight\n");
    else
        kprintf("[tzlib-full] FAIL full ReactOS sdk/lib/tzlib\n");
    return ok ? 0 : 1;
}
