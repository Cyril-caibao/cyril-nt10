#!/usr/bin/env python3
"""Build tiny x64 stub DLLs (WS2_32/CRYPT32/IPHLPAPI/VERSION) for NT10 module pack.
These satisfy import binding for CPython .pyd modules; networking/cert/version
calls fail cleanly until NT10 provides real AFD/Winsock and crypto services."""
import os, subprocess, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
OUT = os.path.join(ROOT, 'build/compat/stubs')
os.makedirs(OUT, exist_ok=True)

COMMON = r'''
typedef unsigned int u32; typedef unsigned long long u64; typedef unsigned short u16;
#define X
'''

SPECIAL_WS2 = r'''
X int WSAStartup(u32 v, void *d) { (void)v; if (d) { unsigned char *p = (unsigned char *)d; for (int i = 0; i < 400; i++) p[i] = 0; *(unsigned short *)p = 2; *(unsigned short *)(p + 2) = 2; } return 0; }
X int WSACleanup(void) { return 0; }
X int WSAGetLastError(void) { return 10022; }
X void WSASetLastError(int e) { (void)e; }
X u64 socket(int af, int t, int p) { (void)af; (void)t; (void)p; return ~0ULL; }
X u64 WSASocketW(int af, int t, int p, void *lp, u32 g, u32 f) { (void)af; (void)t; (void)p; (void)lp; (void)g; (void)f; return ~0ULL; }
X u64 accept(u64 s, void *a, void *l) { (void)s; (void)a; (void)l; return ~0ULL; }
X u32 htonl(u32 x) { return __builtin_bswap32(x); }
X u16 htons(u16 x) { return __builtin_bswap16(x); }
X u32 ntohl(u32 x) { return __builtin_bswap32(x); }
X u16 ntohs(u16 x) { return __builtin_bswap16(x); }
X char *inet_ntoa(u32 a) { (void)a; static char s[8] = {'0','.','0','.','0','.','0',0}; return s; }
X u32 inet_addr(const char *s) { (void)s; return 0xFFFFFFFFu; }
X int inet_pton(int f, const char *s, void *d) { (void)f; (void)s; (void)d; return 0; }
X const char *inet_ntop(int f, const void *s, char *d, u32 n) { (void)f; (void)s; (void)d; (void)n; return 0; }
X void *gethostbyname(const char *n) { (void)n; return 0; }
X void *gethostbyaddr(const void *a, int l, int t) { (void)a; (void)l; (void)t; return 0; }
X void *getprotobyname(const char *n) { (void)n; return 0; }
X void *getservbyname(const char *n, const char *p) { (void)n; (void)p; return 0; }
X void *getservbyport(int p, const char *n) { (void)p; (void)n; return 0; }
X int getaddrinfo(const char *n, const char *s, const void *h, void **r) { (void)n; (void)s; (void)h; (void)r; return 11001; }
X void freeaddrinfo(void *p) { (void)p; }
X int getnameinfo(const void *a, int l, char *h, u32 hl, char *s, u32 sl, int f) { (void)a; (void)l; (void)h; (void)hl; (void)s; (void)sl; (void)f; return 11001; }
X int select(int n, void *a, void *b, void *c, void *t) { (void)n; (void)a; (void)b; (void)c; (void)t; return -1; }
X int __WSAFDIsSet(u64 s, void *f) { (void)s; (void)f; return 0; }
X int InetPtonW(int family, const unsigned short *src, void *dst) {
    if (family == 2) {
        unsigned int parts[4] = {0,0,0,0}; int part = 0, digits = 0; const unsigned short *p = src;
        if (!src || !dst) return -1;
        while (*p) {
            if (*p >= '0' && *p <= '9') { if (digits >= 3) return 0; parts[part] = parts[part]*10 + (*p - '0'); digits++; if (parts[part] > 255) return 0; }
            else if (*p == '.') { if (!digits || part >= 3) return 0; part++; digits = 0; }
            else return 0;
            p++;
        }
        if (part != 3 || !digits) return 0;
        unsigned char *d = (unsigned char *)dst;
        for (int i = 0; i < 4; i++) d[i] = (unsigned char)parts[i];
        return 1;
    }
    return 0;
}
X unsigned short *InetNtopW(int family, const void *src, unsigned short *dst, u32 size) {
    if (family != 2 || !src || !dst || size < 9) return 0;
    const unsigned char *b = (const unsigned char *)src; int k = 0;
    for (int i = 0; i < 4; i++) { int v = b[i]; if (v >= 100) dst[k++] = (unsigned short)('0' + v/100); if (v >= 10) dst[k++] = (unsigned short)('0' + (v/10)%10); dst[k++] = (unsigned short)('0' + v%10); if (i < 3) dst[k++] = '.'; }
    dst[k] = 0; return dst;
}
'''

WS2 = SPECIAL_WS2 + ''.join('X long long %s(void) { return -1; }\n' % n for n in [
    'bind','closesocket','connect','getsockname','getpeername','getsockopt','setsockopt',
    'listen','recv','send','recvfrom','sendto','shutdown','ioctlsocket','WSAIoctl','WSADuplicateSocketW'])

CRYPT32 = '''X long long CertOpenStore(void) { return 1; }
X long long CertAddStoreToCollection(void) { return 1; }
X long long CertCloseStore(void) { return 1; }
X long long CertEnumCertificatesInStore(void) { return 0; }
X long long CertEnumCRLsInStore(void) { return 0; }
X long long CertFreeCRLContext(void) { return 0; }
X long long CertFreeCertificateContext(void) { return 0; }
X long long CertGetEnhancedKeyUsage(void) { return 0; }
'''

IPHLPAPI = ''.join('X long long %s(void) { return %s; }\n' % (n, r)
    for n, r in [('ConvertInterfaceLuidToNameW','1'),('FreeMibTable','0'),('GetIfTable2Ex','1'),
                 ('if_indextoname','0'),('if_nametoindex','0')])

VERSION = ''.join('X long long %s(void) { return 0; }\n' % n for n in [
    'GetFileVersionInfoSizeW','GetFileVersionInfoW','VerQueryValueW'])

OLE32 = r"""
X long long ProgIDFromCLSID(void) { return 0; }
X long long CoInitializeEx(void *res, unsigned int init) { (void)res; (void)init; return 0; }
X void CoUninitialize(void) {}
X long long OleInitialize(void *res) { (void)res; return 0; }
X void OleUninitialize(void) {}
X long long CoCreateInstance(const void *clsid, void *outer, unsigned int ctx, const void *iid, void **ppv) {
    (void)clsid; (void)outer; (void)ctx; (void)iid;
    if (ppv) *ppv = 0;
    return 0x80040154LL; /* REGDB_E_CLASSNOTREG */
}
X long long CoGetClassObject(const void *clsid, unsigned int ctx, void *srv, const void *iid, void **ppv) {
    (void)clsid; (void)ctx; (void)srv; (void)iid;
    if (ppv) *ppv = 0;
    return 0x80040154LL;
}
X long long CoCreateGuid(unsigned char *g) {
    static unsigned long long s = 0x243F6A8885A308D3ULL;
    if (!g) return 0x80070057LL;
    for (int i = 0; i < 16; i++) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; g[i] = (unsigned char)(s >> 24); }
    g[7] = (unsigned char)((g[7] & 0x0F) | 0x40);
    g[8] = (unsigned char)((g[8] & 0x3F) | 0x80);
    return 0;
}
static unsigned long long g_co_off;
X void *CoTaskMemAlloc(unsigned long long n) {
    static unsigned char pool[1 << 20];
    if (!n) return 0;
    n = (n + 15ULL) & ~15ULL;
    if (g_co_off + n > sizeof(pool)) return 0;
    void *p = pool + g_co_off; g_co_off += n;
    unsigned char *q = (unsigned char *)p; for (unsigned long long i = 0; i < n; i++) q[i] = 0;
    return p;
}
X void CoTaskMemFree(void *p) { (void)p; }
X long long CoGetApartmentType(unsigned int *t, unsigned int *q) { if (t) *t = 0; if (q) *q = 0; return 0; }
X long long CoIncrementMTAUsage(void **cookie) { if (cookie) *cookie = (void *)1; return 0; }
X long long CoAllowSetForegroundWindow(void *unk, void *res) { (void)unk; (void)res; return 0; }
X long long CoRegisterInitializeSpy(void *spy, unsigned long long *cookie) { (void)spy; if (cookie) *cookie = 0; return 0x80004001LL; }
X long long CoRevokeInitializeSpy(unsigned long long cookie) { (void)cookie; return 0; }
X long long StringFromGUID2(const unsigned char *g, unsigned short *out, int cch) {
    static const char *hex = "0123456789ABCDEF";
    if (!g || !out || cch < 39) return 0;
    int k = 0;
    out[k++] = '{';
    for (int i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out[k++] = '-';
        unsigned char b = g[i];
        if (i >= 8) { out[k++] = hex[b >> 4]; out[k++] = hex[b & 15]; }
        else if (i == 0 || i == 4 || i == 8) { out[k++] = hex[(b >> 4) & 15]; out[k++] = hex[b & 15]; }
        else { out[k++] = hex[(b >> 4) & 15]; out[k++] = hex[b & 15]; }
    }
    out[k++] = '}'; out[k] = 0;
    /* fix byte order for Data1..Data3 */
    return 39;
}
X long long RoGetAgileReference(unsigned int opts, const void *iid, void *unk, void **out) { (void)opts; (void)iid; (void)unk; if (out) *out = 0; return 0x80004001LL; }
X long long PropVariantClear(void *pv) { (void)pv; return 0; }
X long long PropVariantCopy(void *dst, const void *src) { (void)dst; (void)src; return 0x80004001LL; }
"""
OLEAUT32 = '\n'.join('X long long %s(void) { return 0; }' % n for n in [
    'SysAllocString','SysReAllocString','SysAllocStringLen','SysReAllocStringLen',
    'SysStringLen','SysFreeString','GetErrorInfo']) + '\n' + r'''
X unsigned int GetActiveObject(void *rclsid, void *reserved, void **ppunk) {
    (void)rclsid; (void)reserved;
    if (ppunk) *ppunk = 0;
    return 0x800401E3u; /* MK_E_UNAVAILABLE: no running Office/OLE object */
}
'''

