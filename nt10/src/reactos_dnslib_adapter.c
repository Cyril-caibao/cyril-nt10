/* reactos_dnslib_adapter.c — NT10 kernel-side adapter for the unmodified
 * ReactOS sdk/lib/dnslib DNS helper library (Batch 2 migration).
 * Supplies the Win32/NT primitives dnslib expects (LocalAlloc, TLS error,
 * inet_addr, narrow/wide conversion, wsprintfW) and a kernel selftest. */
#include "reactos_dnslib_full/reactos_dnslib_port.h"
#include "reactos_dnslib_full/dnslib.h"

extern BOOLEAN Dns_StringToDnsAddrEx(PDNS_ADDRESS DnsAddr, PVOID AddressName, DWORD AddressFamily, BOOLEAN Unicode, BOOLEAN Reverse);
extern BOOLEAN Dns_StringToAddressW(PVOID Address, PULONG AddressSize, LPWSTR AddressName, PDWORD AddressFamily);

static DWORD g_dns_last_error = 0;

DWORD GetLastError(void) { return g_dns_last_error; }
VOID SetLastError(DWORD dwErrCode) { g_dns_last_error = dwErrCode; }

PVOID LocalAlloc(UINT uFlags, SIZE_T uBytes)
{
    PVOID p;
    if (uBytes == 0) uBytes = 1;
    p = kmalloc((u64)uBytes);
    if (p && (uFlags & LMEM_ZEROINIT)) memset(p, 0, uBytes);
    return p;
}

PVOID LocalFree(PVOID hMem)
{
    if (hMem) kfree(hMem);
    return NULL;
}

/* Windows inet_addr: dotted-quad / hex forms, returns network-order dword or INADDR_NONE. */
ULONG inet_addr(const char *cp)
{
    ULONG parts[4];
    int n = 0;
    const char *p = cp;
    if (!p) return 0xFFFFFFFFu;
    for (;;) {
        ULONG v = 0; int digits = 0;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '0' && (p[1] == 'x' || p[1] == 'X')) {
            p += 2;
            while (1) {
                char c = *p;
                if (c >= '0' && c <= '9') { v = v * 16 + (ULONG)(c - '0'); p++; digits++; }
                else if (c >= 'a' && c <= 'f') { v = v * 16 + (ULONG)(c - 'a' + 10); p++; digits++; }
                else if (c >= 'A' && c <= 'F') { v = v * 16 + (ULONG)(c - 'A' + 10); p++; digits++; }
                else break;
            }
        } else {
            while (*p >= '0' && *p <= '9') { v = v * 10 + (ULONG)(*p - '0'); p++; digits++; }
        }
        if (!digits || n >= 4) return 0xFFFFFFFFu;
        parts[n++] = v;
        if (*p == '.') { p++; if (n >= 4) return 0xFFFFFFFFu; continue; }
        if (*p == 0) break;
        if (*p == ' ' || *p == '\t') { while (*p == ' ' || *p == '\t') p++; if (*p == 0) break; }
        return 0xFFFFFFFFu;
    }
    if (n == 0) return 0xFFFFFFFFu;
    if (n == 1) {
        if (parts[0] > 0xFFFFFFFFu) return 0xFFFFFFFFu;
        return ((parts[0] >> 24) & 0xFF) | ((parts[0] >> 8) & 0xFF00) |
               ((parts[0] << 8) & 0xFF0000) | ((parts[0] << 24) & 0xFF000000u);
    }
    if (n == 2) {
        if (parts[0] > 0xFF || parts[1] > 0xFFFFFF) return 0xFFFFFFFFu;
        return ((parts[1] >> 16) & 0xFF) | ((parts[1] >> 0) & 0xFF00) |
               ((parts[0] << 16) & 0xFF0000) | ((parts[1] << 24) & 0xFF000000u);
    }
    if (n == 3) {
        if (parts[0] > 0xFF || parts[1] > 0xFF || parts[2] > 0xFFFF) return 0xFFFFFFFFu;
        return ((parts[2] >> 8) & 0xFF) | ((parts[2] & 0xFF) << 8) |
               ((parts[1] << 16) & 0xFF0000) | ((parts[0] << 24) & 0xFF000000u);
    }
    if (parts[0] > 0xFF || parts[1] > 0xFF || parts[2] > 0xFF || parts[3] > 0xFF) return 0xFFFFFFFFu;
    return parts[0] | (parts[1] << 8) | (parts[2] << 16) | (parts[3] << 24);
}

