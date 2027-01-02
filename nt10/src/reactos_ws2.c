/* reactos_ws2.c — NT10 kernel WS2_32 API bridge over reactos_afd/lwIP.
 *
 * Implements the Winsock calls needed by the user-mode ws2_32.dll shim
 * (socket/bind/listen/accept/connect/send/recv/sendto/recvfrom/select/
 * getsockopt/getsockname/getpeername/ioctlsocket/close + WSA last error).
 * AFD endpoint state machine and lwIP live in reactos_afd.c; this layer only
 * translates Winsock status codes, blocking semantics and sockaddr buffers.
 */
#include "nt10.h"
#include "reactos_afd.h"
#include "reactos_ws2.h"

#define WSAEINVAL        10022
#define WSAEWOULDBLOCK   10035
#define WSAENOTSOCK      10038
#define WSAEMSGSIZE      10040
#define WSAENOPROTOOPT   10042
#define WSAEADDRINUSE    10048
#define WSAEADDRNOTAVAIL 10049
#define WSAECONNRESET    10054
#define WSAENOBUFS       10055
#define WSAENOTCONN      10057
#define WSAETIMEDOUT     10060
#define WSAECONNREFUSED  10061
#define WSAENETUNREACH   10051

#define WS2_MAX_FDSET    64
#define WS2_MAX_HANDLES  64
#define WS2_WAIT_MS      15000u

static unsigned int g_ws2_last_error = WSAEINVAL;
static unsigned char g_ws2_nonblocking[WS2_MAX_HANDLES + 1];
typedef struct {
    int used;
    unsigned int op;      /* 7=send, 8=recv */
    u64 ov;               /* user OVERLAPPED* */
    u64 buf;
    u32 len;
    u32 flags;
} ws2_pending_t;
static ws2_pending_t g_ws2_pend[WS2_MAX_HANDLES + 1];
static u64 ws2_send(u64 s, u64 buf, u64 len, u64 flags);
static u64 ws2_recv(u64 s, u64 buf, u64 len, u64 flags);
extern u32 nt10_kobj_iocp_post_file(u64 file_handle, u64 apc_ctx, u32 status, u64 info);

static int ws2_user_ok(u64 addr, u64 len)
{
    u64 va, last;
    if (addr < 0x10000ULL || addr >= (1ULL << 39)) return 0;
    if (len == 0) return 1;
    if (addr + len < addr) return 0;
    va = addr & ~0xFFFULL;
    last = (addr + len - 1) & ~0xFFFULL;
    while (va <= last) {
        if (!vmm_user_is_mapped(va)) return 0;
        if (va + 0x1000ULL < va) return 0;
        va += 0x1000ULL;
    }
    return 1;
}
static u64 ws2_fail(unsigned int err)
{
    g_ws2_last_error = err;
    return (u64)-1;
}
static u64 ws2_fail_afd(int r)
{
    if (r == AFD_STATUS_INVALID) return ws2_fail(WSAENOTSOCK);
    if (r == AFD_STATUS_PENDING) return ws2_fail(WSAEWOULDBLOCK);
    if (r == AFD_STATUS_CLOSED) return ws2_fail(WSAECONNRESET);
    if (r == AFD_STATUS_ERROR) return ws2_fail(WSAECONNREFUSED);
    if (r == AFD_STATUS_NOMEM) return ws2_fail(WSAENOBUFS);
    return ws2_fail(WSAEINVAL);
}
static int ws2_is_nonblock(unsigned int h)
{
    return h >= 1 && h <= WS2_MAX_HANDLES && g_ws2_nonblocking[h];
}
static void ws2_set_nonblock(unsigned int h, int on)
{
    if (h >= 1 && h <= WS2_MAX_HANDLES) g_ws2_nonblocking[h] = (unsigned char)(on ? 1 : 0);
}
/* Wait for AFD events while allowing the PIT IRQ to advance sys_now()/g_ticks.
 * NT10 syscall entry masks IF, so a purely spinning afd_select() would never
 * observe timer ticks; briefly enabling IRQs around the poll loop keeps the
 * timer wheel/lwIP timeouts progressing (single-CPU, main ring3 thread). */