TARGETS = {
    'ws2_32.dll': WS2,
    'crypt32.dll': CRYPT32,
    'iphlpapi.dll': IPHLPAPI,
    'version.dll': VERSION,
    'ole32.dll': OLE32,
    'oleaut32.dll': OLEAUT32,
}

WS2_ORD = {
    'accept':1,'bind':2,'closesocket':3,'connect':4,'getpeername':5,'getsockname':6,
    'getsockopt':7,'htonl':8,'htons':9,'ioctlsocket':10,'inet_addr':11,'inet_ntoa':12,
    'listen':13,'ntohl':14,'ntohs':15,'recv':16,'recvfrom':17,'select':18,'send':19,
    'sendto':20,'setsockopt':21,'shutdown':22,'socket':23,'gethostbyaddr':51,
    'gethostbyname':52,'getprotobyname':53,'getservbyname':55,'getservbyport':56,
    'WSADuplicateSocketW':60,'WSAIoctl':79,'WSAGetLastError':111,'WSASetLastError':112,
    'WSAStartup':115,'WSACleanup':116,'WSASocketW':121,'__WSAFDIsSet':151,
    'freeaddrinfo':191,'getaddrinfo':192,'getnameinfo':193,'inet_ntop':194,'inet_pton':195,
    'InetPtonW':300,'InetNtopW':301,
}
ORDERS = {
    'ws2_32.dll': WS2_ORD,
    'crypt32.dll': {n:i+1 for i,n in enumerate([
        'CertAddStoreToCollection','CertCloseStore','CertEnumCRLsInStore','CertEnumCertificatesInStore',
        'CertFreeCRLContext','CertFreeCertificateContext','CertGetEnhancedKeyUsage','CertOpenStore'])},
    'iphlpapi.dll': {n:i+1 for i,n in enumerate([
        'ConvertInterfaceLuidToNameW','FreeMibTable','GetIfTable2Ex','if_indextoname','if_nametoindex'])},
    'version.dll': {n:i+1 for i,n in enumerate([
        'GetFileVersionInfoSizeW','GetFileVersionInfoW','VerQueryValueW'])},
    'ole32.dll': {'ProgIDFromCLSID':1,'CoInitializeEx':2,'CoUninitialize':3,'OleInitialize':4,'OleUninitialize':5,
        'CoCreateInstance':6,'CoGetClassObject':7,'CoCreateGuid':8,'CoTaskMemAlloc':9,'CoTaskMemFree':10,
        'CoGetApartmentType':11,'CoIncrementMTAUsage':12,'CoAllowSetForegroundWindow':13,
        'CoRegisterInitializeSpy':14,'CoRevokeInitializeSpy':15,'StringFromGUID2':16,'RoGetAgileReference':17,
        'PropVariantClear':18,'PropVariantCopy':19},
    'oleaut32.dll': {'SysAllocString':2,'SysReAllocString':3,'SysAllocStringLen':4,
        'SysReAllocStringLen':5,'SysFreeString':6,'SysStringLen':7,
        'GetActiveObject':35,'GetErrorInfo':200},
}

# --- Edge launch probe stubs (Round 5): satisfy direct imports of msedge.exe/msedge_elf.dll ---
EDGE_FUNCS = {
    'api-ms-win-core-winrt-error-l1-1-1.dll': ['RoOriginateLanguageException'],
    'dbghelp.dll': ['SymCleanup','SymFromAddr','SymGetLineFromAddr64','SymGetModuleInfo64',
                    'SymGetSearchPathW','SymInitialize','SymSetOptions','SymSetSearchPathW'],
    'api-ms-win-core-winrt-l1-1-0.dll': ['RoGetActivationFactory','RoActivateInstance','RoInitialize','RoUninitialize'],
    'api-ms-win-core-winrt-string-l1-1-0.dll': ['WindowsCompareStringOrdinal','WindowsCreateString',
                    'WindowsCreateStringReference','WindowsDeleteString','WindowsGetStringRawBuffer'],
    'winmm.dll': ['timeBeginPeriod','timeEndPeriod','timeGetTime'],
    'shell32.dll': ['CommandLineToArgvW','SHGetFolderPathW','SHGetKnownFolderPath','ShellExecuteExW'],
    'shlwapi.dll': ['PathMatchSpecW'],
    'userenv.dll': ['CreateEnvironmentBlock','DestroyEnvironmentBlock'],
    'api-ms-win-core-synch-l1-2-0.dll': ['WaitOnAddress','WakeByAddressAll'],
}
TARGETS['bcryptprimitives.dll'] = r'''
X long long ProcessPrng(void *buf, u64 len) {
    if (!buf) return 0;
    unsigned char *p = (unsigned char *)buf;
    static u64 s = 0x9E3779B97F4A7C15ULL;
    for (u64 i = 0; i < len; i++) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; p[i] = (unsigned char)(s >> 32); }
    return 1;
}
X long long SystemPrng(void *buf, u64 len) { return ProcessPrng(buf, len); }
'''
ORDERS['bcryptprimitives.dll'] = {'ProcessPrng': 1, 'SystemPrng': 2}
for _n, _fns in EDGE_FUNCS.items():
    TARGETS[_n] = ''.join('X long long %s(void) { return 0; }\n' % f for f in _fns)
    ORDERS[_n] = {f: i + 1 for i, f in enumerate(_fns)}

