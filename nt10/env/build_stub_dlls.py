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
    if (optlen) *optlen = 4;
    return (int)(long long)ws2_call(18, s, (u32)level, (u32)optname, (u64)optval, (u64)optlen, 0,0,0);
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
X u64 AcceptEx(u64 s, u64 as, void *buf, u32 recvlen, u32 locallen, u32 remoteLen, u32 *bytes, void *ov) {
    (void)s; (void)as; (void)buf; (void)recvlen; (void)locallen; (void)remoteLen; (void)bytes; (void)ov;
    WSASetLastError(10022); return 0;
}
X u64 ConnectEx(u64 s, const void *name, int namelen, void *sendbuf, u32 sendlen, u32 *sent, void *ov) {
    (void)s; (void)name; (void)namelen; (void)sendbuf; (void)sendlen; (void)sent; (void)ov;
    WSASetLastError(10022); return 0;
}
X u64 DisconnectEx(u64 s, void *ov, u32 flags, u32 reserved) {
    (void)s; (void)ov; (void)flags; (void)reserved;
    WSASetLastError(10022); return 0;
}
X u64 TransmitFile(u64 s, u64 hfile, u32 low, u32 high, void *ov, void *bufs, u32 flags) {
    (void)s; (void)hfile; (void)low; (void)high; (void)ov; (void)bufs; (void)flags;
    WSASetLastError(10022); return 0;
}
X void GetAcceptExSockaddrs(void *buf, u32 recvlen, u32 locallen, u32 remoteLen, void **laddr, int *laddrlen, void **raddr, int *raddrlen) {
    (void)buf; (void)recvlen; (void)locallen; (void)remoteLen;
    if (laddr) *laddr = buf; if (laddrlen) *laddrlen = 16;
    if (raddr) *raddr = buf; if (raddrlen) *raddrlen = 16;
}
X u64 WSASend(u64 s, const void *bufs, u32 count, u32 *sent, u32 flags, void *ov, u64 completion) {
    (void)completion;
    if (!bufs || count < 1) { WSASetLastError(10022); return (u64)-1; }
    const u8 *b = (const u8 *)bufs;
    u64 bufptr = *(const u64 *)(b + 8);
    u32 buflen = *(const u32 *)(b + 0);
    int r = (int)(long long)ws2_call(7, s, bufptr, buflen, flags, (u64)ov, 0,0,0);
    if (r < 0) return (u64)-1;
    if (sent) *sent = (u32)r;
    return 0;
}
X u64 WSASendTo(u64 s, const void *bufs, u32 count, u32 *sent, u32 flags, const void *to, int tolen, void *ov, u64 completion) {
    (void)ov; (void)completion;
    u64 ip = 0, port = 0;
    if (!parse_sockaddr(to, tolen, &ip, &port)) { WSASetLastError(10047); return (u64)-1; }
    const u8 *b = (const u8 *)bufs;
    u64 bufptr = b ? *(const u64 *)(b + 8) : 0;
    u32 buflen = b ? *(const u32 *)(b + 0) : 0;
    int r = (int)(long long)ws2_call(9, s, bufptr, buflen, ip, port, flags, 0, 0);
    if (r < 0) return (u64)-1;
    if (sent) *sent = (u32)r;
    return 0;
}
X u64 WSARecv(u64 s, void *bufs, u32 count, u32 *recvd, u32 *flags, void *ov, u64 completion) {
    (void)completion;
    if (!bufs || count < 1) { WSASetLastError(10022); return (u64)-1; }
    u8 *b = (u8 *)bufs;
    u64 bufptr = *(u64 *)(b + 8);
    u32 buflen = *(u32 *)(b + 0);
    u32 fl = flags ? *flags : 0;
    int r = (int)(long long)ws2_call(8, s, bufptr, buflen, fl, (u64)ov, 0,0,0);
    if (r < 0) return (u64)-1;
    if (recvd) *recvd = (u32)r;
    return 0;
}
X u64 WSARecvFrom(u64 s, void *bufs, u32 count, u32 *recvd, u32 *flags, void *from, int *fromlen, void *ov, u64 completion) {
    (void)ov; (void)completion;
    u64 ip = 0, port = 0;
    u8 *b = (u8 *)bufs;
    u64 bufptr = b ? *(u64 *)(b + 8) : 0;
    u32 buflen = b ? *(u32 *)(b + 0) : 0;
    u32 fl = flags ? *flags : 0;
    int r = (int)(long long)ws2_call(10, s, bufptr, buflen, fl, (u64)&ip, (u64)&port, 0, 0);
    if (r < 0) return (u64)-1;
    if (recvd) *recvd = (u32)r;
    if (from) { fill_sockaddr((u8 *)from, ip, port); if (fromlen) *fromlen = 16; }
    return 0;
}
X int WSAConnect(u64 s, const void *name, int namelen, void *callerid, void *calldata, void *sqos, void *gqos) {
    u64 ip = 0, port = 0;
    (void)callerid; (void)calldata; (void)sqos; (void)gqos;
    if (!parse_sockaddr(name, namelen, &ip, &port)) { WSASetLastError(10047); return -1; }
    return (int)(long long)ws2_call(6, s, ip, port, 0,0,0,0,0);
}
X int WSAStringToAddressW(const void *addr, int family, void *info, void *out, int *outlen) {
    (void)addr; (void)family; (void)info; (void)out; (void)outlen;
    WSASetLastError(10047); return -1;
}
X int WSAIoctl(u64 s, u32 code, void *inbuf, u32 inlen, void *outbuf, u32 outlen, u32 *ret, void *over, void *comp) {
    typedef struct { u32 d1; u16 d2; u16 d3; u8 d4[8]; } WGUID;
    static const WGUID g_accept = {0xb5367df1u, 0xcbacu, 0x11cfu, {0x95,0xca,0x00,0x80,0x5f,0x48,0xa1,0x92}};
    static const WGUID g_connect = {0x25a207b9u, 0xddf3u, 0x4660u, {0x8e,0x58,0x76,0xe9,0xc2,0x63,0xc5,0x42}};
    static const WGUID g_disconnect = {0x7fda2e11u, 0x8630u, 0x436fu, {0xa0,0x31,0xee,0xf5,0x36,0xa5,0x7f,0x99}};
    static const WGUID g_transmit = {0xb5367df0u, 0xcbacu, 0x11cfu, {0x95,0xca,0x00,0x80,0x5f,0x48,0xa1,0x92}};
    static const WGUID g_getaddrs = {0xb5367df2u, 0xcbacu, 0x11cfu, {0x95,0xca,0x00,0x80,0x5f,0x48,0xa1,0x92}};
    (void)over; (void)comp;
    if (code == 0xC8000006u && inbuf && inlen >= 16 && outbuf && outlen >= 8) {
        const WGUID *g = (const WGUID *)inbuf;
        void *fp = 0;
        if (g->d1 == g_accept.d1 && g->d2 == g_accept.d2 && g->d3 == g_accept.d3) fp = (void *)&AcceptEx;
        else if (g->d1 == g_connect.d1 && g->d2 == g_connect.d2 && g->d3 == g_connect.d3) fp = (void *)&ConnectEx;
        else if (g->d1 == g_disconnect.d1 && g->d2 == g_disconnect.d2 && g->d3 == g_disconnect.d3) fp = (void *)&DisconnectEx;
        else if (g->d1 == g_transmit.d1 && g->d2 == g_transmit.d2 && g->d3 == g_transmit.d3) fp = (void *)&TransmitFile;
        else if (g->d1 == g_getaddrs.d1 && g->d2 == g_getaddrs.d2 && g->d3 == g_getaddrs.d3) fp = (void *)&GetAcceptExSockaddrs;
        if (fp) { *(void **)outbuf = fp; if (ret) *ret = 8; WSASetLastError(0); return 0; }
    }
    int r = (int)(long long)ws2_call(21, s, (u32)code, (u64)inbuf, (u32)inlen, (u64)outbuf, (u32)outlen, (u64)ret, 0);
    if (r < 0) WSASetLastError(10022);
    return r;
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


COM_CORE = r"""
typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef unsigned short u16;
typedef int i32;
typedef long long i64;
typedef struct { u32 d1; u16 d2; u16 d3; u8 d4[8]; } GUID;
typedef struct { u32 d1; u16 d2; u16 d3; u8 d4[8]; } GUID_T;
#define S_OK 0
#define S_FALSE 1
#define E_INVALIDARG ((i32)0x80070057)
#define E_POINTER ((i32)0x80004003)
#define E_NOINTERFACE ((i32)0x80004002)
#define E_OUTOFMEMORY ((i32)0x8007000E)
#define E_NOTIMPL ((i32)0x80004001)
#define CLASS_E_CLASSNOTAVAILABLE ((i32)0x80040111)
#define REGDB_E_CLASSNOTREG ((i32)0x80040154)
static u64 __attribute__((noinline)) com_sys(u64 op, u64 *args) {
    u64 ret;
    register u64 r10 __asm__("r10") = op;
    register u64 rdx __asm__("rdx") = (u64)args;
    __asm__ __volatile__("syscall" : "=a"(ret) : "a"(0x1e1ULL), "r"(r10), "r"(rdx) : "rcx", "r11", "r8", "r9", "memory");
    return ret;
}
static u64 __attribute__((noinline)) com_call(u64 op, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6, u64 a7) {
    u64 a[8];
    a[0] = a0; a[1] = a1; a[2] = a2; a[3] = a3; a[4] = a4; a[5] = a5; a[6] = a6; a[7] = a7;
    return com_sys(op, a);
}
static u8 com_heap[262144];
static u32 com_heap_pos;
static u64 com_alloc(u64 n) {
    u64 p;
    if (!n) n = 1;
    p = ((u64)com_heap_pos + 15ULL) & ~15ULL;
    if (p + n > sizeof(com_heap)) return 0;
    com_heap_pos = (u32)(p + n);
    return (u64)(com_heap + p);
}
static void com_copy(char *d, const char *s, u32 cap) {
    u32 i = 0;
    if (!d || !cap) return;
    if (s) { while (s[i] && i + 1 < cap) { d[i] = s[i]; i++; } }
    d[i] = 0;
}
static int com_strlen(const char *s) { int n = 0; if (!s) return 0; while (s[n]) n++; return n; }
static int com_hex(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int com_parse_guid_ascii(const char *s, GUID *g) {
    int i; u32 d1 = 0, d2 = 0, d3 = 0; u8 tail[8];
    if (!s || !g) return 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '{') s++;
    for (i = 0; i < 8; i++) { int h = com_hex(s[i]); if (h < 0) return 0; d1 = (d1 << 4) | (u32)h; }
    if (s[8] != '-') return 0;
    for (i = 0; i < 4; i++) { int h = com_hex(s[9+i]); if (h < 0) return 0; d2 = (d2 << 4) | (u32)h; }
    if (s[13] != '-') return 0;
    for (i = 0; i < 4; i++) { int h = com_hex(s[14+i]); if (h < 0) return 0; d3 = (d3 << 4) | (u32)h; }
    if (s[18] != '-') return 0;
    /* parse positions 19..22 as 4 hex digits */
    {
        int a = com_hex(s[19]), b = com_hex(s[20]), c = com_hex(s[21]), d = com_hex(s[22]);
        if (a < 0 || b < 0 || c < 0 || d < 0 || s[23] != '-') return 0;
        tail[0] = (u8)((a << 4) | b); tail[1] = (u8)((c << 4) | d);
    }
    for (i = 0; i < 6; i++) {
        int a = com_hex(s[24 + i*2]), b = com_hex(s[25 + i*2]);
        if (a < 0 || b < 0) return 0;
        tail[2 + i] = (u8)((a << 4) | b);
    }
    if (s[36] != '}' && s[36] != 0) return 0;
    g->d1 = d1; g->d2 = (u16)d2; g->d3 = (u16)d3;
    for (i = 0; i < 8; i++) g->d4[i] = tail[i];
    return 1;
}
static int com_parse_guid_wstr(const u16 *s, GUID *g) {
    char tmp[64]; int i = 0;
    if (!s || !g) return 0;
    while (s[i] && i < 63) { tmp[i] = (char)(s[i] & 0xff); i++; }
    tmp[i] = 0;
    return com_parse_guid_ascii(tmp, g);
}
static void com_fmt_hex(char *d, u32 v, int digits) {
    static const char hx[] = "0123456789ABCDEF";
    int i;
    for (i = digits - 1; i >= 0; i--) { d[i] = hx[v & 0xf]; v >>= 4; }
}
static void com_format_guid_ascii(const GUID *g, char *out) {
    int i;
    out[0] = '{';
    com_fmt_hex(out + 1, g->d1, 8); out[9] = '-';
    com_fmt_hex(out + 10, g->d2, 4); out[14] = '-';
    com_fmt_hex(out + 15, g->d3, 4); out[19] = '-';
    com_fmt_hex(out + 20, g->d4[0], 2);
    com_fmt_hex(out + 22, g->d4[1], 2); out[24] = '-';
    for (i = 0; i < 6; i++) com_fmt_hex(out + 25 + i*2, g->d4[2+i], 2);
    out[37] = '}'; out[38] = 0;
}
static void com_format_guid_w(const GUID *g, u16 *out) {
    char tmp[40]; int i;
    com_format_guid_ascii(g, tmp);
    for (i = 0; i < 39; i++) out[i] = (u16)(u8)tmp[i];
}
static int com_streq_ci(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        int ca = *a++, cb = *b++;
        if (ca >= 'a' && ca <= 'z') ca -= 32;
        if (cb >= 'a' && cb <= 'z') cb -= 32;
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}
static int com_wstr_to_ascii(const u16 *w, char *out, u32 cap) {
    u32 i = 0;
    if (!w || !out || !cap) return 0;
    while (w[i] && i + 1 < cap) { out[i] = (char)(w[i] & 0xff); i++; }
    out[i] = 0;
    return w[i] == 0;
}
static const GUID com_iid_iclassfactory = {1u, 0u, 0u, {0xC0,0,0,0,0,0,0,0x46}};
static i32 com_map_missing(i32 st) {
    if ((u32)st == (u32)CLASS_E_CLASSNOTAVAILABLE) return REGDB_E_CLASSNOTREG;
    return st;
}
static int com_guid_equal(const GUID *a, const GUID *b) {
    int i;
    if (!a || !b) return 0;
    if (a->d1 != b->d1 || a->d2 != b->d2 || a->d3 != b->d3) return 0;
    for (i = 0; i < 8; i++) if (a->d4[i] != b->d4[i]) return 0;
    return 1;
}
"""

COM_OLE32 = COM_CORE + r"""
static int com_init_refs;
X i32 CoInitializeEx(void *reserved, u32 coinit) {
    (void)reserved; (void)coinit;
    com_init_refs++;
    return com_init_refs == 1 ? S_OK : S_FALSE;
}
X void CoUninitialize(void) { if (com_init_refs > 0) com_init_refs--; }
X void *CoTaskMemAlloc(u64 size) {
    return (void *)com_alloc(size);
}
X void CoTaskMemFree(void *p) { (void)p; }
X void *CoTaskMemRealloc(void *p, u64 size) {
    u64 q = com_alloc(size);
    if (!q) return 0;
    if (p) {
        u8 *d = (u8 *)q; const u8 *s = (const u8 *)p;
        u64 i;
        for (i = 0; i < size; i++) d[i] = s[i];
    }
    return (void *)q;
}
X i32 StringFromGUID2(const GUID *g, u16 *buf, i32 cch) {
    if (!g || !buf || cch < 39) return 0;
    com_format_guid_w(g, buf);
    return 39;
}
X i32 StringFromCLSID(const GUID *clsid, u16 **out) {
    u64 p;
    if (!clsid || !out) return E_INVALIDARG;
    *out = 0;
    p = com_alloc(80);
    if (!p) return E_OUTOFMEMORY;
    com_format_guid_w(clsid, (u16 *)p);
    *out = (u16 *)p;
    return S_OK;
}
X i32 CLSIDFromString(const u16 *s, GUID *clsid) {
    if (!clsid) return E_INVALIDARG;
    if (!com_parse_guid_wstr(s, clsid)) return E_INVALIDARG;
    return S_OK;
}
X i32 IIDFromString(const u16 *s, GUID *iid) { return CLSIDFromString(s, iid); }
X i32 CoCreateGuid(GUID *g) {
    static u64 counter = 0x123456789ABCDEFULL;
    u64 v;
    if (!g) return E_INVALIDARG;
    counter += 0x9E3779B97F4A7C15ULL;
    v = counter ^ (counter >> 29);
    g->d1 = (u32)v;
    g->d2 = (u16)(v >> 32);
    g->d3 = (u16)((v >> 48) | 0x4000);
    for (int i = 0; i < 8; i++) g->d4[i] = (u8)(v >> ((i * 5) & 31));
    g->d4[0] = (u8)((g->d4[0] & 0x3f) | 0x80);
    return S_OK;
}
X i32 CLSIDFromProgID(const u16 *progid, GUID *clsid) {
    char ab[128];
    if (!progid || !clsid) return E_INVALIDARG;
    if (!com_wstr_to_ascii(progid, ab, sizeof(ab))) return REGDB_E_CLASSNOTREG;
    return com_map_missing((i32)(u32)com_call(3, (u64)ab, (u64)clsid, 0,0,0,0,0,0));
}
X i32 ProgIDFromCLSID(const GUID *clsid, char **out) {
    char buf[128];
    u64 st;
    if (!clsid || !out) return E_INVALIDARG;
    *out = 0;
    st = com_call(4, (u64)clsid, (u64)buf, sizeof(buf), 0,0,0,0,0);
    if ((u32)st != 0) return com_map_missing((i32)(u32)st);
    {
        u64 p = com_alloc((u64)com_strlen(buf) + 1);
        if (!p) return E_OUTOFMEMORY;
        com_copy((char *)p, buf, 128);
        *out = (char *)p;
    }
    return S_OK;
}
X i32 CoRegisterInitializeSpy(void *spy, u32 *cookie) {
    (void)spy;
    if (cookie) *cookie = 1;
    return S_OK;
}
X i32 CoRevokeInitializeSpy(u32 cookie) { (void)cookie; return S_OK; }
X i32 CoWaitForMultipleHandles(u32 flags, u32 timeout, u32 count, void *handles, u32 *index) {
    (void)flags; (void)timeout; (void)count; (void)handles;
    if (index) *index = 0;
    return S_OK;
}
X i32 CoCreateFreeThreadedMarshaler(void *outer, void **ppunk) {
    (void)outer;
    if (ppunk) *ppunk = 0;
    return E_NOINTERFACE;
}
X i32 CoRegisterClassObject(const GUID *clsid, void *unk, u32 ctx, u32 flags, u32 *cookie) {
    (void)ctx; (void)flags;
    if (!clsid || !unk || !cookie) return E_INVALIDARG;
    return (i32)(u32)com_call(1, (u64)clsid, (u64)"", (u64)unk, (u64)cookie, 0,0,0,0);
}
X i32 CoRevokeClassObject(u32 cookie) {
    return (i32)(u32)com_call(2, (u64)cookie, 0,0,0,0,0,0,0);
}
X i32 CoGetClassObject(const GUID *clsid, u32 ctx, void *server_info, const GUID *iid, void **ppv) {
    u64 factory = 0, st;
    (void)ctx; (void)server_info;
    if (!clsid || !iid || !ppv) return E_INVALIDARG;
    *ppv = 0;
    st = com_call(5, (u64)clsid, (u64)iid, (u64)&factory, 0,0,0,0,0);
    if ((u32)st != 0) return com_map_missing((i32)(u32)st);
    if (!factory) return REGDB_E_CLASSNOTREG;
    if (com_guid_equal(iid, &com_iid_iclassfactory)) { *ppv = (void *)factory; return S_OK; }
    {
        typedef i32 (*qi_fn)(void *, const GUID *, void **);
        void **vt = *(void ***)factory;
        qi_fn qi;
        if (!vt) return E_NOINTERFACE;
        qi = (qi_fn)vt[0];
        if (!qi) return E_NOINTERFACE;
        return qi((void *)factory, iid, ppv);
    }
}
X i32 Nt10TestCreateInstance(void *t, void *outer, const GUID *iid, void **ppv) {
    (void)t; (void)outer; (void)iid;
    if (ppv) *ppv = (void *)0x12345678ULL;
    return S_OK;
}
X i32 Nt10TestQueryInterface(void *t, const GUID *iid, void **ppv) {
    (void)t; (void)iid;
    if (ppv) *ppv = (void *)0x22334455ULL;
    return S_OK;
}
X i32 CoCreateInstance(const GUID *clsid, void *outer, u32 ctx, const GUID *iid, void **ppv) {
    u64 factory = 0, st;
    (void)ctx;
    if (!clsid || !iid || !ppv) return E_INVALIDARG;
    *ppv = 0;
    st = com_call(5, (u64)clsid, (u64)iid, (u64)&factory, 0,0,0,0,0);
    if ((u32)st != 0) return com_map_missing((i32)(u32)st);
    if (!factory) return REGDB_E_CLASSNOTREG;
    {
        typedef i32 (*ci_fn)(void *, void *, const GUID *, void **);
        void **vt = *(void ***)factory;
        ci_fn ci;
        if (!vt) return E_NOINTERFACE;
        ci = (ci_fn)vt[3];
        if (!ci) return E_NOINTERFACE;
        return ci((void *)factory, outer, iid, ppv);
    }
}
"""

COM_OLEAUT32 = COM_CORE + r"""
X void *SysAllocStringLen(const u16 *src, u32 len) {
    u64 raw = com_alloc(4 + (u64)len * 2 + 2);
    u32 i;
    if (!raw) return 0;
    *(u32 *)raw = len * 2;
    {
        u16 *dst = (u16 *)(raw + 4);
        for (i = 0; i < len; i++) dst[i] = src ? src[i] : 0;
        dst[len] = 0;
        return dst;
    }
}
X void *SysAllocString(const u16 *src) {
    u32 n = 0;
    if (src) while (src[n]) n++;
    return SysAllocStringLen(src, n);
}
X void *SysAllocStringByteLen(const char *src, u32 len) {
    u32 chars = len / 2, i;
    u64 raw = com_alloc(4 + (u64)chars * 2 + 2);
    if (!raw) return 0;
    *(u32 *)raw = chars * 2;
    {
        u16 *dst = (u16 *)(raw + 4);
        for (i = 0; i < chars; i++) dst[i] = src ? (u16)((u8)src[i*2] | ((u16)(u8)src[i*2+1] << 8)) : 0;
        dst[chars] = 0;
        return dst;
    }
}
X u32 SysStringLen(void *bstr) {
    if (!bstr) return 0;
    return *(u32 *)((u8 *)bstr - 4) / 2;
}
X void SysFreeString(void *bstr) { (void)bstr; }
X i32 GetErrorInfo(u32 reserved, void **perrinfo) {
    (void)reserved;
    if (perrinfo) *perrinfo = 0;
    return S_FALSE;
}
X i32 SetErrorInfo(u32 reserved, void *perrinfo) {
    (void)reserved; (void)perrinfo;
    return S_OK;
}
"""

HSTRING_CODE = r"""
/* Round 26: stateless HSTRING encoding shared by winrt-l1 and winrt-string stubs.
 * Handle = buffer_ptr | (len << 48); NT10 user VAs are < 2^48. */
static u16 hs_empty[1] = {0};
static const u16 *hs_get(void *h, u32 *out_len) {
    u64 v = (u64)h;
    u32 len;
    const u16 *src;
    if (!v) { if (out_len) *out_len = 0; return hs_empty; }
    len = (u32)(v >> 48);
    src = (const u16 *)(v & 0x0000FFFFFFFFFFFFULL);
    if (!src) { if (out_len) *out_len = 0; return hs_empty; }
    if (out_len) *out_len = len;
    return src;
}
X i32 WindowsCreateString(const u16 *src, u32 len, void **out) {
    u64 p;
    u32 i;
    if (!out) return E_POINTER;
    *out = 0;
    if (!src && len) return E_INVALIDARG;
    if (len > 0xffff) return E_OUTOFMEMORY;
    p = com_alloc((u64)len * 2 + 2);
    if (!p) return E_OUTOFMEMORY;
    for (i = 0; i < len; i++) ((u16 *)p)[i] = src[i];
    ((u16 *)p)[len] = 0;
    *out = (void *)(p | ((u64)len << 48));
    return S_OK;
}
X i32 WindowsCreateStringReference(const u16 *src, u32 len, void *header, void **out) {
    (void)header;
    if (!out) return E_POINTER;
    *out = 0;
    if (!src && len) return E_INVALIDARG;
    if (len > 0xffff) return E_OUTOFMEMORY;
    if (!src) src = hs_empty;
    *out = (void *)((u64)src | ((u64)len << 48));
    return S_OK;
}
X const u16 *WindowsGetStringRawBuffer(void *h, u32 *len) {
    return hs_get(h, len);
}
X i32 WindowsDeleteString(void *h) {
    (void)h;
    return S_OK;
}
X i32 WindowsCompareStringOrdinal(void *s1, void *s2, u8 ignore_case, i32 *result) {
    u32 l1 = 0, l2 = 0, n, i;
    const u16 *p1 = hs_get(s1, &l1);
    const u16 *p2 = hs_get(s2, &l2);
    if (!result) return E_POINTER;
    n = l1 < l2 ? l1 : l2;
    for (i = 0; i < n; i++) {
        u16 a = p1[i], b = p2[i];
        if (ignore_case) {
            if (a >= 'A' && a <= 'Z') a = (u16)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (u16)(b + 32);
        }
        if (a != b) { *result = a < b ? -1 : 1; return S_OK; }
    }
    *result = (l1 < l2) ? -1 : (l1 > l2 ? 1 : 0);
    return S_OK;
}
"""

COM_WINRT = COM_CORE + HSTRING_CODE + r"""
static int ro_refs;
X i32 RoInitialize(u32 init_type) {
    i32 st;
    (void)init_type;
    st = (i32)(u32)com_call(6, 0,0,0,0,0,0,0,0);
    if (st < 0) return st;
    ro_refs++;
    return ro_refs == 1 ? S_OK : S_FALSE;
}
X void RoUninitialize(void) {
    if (ro_refs > 0) ro_refs--;
    (void)com_call(7, 0,0,0,0,0,0,0,0);
}
X i32 RoOriginateLanguageException(i32 hr, void *message, void *error) {
    (void)hr; (void)message; (void)error;
    return 0;
}
X i32 RoGetActivationFactory(void *hstring, const GUID *iid, void **factory) {
    char name[128];
    u32 len = 0;
    const u16 *w;
    u64 fac = 0, st;
    if (!hstring || !iid || !factory) return E_INVALIDARG;
    *factory = 0;
    w = hs_get(hstring, &len);
    if (!w || len >= sizeof(name)) return E_INVALIDARG;
    if (!com_wstr_to_ascii(w, name, sizeof(name))) return E_INVALIDARG;
    st = com_call(9, (u64)name, (u64)iid, (u64)&fac, 0,0,0,0,0);
    if ((u32)st == 0x80040111u) return REGDB_E_CLASSNOTREG;
    if ((u32)st != 0) return (i32)(u32)st;
    *factory = (void *)fac;
    return S_OK;
}
X i32 RoRegisterActivatableClassForTest(const u16 *class_name, void *factory) {
    char name[128];
    if (!class_name || !factory) return E_INVALIDARG;
    if (!com_wstr_to_ascii(class_name, name, sizeof(name))) return E_INVALIDARG;
    return (i32)(u32)com_call(8, (u64)name, (u64)factory, 0,0,0,0,0,0);
}
"""

OLE32 = COM_OLE32
OLEAUT32 = COM_OLEAUT32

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
    'AcceptEx':500,'ConnectEx':501,'DisconnectEx':502,'TransmitFile':503,'GetAcceptExSockaddrs':504,
    'WSASend':505,'WSASendTo':506,'WSARecv':507,'WSARecvFrom':508,'WSAConnect':509,'WSAStringToAddressW':510,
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
    'ole32.dll': {n:i+1 for i,n in enumerate([
        'ProgIDFromCLSID','CLSIDFromProgID','CoInitializeEx','CoUninitialize',
        'CoCreateInstance','CoGetClassObject','CoRegisterClassObject','CoRevokeClassObject',
        'CoTaskMemAlloc','CoTaskMemFree','CoTaskMemRealloc','StringFromCLSID',
        'StringFromGUID2','CLSIDFromString','IIDFromString','CoCreateGuid',
        'CoRegisterInitializeSpy','CoRevokeInitializeSpy','CoWaitForMultipleHandles',
        'CoCreateFreeThreadedMarshaler','Nt10TestCreateInstance','Nt10TestQueryInterface'])},
    'oleaut32.dll': {n:i+1 for i,n in enumerate([
        'SysStringLen','SysFreeString','GetErrorInfo','SysAllocStringLen',
        'SysAllocString','SysAllocStringByteLen','SetErrorInfo'])},
}

