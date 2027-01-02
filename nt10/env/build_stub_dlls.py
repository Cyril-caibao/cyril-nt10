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


# Round 24: real ws2_32 user-mode shim issuing custom NT10 syscall 0x1e0 to
# the kernel AFD/lwIP bridge (reactos_ws2.c).  No Wine/emulation involved.
WS2 = r"""
typedef unsigned char u8;
static u64 __attribute__((noinline)) ws2_sys(u64 op, u64 *args) {
    u64 ret;
    register u64 r10 __asm__("r10") = op;
    register u64 rdx __asm__("rdx") = (u64)args;
    __asm__ __volatile__("syscall" : "=a"(ret) : "a"(0x1e0ULL), "r"(r10), "r"(rdx) : "rcx", "r11", "r8", "r9", "memory");
    return ret;
}
static u64 __attribute__((noinline)) ws2_call(u64 op, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7) {
    u64 a[8];
    a[0] = a0; a[1] = a1; a[2] = a2; a[3] = a3; a[4] = a4; a[5] = a5; a[6] = a6; a[7] = a7;
    return ws2_sys(op, a);
}
#define INVALID_SOCKET (~0ULL)
static int parse_ipv4(const char *s, u64 *host_ip) {
    unsigned int parts[4] = {0,0,0,0}; int p = 0, d = 0;
    if (!s) return 0;
    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') {
            if (d >= 3) return 0;
            parts[p] = parts[p] * 10u + (unsigned int)(*s - '0');
            if (parts[p] > 255u) return 0;
            d++;
        } else if (*s == '.') {
            if (!d || p >= 3) return 0;
            p++; d = 0;
        } else return 0;
    }
    if (p != 3 || !d) return 0;
    *host_ip = ((u64)parts[0] << 24) | ((u64)parts[1] << 16) | ((u64)parts[2] << 8) | (u64)parts[3];
    return 1;
}
static int parse_sockaddr(const void *addr, int len, u64 *ip, u64 *port) {
    const u8 *p = (const u8 *)addr;
    unsigned int fam;
    if (!p || len < 16) return 0;
    fam = (unsigned int)p[0] | ((unsigned int)p[1] << 8);
    if (fam != 2) return 0;
    *port = ((u64)p[2] << 8) | (u64)p[3];
    *ip = ((u64)p[4] << 24) | ((u64)p[5] << 16) | ((u64)p[6] << 8) | (u64)p[7];
    return 1;
}
static void fill_sockaddr(u8 *out, u64 ip, u64 port) {
    int i;
    if (!out) return;
    out[0] = 2; out[1] = 0;
    out[2] = (u8)(port >> 8); out[3] = (u8)(port & 0xff);
    out[4] = (u8)(ip >> 24); out[5] = (u8)(ip >> 16); out[6] = (u8)(ip >> 8); out[7] = (u8)(ip & 0xff);
    for (i = 8; i < 16; i++) out[i] = 0;
}
static void ws2_copy(char *dst, const char *src, u32 cap) {
    u32 i = 0; if (!dst || !cap) return;
    if (src) { while (src[i] && i + 1 < cap) { dst[i] = src[i]; i++; } }
    dst[i] = 0;
}
X int WSAStartup(u32 ver, void *data) {
    if (data) { u8 *p = (u8 *)data; int i; for (i = 0; i < 400; i++) p[i] = 0; p[0] = (u8)(ver & 0xff); p[1] = (u8)(ver >> 8); p[2] = p[0]; p[3] = p[1]; }
    ws2_call(1, 0,0,0,0,0,0,0,0);
    return 0;
}
X int WSACleanup(void) { return 0; }
X int WSAGetLastError(void) { return (int)ws2_call(13, 0,0,0,0,0,0,0,0); }
X void WSASetLastError(int e) { ws2_call(14, (u32)e, 0,0,0,0,0,0,0); }
X u64 WSASocketW(int af, int type, int proto, void *info, u32 group, u32 flags) {
    (void)info; (void)group; (void)flags;
    return (u64)(long long)ws2_call(2, (u32)af, (u32)type, (u32)proto, 0,0,0,0,0);
}
X u64 socket(int af, int type, int proto) { return WSASocketW(af, type, proto, 0, 0, 0); }
X int bind(u64 s, const void *addr, int len) {
    u64 ip = 0, port = 0;
    if (!parse_sockaddr(addr, len, &ip, &port)) { WSASetLastError(10047); return -1; }
    return (int)(long long)ws2_call(3, s, ip, port, 0,0,0,0,0);
}
X int listen(u64 s, int backlog) { return (int)(long long)ws2_call(4, s, (u32)(backlog > 0 ? backlog : 1), 0,0,0,0,0,0); }
X u64 accept(u64 s, void *addr, void *addrlen) {
    u64 ip = 0, port = 0;
    u64 r = ws2_call(5, s, (u64)&ip, (u64)&port, 0,0,0,0,0);
    if ((long long)r < 0) return INVALID_SOCKET;
    if (addr) {
        fill_sockaddr((u8 *)addr, ip, port);
        if (addrlen) *(int *)addrlen = 16;
    }
    return r;
}
X int connect(u64 s, const void *addr, int len) {
    u64 ip = 0, port = 0;
    if (!parse_sockaddr(addr, len, &ip, &port)) { WSASetLastError(10047); return -1; }
    return (int)(long long)ws2_call(6, s, ip, port, 0,0,0,0,0);
}
X int send(u64 s, const char *buf, int len, int flags) {
    return (int)(long long)ws2_call(7, s, (u64)buf, (u32)(len < 0 ? 0 : len), (u32)flags, 0,0,0,0);
}
X int recv(u64 s, char *buf, int len, int flags) {
    return (int)(long long)ws2_call(8, s, (u64)buf, (u32)(len < 0 ? 0 : len), (u32)flags, 0,0,0,0);
}
X int sendto(u64 s, const char *buf, int len, int flags, const void *to, int tolen) {
    u64 ip = 0, port = 0;
    if (!parse_sockaddr(to, tolen, &ip, &port)) { WSASetLastError(10047); return -1; }
    return (int)(long long)ws2_call(9, s, (u64)buf, (u32)(len < 0 ? 0 : len), ip, port, (u32)flags, 0, 0);
}
X int recvfrom(u64 s, char *buf, int len, int flags, void *from, void *fromlen) {
    u64 ip = 0, port = 0;
    u64 r = ws2_call(10, s, (u64)buf, (u32)(len < 0 ? 0 : len), (u32)flags, (u64)&ip, (u64)&port, 0, 0);
    if ((long long)r >= 0 && from) {
        fill_sockaddr((u8 *)from, ip, port);
        if (fromlen) *(int *)fromlen = 16;
    }
    return (int)(long long)r;
}
X int closesocket(u64 s) { return (int)(long long)ws2_call(11, s, 0,0,0,0,0,0,0); }
X int shutdown(u64 s, int how) { return (int)(long long)ws2_call(20, s, (u32)how, 0,0,0,0,0,0); }
X int select(int nfds, void *rfds, void *wfds, void *efds, const void *timeout) {
    long long tmo = -1;
    if (timeout) {
        const int *tv = (const int *)timeout;
        tmo = (long long)tv[0] * 1000LL + (long long)tv[1] / 1000LL;
        if (tmo < 0) tmo = 0;
    }
    return (int)(long long)ws2_call(12, (u32)nfds, (u64)rfds, (u64)wfds, (u64)efds, (u64)tmo, 0,0,0);
}
X int ioctlsocket(u64 s, u32 cmd, void *argp) { return (int)(long long)ws2_call(19, s, (u64)cmd, (u64)argp, 0,0,0,0,0); }
X int setsockopt(u64 s, int level, int optname, const char *optval, int optlen) {
    return (int)(long long)ws2_call(17, s, (u32)level, (u32)optname, (u64)optval, (u32)optlen, 0,0,0);
}
X int getsockopt(u64 s, int level, int optname, char *optval, int *optlen) {
    u64 len = optlen ? (u32)*optlen : 4;
    if (optlen) *optlen = 4;
    return (int)(long long)ws2_call(18, s, (u32)level, (u32)optname, (u64)optval, len, 0,0,0);
}
X int getsockname(u64 s, void *name, void *namelen) {
    u64 ip = 0, port = 0;
    u64 r = ws2_call(16, s, (u64)&ip, (u64)&port, 0,0,0,0,0);
    if ((long long)r < 0) return -1;
    if (name) { fill_sockaddr((u8 *)name, ip, port); if (namelen) *(int *)namelen = 16; }
    return 0;
}
X int getpeername(u64 s, void *name, void *namelen) {
    u64 ip = 0, port = 0;
    u64 r = ws2_call(15, s, (u64)&ip, (u64)&port, 0,0,0,0,0);
    if ((long long)r < 0) return -1;
    if (name) { fill_sockaddr((u8 *)name, ip, port); if (namelen) *(int *)namelen = 16; }
    return 0;
}
X int WSAIoctl(u64 s, u32 code, void *inbuf, u32 inlen, void *outbuf, u32 outlen, u32 *ret, void *over, void *comp) {
    (void)s; (void)code; (void)inbuf; (void)inlen; (void)outbuf; (void)outlen; (void)ret; (void)over; (void)comp;
    WSASetLastError(10022); return -1;
}
X int WSADuplicateSocketW(u64 s, u32 pid, void *info) { (void)s; (void)pid; (void)info; WSASetLastError(10038); return -1; }
X int __WSAFDIsSet(u64 s, void *fds) {
    u32 n = fds ? *(u32 *)fds : 0; u64 *a = (u64 *)((u8 *)fds + 8); u32 i;
    for (i = 0; i < n; i++) if (a[i] == s) return 1;
    return 0;
}
X u32 htonl(u32 x) { return __builtin_bswap32(x); }
X u16 htons(u16 x) { return __builtin_bswap16(x); }
X u32 ntohl(u32 x) { return __builtin_bswap32(x); }
X u16 ntohs(u16 x) { return __builtin_bswap16(x); }
X u32 inet_addr(const char *s) {
    u64 ip = 0;
    if (!parse_ipv4(s, &ip)) return 0xffffffffu;
    return __builtin_bswap32((u32)ip);
}
X char *inet_ntoa(u32 a) {
    static char buf[16];
    u32 h = __builtin_bswap32(a);
    int i, k = 0;
    for (i = 0; i < 4; i++) {
        unsigned int v = (h >> (24 - i * 8)) & 0xffu;
        if (v >= 100) buf[k++] = (char)('0' + v / 100);
        if (v >= 10) buf[k++] = (char)('0' + (v / 10) % 10);
        buf[k++] = (char)('0' + v % 10);
        if (i < 3) buf[k++] = '.';
    }
    buf[k] = 0;
    return buf;
}
X int inet_pton(int af, const char *src, void *dst) {
    u64 ip = 0; u8 *d = (u8 *)dst; int i;
    if (af != 2 || !src || !dst) return 0;
    if (!parse_ipv4(src, &ip)) return 0;
    for (i = 0; i < 4; i++) d[i] = (u8)((ip >> (24 - i * 8)) & 0xff);
    return 1;
}
X const char *inet_ntop(int af, const void *src, char *dst, u32 size) {
    const u8 *b = (const u8 *)src; int k = 0, i;
    if (af != 2 || !src || !dst || size < 8) return 0;
    for (i = 0; i < 4; i++) {
        unsigned int v = b[i];
        if (v >= 100) { if ((u32)k + 1 >= size) return 0; dst[k++] = (char)('0' + v / 100); }
        if (v >= 10) { if ((u32)k + 1 >= size) return 0; dst[k++] = (char)('0' + (v / 10) % 10); }
        if ((u32)k + 1 >= size) return 0;
        dst[k++] = (char)('0' + v % 10);
        if (i < 3) { if ((u32)k + 1 >= size) return 0; dst[k++] = '.'; }
    }
    dst[k] = 0;
    return dst;
}
X int InetPtonW(int family, const unsigned short *src, void *dst) {
    char tmp[32]; int i = 0;
    if (family != 2 || !src || !dst) return 0;
    while (src[i] && i < 31) { tmp[i] = (char)src[i]; i++; }
    tmp[i] = 0;
    return inet_pton(2, tmp, dst);
}
X unsigned short *InetNtopW(int family, const void *src, unsigned short *dst, u32 size) {
    char tmp[32]; int i = 0;
    if (family != 2 || !src || !dst || size < 9) return 0;
    if (!inet_ntop(2, src, tmp, sizeof(tmp))) return 0;
    while (tmp[i] && (u32)i + 1 < size) { dst[i] = (unsigned short)tmp[i]; i++; }
    dst[i] = 0;
    return dst;
}
typedef struct hostent_t {
    char *h_name; char **h_aliases; short h_addrtype; short h_length; char **h_addr_list;
} hostent_t;
static char g_hn_name[] = "localhost";
static u8 g_hn_addr[4] = {127,0,0,1};
static char *g_hn_addr_list[2] = {(char *)g_hn_addr, 0};
static char *g_hn_aliases[1] = {0};
static hostent_t g_hn;
static void init_hostent(void) {
    g_hn.h_name = g_hn_name; g_hn.h_aliases = g_hn_aliases;
    g_hn.h_addrtype = 2; g_hn.h_length = 4; g_hn.h_addr_list = g_hn_addr_list;
}
X void *gethostbyname(const char *name) {
    u64 ip = 0;
    if (!name) return 0;
    if (name[0] == 'l' && name[1] == 'o' && name[2] == 'c') { init_hostent(); return &g_hn; }
    if (!parse_ipv4(name, &ip)) return 0;
    g_hn_addr[0] = (u8)(ip >> 24); g_hn_addr[1] = (u8)(ip >> 16);
    g_hn_addr[2] = (u8)(ip >> 8); g_hn_addr[3] = (u8)ip;
    init_hostent(); return &g_hn;
}
X void *gethostbyaddr(const void *addr, int len, int type) {
    if (!addr || len < 4 || type != 2) return 0;
    const u8 *b = (const u8 *)addr;
    g_hn_addr[0] = b[0]; g_hn_addr[1] = b[1]; g_hn_addr[2] = b[2]; g_hn_addr[3] = b[3];
    init_hostent(); return &g_hn;
}
X void *getprotobyname(const char *name) { (void)name; return 0; }
X void *getservbyname(const char *name, const char *proto) { (void)name; (void)proto; return 0; }
X void *getservbyport(int port, const char *proto) { (void)port; (void)proto; return 0; }
typedef struct ai_t {
    int ai_flags; int ai_family; int ai_socktype; int ai_protocol;
    u64 ai_addrlen; char *ai_canonname; void *ai_addr; struct ai_t *ai_next;
} ai_t;
static ai_t g_ai;
static u8 g_ai_sockaddr[16];
X int getaddrinfo(const char *node, const char *service, const void *hints, void **res) {
    u64 ip = 0; u64 port = 0; int socktype = 1, family = 2;
    const int *h = (const int *)hints;
    if (!res) return 10022;
    *res = 0;
    if (node && node[0]) {
        if (node[0] == 'l' && node[1] == 'o' && node[2] == 'c') ip = 0x7f000001ULL;
        else if (!parse_ipv4(node, &ip)) return 11001;
    } else ip = 0x7f000001ULL;
    if (service && service[0]) {
        const char *sp = service; u64 p = 0;
        while (*sp >= '0' && *sp <= '9') { p = p * 10 + (u64)(*sp - '0'); sp++; }
        if (*sp || p > 65535) return 11001;
        port = p;
    }
    if (h) {
        family = h[1];
        if (h[2]) socktype = h[2];
    }
    if (family != 0 && family != 2) return 11001;
    if (socktype != 1 && socktype != 2) socktype = 1;
    g_ai.ai_flags = 0; g_ai.ai_family = 2; g_ai.ai_socktype = socktype;
    g_ai.ai_protocol = (socktype == 2) ? 17 : 6;
    g_ai.ai_addrlen = 16; g_ai.ai_canonname = 0;
    fill_sockaddr(g_ai_sockaddr, ip, port);
    g_ai.ai_addr = g_ai_sockaddr;
    g_ai.ai_next = 0;
    *res = &g_ai;
    return 0;
}
X void freeaddrinfo(void *res) { (void)res; }
X int getnameinfo(const void *sa, int salen, char *host, u32 hostlen, char *serv, u32 servlen, int flags) {
    u64 ip = 0, port = 0; u8 addr[4]; char hbuf[32], sbuf[16]; int i, k = 0;
    (void)flags;
    if (!parse_sockaddr(sa, salen, &ip, &port)) return 10047;
    addr[0] = (u8)(ip >> 24); addr[1] = (u8)(ip >> 16); addr[2] = (u8)(ip >> 8); addr[3] = (u8)ip;
    if (!inet_ntop(2, addr, hbuf, sizeof(hbuf))) return 10014;
    if (host && hostlen) ws2_copy(host, hbuf, hostlen);
    do { sbuf[k++] = (char)('0' + (port % 10)); } while ((port /= 10) && k < 15);
    for (i = 0; i < k / 2; i++) { char t = sbuf[i]; sbuf[i] = sbuf[k - 1 - i]; sbuf[k - 1 - i] = t; }
    sbuf[k] = 0;
    if (serv && servlen) ws2_copy(serv, sbuf, servlen);
    return 0;
}
"""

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
