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

OLE32 = 'X long long ProgIDFromCLSID(void) { return 0; }\n'
OLEAUT32 = '\n'.join('X long long %s(void) { return 0; }' % n for n in [
    'SysStringLen','SysFreeString','GetErrorInfo','SysAllocStringLen']) + '\n'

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
    'ole32.dll': {'ProgIDFromCLSID': 1},
    'oleaut32.dll': {n:i+1 for i,n in enumerate([
        'SysStringLen','SysFreeString','GetErrorInfo','SysAllocStringLen'])},
}

# --- Edge launch probe stubs (Round 5): satisfy direct imports of msedge.exe/msedge_elf.dll ---
EDGE_FUNCS = {
    'api-ms-win-core-winrt-error-l1-1-1.dll': ['RoOriginateLanguageException'],
    'dbghelp.dll': ['SymCleanup','SymFromAddr','SymGetLineFromAddr64','SymGetModuleInfo64',
                    'SymGetSearchPathW','SymInitialize','SymSetOptions','SymSetSearchPathW'],
    'api-ms-win-core-winrt-l1-1-0.dll': ['RoGetActivationFactory','RoInitialize','RoUninitialize'],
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