# --- Edge launch probe stubs (Round 5): satisfy direct imports of msedge.exe/msedge_elf.dll ---
EDGE_FUNCS = {
    'api-ms-win-core-winrt-error-l1-1-1.dll': ['RoOriginateLanguageException'],
    'dbghelp.dll': ['SymCleanup','SymFromAddr','SymGetLineFromAddr64','SymGetModuleInfo64',
                    'SymGetSearchPathW','SymInitialize','SymSetOptions','SymSetSearchPathW'],
    'winmm.dll': ['timeBeginPeriod','timeEndPeriod','timeGetTime'],
    'shlwapi.dll': ['PathMatchSpecW'],
    'userenv.dll': ['CreateEnvironmentBlock','DestroyEnvironmentBlock'],
    'api-ms-win-core-synch-l1-2-0.dll': ['WaitOnAddress','WakeByAddressAll'],
}

# Round 41: real CommandLineToArgvW (Chromium/Edge resolves it dynamically
# from the downlevel-shell32 API set; returning NULL makes browser startup
# abort with RESULT_CODE_MISSING_DATA=13). Uses kernel32 GetCommandLineW and
# LocalAlloc so callers can release the result with LocalFree.
TARGETS['shell32.dll'] = r"""
typedef unsigned int u32; typedef unsigned long long u64; typedef unsigned short u16;
typedef u16 wchar_t;
__declspec(dllimport) wchar_t * GetCommandLineW(void);
__declspec(dllimport) void * LocalAlloc(u32 flags, u64 bytes);
static int cl_is_space(wchar_t c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
long long CommandLineToArgvW(const wchar_t *cmd, int *argc_out) {
    wchar_t *out; wchar_t **argv; u64 cap, total = 0, nargs = 0, olen = 0;
    const wchar_t *p = cmd ? cmd : GetCommandLineW();
    int in_quotes = 0, started = 0;
    wchar_t *dst;
    if (!p) { if (argc_out) *argc_out = 0; return 0; }
    /* first pass: count args and needed chars (program name follows simpler
       rule: whitespace separates; quotes group) */
    { const wchar_t *q = p;
      while (*q) {
          while (cl_is_space(*q)) q++;
          if (!*q) break;
          nargs++;
          in_quotes = 0;
          while (*q) {
              if (*q == '\\') { q++; if (*q) q++; continue; }
              if (*q == '"') { in_quotes = !in_quotes; q++; continue; }
              if (!in_quotes && cl_is_space(*q)) break;
              q++;
          }
      }
    }
    if (!nargs) { if (argc_out) *argc_out = 0; return 0; }
    cap = (u64)(nargs + 1) * sizeof(wchar_t *) + 16;
    total = cap;
    { const wchar_t *q = p; in_quotes = 0;
      while (*q) {
          while (cl_is_space(*q)) q++;
          if (!*q) break;
          total += 2;
          while (*q) {
              if (*q == '\\') { q++; if (*q) { total += 4; q++; } else total += 2; continue; }
              if (*q == '"') { in_quotes = !in_quotes; q++; continue; }
              if (!in_quotes && cl_is_space(*q)) break;
              total += 2; q++;
          }
      }
    }
    out = (wchar_t *)LocalAlloc(0, total);
    if (!out) { if (argc_out) *argc_out = 0; return 0; }
    argv = (wchar_t **)out;
    dst = (wchar_t *)(out + (nargs + 1));
    nargs = 0; in_quotes = 0; started = 0;
    {
        const wchar_t *q = p;
        while (*q) {
            while (cl_is_space(*q)) q++;
            if (!*q) break;
            argv[nargs++] = dst;
            in_quotes = 0;
            while (*q) {
                if (*q == '\\') {
                    u64 bs = 0;
                    while (*q == '\\') { bs++; q++; }
                    if (*q == '"') {
                        u64 i;
                        for (i = 0; i < bs / 2; i++) *dst++ = '\\';
                        if (bs & 1) { *dst++ = '"'; q++; }
                        else { q++; in_quotes = !in_quotes; }
                    } else {
                        u64 i;
                        for (i = 0; i < bs; i++) *dst++ = '\\';
                    }
                    continue;
                }
                if (*q == '"') { in_quotes = !in_quotes; q++; continue; }
                if (!in_quotes && cl_is_space(*q)) break;
                *dst++ = *q++;
            }
            *dst++ = 0;
            while (*q && cl_is_space(*q)) q++;
        }
    }
    argv[nargs] = 0;
    if (argc_out) *argc_out = (int)nargs;
    return (long long)argv;
}
X long long SHGetFolderPathW(void *h, int csidl, void *tok, u32 flags, wchar_t *path) { (void)h;(void)csidl;(void)tok;(void)flags; if (path) path[0]=0; return 0x80004005LL; }
X long long SHGetKnownFolderPath(const void *id, u32 flags, void *tok, wchar_t **path) { (void)id;(void)flags;(void)tok; if (path) *path=0; return 0x80004005LL; }
X long long ShellExecuteExW(void *ei) { (void)ei; return 0; }
"""