# Round 25 (r101): WinRT activation must fail honestly (and clear out ptrs)
# instead of returning S_OK with a NULL interface (Edge dereferenced NULL).
# Provide a tiny self-consistent HSTRING so string helpers don't crash either.
_old_winrt = TARGETS['api-ms-win-core-winrt-l1-1-0.dll']
TARGETS['api-ms-win-core-winrt-l1-1-0.dll'] = r"""
X long long RoGetActivationFactory(void *hstr, const void *iid, void **ppv) {
    (void)hstr; (void)iid;
    if (ppv) *ppv = 0;
    return 0x80040154LL; /* REGDB_E_CLASSNOTREG */
}
X long long RoActivateInstance(void *hstr, void **ppv) {
    (void)hstr;
    if (ppv) *ppv = 0;
    return 0x80040154LL; /* REGDB_E_CLASSNOTREG */
}
X long long RoInitialize(unsigned int init) { (void)init; return 0; }
X void RoUninitialize(void) {}
"""
_old_wstr = TARGETS['api-ms-win-core-winrt-string-l1-1-0.dll']
TARGETS['api-ms-win-core-winrt-string-l1-1-0.dll'] = r"""
typedef unsigned int u32; typedef unsigned long long u64; typedef unsigned short u16;
static unsigned char g_hs_pool[1 << 16];
static u32 g_hs_off;
X long long WindowsCreateString(const u16 *src, u32 len, void **out) {
    if (!out) return 0x80070057LL;
    *out = 0;
    if (!src || !len) { return 0; }
    g_hs_off = (g_hs_off + 7u) & ~7u;
    if (g_hs_off + 4 + (len + 1) * 2 > sizeof(g_hs_pool)) return 0x8007000EULL;
    unsigned char *p = g_hs_pool + g_hs_off; g_hs_off += 4 + (len + 1) * 2;
    *(u32 *)p = len;
    u16 *c = (u16 *)(p + 4);
    for (u32 i = 0; i < len; i++) c[i] = src[i];
    c[len] = 0;
    *out = p;
    return 0;
}
X long long WindowsCreateStringReference(const u16 *src, u32 len, void *hdr, void **out) {
    (void)hdr;
    return WindowsCreateString(src, len, out);
}
X void WindowsDeleteString(void *hstr) { (void)hstr; }
X const u16 *WindowsGetStringRawBuffer(void *hstr, u32 *len) {
    if (!hstr) { if (len) *len = 0; return (const u16 *)0; }
    if (len) *len = *(u32 *)hstr;
    return (const u16 *)((unsigned char *)hstr + 4);
}
X long long WindowsCompareStringOrdinal(void *a, void *b, int *res) {
    u32 la = a ? *(u32 *)a : 0, lb = b ? *(u32 *)b : 0;
    const u16 *ca = a ? (const u16 *)((unsigned char *)a + 4) : 0;
    const u16 *cb = b ? (const u16 *)((unsigned char *)b + 4) : 0;
    u32 n = la < lb ? la : lb; int r = 0;
    for (u32 i = 0; i < n; i++) { if (ca[i] != cb[i]) { r = ca[i] < cb[i] ? -1 : 1; break; } }
    if (r == 0 && la != lb) r = la < lb ? -1 : 1;
    if (res) *res = r;
    return 0;
}
"""

# Round 25: exports imported by the real msedge.dll (Edge 159) from its direct
# import DLLs.  All are intentionally minimal stubs (return 0/-1) until the
# real networking/GDI/DWrite stack is available; they only let the NT10 loader
# bind msedge.dll's import table.
MSEDGE_EXTRA = {
    'winmm.dll': ['PlaySoundW','midiInAddBuffer','midiInClose','midiInGetDevCapsW','midiInGetNumDevs',
                  'midiInOpen','midiInPrepareHeader','midiInReset','midiInStart','midiInUnprepareHeader',
                  'midiOutClose','midiOutGetDevCapsW','midiOutGetNumDevs','midiOutLongMsg','midiOutOpen',
                  'midiOutPrepareHeader','midiOutReset','midiOutShortMsg','midiOutUnprepareHeader',
                  'waveInGetNumDevs','waveOutClose','waveOutGetNumDevs','waveOutOpen','waveOutPause',
                  'waveOutPrepareHeader','waveOutReset','waveOutRestart','waveOutUnprepareHeader','waveOutWrite'],
    'ws2_32.dll': ['FreeAddrInfoExW','GetAddrInfoExCancel','GetAddrInfoExW','WSACloseEvent','WSACreateEvent',
                   'WSAEnumNameSpaceProvidersW','WSAEnumNetworkEvents','WSAEnumProtocolsW','WSAEventSelect',
                   'WSAGetOverlappedResult','WSALookupServiceBeginW','WSALookupServiceEnd','WSALookupServiceNextW',
                   'WSARecv','WSARecvFrom','WSAResetEvent','WSASend','WSASendTo','WSASetEvent','WSASetServiceW',
                   'WSAWaitForMultipleEvents','WSCEnumProtocols','WSCGetProviderPath','gethostname'],
    'crypt32.dll': ['CertAddCertificateContextToStore','CertAddEncodedCertificateToStore',
                    'CertCompareCertificateName','CertControlStore','CertDuplicateCertificateContext',
                    'CertFindCertificateInStore','CertFindChainInStore','CertGetCertificateContextProperty',
                    'CertGetIntendedKeyUsage','CertGetNameStringW','CertOpenSystemStoreW',
                    'CertSetCertificateContextProperty','CertVerifyCertificateChainPolicy','CertVerifyTimeValidity',
                    'CryptAcquireCertificatePrivateKey','CryptDecodeObject','CryptFindOIDInfo','CryptMsgClose',
                    'CryptMsgGetParam','CryptProtectData','CryptProtectMemory','CryptQueryObject',
                    'CryptUnprotectData','CryptUnprotectMemory','CryptVerifyCertificateSignatureEx'],
    'version.dll': ['GetFileVersionInfoExW','GetFileVersionInfoSizeExW'],
    'dwrite.dll': ['DWriteCreateFactory'],
}
for _n, _fns in MSEDGE_EXTRA.items():
    body = ''.join('X long long %s(void) { return 0; }\n' % f for f in _fns)
    TARGETS[_n] = TARGETS.get(_n, '') + body
    ORDERS.setdefault(_n, {})
    nxt = max(ORDERS[_n].values()) + 1 if ORDERS[_n] else 1
    for f in _fns:
        if f not in ORDERS[_n]:
            ORDERS[_n][f] = nxt; nxt += 1

# Round 25: winmm!timeGetTime must return real milliseconds. Chromium's
# TimeTicks::Now() fast path (selected when the QPC bypass flag is cleared) reads
# it directly; returning 0 makes ChromeMain receive a 0 TimeTicks and CHECK-fail.
TARGETS['winmm.dll'] = ''.join(
    'X long long %s(void) { return 0; }\n' % f
    for f in (EDGE_FUNCS['winmm.dll'] + MSEDGE_EXTRA['winmm.dll']) if f != 'timeGetTime') + r"""
X u32 timeGetTime(void) {
    volatile u32 *k = (volatile u32 *)0x7FFE0320ULL;
    u32 lo, hi;
    do { hi = k[1]; lo = k[0]; } while (hi != k[1]);
    return lo;
}
"""


# Round 25 (r91): export the whole OLEAUT32 surface with the REAL Windows
# ordinals (from ReactOS oleaut32.spec) so Edge's table-driven resolver
# (LoadLibraryA("OLEAUT32.dll") + GetProcAddress(ordinal 35/200/162/...))
# succeeds.  A handful of entry points have tiny real implementations.
OLEAUT_SPECIAL = {
'SysAllocString','SysAllocStringLen','SysReAllocString','SysReAllocStringLen',
'SysAllocStringByteLen','SysFreeString','SysStringLen','GetActiveObject',
'GetErrorInfo','SetErrorInfo','CreateErrorInfo','LoadRegTypeLib','LoadTypeLib',
'LoadTypeLibEx','QueryPathOfRegTypeLib','RegisterTypeLib'}
OLEAUT_SPECIAL_C = r"""
static unsigned char g_bstr_pool[1 << 20];
static unsigned long g_bstr_off;
static unsigned short *bstr_alloc_len(const unsigned short *w, unsigned int n) {
    unsigned long need = 4 + (unsigned long)(n + 1) * 2, base;
    g_bstr_off = (g_bstr_off + 7UL) & ~7UL;
    if (g_bstr_off + need > sizeof(g_bstr_pool)) return 0;
    base = g_bstr_off; g_bstr_off += need;
    *(unsigned int *)(g_bstr_pool + base) = n * 2;
    unsigned short *d = (unsigned short *)(g_bstr_pool + base + 4);
    unsigned int i;
    for (i = 0; i < n; i++) d[i] = w ? w[i] : 0;
    d[n] = 0;
    return d;
}
X unsigned short *SysAllocString(const unsigned short *w) {
    unsigned int n = 0; if (w) while (w[n]) n++;
    return bstr_alloc_len(w, n);
}
X unsigned short *SysAllocStringLen(const unsigned short *w, unsigned int n) { return bstr_alloc_len(w, n); }
X int SysReAllocString(unsigned short **pb, const unsigned short *w) {
    unsigned int n = 0; if (w) while (w[n]) n++;
    if (pb) *pb = bstr_alloc_len(w, n); return pb ? 1 : 0;
}
X int SysReAllocStringLen(unsigned short **pb, const unsigned short *w, unsigned int n) {
    if (pb) *pb = bstr_alloc_len(w, n); return pb ? 1 : 0;
}
X unsigned short *SysAllocStringByteLen(const char *src, unsigned int n) {
    unsigned long need = 4 + (unsigned long)n + 2, base;
    g_bstr_off = (g_bstr_off + 7UL) & ~7UL;
    if (g_bstr_off + need > sizeof(g_bstr_pool)) return 0;
    base = g_bstr_off; g_bstr_off += need;
    *(unsigned int *)(g_bstr_pool + base) = n;
    unsigned char *d = g_bstr_pool + base + 4; unsigned int i;
    for (i = 0; i < n; i++) d[i] = src ? (unsigned char)src[i] : 0;
    d[n] = 0; d[n + 1] = 0;
    return (unsigned short *)d;
}
X void SysFreeString(const unsigned short *b) { (void)b; }
X unsigned int SysStringLen(const unsigned short *b) {
    if (!b) return 0; return *(const unsigned int *)((const unsigned char *)b - 4) / 2;
}
X unsigned int GetActiveObject(void *rclsid, void *reserved, void **ppunk) {
    (void)rclsid; (void)reserved; if (ppunk) *ppunk = 0; return 0x800401E3u;
}
X unsigned int GetErrorInfo(unsigned int res, void **out) { (void)res; if (out) *out = 0; return 1; }
X unsigned int SetErrorInfo(unsigned int res, void *info) { (void)res; (void)info; return 0; }
X unsigned int CreateErrorInfo(void **out) { if (out) *out = 0; return 0x80004005u; }
X unsigned int LoadTypeLib(const unsigned short *w, void **out) { (void)w; if (out) *out = 0; return 0x8002801Du; }
X unsigned int LoadTypeLibEx(const unsigned short *w, unsigned int r, void **out) { (void)w; (void)r; if (out) *out = 0; return 0x8002801Du; }
X unsigned int LoadRegTypeLib(void *a, void *b, void *c, void *d, void **out) {
    (void)a; (void)b; (void)c; (void)d; if (out) *out = 0; return 0x8002801Du;
}
X unsigned int QueryPathOfRegTypeLib(void *a, void *b, void *c, void *d, void **out) {
    (void)a; (void)b; (void)c; (void)d; if (out) *out = 0; return 0x8002801Du;
}
X unsigned int RegisterTypeLib(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
"""
def _gen_oleaut():
    import re
    ords = {}
    pat = re.compile(r'^\s*(\d+)\s+(.*)$')
    for ln in open(os.path.join(ROOT, '..', 'dll', 'win32', 'oleaut32', 'oleaut32.spec')):
        m = pat.match(ln)
        if not m: continue
        name = None
        for tok in m.group(2).split():
            if tok.startswith('-') or tok in ('stdcall','cdecl','varargs','stub','private','import'): continue
            name = tok.split('(')[0]; break
        if not name or not re.match(r'^[A-Za-z_][A-Za-z0-9_]*$', name): continue
        ords[int(m.group(1))] = name
    body = OLEAUT_SPECIAL_C + '\n'
    for _, name in sorted(ords.items()):
        if name in OLEAUT_SPECIAL: continue
        body += 'X long long %s(void) { return 0; }\n' % name
    TARGETS['oleaut32.dll'] = body
    ORDERS['oleaut32.dll'] = {name: o for o, name in ords.items()}