static int ws2_wait_events(unsigned int *handles, const unsigned int *want,
                           unsigned int count, unsigned int timeout_ms,
                           unsigned int *revents)
{
    unsigned int start = sys_now();
    int r = 0;
    __asm__ __volatile__("sti" ::: "memory");
    for (;;) {
        r = afd_select(handles, want, count, 0, revents);
        if (r > 0) break;
        if (timeout_ms == 0 || (unsigned int)(sys_now() - start) >= timeout_ms) { r = 0; break; }
        __asm__ __volatile__("pause" ::: "memory");
    }
    __asm__ __volatile__("cli" ::: "memory");
    return r;
}
static int ws2_wait(unsigned int h, unsigned int want, unsigned int timeout_ms)
{
    unsigned int rev = 0;
    int r;
    if (!h) return 0;
    r = ws2_wait_events(&h, &want, 1, timeout_ms, &rev);
    return r > 0 && (rev & want) != 0;
}
static void ws2_wr32(u64 ptr, unsigned int v)
{
    if (ptr && ws2_user_ok(ptr, 4)) *(volatile u32 *)ptr = v;
}

static u64 ws2_rd64_u(u64 addr)
{
    if (!addr || !ws2_user_ok(addr, 8)) return 0;
    return *(volatile u64 *)addr;
}
static void ws2_wr64_u(u64 addr, u64 v)
{
    if (addr && ws2_user_ok(addr, 8)) *(volatile u64 *)addr = v;
}
static void ws2_pending_cancel(unsigned int h, u32 status)
{
    ws2_pending_t p;
    if (h < 1 || h > WS2_MAX_HANDLES || !g_ws2_pend[h].used) return;
    p = g_ws2_pend[h];
    g_ws2_pend[h].used = 0;
    ws2_wr64_u(p.ov + 0, (u64)status);
    ws2_wr64_u(p.ov + 8, 0);
    /* Cancellation path: do not queue a completion packet; asyncio has
     * already marked the overlapped future cancelled and dropped it. */
}
static void ws2_pending_complete(unsigned int h, u32 status, u64 info)
{
    ws2_pending_t p;
    if (h < 1 || h > WS2_MAX_HANDLES || !g_ws2_pend[h].used) return;
    p = g_ws2_pend[h];
    g_ws2_pend[h].used = 0;
    ws2_wr64_u(p.ov + 0, (u64)status);
    ws2_wr64_u(p.ov + 8, info);
    nt10_kobj_iocp_post_file((u64)h, p.ov, status, info);
}
/* Drive lwIP/AFD and complete queued overlapped WSARecv/WSASend requests
 * whose sockets have become ready.  Called after any ws2 send/wakeup path. */