ORDERS['shell32.dll'] = {'CommandLineToArgvW':1,'SHGetFolderPathW':2,'SHGetKnownFolderPath':3,'ShellExecuteExW':4}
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

# Round 26: COM/WinRT user-mode bridge -> custom syscall 0x1e1 -> kernel reactos_com
TARGETS['api-ms-win-core-winrt-l1-1-0.dll'] = COM_WINRT
ORDERS['api-ms-win-core-winrt-l1-1-0.dll'] = {
    'RoGetActivationFactory': 1, 'RoInitialize': 2, 'RoUninitialize': 3,
    'RoOriginateLanguageException': 4, 'RoRegisterActivatableClassForTest': 5,
}
TARGETS['api-ms-win-core-winrt-string-l1-1-0.dll'] = COM_CORE + HSTRING_CODE
ORDERS['api-ms-win-core-winrt-string-l1-1-0.dll'] = {n:i+1 for i,n in enumerate([
    'WindowsCompareStringOrdinal','WindowsCreateString','WindowsCreateStringReference',
    'WindowsDeleteString','WindowsGetStringRawBuffer'])}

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
    if name == 'shell32.dll':
        subprocess.check_call(['x86_64-w64-mingw32-gcc', '-shared', '-O2', '-nostdlib',
                               '-Wl,--entry=0', '-Wl,--kill-at', '-o', dpath, cpath,
                               defpath, '-lkernel32'])
    else:
        subprocess.check_call(['clang', '-target', 'x86_64-pc-windows-msvc', '-ffreestanding',
                               '-fno-builtin', '-O2', '-c', cpath, '-o', opath])
        subprocess.check_call(['lld-link', '/dll', '/noentry', '/nodefaultlib', '/machine:x64',
                               '/def:' + defpath, '/out:' + dpath, opath])
    print('  stub %s (%d bytes)' % (name, os.path.getsize(dpath)))

for n, b in TARGETS.items():
    build(n, b)