_gen_oleaut()

# Round 25 (r93): DWriteCreateFactory must not report S_OK without producing a
# factory pointer (Edge dereferenced NULL right after the call).  Report E_FAIL
# so the caller takes its no-DirectWrite fallback path.
TARGETS['dwrite.dll'] = r"""
typedef unsigned int u32; typedef unsigned long long u64;
static unsigned char g_dw_pool[1 << 16];
static u32 g_dw_off;
static void *dw_alloc(u32 n) {
    g_dw_off = (g_dw_off + 15u) & ~15u;
    if (g_dw_off + n > sizeof(g_dw_pool)) return 0;
    void *p = g_dw_pool + g_dw_off; g_dw_off += n;
    unsigned char *q = (unsigned char *)p; for (u32 i = 0; i < n; i++) q[i] = 0;
    return p;
}
typedef long long (*dw_fn)(void);
static dw_fn g_dw_vt[80];
static void *g_dw_factory;
static unsigned int dw_qi(void *self, const void *iid, void **out) { (void)iid; if (out) *out = self; return 0; }
static unsigned int dw_addref(void *self) { (void)self; return 1; }
static unsigned int dw_release(void *self) { (void)self; return 1; }
static unsigned int dw_notimpl(void) { return 0x80004001u; }
static unsigned int dw_ok(void) { return 0; }
static unsigned int dw_collection_count(void *self) { (void)self; return 0; }
static dw_fn g_dw_cvt[80];
static dw_fn g_dw_fvt[80];
static void *g_dw_fallback;
static void *dw_get_fallback(void *self, void **out_void) {
    (void)self;
    if (!g_dw_fallback) {
        for (int i = 0; i < 80; i++) g_dw_fvt[i] = (dw_fn)dw_notimpl;
        g_dw_fvt[0] = (dw_fn)dw_qi; g_dw_fvt[1] = (dw_fn)dw_addref; g_dw_fvt[2] = (dw_fn)dw_release;
        g_dw_fallback = dw_alloc(16);
        *(void **)g_dw_fallback = (void *)g_dw_fvt;
    }
    if (out_void) *out_void = g_dw_fallback;
    return 0;
}
static void *g_dw_collection;
static void *dw_get_collection(void *self, void **out_void, unsigned int check) {
    (void)self; (void)check;
    if (!g_dw_collection) {
        for (int i = 0; i < 80; i++) g_dw_cvt[i] = (dw_fn)dw_notimpl;
        g_dw_cvt[0] = (dw_fn)dw_qi; g_dw_cvt[1] = (dw_fn)dw_addref; g_dw_cvt[2] = (dw_fn)dw_release;
        g_dw_cvt[3] = (dw_fn)dw_collection_count;
        g_dw_collection = dw_alloc(16);
        *(void **)g_dw_collection = (void *)g_dw_cvt;
    }
    if (out_void) *out_void = g_dw_collection;
    return 0;
}
static unsigned int DWriteCreateFactory_impl(unsigned int factoryType, const void *iid, void **out, void *self) {
    (void)factoryType; (void)iid; (void)self;
    if (!g_dw_factory) {
        for (int i = 0; i < 80; i++) g_dw_vt[i] = (dw_fn)dw_notimpl;
        g_dw_vt[0] = (dw_fn)dw_qi; g_dw_vt[1] = (dw_fn)dw_addref; g_dw_vt[2] = (dw_fn)dw_release;
        g_dw_vt[3] = (dw_fn)dw_get_collection; /* IDWriteFactory::GetSystemFontCollection */
        g_dw_vt[15] = (dw_fn)dw_ok;            /* CreateTextFormat (stub) */
        g_dw_vt[24] = (dw_fn)dw_get_collection;/* IDWriteFactory1::GetEudcFontCollection */
        g_dw_vt[26] = (dw_fn)dw_get_fallback;  /* IDWriteFactory2::GetSystemFontFallback */
        g_dw_factory = dw_alloc(16);
        *(void **)g_dw_factory = (void *)g_dw_vt;
    }
    if (out) *out = g_dw_factory;
    return 0;
}
X unsigned int DWriteCreateFactory(unsigned int factoryType, const void *iid, void **out) {
    return DWriteCreateFactory_impl(factoryType, iid, out, 0);
}
"""
ORDERS['dwrite.dll'] = {'DWriteCreateFactory': 1}