INT MultiByteToWideChar(UINT CodePage, DWORD dwFlags, const CHAR *src, INT cbSrc,
                        WCHAR *dst, INT cchDst)
{
    INT i, count = cbSrc;
    (void)CodePage; (void)dwFlags;
    if (!src) return 0;
    if (count < 0) { count = 0; while (src[count]) count++; }
    if (!dst || cchDst == 0) return count;
    if (cchDst < 0) {
        for (i = 0; i < count; i++) dst[i] = (WCHAR)(unsigned char)src[i];
        dst[count] = 0;
        return count + 1;
    }
    if (count > cchDst) count = cchDst;
    for (i = 0; i < count; i++) dst[i] = (WCHAR)(unsigned char)src[i];
    return count;
}

INT WideCharToMultiByte(UINT CodePage, DWORD dwFlags, const WCHAR *src, INT cchSrc,
                        CHAR *dst, INT cbDst, const CHAR *defChar, BOOL *usedDef)
{
    INT i, count = cchSrc;
    (void)CodePage; (void)dwFlags; (void)defChar;
    if (usedDef) *usedDef = FALSE;
    if (!src) return 0;
    if (count < 0) { count = 0; while (src[count]) count++; }
    if (!dst || cbDst == 0) return count;
    if (cbDst < 0) {
        for (i = 0; i < count; i++) {
            WCHAR c = src[i];
            if (c > 0xFF && usedDef) *usedDef = TRUE;
            dst[i] = (CHAR)(c > 0xFF ? '?' : c);
        }
        dst[count] = 0;
        return count + 1;
    }
    if (count > cbDst) count = cbDst;
    for (i = 0; i < count; i++) {
        WCHAR c = src[i];
        if (c > 0xFF && usedDef) *usedDef = TRUE;
        dst[i] = (CHAR)(c > 0xFF ? '?' : c);
    }
    return count;
}