void reactos_ws2_poll_pending(void)
{
    unsigned int i;
    afd_poll_once();
    for (i = 1; i <= WS2_MAX_HANDLES; i++) {
        ws2_pending_t *p = &g_ws2_pend[i];
        int r;
        if (!p->used) continue;
        if (p->op == 8) {
            r = afd_recv(i, (void *)p->buf, p->len,
                         AFD_MSG_DONTWAIT | ((p->flags & 2u) ? AFD_MSG_PEEK : 0));
            if (r >= 0) ws2_pending_complete(i, 0, (u64)r);
            else if (r == AFD_STATUS_CLOSED) ws2_pending_complete(i, 0, 0);
        } else if (p->op == 7) {
            r = afd_send(i, (const void *)p->buf, p->len, 0);
            if (r >= 0) ws2_pending_complete(i, 0, (u64)r);
        }
    }
}
u32 reactos_ws2_cancel_ov(unsigned int h, u64 ov)
{
    if (h < 1 || h > WS2_MAX_HANDLES) return 0xC0000008u; /* INVALID_HANDLE */
    if (!g_ws2_pend[h].used) return 0;
    if (ov && g_ws2_pend[h].ov != ov) return 0;
    ws2_pending_cancel(h, 0xC0000120u); /* STATUS_CANCELLED */
    return 0;
}
static u64 ws2_recv_ov(u64 s, u64 buf, u64 len, u64 flags, u64 ov)
{
    int r;
    unsigned int h = (unsigned int)s;
    unsigned int af;
    if (h < 1 || h > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    if (len > 0 && !ws2_user_ok(buf, len)) return ws2_fail(10014);
    if (!ov) return ws2_recv(s, buf, len, flags);
    if (!ws2_user_ok(ov, 0x40)) return ws2_fail(10014);
    if (len == 0) { ws2_wr64_u(ov + 0, 0); ws2_wr64_u(ov + 8, 0); return 0; }
    if (g_ws2_pend[h].used) return ws2_fail(WSAEINVAL);
    af = AFD_MSG_DONTWAIT | ((flags & 2u) ? AFD_MSG_PEEK : 0);
    r = afd_recv(h, (void *)buf, (unsigned int)len, af);
    if (r >= 0) {
        ws2_wr64_u(ov + 0, 0);
        ws2_wr64_u(ov + 8, (u64)r);
        g_ws2_last_error = 0;
        return (u64)r;
    }
    if (r == AFD_STATUS_CLOSED) {
        ws2_wr64_u(ov + 0, 0);
        ws2_wr64_u(ov + 8, 0);
        g_ws2_last_error = 0;
        return 0;
    }
    if (r == AFD_STATUS_PENDING || r == AFD_STATUS_INVALID) {
        if (r == AFD_STATUS_INVALID) return ws2_fail(WSAENOTSOCK);
        g_ws2_pend[h].used = 1;
        g_ws2_pend[h].op = 8;
        g_ws2_pend[h].ov = ov;
        g_ws2_pend[h].buf = buf;
        g_ws2_pend[h].len = (u32)len;
        g_ws2_pend[h].flags = (u32)flags;
        ws2_wr64_u(ov + 0, 0x103ULL); /* STATUS_PENDING */
        return ws2_fail(997);         /* WSA_IO_PENDING */
    }
    return ws2_fail_afd(r);
}
static u64 ws2_send_ov(u64 s, u64 buf, u64 len, u64 flags, u64 ov)
{
    int r;
    unsigned int h = (unsigned int)s;
    (void)flags;
    if (h < 1 || h > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    if (len > 0 && !ws2_user_ok(buf, len)) return ws2_fail(10014);
    if (!ov) return ws2_send(s, buf, len, flags);
    if (!ws2_user_ok(ov, 0x40)) return ws2_fail(10014);
    if (len == 0) { ws2_wr64_u(ov + 0, 0); ws2_wr64_u(ov + 8, 0); return 0; }
    if (g_ws2_pend[h].used) return ws2_fail(WSAEINVAL);
    r = afd_send(h, (const void *)buf, (unsigned int)len, 0);
    if (r >= 0) {
        ws2_wr64_u(ov + 0, 0);
        ws2_wr64_u(ov + 8, (u64)r);
        g_ws2_last_error = 0;
        return (u64)r;
    }
    if (r == AFD_STATUS_PENDING) {
        g_ws2_pend[h].used = 1;
        g_ws2_pend[h].op = 7;
        g_ws2_pend[h].ov = ov;
        g_ws2_pend[h].buf = buf;
        g_ws2_pend[h].len = (u32)len;
        g_ws2_pend[h].flags = (u32)flags;
        ws2_wr64_u(ov + 0, 0x103ULL);
        return ws2_fail(997);
    }
    return ws2_fail_afd(r);
}
static u64 ws2_socket(u64 af, u64 type, u64 protocol)
{
    unsigned int h;
    if (af != 2) return ws2_fail(10047); /* WSAEAFNOSUPPORT */
    if (type == 1) { /* SOCK_STREAM */
        h = afd_socket(AFD_SOCK_STREAM, (int)protocol);
    } else if (type == 2) { /* SOCK_DGRAM */
        h = afd_socket(AFD_SOCK_DGRAM, (int)protocol);
    } else if (type == 0 || (type & 0xff) == 0) {
        h = afd_socket(AFD_SOCK_STREAM, (int)protocol);
    } else if ((type & 0xff) == 2) {
        h = afd_socket(AFD_SOCK_DGRAM, (int)protocol);
    } else {
        return ws2_fail(WSAEINVAL);
    }
    if (!h) return ws2_fail(WSAENOBUFS);
    ws2_set_nonblock(h, 0);
    g_ws2_last_error = 0;
    return (u64)h;
}

static u64 ws2_bind(u64 s, u64 ip, u64 port)
{
    int r;
    if (s < 1 || s > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    r = afd_bind((unsigned int)s, (unsigned int)ip, (unsigned short)port);
    if (r == 0) { g_ws2_last_error = 0; return 0; }
    if (r != AFD_STATUS_INVALID && r != AFD_STATUS_ERROR && r != AFD_STATUS_NOMEM)
        return ws2_fail(WSAEADDRINUSE);
    return ws2_fail_afd(r);
}

static u64 ws2_listen(u64 s, u64 backlog)
{
    int r;
    if (s < 1 || s > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    r = afd_listen((unsigned int)s, (int)backlog);
    if (r == 0) { g_ws2_last_error = 0; return 0; }
    return ws2_fail_afd(r);
}

static u64 ws2_accept(u64 s, u64 out_ip, u64 out_port)
{
    unsigned int nh = 0;
    if (s < 1 || s > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    for (;;) {
        int r = afd_accept((unsigned int)s, &nh);
        if (r == 0) {
            unsigned int ip = 0; unsigned short port = 0;
            afd_get_peer(nh, &ip, &port);
            if (out_ip) ws2_wr32(out_ip, ip);
            if (out_port) ws2_wr32(out_port, (unsigned int)port);
            ws2_set_nonblock(nh, 0);
            g_ws2_last_error = 0;
            return (u64)nh;
        }
        if (r == AFD_STATUS_PENDING) {
            if (ws2_is_nonblock((unsigned int)s)) return ws2_fail(WSAEWOULDBLOCK);
            if (!ws2_wait((unsigned int)s, AFD_EVENT_ACCEPT | AFD_EVENT_ERROR, WS2_WAIT_MS))
                return ws2_fail(WSAEWOULDBLOCK);
            if (afd_is_error((unsigned int)s)) return ws2_fail(WSAECONNREFUSED);
            continue;
        }
        return ws2_fail_afd(r);
    }
}

static u64 ws2_connect(u64 s, u64 ip, u64 port)
{
    int r;
    if (s < 1 || s > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    r = afd_connect((unsigned int)s, (unsigned int)ip, (unsigned short)port);
    if (r == 0) { g_ws2_last_error = 0; return 0; }
    if (r == AFD_STATUS_PENDING) {
        if (ws2_is_nonblock((unsigned int)s)) return ws2_fail(WSAEWOULDBLOCK);
        if (ws2_wait((unsigned int)s, AFD_EVENT_CONNECT | AFD_EVENT_ERROR, 5000u)) {
            if (afd_is_error((unsigned int)s)) return ws2_fail(WSAECONNREFUSED);
            g_ws2_last_error = 0;
            return 0;
        }
        return ws2_fail(WSAETIMEDOUT);
    }
    return ws2_fail_afd(r);
}

static u64 ws2_send(u64 s, u64 buf, u64 len, u64 flags)
{
    int r;
    (void)flags;
    if (s < 1 || s > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    if (len > 0 && !ws2_user_ok(buf, len)) return ws2_fail(10014); /* WSAEFAULT */
    if (len == 0) return 0;
    for (;;) {
        r = afd_send((unsigned int)s, (const void *)buf, (unsigned int)len, 0);
        if (r >= 0) { g_ws2_last_error = 0; return (u64)r; }
        if (r == AFD_STATUS_PENDING) {
            if (ws2_is_nonblock((unsigned int)s)) return ws2_fail(WSAEWOULDBLOCK);
            if (!ws2_wait((unsigned int)s, AFD_EVENT_WRITE | AFD_EVENT_ERROR, WS2_WAIT_MS))
                return ws2_fail(WSAEWOULDBLOCK);
            if (afd_is_error((unsigned int)s)) return ws2_fail(WSAECONNRESET);
            continue;
        }
        return ws2_fail_afd(r);
    }
}

static u64 ws2_recv(u64 s, u64 buf, u64 len, u64 flags)
{
    unsigned int af = AFD_MSG_DONTWAIT | ((flags & 2u) ? AFD_MSG_PEEK : 0); /* MSG_PEEK=2 */
    if (s < 1 || s > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    if (len > 0 && !ws2_user_ok(buf, len)) return ws2_fail(10014);
    if (len == 0) return 0;
    for (;;) {
        int r = afd_recv((unsigned int)s, (void *)buf, (unsigned int)len, af);
        if (r >= 0) { g_ws2_last_error = 0; return (u64)r; }
        if (r == AFD_STATUS_PENDING) {
            if (ws2_is_nonblock((unsigned int)s)) return ws2_fail(WSAEWOULDBLOCK);
            if (!ws2_wait((unsigned int)s, AFD_EVENT_READ | AFD_EVENT_CLOSE | AFD_EVENT_ERROR, WS2_WAIT_MS))
                return ws2_fail(WSAEWOULDBLOCK);
            continue;
        }
        if (r == AFD_STATUS_CLOSED) { g_ws2_last_error = 0; return 0; }
        return ws2_fail_afd(r);
    }
}

static u64 ws2_sendto(u64 s, u64 buf, u64 len, u64 ip, u64 port, u64 flags)
{
    int r;
    (void)flags;
    if (s < 1 || s > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    if (len > 0 && !ws2_user_ok(buf, len)) return ws2_fail(10014);
    r = afd_sendto((unsigned int)s, (const void *)buf, (unsigned int)len,
                   (unsigned int)ip, (unsigned short)port);
    if (r >= 0) { g_ws2_last_error = 0; return (u64)r; }
    return ws2_fail_afd(r);
}

static u64 ws2_recvfrom(u64 s, u64 buf, u64 len, u64 flags, u64 out_ip, u64 out_port)
{
    unsigned int af = AFD_MSG_DONTWAIT | ((flags & 2u) ? AFD_MSG_PEEK : 0);
    if (s < 1 || s > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    if (len > 0 && !ws2_user_ok(buf, len)) return ws2_fail(10014);
    for (;;) {
        unsigned int ip = 0;
        unsigned short port = 0;
        int r = afd_recvfrom((unsigned int)s, (void *)buf, (unsigned int)len,
                             &ip, &port, af);
        if (r >= 0) {
            if (out_ip) ws2_wr32(out_ip, ip);
            if (out_port) ws2_wr32(out_port, (unsigned int)port);
            g_ws2_last_error = 0;
            return (u64)r;
        }
        if (r == AFD_STATUS_PENDING) {
            if (ws2_is_nonblock((unsigned int)s)) return ws2_fail(WSAEWOULDBLOCK);
            if (!ws2_wait((unsigned int)s, AFD_EVENT_READ | AFD_EVENT_ERROR, WS2_WAIT_MS))
                return ws2_fail(WSAEWOULDBLOCK);
            continue;
        }
        if (r == AFD_STATUS_CLOSED) { g_ws2_last_error = 0; return 0; }
        return ws2_fail_afd(r);
    }
}

/* Windows fd_set layout on x64: u32 fd_count + 4 pad + SOCKET fd_array[64]. */
static int ws2_fdset_read(u64 ptr, u64 *out, unsigned int *count)
{
    unsigned int n, i;
    if (!ptr) { *count = 0; return 1; }
    if (!ws2_user_ok(ptr, 8)) return 0;
    n = *(volatile u32 *)ptr;
    if (n > WS2_MAX_FDSET) return 0;
    if (n && !ws2_user_ok(ptr, 8 + (u64)n * 8)) return 0;
    *count = n;
    for (i = 0; i < n; i++) out[i] = *(volatile u64 *)(ptr + 8 + (u64)i * 8);
    return 1;
}
static void ws2_fdset_write(u64 ptr, const u64 *fds, unsigned int count)
{
    unsigned int i;
    if (!ptr) return;
    *(volatile u32 *)ptr = count;
    for (i = 0; i < count; i++) *(volatile u64 *)(ptr + 8 + (u64)i * 8) = fds[i];
}

static u64 ws2_select(u64 read_ptr, u64 write_ptr, u64 except_ptr, u64 timeout_ms)
{
    u64 rset[WS2_MAX_FDSET], wset[WS2_MAX_FDSET], eset[WS2_MAX_FDSET];
    unsigned int rn = 0, wn = 0, en = 0, i;
    u64 handles[WS2_MAX_HANDLES];
    unsigned int want[WS2_MAX_HANDLES];
    unsigned int rev[WS2_MAX_HANDLES];
    unsigned int hn = 0;
    unsigned int ready_total = 0;
    unsigned int tmo;
    int r;

    if (!ws2_fdset_read(read_ptr, rset, &rn) ||
        !ws2_fdset_read(write_ptr, wset, &wn) ||
        !ws2_fdset_read(except_ptr, eset, &en))
        return ws2_fail(WSAEINVAL);
    if (rn > WS2_MAX_FDSET || wn > WS2_MAX_FDSET || en > WS2_MAX_FDSET)
        return ws2_fail(WSAEINVAL);

#define WS2_ADD_HANDLE(s, w) do { \
        unsigned int _s = (unsigned int)(s), _j, _found = 0; \
        if (_s < 1 || _s > WS2_MAX_HANDLES) { g_ws2_last_error = WSAENOTSOCK; return (u64)-1; } \
        for (_j = 0; _j < hn; _j++) if (handles[_j] == _s) { want[_j] |= (w); _found = 1; break; } \
        if (!_found) { \
            if (hn >= WS2_MAX_HANDLES) { g_ws2_last_error = WSAEINVAL; return (u64)-1; } \
            handles[hn] = _s; want[hn] = (w); hn++; \
        } \
    } while (0)
    for (i = 0; i < rn; i++) WS2_ADD_HANDLE(rset[i], AFD_EVENT_READ | AFD_EVENT_ACCEPT | AFD_EVENT_CLOSE | AFD_EVENT_ERROR);
    for (i = 0; i < wn; i++) WS2_ADD_HANDLE(wset[i], AFD_EVENT_WRITE | AFD_EVENT_ERROR);
    for (i = 0; i < en; i++) WS2_ADD_HANDLE(eset[i], AFD_EVENT_ERROR);
#undef WS2_ADD_HANDLE

    tmo = (timeout_ms == (u64)-1) ? 0x7FFFFFFFu : (unsigned int)timeout_ms;
    if (hn == 0) { g_ws2_last_error = 0; return 0; }
    r = ws2_wait_events((unsigned int *)handles, want, hn, tmo, rev);
    if (r < 0) return ws2_fail(WSAEINVAL);

#define WS2_FILTER_SET(orig, n, ptr, mask) do { \
        u64 _out[WS2_MAX_FDSET]; unsigned int _on = 0, _i, _j; \
        for (_i = 0; _i < (n); _i++) { \
            unsigned int _ev = 0; \
            for (_j = 0; _j < hn; _j++) if (handles[_j] == (unsigned int)(orig)[_i]) { _ev = rev[_j]; break; } \
            if (_ev & (mask)) _out[_on++] = (orig)[_i]; \
        } \
        ready_total += _on; \
        ws2_fdset_write((ptr), _out, _on); \
    } while (0)
    WS2_FILTER_SET(rset, rn, read_ptr, AFD_EVENT_READ | AFD_EVENT_ACCEPT | AFD_EVENT_CLOSE | AFD_EVENT_ERROR);
    WS2_FILTER_SET(wset, wn, write_ptr, AFD_EVENT_WRITE | AFD_EVENT_ERROR);
    WS2_FILTER_SET(eset, en, except_ptr, AFD_EVENT_ERROR);
#undef WS2_FILTER_SET
    g_ws2_last_error = 0;
    return (u64)ready_total;
}

static u64 ws2_getpeer(u64 s, u64 out_ip, u64 out_port, int local)
{
    unsigned int ip = 0;
    unsigned short port = 0;
    int r;
    if (s < 1 || s > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    r = local ? afd_get_local((unsigned int)s, &ip, &port)
              : afd_get_peer((unsigned int)s, &ip, &port);
    if (r != 0) return ws2_fail_afd(r);
    if (out_ip) ws2_wr32(out_ip, ip);
    if (out_port) ws2_wr32(out_port, (unsigned int)port);
    g_ws2_last_error = 0;
    return 0;
}

static u64 ws2_getsockopt(u64 s, u64 level, u64 optname, u64 optval, u64 optlen_ptr)
{
    unsigned int v = 0;
    unsigned int len;
    if (s < 1 || s > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
    if (!optval || !ws2_user_ok(optval, 4) || !optlen_ptr || !ws2_user_ok(optlen_ptr, 4))
        return ws2_fail(10014);
    len = *(volatile u32 *)optlen_ptr;
    if (len < 4) return ws2_fail(WSAEINVAL);
    if (level == 0xffffu && optname == 0x1007u) { /* SOL_SOCKET/SO_ERROR */
        v = afd_is_error((unsigned int)s) ? WSAECONNREFUSED : 0;
    } else if (level == 0xffffu && optname == 0x1008u) { /* SO_TYPE */
        v = (unsigned int)afd_socket_type((unsigned int)s);
    } else if (level == 0xffffu && optname == 0x0004u) { /* SO_REUSEADDR */
        v = 0;
    } else if (level == 0xffffu && optname == 0x0002u) { /* SO_SNDBUF / RCVBUF */
        v = 8192;
    } else {
        v = 0;
    }
    *(volatile u32 *)optval = v;
    g_ws2_last_error = 0;
    return 0;
}

u64 reactos_ws2_dispatch(unsigned int op, const u64 *a)
{
    switch (op) {
    case WS2_OP_STARTUP:
        reactos_ws2_poll_pending();
        g_ws2_last_error = 0;
        return 0;
    case WS2_OP_SOCKET:
        return ws2_socket(a[0], a[1], a[2]);
    case WS2_OP_BIND:
        return ws2_bind(a[0], a[1], a[2]);
    case WS2_OP_LISTEN:
        return ws2_listen(a[0], a[1]);
    case WS2_OP_ACCEPT:
        return ws2_accept(a[0], a[1], a[2]);
    case WS2_OP_CONNECT:
        return ws2_connect(a[0], a[1], a[2]);
    case WS2_OP_SEND: {
        u64 rr = ws2_send_ov(a[0], a[1], a[2], a[3], a[4]);
        reactos_ws2_poll_pending();
        return rr;
    }
    case WS2_OP_RECV:
        return ws2_recv_ov(a[0], a[1], a[2], a[3], a[4]);
    case WS2_OP_SENDTO:
        return ws2_sendto(a[0], a[1], a[2], a[3], a[4], a[5]);
    case WS2_OP_RECVFROM:
        return ws2_recvfrom(a[0], a[1], a[2], a[3], a[4], a[5]);
    case WS2_OP_CLOSE:
        if (a[0] >= 1 && a[0] <= WS2_MAX_HANDLES) {
            ws2_pending_cancel((unsigned int)a[0], 0xC0000120u);
            afd_close((unsigned int)a[0]);
            ws2_set_nonblock((unsigned int)a[0], 0);
            g_ws2_last_error = 0;
            return 0;
        }
        return ws2_fail(WSAENOTSOCK);
    case WS2_OP_SELECT:
        return ws2_select(a[1], a[2], a[3], a[4]);
    case WS2_OP_GET_LAST_ERROR:
        return (u64)g_ws2_last_error;
    case WS2_OP_SET_LAST_ERROR:
        g_ws2_last_error = (unsigned int)a[0];
        return 0;
    case WS2_OP_GETPEER:
        return ws2_getpeer(a[0], a[1], a[2], 0);
    case WS2_OP_GETSOCKNAME:
        return ws2_getpeer(a[0], a[1], a[2], 1);
    case WS2_OP_SETSOCKOPT:
        if (a[0] < 1 || a[0] > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
        g_ws2_last_error = 0;
        return 0;
    case WS2_OP_GETSOCKOPT:
        return ws2_getsockopt(a[0], a[1], a[2], a[3], a[4]);
    case WS2_OP_IOCTLSOCKET: {
        u32 cmd = (u32)a[1];
        if (a[0] < 1 || a[0] > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
        if (cmd == 0x8004667Eu) { /* FIONBIO */
            unsigned int v = 0;
            if (!a[2] || !ws2_user_ok(a[2], 4)) return ws2_fail(10014);
            v = *(volatile u32 *)a[2];
            ws2_set_nonblock((unsigned int)a[0], v ? 1 : 0);
        } else if (cmd == 0x4004667Fu) { /* FIONREAD */
            if (!a[2] || !ws2_user_ok(a[2], 4)) return ws2_fail(10014);
            *(volatile u32 *)a[2] = afd_pending_bytes((unsigned int)a[0]);
        }
        g_ws2_last_error = 0;
        return 0;
    }
    case WS2_OP_SHUTDOWN:
        if (a[0] < 1 || a[0] > WS2_MAX_HANDLES) return ws2_fail(WSAENOTSOCK);
        g_ws2_last_error = 0;
        return 0;
    case 21: /* WSAIoctl fallback (extension function GUIDs are served in ws2_32 stub) */
        return ws2_fail(WSAEINVAL);
    default:
        return ws2_fail(WSAEINVAL);
    }
}