TARGETS['comctl32.dll'] = r"""
X unsigned int InitCommonControlsEx(const void *icc) { (void)icc; return 1; }
X long long ImageList_Add(void *il, void *hbmp, void *hmask) { (void)il; (void)hbmp; (void)hmask; return 0; }
X long long ImageList_Create(int cx, int cy, unsigned int flags, int initial, int grow) { (void)cx; (void)cy; (void)flags; (void)initial; (void)grow; return 0x5A5A0001LL; }
X unsigned int ImageList_Destroy(void *il) { (void)il; return 1; }
X long long ImageList_ReplaceIcon(void *il, int index, void *hicon) { (void)il; (void)index; (void)hicon; return 0; }
X unsigned int SetWindowSubclass(void *hwnd, void *pfn, unsigned long long id, unsigned long long ref) { (void)hwnd; (void)pfn; (void)id; (void)ref; return 1; }
X unsigned int GetWindowSubclass(void *hwnd, void *pfn, unsigned long long id, void *ref) { (void)hwnd; (void)pfn; (void)id; (void)ref; return 0; }
X unsigned int RemoveWindowSubclass(void *hwnd, void *pfn, unsigned long long id) { (void)hwnd; (void)pfn; (void)id; return 1; }
X long long DefSubclassProc(void *hwnd, unsigned int msg, unsigned long long wp, long long lp) { (void)hwnd; (void)msg; (void)wp; (void)lp; return 0; }
"""
TARGETS['shell32.dll'] = r"""
typedef unsigned int u32; typedef unsigned short u16; typedef unsigned long long u64;
static u16 g_known[8][128];
static u32 g_known_i;
static int guid_eq(const unsigned char *g, const unsigned char *b16) {
    for (int i = 0; i < 16; i++) if (g[i] != b16[i]) return 0;
    return 1;
}
static u16 *wset(u16 *d, const char *s) {
    u32 i = 0;
    while (s[i]) { d[i] = (u16)(unsigned char)s[i]; i++; }
    d[i] = 0; return d;
}
X long long SHGetKnownFolderPath(const unsigned char *rfid, unsigned int flags, void *token, u16 **out) {
    static const unsigned char kDownloads[16] = {0x90,0xe2,0x4d,0x37,0x3f,0x12,0x65,0x45,0x91,0x64,0x39,0xc4,0x92,0x5e,0x46,0x7b};
    static const unsigned char kLocal[16]     = {0x85,0x27,0xb3,0xf1,0xba,0x6f,0xcf,0x4f,0x9d,0x55,0x7b,0x8e,0x7f,0x15,0x70,0x91};
    static const unsigned char kRoaming[16]   = {0xdb,0x85,0xe6,0x3e,0xf9,0x65,0xf6,0x4c,0xa0,0x3a,0xe3,0xef,0x65,0x72,0x9f,0x3d};
    static const unsigned char kProfile[16]   = {0x8f,0x85,0x6c,0x5e,0x22,0x0e,0x60,0x47,0x9a,0xfe,0xea,0x33,0x17,0xb6,0x71,0x73};
    static const unsigned char kDesktop[16]   = {0x3a,0xcc,0xbf,0xb4,0x2c,0xdb,0x4c,0x42,0xb0,0x29,0x7f,0xe9,0x9a,0x87,0xc6,0x41};
    static const unsigned char kProgramData[16]={0x82,0x5d,0xab,0x62,0xc1,0xfd,0xc3,0x4d,0xa9,0xdd,0x07,0x0d,0x1d,0x49,0x5d,0x97};
    static const unsigned char kWindows[16]   = {0x04,0xf4,0x8b,0xf3,0x43,0x1d,0xf2,0x42,0x93,0x05,0x67,0xde,0x0b,0x28,0xfc,0x23};
    static const unsigned char kSystem[16]    = {0x77,0x0e,0xc1,0x1a,0xe7,0x02,0x5d,0x4e,0xb7,0x44,0x2e,0xb1,0xae,0x51,0x98,0xb7};
    static const unsigned char kProgramFiles[16]={0xb6,0x63,0x5e,0x90,0xbf,0xc1,0x4e,0x49,0xb2,0x9c,0x65,0xb7,0x32,0xd3,0xd2,0x1a};
    const char *path = "C:\\Users\\User\\AppData\\Local";
    if (!out) return 0x80070057LL;
    if (rfid) {
        if (guid_eq(rfid, kDownloads)) path = "C:\\Users\\User\\Downloads";
        else if (guid_eq(rfid, kLocal)) path = "C:\\Users\\User\\AppData\\Local";
        else if (guid_eq(rfid, kRoaming)) path = "C:\\Users\\User\\AppData\\Roaming";
        else if (guid_eq(rfid, kProfile)) path = "C:\\Users\\User";
        else if (guid_eq(rfid, kDesktop)) path = "C:\\Users\\User\\Desktop";
        else if (guid_eq(rfid, kProgramData)) path = "C:\\ProgramData";
        else if (guid_eq(rfid, kWindows)) path = "C:\\Windows";
        else if (guid_eq(rfid, kSystem)) path = "C:\\Windows\\System32";
        else if (guid_eq(rfid, kProgramFiles)) path = "C:\\Program Files";
    }
    *out = wset(g_known[g_known_i++ & 7], path);
    return 0;
}
X long long SHGetFolderPathW(void *hwnd, int csidl, void *token, unsigned int flags, u16 *pszPath) {
    (void)hwnd; (void)token; (void)flags;
    if (!pszPath) return 0x80004005LL;
    const char *path = "C:\\Users\\User\\AppData\\Roaming";
    int base = csidl & 0xff;
    if (base == 0x1a) path = "C:\\Users\\User\\AppData\\Roaming";      /* CSIDL_APPDATA */
    else if (base == 0x1c) path = "C:\\Users\\User\\AppData\\Local";   /* CSIDL_LOCAL_APPDATA */
    else if (base == 0x05) path = "C:\\Users\\User\\Documents";
    else if (base == 0x10) path = "C:\\Users\\User\\Desktop";
    else if (base == 0x23) path = "C:\\ProgramData";
    else if (base == 0x24) path = "C:\\Windows";
    else if (base == 0x25) path = "C:\\Windows\\System32";
    wset(pszPath, path);
    return 0;
}
X void *CommandLineToArgvW(const u16 *cmd, int *argc) { (void)cmd; if (argc) *argc = 0; return 0; }
X long long ShellExecuteExW(void *info) { (void)info; return 0; }
/* Round 25 r125: Edge calls SHGetPropertyStoreForWindow(hwnd, &IID_IPropertyStore, &store).
 * Historically unresolved -> generic stub returned S_OK with a NULL out pointer,
 * so RenderProcessHostImpl (window property setup) dereferenced NULL. Return E_FAIL
 * (FAILED check causes Edge to skip the AppUserModel property block cleanly). */
X long long SHGetPropertyStoreForWindow(void *hwnd, const void *iid, void **out) {
    (void)hwnd; (void)iid; if (out) *out = 0; return 0x80004005LL;
}
"""
ORDERS['shell32.dll'] = {'CommandLineToArgvW': 1, 'SHGetFolderPathW': 2, 'SHGetKnownFolderPath': 3, 'ShellExecuteExW': 4, 'SHGetPropertyStoreForWindow': 5}
TARGETS['CFGMGR32.dll'] = r'''
X long long CM_Get_DevNode_PropertyW(unsigned int dn, const void *pk, unsigned int *pt, unsigned char *buf, unsigned int *sz, unsigned int fl) {
    (void)dn; (void)pk; (void)fl;
    if (pt) *pt = 0;
    if (sz) *sz = 0;
    (void)buf;
    return 13; /* CR_FAILURE */
}
X long long CM_Get_Device_IDW(unsigned int dn, unsigned short *buf, unsigned int len, unsigned int fl) {
    (void)dn; (void)fl;
    if (buf && len) buf[0] = 0;
    return 4; /* CR_NO_SUCH_DEVNODE */
}
X long long CM_Get_Parent(unsigned int *pdn, unsigned int dn, unsigned int fl) {
    (void)pdn; (void)dn; (void)fl; return 4;
}
X long long CM_Locate_DevNodeW(unsigned int *pdn, unsigned short *id, unsigned int fl) {
    (void)pdn; (void)id; (void)fl; return 4;
}
'''
ORDERS['CFGMGR32.dll'] = {'CM_Get_DevNode_PropertyW': 1, 'CM_Get_Device_IDW': 2, 'CM_Get_Parent': 3, 'CM_Locate_DevNodeW': 4}
TARGETS['cryptbase.dll'] = r'''
static u64 g_cb_state = 0;
static u64 cb_next(void) {
    u64 x = g_cb_state;
    if (!x) {
        unsigned int lo, hi;
        __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
        x = ((u64)hi << 32) | lo;
        x ^= (u64)(unsigned long long)&g_cb_state * 0x9E3779B97F4A7C15ULL;
        if (!x) x = 0x123456789ABCDEFULL;
    }
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    g_cb_state = x;
    return x;
}
X unsigned char SystemFunction036(void *buf, unsigned int len) {
    unsigned char *p = (unsigned char *)buf;
    unsigned int i;
    if (!buf) return 0;
    for (i = 0; i < len; i++) p[i] = (unsigned char)cb_next();
    return 1;
}
X int SystemFunction040(void *buf, unsigned int len, unsigned int fl) { (void)buf; (void)len; (void)fl; return (int)0xC0000002; }
X int SystemFunction041(void *buf, unsigned int len, unsigned int fl) { (void)buf; (void)len; (void)fl; return (int)0xC0000002; }
'''
ORDERS['cryptbase.dll'] = {'SystemFunction036': 1, 'SystemFunction040': 2, 'SystemFunction041': 3}
ORDERS['comctl32.dll'] = {'ImageList_Add': 142, 'ImageList_Create': 146, 'ImageList_Destroy': 147, 'ImageList_ReplaceIcon': 171, 'InitCommonControlsEx': 180, 'SetWindowSubclass': 410, 'GetWindowSubclass': 411, 'RemoveWindowSubclass': 412, 'DefSubclassProc': 413}