/* Minimal wsprintfA/W: %u %d %x %X %c %s %S %p %% with optional l/I64/width. */
static int dns_fmt_core(char *out, u64 cap, int wide_out, const void *fmt, __builtin_va_list ap)
{
    char *o = out; u64 pos = 0;
    const char *f = (const char *)fmt;
    if (!f || !out || cap == 0) return 0;
    while (*f) {
        if (*f != '%') { out[pos++] = *f++; if (pos + 1 >= cap) break; continue; }
        f++;
        if (*f == '%') { out[pos++] = '%'; f++; continue; }
        /* skip flags/width/precision/length modifiers */
        while (*f && (*f == '-' || *f == '+' || *f == ' ' || *f == '#' || *f == '0' ||
                      (*f >= '1' && *f <= '9') || *f == '.' || *f == 'l' || *f == 'I' ||
                      *f == '6' || *f == '4' || *f == 'h')) f++;
        if (!*f) break;
        if (*f == 'u' || *f == 'd' || *f == 'x' || *f == 'X') {
            u64 v; char tmp[32]; int n = 0; u64 base = (*f == 'x' || *f == 'X') ? 16 : 10;
            if (*f == 'u' || *f == 'x' || *f == 'X') v = __builtin_va_arg(ap, unsigned int);
            else v = (u64)(signed int)__builtin_va_arg(ap, int);
            if (v == 0) tmp[n++] = '0';
            while (v) { unsigned d = (unsigned)(v % base); tmp[n++] = (char)(d < 10 ? '0' + d : ((*f == 'X' ? 'A' : 'a') + d - 10)); v /= base; }
            while (n && pos + 1 < cap) out[pos++] = tmp[--n];
        } else if (*f == 'c') {
            int c = __builtin_va_arg(ap, int);
            if (pos + 1 < cap) out[pos++] = (char)c;
        } else if (*f == 's' || *f == 'S') {
            int argwide = wide_out ? (*f == 'S') : (*f == 'S');
            if (argwide) {
                const WCHAR *ws = __builtin_va_arg(ap, const WCHAR *);
                if (ws) { while (*ws && pos + 1 < cap) out[pos++] = (char)(*ws++ & 0xFF); }
            } else {
                const char *s = __builtin_va_arg(ap, const char *);
                if (s) { while (*s && pos + 1 < cap) out[pos++] = *s++; }
            }
        } else if (*f == 'p') {
            u64 v = (u64)(unsigned long long)__builtin_va_arg(ap, void *);
            char tmp[32]; int n = 0;
            if (!v) tmp[n++] = '0';
            while (v) { unsigned d = (unsigned)(v & 15); tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
            if (pos + 2 < cap) { out[pos++] = '0'; out[pos++] = 'x'; }
            while (n && pos + 1 < cap) out[pos++] = tmp[--n];
        } else { break; }
        f++;
    }
    out[pos] = 0;
    return (int)pos;
}

LONG wsprintfA(char *buf, const char *fmt, ...)
{
    __builtin_va_list ap; int r;
    __builtin_va_start(ap, fmt);
    r = dns_fmt_core(buf, 4096, 0, fmt, ap);
    __builtin_va_end(ap);
    return r;
}

LONG wsprintfW(WCHAR *buf, const WCHAR *fmt, ...)
{
    char tmp[512]; __builtin_va_list ap; int r, i;
    __builtin_va_start(ap, fmt);
    r = dns_fmt_core(tmp, sizeof(tmp), 1, fmt, ap);
    __builtin_va_end(ap);
    for (i = 0; i <= r && i < 512; i++) buf[i] = (WCHAR)(unsigned char)tmp[i];
    return r;
}

BOOL DnsNameCompare_W(PCWSTR name1, PCWSTR name2)
{
    if (!name1 || !name2) return FALSE;
    while (*name1 && *name2) {
        WCHAR a = *name1++, b = *name2++;
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return FALSE;
    }
    return (*name1 == 0 && *name2 == 0);
}

/* Kernel dnsapi glue: no DNS resolver is wired in-kernel yet; return the RPC
 * unavailable code so SaBlob_Query exercises its documented normalization. */
LONG DnsQuery_W(PCWSTR pszName, WORD wType, DWORD options, PVOID pExtra,
                PDNS_RECORD *ppQueryResults, PVOID *pReserved)
{
    (void)pszName; (void)wType; (void)options; (void)pExtra;
    if (ppQueryResults) *ppQueryResults = NULL;
    if (pReserved) *pReserved = NULL;
    return RPC_S_SERVER_UNAVAILABLE;
}

PVOID WINAPI DnsApiAlloc(DWORD Size) { return LocalAlloc(LMEM_ZEROINIT, Size); }
PVOID WINAPI DnsApiFree(PVOID pBuffer) { return LocalFree(pBuffer); }
PVOID WINAPI DnsQueryConfigAllocEx(DNS_CONFIG_TYPE Config, PVOID pBuffer, PDWORD pBufferLength)
{
    (void)Config; (void)pBuffer; (void)pBufferLength;
    return NULL;
}
VOID DnsRecordListFree(PDNS_RECORD pRecord, DNS_FREE_TYPE freeType)
{
    (void)freeType;
    while (pRecord) {
        PDNS_RECORD next = pRecord->pNext;
        if (pRecord->pName) LocalFree(pRecord->pName);
        LocalFree(pRecord);
        pRecord = next;
    }
}

static int dnslib_fail(const char *what, int line)
{
    char b[160];
    ksnprintf(b, sizeof(b), "[dnslib-full] FAIL %s at line %d\n", what, line);
    kprintf("%s", b);
    return 1;
}
#define DNS_CHK(cond, what) do { if (!(cond)) return dnslib_fail(what, __LINE__); } while (0)

int reactos_dnslib_full_selftest(void)
{
    IN_ADDR in4; IN6_ADDR in6; DNS_ADDRESS da; SOCKADDR_IN sa4; SOCKADDR_IN6 sa6;
    DNS_ARRAY *arr; DNS_BLOB *blob; DNS_FAMILY_INFO *fi;
    DNS_RECORDW rec; ULONG asz; DWORD af;
    static const WCHAR w_ip4[] = { '1','9','2','.','1','6','8','.','1','.','1','0', 0 };
    static const WCHAR w_ip4b[] = { '1','0','.','0','.','0','.','7', 0 };
    static const WCHAR w_ip6[] = { '2','0','0','1',':','d','b','8',':',':','1', 0 };
    static const WCHAR w_ip6b[] = { '2','0','0','1',':','d','b','8',':',':','2', 0 };
    static const WCHAR w_name[] = { 'n','t','1','0','.','t','e','s','t', 0 };
    unsigned char expect4[4] = { 192, 168, 1, 10 };
    u8 *p; int i;

    /* 1. ReactOS straddr.c IPv4/IPv6 string -> address helpers */
    memset(&in4, 0, sizeof(in4));
    DNS_CHK(Dns_Ip4StringToAddress_A(&in4, "192.168.1.10"), "Ip4StringToAddress_A");
    p = (u8 *)&in4.S_un.S_addr;
    for (i = 0; i < 4; i++) DNS_CHK(p[i] == expect4[i], "Ip4 A bytes");
    memset(&in4, 0, sizeof(in4));
    DNS_CHK(Dns_Ip4StringToAddress_W(&in4, w_ip4), "Ip4StringToAddress_W");
    p = (u8 *)&in4.S_un.S_addr;
    for (i = 0; i < 4; i++) DNS_CHK(p[i] == expect4[i], "Ip4 W bytes");

    memset(&in6, 0, sizeof(in6));
    DNS_CHK(Dns_Ip6StringToAddress_W(&in6, w_ip6), "Ip6StringToAddress_W");
    DNS_CHK(in6.u.Byte[0] == 0x20 && in6.u.Byte[1] == 0x01 &&
            in6.u.Byte[2] == 0x0d && in6.u.Byte[3] == 0xb8 &&
            in6.u.Byte[15] == 1, "Ip6 W bytes");

    /* 2. Dns_StringToAddressW (Unicode -> ANSI -> inet_addr) and Ex */
    memset(&sa4, 0, sizeof(sa4));
    asz = sizeof(sa4); af = AF_UNSPEC;
    DNS_CHK(Dns_StringToAddressW(&sa4, &asz, (PVOID)w_ip4b, &af), "Dns_StringToAddressW rv");
    DNS_CHK(af == AF_INET, "Dns_StringToAddressW family");
    DNS_CHK(((u8 *)&sa4)[0] == 10 && ((u8 *)&sa4)[1] == 0 && ((u8 *)&sa4)[3] == 7, "Dns_StringToAddressW bytes");

    memset(&da, 0, sizeof(da));
    DNS_CHK(Dns_StringToDnsAddrEx(&da, (PVOID)w_ip6b, AF_INET6, TRUE, FALSE), "Dns_StringToDnsAddrEx rv");
    DNS_CHK(da.AddressLength == sizeof(SOCKADDR_IN6), "Dns_StringToDnsAddrEx len");
    DNS_CHK(da.Ip6Address.sin6_family == AF_INET6, "Dns_StringToDnsAddrEx family");
    p = (u8 *)&da.Ip6Address.sin6_addr;
    DNS_CHK(p[0] == 0x20 && p[1] == 0x01 && p[3] == 0xb8 && p[15] == 2, "Dns_StringToDnsAddrEx bytes");

    /* 3. addr.c family table + dnsaddr.c builders */
    fi = FamilyInfo_GetForFamily(AF_INET);
    DNS_CHK(fi && fi->DnsType == DNS_TYPE_A && fi->SockaddrSize == sizeof(SOCKADDR_IN), "FamilyInfo IPv4");
    fi = FamilyInfo_GetForFamily(AF_INET6);
    DNS_CHK(fi && fi->DnsType == DNS_TYPE_AAAA && fi->SockaddrSize == sizeof(SOCKADDR_IN6), "FamilyInfo IPv6");
    fi = FamilyInfo_GetForFamily(AF_ATM);
    DNS_CHK(fi && fi->DnsType == DNS_TYPE_ATMA && fi->AddressOffset == (DWORD)FIELD_OFFSET(SOCKADDR_ATM, satm_number), "FamilyInfo ATM");
    DNS_CHK(FamilyInfo_GetForFamily(999) == NULL, "FamilyInfo bad");

    memset(&rec, 0, sizeof(rec)); memset(&da, 0, sizeof(da));
    rec.wType = DNS_TYPE_A; rec.Data.A.IpAddress = in4.S_un.S_addr;
    memcpy(&rec.Data.A.IpAddress, expect4, 4);
    DNS_CHK(DnsAddr_BuildFromDnsRecord(&rec, &da), "BuildFromDnsRecord A rv");
    DNS_CHK(da.AddressLength == sizeof(SOCKADDR_IN) && da.Ip4Address.sin_family == AF_INET, "BuildFromDnsRecord A");
    DNS_CHK(da.Ip4Address.sin_addr.S_un.S_un_b.s_b2 == 168, "BuildFromDnsRecord A addr");

    memset(&rec, 0, sizeof(rec)); memset(&da, 0, sizeof(da));
    rec.wType = DNS_TYPE_AAAA; rec.dwReserved = 7;
    rec.Data.AAAA.Ip6Address.u.Byte[0] = 0xfe; rec.Data.AAAA.Ip6Address.u.Byte[15] = 0x80;
    DNS_CHK(DnsAddr_BuildFromDnsRecord(&rec, &da), "BuildFromDnsRecord AAAA rv");
    DNS_CHK(da.Ip6Address.sin6_family == AF_INET6 && da.Ip6Address.sin6_scope_id == 7 &&
            da.Ip6Address.sin6_addr.u.Byte[0] == 0xfe && da.Ip6Address.sin6_addr.u.Byte[15] == 0x80,
            "BuildFromDnsRecord AAAA");

    memset(&rec, 0, sizeof(rec)); memset(&da, 0, sizeof(da));
    rec.wType = DNS_TYPE_ATMA; rec.Data.Atma.AddressType = 1;
    for (i = 0; i < 20; i++) rec.Data.Atma.Address[i] = (BYTE)(0x40 + i);
    DNS_CHK(DnsAddr_BuildFromDnsRecord(&rec, &da), "BuildFromDnsRecord ATMA rv");
    DNS_CHK(da.AddressLength == sizeof(ATM_ADDRESS) && da.AtmAddress.AddressType == 1 &&
            da.AtmAddress.NumofDigits == 20 && da.AtmAddress.Addr[19] == (BYTE)(0x40 + 19),
            "BuildFromDnsRecord ATMA");

    /* 4. dnsaddr.c DNS_ARRAY + sablob.c SaBlob_CreateFromIp4 */
    arr = DnsAddrArray_Create(4);
    DNS_CHK(arr != NULL, "DnsAddrArray_Create");
    DNS_CHK(arr->AllocatedAddresses == 4, "DnsAddrArray count");
    memset(&in4, 0, sizeof(in4)); p = (u8 *)&in4; p[0] = 172; p[1] = 16; p[2] = 5; p[3] = 9;
    DNS_CHK(DnsAddrArray_AddIp4(arr, in4, IpV4Address), "DnsAddrArray_AddIp4 rv");
    DNS_CHK(arr->Addresses[0].Ip4Address.sin_family == AF_INET &&
            arr->Addresses[0].Ip4Address.sin_addr.S_un.S_un_b.s_b1 == 172 &&
            arr->Addresses[0].Ip4Address.sin_addr.S_un.S_un_b.s_b4 == 9 &&
            arr->Addresses[0].AddressLength == sizeof(SOCKADDR_IN), "DnsAddrArray_AddIp4 data");
    DnsAddrArray_Free(arr);

    memset(&in4, 0, sizeof(in4)); p = (u8 *)&in4; p[0] = 203; p[1] = 0; p[2] = 113; p[3] = 42;
    blob = SaBlob_CreateFromIp4((LPWSTR)w_name, 1, &in4);
    DNS_CHK(blob != NULL, "SaBlob_CreateFromIp4");
    DNS_CHK(blob->Name && DnsNameCompare_W(blob->Name, w_name), "SaBlob name");
    DNS_CHK(blob->DnsAddrArray != NULL, "SaBlob array");
    DNS_CHK(blob->DnsAddrArray->Addresses[0].Ip4Address.sin_addr.S_un.S_un_b.s_b3 == 113,
            "SaBlob addr");
    SaBlob_Free(blob);

    /* 5. SaBlob_Query error normalization with the kernel DNS stub */
    blob = SaBlob_Query((LPWSTR)w_name, DNS_TYPE_A, 0, NULL, AF_INET);
    DNS_CHK(blob == NULL, "SaBlob_Query null");
    DNS_CHK(GetLastError() == WSATRY_AGAIN, "SaBlob_Query error normalized");

    kprintf("[dnslib-full] PASS full ReactOS sdk/lib/dnslib: ip4/ip6 parse, Dns_StringToAddress, FamilyInfo, BuildFromDnsRecord A/AAAA/ATMA, DnsAddrArray, SaBlob, SaBlob_Query error\n");
    return 0;
}