# Round 25 r134: gdi32full.dll (real GDI host, imported by gdi32.dll's ext-ms
# delay imports) imports exactly two C++ runtime functions from msvcp_win.dll:
#   std::_Xlength_error(char const*)  and  std::_Random_device()
# Provide a minimal MSVCP_WIN stub exporting those decorated names so
# gdi32full.dll can bind its import table.
TARGETS['msvcp_win.dll'] = r'''
X void msvcp_xlength_error(const char *s) __asm__("?_Xlength_error@std@@YAXPEBD@Z");
X void msvcp_xlength_error(const char *s) { (void)s; }
X u32 msvcp_random_device(void) __asm__("?_Random_device@std@@YAIXZ");
X u32 msvcp_random_device(void) {
    static u64 st;
    if (!st) { unsigned int lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); st = ((u64)hi << 32) | lo; if (!st) st = 0x9E3779B97F4A7C15ULL; }
    st ^= st << 13; st ^= st >> 7; st ^= st << 17;
    return (u32)st;
}
'''
ORDERS['msvcp_win.dll'] = {'?_Xlength_error@std@@YAXPEBD@Z': 1, '?_Random_device@std@@YAIXZ': 2}

# Round 25 (r149): DirectWrite stub v2 -- instrumented.  Every COM vtable slot
# of the fake IDWriteFactory / IDWriteFontCollection / IDWriteFontFallback gets
# its own logging stub (syscall 0x1fb utrace: a1=0xD0000000|base<<16|slot,
# a2=return address) so the serial log shows exactly which DirectWrite methods
# Chromium/Skia calls and from where.  Slots 0..2 = IUnknown, 3 = factory
# GetSystemFontCollection / collection GetFontFamilyCount, etc.
_dw_parts = [r'''
typedef unsigned int u32; typedef unsigned long long u64; typedef unsigned short u16;
static long long dw_sys(long long a1, long long a2) {
    long long r;
    register long long r10 __asm__("r10") = a1;
    register long long rdx __asm__("rdx") = a2;
    __asm__ volatile("movl $0x1fb, %%eax\n\tsyscall" : "=a"(r) : "r"(r10), "r"(rdx) : "rcx", "r11", "memory");
    return r;
}
static void dw_log(u32 base, u32 slot, void *ra) {
    dw_sys((long long)(0xD0000000ULL | ((u64)base << 16) | (slot & 0xFFFFu)), (long long)(u64)ra);
}
static unsigned char g_dw_pool[1 << 16];
static u32 g_dw_off;
static void *dw_alloc(u32 n) {
    g_dw_off = (g_dw_off + 15u) & ~15u;
    if (g_dw_off + n > sizeof(g_dw_pool)) return 0;
    void *p = g_dw_pool + g_dw_off; g_dw_off += n;
    unsigned char *q = (unsigned char *)p; for (u32 i = 0; i < n; i++) q[i] = 0;
    return p;
}
typedef long long (*dw_fn)(void);
''']
for _b in (1, 2, 3):
    for _i in range(80):
        _dw_parts.append("static long long dws_%d_%d(void *s,long long a,long long b,long long c,long long d,long long e,long long f){(void)s;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;dw_log(%du,%du,(void*)__builtin_return_address(0));return 0x80004001u;}\n" % (_b, _i, _b, _i))
_dw_parts.append(r'''
static dw_fn g_dw_vt[80], g_dw_cvt[80], g_dw_fvt[80];
static void *g_dw_factory, *g_dw_collection, *g_dw_fallback;
static unsigned int dw_qi(void *self, const void *iid, void **out) {
    dw_log(15u, 1u, (void *)__builtin_return_address(0));
    if (iid) dw_sys(0xD0F00001LL, (long long)(u64)*(const u32 *)iid);
    if (out) *out = self;
    return 0;
}
static unsigned int dw_addref(void *self) { (void)self; return 1; }
static unsigned int dw_release(void *self) { (void)self; return 1; }
static unsigned int dw_ok(void *self) { (void)self; return 0; }
static unsigned int dw_f_getcol24(void *self, void **out, u32 check) { (void)self;(void)check; dw_log(1u,24u,(void*)__builtin_return_address(0)); if (out) *out = g_dw_collection; return 0; }
static unsigned int dw_c_count(void *self) { (void)self; dw_log(2u,3u,(void*)__builtin_return_address(0)); return 0; }
static unsigned int dw_f_fallback(void *self, void **out) {
    (void)self; dw_log(1u,26u,(void*)__builtin_return_address(0));
    if (!g_dw_fallback) { g_dw_fallback = dw_alloc(16); *(void **)g_dw_fallback = (void *)g_dw_fvt; }
    if (out) *out = g_dw_fallback; return 0;
}
static unsigned int dw_f_getcol(void *self, void **out, u32 check) { (void)self;(void)check; dw_log(1u,3u,(void*)__builtin_return_address(0)); if (out) *out = g_dw_collection; return 0; }
static unsigned int dw_f_oklog(void *self) { (void)self; dw_log(1u,15u,(void*)__builtin_return_address(0)); return 0; }
static void dw_fill(void) {
    dw_fn *vt;
    vt = g_dw_vt;
''')
for _i in range(80):
    _dw_parts.append("    vt[%d] = (dw_fn)dws_1_%d;\n" % (_i, _i))
_dw_parts.append("    vt = g_dw_cvt;\n")
for _i in range(80):
    _dw_parts.append("    vt[%d] = (dw_fn)dws_2_%d;\n" % (_i, _i))
_dw_parts.append("    vt = g_dw_fvt;\n")
for _i in range(80):
    _dw_parts.append("    vt[%d] = (dw_fn)dws_3_%d;\n" % (_i, _i))
_dw_parts.append(r'''
    g_dw_vt[0] = (dw_fn)dw_qi; g_dw_vt[1] = (dw_fn)dw_addref; g_dw_vt[2] = (dw_fn)dw_release;
    g_dw_vt[3] = (dw_fn)dw_f_getcol; g_dw_vt[15] = (dw_fn)dw_f_oklog; g_dw_vt[24] = (dw_fn)dw_f_getcol24; g_dw_vt[26] = (dw_fn)dw_f_fallback;
    g_dw_cvt[0] = (dw_fn)dw_qi; g_dw_cvt[1] = (dw_fn)dw_addref; g_dw_cvt[2] = (dw_fn)dw_release; g_dw_cvt[3] = (dw_fn)dw_c_count;
    g_dw_fvt[0] = (dw_fn)dw_qi; g_dw_fvt[1] = (dw_fn)dw_addref; g_dw_fvt[2] = (dw_fn)dw_release;
    g_dw_factory = dw_alloc(16); *(void **)g_dw_factory = (void *)g_dw_vt;
    g_dw_collection = dw_alloc(16); *(void **)g_dw_collection = (void *)g_dw_cvt;
}
X unsigned int DWriteCreateFactory(unsigned int factoryType, const void *iid, void **out) {
    (void)factoryType;
    dw_sys(0xD0F00000LL, iid ? (long long)(u64)*(const u32 *)iid : 0);
    if (!g_dw_factory) dw_fill();
    if (out) *out = g_dw_factory;
    return 0;
}
''')
TARGETS['dwrite.dll'] = ''.join(_dw_parts)
ORDERS['dwrite.dll'] = {'DWriteCreateFactory': 1}

# Round 25 (r151): DirectWrite stub v3 -- real (minimal) font model.
# r149 trace showed Skia/SkFontMgr_DirectWrite calls:
#   DWriteCreateFactory -> factory.3 GetSystemFontCollection
#   -> QI -> DWriteCreateFactory(IDWriteFactory5 iid) -> factory.26 GetSystemFontFallback
#   -> collection.5 FindFamilyName -> (failed) -> Chromium font fallback loop.
# Now: collection has 1 family "Segoe UI" with 1 regular font + face, and
# FindFamilyName accepts any requested family (index 0), so Skia matchFamilyStyle
# returns a typeface instead of triggering the fallback loop.
_dq = [r'''
typedef unsigned int u32; typedef unsigned long long u64; typedef unsigned short u16; typedef long long LL;
static long long dw_sys(long long a1, long long a2) {
    long long r;
    register long long r10 __asm__("r10") = a1;
    register long long rdx __asm__("rdx") = a2;
    __asm__ volatile("movl $0x1fb, %%eax\n\tsyscall" : "=a"(r) : "r"(r10), "r"(rdx) : "rcx", "r11", "memory");
    return r;
}
static void dw_log(u32 base, u32 slot, void *ra) {
    dw_sys((long long)(0xD0000000ULL | ((u64)base << 16) | (slot & 0xFFFFu)), (long long)(u64)ra);
}
static unsigned char g_dw_pool[1 << 16];
static u32 g_dw_off;
static void *dw_alloc(u32 n) {
    g_dw_off = (g_dw_off + 15u) & ~15u;
    if (g_dw_off + n > sizeof(g_dw_pool)) return 0;
    void *p = g_dw_pool + g_dw_off; g_dw_off += n;
    unsigned char *q = (unsigned char *)p; for (u32 i = 0; i < n; i++) q[i] = 0;
    return p;
}
typedef long long (*dw_fn)(void);
''']
for _b in (1, 2, 3, 4, 5, 6, 7):
    for _i in range(80):
        _dq.append("static long long dwq_%d_%d(void *s,long long a,long long b,long long c,long long d,long long e,long long f){(void)s;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;dw_log(%du,%du,(void*)__builtin_return_address(0));return 0x80004001u;}\n" % (_b, _i, _b, _i))
_dq.append(r'''
/* base: 1=factory 2=collection 3=family 4=font 5=face 6=localizedstrings 7=fallback/dummysubstr */
static dw_fn g_vt1[80], g_vt2[80], g_vt3[80], g_vt4[80], g_vt5[80], g_vt6[80], g_vt7[80];
static void *g_factory, *g_coll, *g_family, *g_font, *g_face, *g_lstr_family, *g_lstr_face, *g_fallback, *g_nsub;
static const u16 S_SEGOE[] = {'S','e','g','o','e',' ','U','I',0};
static const u16 S_REG[] = {'R','e','g','u','l','a','r',0};
static const u16 S_ENUS[] = {'e','n','-','U','S',0};
static u32 dw_hr(long long v) { return (u32)v; }
static LL q_qi(void *self, const void *iid, void **out) {
    dw_log(1u, 1u, (void *)__builtin_return_address(0));
    if (iid) dw_sys(0xD0F00001LL, (long long)(u64)*(const u32 *)iid);
    if (out) *out = self;
    return 0;
}
static LL q_addref(void *self) { (void)self; return 1; }
static LL q_release(void *self) { (void)self; return 1; }
static LL q_getcol(void *self, void **out, u32 check) { (void)self; (void)check; dw_log(1u, 3u, (void*)__builtin_return_address(0)); if (out) *out = g_coll; return 0; }
static LL q_getcol24(void *self, void **out, u32 check) { (void)self; (void)check; if (out) *out = g_coll; return 0; }
static LL q_fallback(void *self, void **out) { (void)self; if (out) *out = g_fallback; return 0; }
static LL q_fnsub(void *self, u32 method, const u16 *loc, u32 ignore, void **out) {
    (void)self; (void)method; (void)loc; (void)ignore; dw_log(1u, 22u, (void*)__builtin_return_address(0));
    if (out) *out = g_nsub; return 0;
}
static LL q_ctf(void *self, void *a, void *b, void *c, void *d, void *e) { (void)self;(void)a;(void)b;(void)c;(void)d;(void)e; return 0x80004001u; }
/* collection (base 2) */
static LL c_count(void *self) { (void)self; return 1; }
static LL c_getfamily(void *self, u32 idx, void **out) { (void)self; if (idx != 0) return 0x80070057u; if (out) *out = g_family; return 0; }
static LL c_findfamily(void *self, const u16 *name, u32 *idx, u32 *exists) {
    (void)self;
    u64 tag = 0; if (name) { for (int i = 0; i < 4; i++) tag |= (u64)(name[i] & 0xff) << (8 * i); }
    dw_sys(0xD0F00002LL, (long long)tag);
    if (idx) *idx = 0; if (exists) *exists = 1; return 0;
}
/* family (base 3) */
static LL y_getcoll(void *self, void **out) { (void)self; if (out) *out = g_coll; return 0; }
static LL y_count(void *self) { (void)self; return 1; }
static LL y_getfont(void *self, u32 idx, void **out) { (void)self; (void)idx; if (out) *out = g_font; return 0; }
static LL y_names(void *self, void **out) { (void)self; if (out) *out = g_lstr_family; return 0; }
static LL y_firstmatch(void *self, u32 w, u32 st, u32 sty, void **out) { (void)self;(void)w;(void)st;(void)sty; if (out) *out = g_font; return 0; }
static LL y_matching(void *self, u32 w, u32 st, u32 sty, void **out) { (void)self;(void)w;(void)st;(void)sty; if (out) *out = g_family; return 0; }
/* font (base 4) */
static void put_metrics(void *p) {
    u16 *m = (u16 *)p;
    if (!m) return;
    m[0] = 2048; m[1] = 1825; m[2] = (u16)-443; m[3] = 0; m[4] = 1409; m[5] = 1024;
    m[6] = (u16)-235; m[7] = 191; m[8] = 629; m[9] = 150;
}
static LL f_metrics(void *self, void *out) { (void)self; put_metrics(out); return 0; }
static LL f_facenames(void *self, void **out) { (void)self; if (out) *out = g_lstr_face; return 0; }
static LL f_info(void *self, u32 id, void **out, u32 *exists) { (void)self; (void)id; if (out) *out = 0; if (exists) *exists = 0; return 0; }
static LL f_zero(void *self) { (void)self; return 0; }
static LL f_weight(void *self) { (void)self; return 400; }
static LL f_stretch(void *self) { (void)self; return 5; }
static LL f_haschar(void *self, u32 cp, u32 *exists) { (void)self; (void)cp; if (exists) *exists = 1; return 0; }
static LL f_family(void *self, void **out) { (void)self; if (out) *out = g_family; return 0; }
static LL f_createface(void *self, void **out) { (void)self; if (out) *out = g_face; return 0; }
/* fontface (base 5) */
static LL a_metrics(void *self, void *out) { (void)self; put_metrics(out); return 0; }
static LL a_glyphcount(void *self) { (void)self; return 0x1000; }
static LL a_designmetrics(void *self, const u16 *gids, u32 cnt, void *out, u32 a, u32 b) {
    (void)self;(void)a;(void)b;
    int *m = (int *)out;
    if (m) for (u32 i = 0; i < cnt; i++) {
        m[i*7+0] = 1024; m[i*7+1] = 0; m[i*7+2] = 0; m[i*7+3] = 1400; m[i*7+4] = 0; m[i*7+5] = 2048; m[i*7+6] = 1825;
    }
    (void)gids; return 0;
}
static LL a_glyphindices(void *self, const u32 *cps, u32 cnt, u16 *out) {
    (void)self; if (cps && out) for (u32 i = 0; i < cnt; i++) { u32 c = cps[i]; out[i] = (u16)((c < 0x100 && c >= 0x20) ? c : 1); }
    return 0;
}
static LL a_trytable(void *self, void *tag, void **table, u32 *size, u32 *exists, void *ctx) {
    (void)self;(void)tag;(void)ctx; if (table) *table = 0; if (size) *size = 0; if (exists) *exists = 0; return 1;
}
static LL a_gticket(void *self, void *a) { (void)self;(void)a; return 0; }
static LL a_outline(void *self, float a, void *b, void *c, u32 d, u32 e, void *f, void *g, void *h, void *i, void *j, void *k) {
    (void)self;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;(void)i;(void)j;(void)k; return 0;
}
static LL a_gdicmetrics(void *self, float a, float b, float c, void *d, u32 e, void *out) { (void)self;(void)a;(void)b;(void)c;(void)d;(void)e; put_metrics(out); return 0; }
static LL a_gdicglyphmetrics(void *self, float a, float b, float c, u16 d, void *e, u32 f, void *out, u32 g, u32 h) {
    (void)self;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h; if (out) { u16 *m = (u16*)out; for (int i=0;i<10;i++) m[i]=0; } return 0;
}
static LL a_recrmode(void *self, void *a, void *b, u32 c, void *d) { (void)self;(void)a;(void)b;(void)c;(void)d; if (d) *(u32*)d = 0; return 0; }
static LL a_noop(void *self, void *a, void *b, void *c, void *d, void *e) { (void)self;(void)a;(void)b;(void)c;(void)d;(void)e; return 0; }
/* localized strings (base 6): struct { vt; const u16 *str; u32 len; } */
static LL l_count(void *self) { (void)self; return 1; }
static LL l_find(void *self, const u16 *loc, u32 *idx, u32 *exists) { (void)self;(void)loc; if (idx) *idx = 0; if (exists) *exists = 1; return 0; }
static LL l_loclen(void *self, u32 i, u32 *len) { (void)self;(void)i; if (len) *len = 5; return 0; }
static LL l_loc(void *self, u32 i, u16 *buf, u32 size) { (void)self;(void)i; if (buf && size) { u32 n = 5; if (n >= size) n = size - 1; for (u32 k = 0; k <= n; k++) buf[k] = k < n ? S_ENUS[k] : 0; } return 0; }
static LL l_len(void *self, u32 i, u32 *len) { (void)i; if (len) *len = ((u32 *)self)[4]; return 0; }
static LL l_str(void *self, u32 i, u16 *buf, u32 size) {
    (void)i; const u16 *s = *(const u16 **)((char *)self + 8); u32 n = ((u32 *)self)[4];
    if (buf && size) { u32 k; for (k = 0; k < n && k + 1 < size; k++) buf[k] = s[k]; buf[k] = 0; }
    return 0;
}
static LL n_noop(void *self) { (void)self; return 0x80004001u; }
''')
_dq.append('static LL a_files(void *self, u32 *cnt, void **arr) { (void)self; (void)arr; if (cnt) *cnt = 0; return 0; }\n')
_dq.append('static void dw_fill(void) {\n')
for _b, _name in ((1, 'g_vt1'), (2, 'g_vt2'), (3, 'g_vt3'), (4, 'g_vt4'), (5, 'g_vt5'), (6, 'g_vt6'), (7, 'g_vt7')):
    for _i in range(80):
        _dq.append('    %s[%d] = (dw_fn)dwq_%d_%d;\n' % (_name, _i, _b, _i))
_dq.append(r'''
    g_vt1[0] = (dw_fn)q_qi; g_vt1[1] = (dw_fn)q_addref; g_vt1[2] = (dw_fn)q_release;
    g_vt1[3] = (dw_fn)q_getcol; g_vt1[15] = (dw_fn)q_ctf; g_vt1[22] = (dw_fn)q_fnsub; g_vt1[24] = (dw_fn)q_getcol24; g_vt1[26] = (dw_fn)q_fallback;
    g_vt2[0] = (dw_fn)q_qi; g_vt2[1] = (dw_fn)q_addref; g_vt2[2] = (dw_fn)q_release;
    g_vt2[3] = (dw_fn)c_count; g_vt2[4] = (dw_fn)c_getfamily; g_vt2[5] = (dw_fn)c_findfamily;
    g_vt3[0] = (dw_fn)q_qi; g_vt3[1] = (dw_fn)q_addref; g_vt3[2] = (dw_fn)q_release;
    g_vt3[3] = (dw_fn)y_getcoll; g_vt3[4] = (dw_fn)y_count; g_vt3[5] = (dw_fn)y_getfont; g_vt3[6] = (dw_fn)y_names; g_vt3[7] = (dw_fn)y_firstmatch; g_vt3[8] = (dw_fn)y_matching;
    g_vt4[0] = (dw_fn)q_qi; g_vt4[1] = (dw_fn)q_addref; g_vt4[2] = (dw_fn)q_release;
    /* IDWriteFont (real dwrite.h order): 3 GetFontFamily 4 GetWeight 5 GetStretch 6 GetStyle 7 IsSymbolFont
       8 GetFaceNames 9 GetInformationalStrings 10 GetSimulations 11 GetMetrics 12 HasCharacter 13 CreateFontFace */
    g_vt4[3] = (dw_fn)f_family; g_vt4[4] = (dw_fn)f_weight; g_vt4[5] = (dw_fn)f_stretch; g_vt4[6] = (dw_fn)f_zero;
    g_vt4[7] = (dw_fn)f_zero; g_vt4[8] = (dw_fn)f_facenames; g_vt4[9] = (dw_fn)f_info; g_vt4[10] = (dw_fn)f_zero;
    g_vt4[11] = (dw_fn)f_metrics; g_vt4[12] = (dw_fn)f_haschar; g_vt4[13] = (dw_fn)f_createface;
    /* IDWriteFontFace: 3 GetType 4 GetFiles 5 GetIndex 6 GetSimulations 7 IsSymbolFont 8 GetMetrics 9 GetGlyphCount
       10 GetDesignGlyphMetrics 11 GetGlyphIndices 12 TryGetFontTable 13 ReleaseFontTable 14 GetGlyphRunOutline
       15 GetRecommendedRenderingMode 16 GetGdiCompatibleMetrics 17 GetGdiCompatibleGlyphMetrics */
    g_vt5[0] = (dw_fn)q_qi; g_vt5[1] = (dw_fn)q_addref; g_vt5[2] = (dw_fn)q_release;
    g_vt5[3] = (dw_fn)f_zero; g_vt5[4] = (dw_fn)a_files; g_vt5[5] = (dw_fn)f_zero; g_vt5[6] = (dw_fn)f_zero; g_vt5[7] = (dw_fn)f_zero;
    g_vt5[8] = (dw_fn)a_metrics; g_vt5[9] = (dw_fn)a_glyphcount; g_vt5[10] = (dw_fn)a_designmetrics; g_vt5[11] = (dw_fn)a_glyphindices; g_vt5[12] = (dw_fn)a_trytable;
    g_vt5[13] = (dw_fn)a_gticket; g_vt5[14] = (dw_fn)a_outline; g_vt5[15] = (dw_fn)a_recrmode; g_vt5[16] = (dw_fn)a_gdicmetrics; g_vt5[17] = (dw_fn)a_gdicglyphmetrics; g_vt5[18] = (dw_fn)a_noop; g_vt5[19] = (dw_fn)a_noop; g_vt5[20] = (dw_fn)a_noop;
    g_vt6[0] = (dw_fn)q_qi; g_vt6[1] = (dw_fn)q_addref; g_vt6[2] = (dw_fn)q_release;
    g_vt6[3] = (dw_fn)l_count; g_vt6[4] = (dw_fn)l_find; g_vt6[5] = (dw_fn)l_loclen; g_vt6[6] = (dw_fn)l_loc; g_vt6[7] = (dw_fn)l_len; g_vt6[8] = (dw_fn)l_str;
    g_vt7[0] = (dw_fn)q_qi; g_vt7[1] = (dw_fn)q_addref; g_vt7[2] = (dw_fn)q_release;
    g_factory = dw_alloc(16); *(void **)g_factory = (void *)g_vt1;
    g_coll = dw_alloc(16); *(void **)g_coll = (void *)g_vt2;
    g_family = dw_alloc(16); *(void **)g_family = (void *)g_vt3;
    g_font = dw_alloc(16); *(void **)g_font = (void *)g_vt4;
    g_face = dw_alloc(16); *(void **)g_face = (void *)g_vt5;
    g_fallback = dw_alloc(16); *(void **)g_fallback = (void *)g_vt7;
    g_nsub = dw_alloc(16); *(void **)g_nsub = (void *)g_vt7;
    g_lstr_family = dw_alloc(24); *(void **)g_lstr_family = (void *)g_vt6; *(const u16 **)((char *)g_lstr_family + 8) = S_SEGOE; ((u32 *)g_lstr_family)[4] = 8;
    g_lstr_face = dw_alloc(24); *(void **)g_lstr_face = (void *)g_vt6; *(const u16 **)((char *)g_lstr_face + 8) = S_REG; ((u32 *)g_lstr_face)[4] = 7;
}
X unsigned int DWriteCreateFactory(unsigned int factoryType, const void *iid, void **out) {
    (void)factoryType;
    dw_sys(0xD0F00000LL, iid ? (long long)(u64)*(const u32 *)iid : 0);
    if (!g_factory) dw_fill();
    if (out) *out = g_factory;
    return 0;
}
''')
TARGETS['dwrite.dll'] = ''.join(_dq)
ORDERS['dwrite.dll'] = {'DWriteCreateFactory': 1}

def build(name, body):
    cpath = os.path.join(OUT, name + '.c')
    opath = os.path.join(OUT, name + '.obj')
    dpath = os.path.join(OUT, name)
    defpath = os.path.join(OUT, name + '.def')
    with open(cpath, 'w') as f:
        f.write(COMMON + body)
    with open(defpath, 'w') as f:
        f.write('LIBRARY %s\nEXPORTS\n' % name)
        for n, o in sorted(ORDERS[name].items(), key=lambda kv: kv[1]):
            f.write('  %s @%d\n' % (n, o))
    subprocess.check_call(['clang', '-target', 'x86_64-pc-windows-msvc', '-ffreestanding',
                           '-fno-builtin', '-O2', '-c', cpath, '-o', opath])
    subprocess.check_call(['lld-link', '/dll', '/noentry', '/nodefaultlib', '/machine:x64',
                           '/def:' + defpath, '/out:' + dpath, opath])
    print('  stub %s (%d bytes)' % (name, os.path.getsize(dpath)))

for n, b in TARGETS.items():
    build(n, b)
