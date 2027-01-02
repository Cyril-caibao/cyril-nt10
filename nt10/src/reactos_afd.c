/* reactos_afd.c — NT10 kernel AFD endpoint layer over ReactOS lwIP 2.2.0.
 * Semantic reference: ReactOS drivers/network/afd/include/afd.h and
 * drivers/network/afd/afd/{connect,listen,read,write,select}.c plus
 * sdk/include/reactos/drivers/afd/shared.h (AFD endpoint states/IOCTL model).
 *
 * This is the kernel-side socket/endpoint state machine that the future
 * user-mode ws2_32.dll / NtDeviceIoControlFile AFD bridge will call:
 *   socket / bind / listen / accept / connect / send / recv / wait / close
 * backed by lwIP raw TCP PCB callbacks (NO_SYS polling, loopback netif today;
 * virtio-net can register an additional netif later without API changes).
 */
#include "nt10.h"
#include "compat_abi.h"
#include "lwip/init.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/pbuf.h"
#include "lwip/netif.h"
#include "lwip/timeouts.h"
#include "lwip/ip_addr.h"

#ifndef NULL
#define NULL ((void *)0)
#endif

#define AFD_MAX_ENDPOINTS 16
#define AFD_RX_SIZE       2048
#define AFD_ACCEPT_Q      4

#define AFD_HANDLE_BASE   0x000AFD00ULL
#define AFD_HANDLE_STEP   4ULL

#define AFD_AF_INET       2
#define AFD_SOCK_STREAM   1
#define AFD_SOCK_DGRAM    2

#define AFD_STATE_FREE       0
#define AFD_STATE_OPEN       1
#define AFD_STATE_BOUND      2
#define AFD_STATE_LISTEN     3
#define AFD_STATE_CONNECTING 4
#define AFD_STATE_CONNECTED  5
#define AFD_STATE_CLOSED     6
#define AFD_STATE_ERROR      7

#define AFD_FLAG_READABLE  0x0001u
#define AFD_FLAG_WRITABLE  0x0002u
#define AFD_FLAG_EOF       0x0004u
#define AFD_FLAG_ERROR     0x0008u
#define AFD_FLAG_ACCEPT    0x0010u
#define AFD_FLAG_CONNECTED 0x0020u

#define AFD_ERR_WOULDBLOCK (-1)
#define AFD_ERR_INVALID    (-2)
#define AFD_ERR_NOTCONN    (-3)
#define AFD_ERR_NOMEM      (-4)
#define AFD_ERR_REFUSED    (-5)
#define AFD_ERR_CLOSED     (-6)

typedef struct {
    u32 in_use;
    u32 state;
    u32 flags;
    u32 local_ip;      /* host-order IPv4: a<<24|b<<16|c<<8|d */
    u16 local_port;
    u32 remote_ip;
    u16 remote_port;
    struct tcp_pcb *pcb;       /* active pcb or listen pcb */
    struct udp_pcb *udp;       /* datagram pcb (SOCK_DGRAM) */
    u32 type;                  /* AFD_SOCK_STREAM / AFD_SOCK_DGRAM */
    u8 rx[AFD_RX_SIZE];
    u32 rx_head, rx_tail, rx_len;
    u64 accept_q[AFD_ACCEPT_Q];
    u32 aq_head, aq_tail, aq_count;
    i32 last_err;
    u32 close_pending;
} afd_ep_t;

static afd_ep_t g_afd[AFD_MAX_ENDPOINTS];
static u32 g_afd_inited;

static u64 afd_handle(u32 idx) { return AFD_HANDLE_BASE + (u64)idx * AFD_HANDLE_STEP; }
static int afd_idx(u64 h, u32 *idx)
{
    u64 d;
    if (h < AFD_HANDLE_BASE) return 0;
    d = h - AFD_HANDLE_BASE;
    if (d % AFD_HANDLE_STEP || d / AFD_HANDLE_STEP >= AFD_MAX_ENDPOINTS) return 0;
    *idx = (u32)(d / AFD_HANDLE_STEP);
    return 1;
}
static afd_ep_t *afd_get(u64 h)
{
    u32 i;
    if (!afd_idx(h, &i) || !g_afd[i].in_use) return NULL;
    return &g_afd[i];
}
static void afd_reset(void)
{
    memset(g_afd, 0, sizeof(g_afd));
    g_afd_inited = 1;
}
static void afd_ensure(void)
{
    if (!g_afd_inited) afd_reset();
}
static u32 afd_ep_idx(afd_ep_t *ep) { return (u32)(ep - g_afd); }
static void *afd_arg(afd_ep_t *ep) { return (void *)(u64)(afd_ep_idx(ep) + 1); }
static afd_ep_t *afd_from_arg(void *arg)
{
    u32 n;
    if (!arg) return NULL;
    n = (u32)(u64)arg;
    if (!n || n > AFD_MAX_ENDPOINTS) return NULL;
    return &g_afd[n - 1];
}
static void afd_ep_clear_callbacks(afd_ep_t *ep)
{
    if (ep->pcb) {
        tcp_arg(ep->pcb, NULL);
        tcp_recv(ep->pcb, NULL);
        tcp_err(ep->pcb, NULL);
        tcp_sent(ep->pcb, NULL);
        if (ep->state == AFD_STATE_LISTEN) tcp_accept(ep->pcb, NULL);
    }
}
static u64 afd_alloc_ep(void)
{
    u32 i;
    for (i = 0; i < AFD_MAX_ENDPOINTS; i++) {
        if (!g_afd[i].in_use) {
            memset(&g_afd[i], 0, sizeof(g_afd[i]));
            g_afd[i].in_use = 1;
            g_afd[i].state = AFD_STATE_OPEN;
            return afd_handle(i);
        }
    }
    return 0;
}

/* ---------------- lwIP callbacks ---------------- */
static err_t afd_on_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    afd_ep_t *ep = afd_from_arg(arg);
    u32 space, n;
    (void)pcb; (void)err;
    if (!ep) {
        if (p) pbuf_free(p);
        return ERR_ABRT;
    }
    if (!p) {
        ep->flags |= AFD_FLAG_EOF | AFD_FLAG_READABLE;
        ep->close_pending = 1;
        return ERR_OK;
    }
    space = AFD_RX_SIZE - ep->rx_len;
    n = p->tot_len;
    if (n > space) n = space;
    if (n) {
        pbuf_copy_partial(p, ep->rx + ep->rx_tail, (u16_t)n, 0);
        ep->rx_tail = (ep->rx_tail + n) % AFD_RX_SIZE;
        ep->rx_len += n;
        ep->flags |= AFD_FLAG_READABLE;
    }
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}
static err_t afd_on_sent(void *arg, struct tcp_pcb *pcb, u16_t len)
{
    afd_ep_t *ep = afd_from_arg(arg);
    (void)pcb; (void)len;
    if (ep) ep->flags |= AFD_FLAG_WRITABLE;
    return ERR_OK;
}
static void afd_on_err(void *arg, err_t err)
{
    afd_ep_t *ep = afd_from_arg(arg);
    if (!ep) return;
    ep->pcb = NULL;             /* lwIP has already freed the pcb */
    ep->state = AFD_STATE_ERROR;
    ep->last_err = (i32)err;
    ep->flags |= AFD_FLAG_ERROR | AFD_FLAG_EOF | AFD_FLAG_READABLE;
}
static err_t afd_on_connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
    afd_ep_t *ep = afd_from_arg(arg);
    if (!ep) return ERR_OK;
    if (err != ERR_OK) {
        ep->state = AFD_STATE_ERROR;
        ep->last_err = (i32)err;
        ep->flags |= AFD_FLAG_ERROR;
        return ERR_OK;
    }
    ep->pcb = pcb;
    ep->state = AFD_STATE_CONNECTED;
    ep->flags |= AFD_FLAG_CONNECTED | AFD_FLAG_WRITABLE;
    tcp_recv(pcb, afd_on_recv);
    tcp_sent(pcb, afd_on_sent);
    tcp_err(pcb, afd_on_err);
    return ERR_OK;
}
static err_t afd_on_accept(void *arg, struct tcp_pcb *newpcb, err_t err)
{
    afd_ep_t *listen_ep = afd_from_arg(arg);
    afd_ep_t *child;
    u64 h;
    if (!listen_ep || err != ERR_OK || !newpcb) {
        if (newpcb) tcp_abort(newpcb);
        return ERR_ABRT;
    }
    if (listen_ep->aq_count >= AFD_ACCEPT_Q) {
        tcp_abort(newpcb);
        return ERR_ABRT;
    }
    h = afd_alloc_ep();
    if (!h) {
        tcp_abort(newpcb);
        return ERR_ABRT;
    }
    child = afd_get(h);
    child->pcb = newpcb;
    child->state = AFD_STATE_CONNECTED;
    child->flags |= AFD_FLAG_CONNECTED | AFD_FLAG_WRITABLE;
    child->local_ip = listen_ep->local_ip;
    child->local_port = listen_ep->local_port;
    tcp_arg(newpcb, afd_arg(child));
    tcp_recv(newpcb, afd_on_recv);
    tcp_sent(newpcb, afd_on_sent);
    tcp_err(newpcb, afd_on_err);
    listen_ep->accept_q[listen_ep->aq_tail] = h;
    listen_ep->aq_tail = (listen_ep->aq_tail + 1) % AFD_ACCEPT_Q;
    listen_ep->aq_count++;
    listen_ep->flags |= AFD_FLAG_ACCEPT | AFD_FLAG_READABLE;
    return ERR_OK;
}

static void afd_on_udp_recv(void *arg, struct udp_pcb *pcb, struct pbuf *p,
                             const ip_addr_t *addr, u16_t port)
{
    afd_ep_t *ep = afd_from_arg(arg);
    u32 space, n;
    (void)pcb;
    if (!ep || !p) {
        if (p) pbuf_free(p);
        return;
    }
    space = AFD_RX_SIZE - ep->rx_len;
    n = p->tot_len;
    if (n > space) n = space;
    if (n) {
        pbuf_copy_partial(p, ep->rx + ep->rx_tail, (u16_t)n, 0);
        ep->rx_tail = (ep->rx_tail + n) % AFD_RX_SIZE;
        ep->rx_len += n;
        ep->flags |= AFD_FLAG_READABLE;
    }
#if LWIP_IPV4
    if (addr && IP_IS_V4(addr)) {
        ep->remote_ip = ((u32)ip4_addr1(ip_2_ip4(addr)) << 24) |
                        ((u32)ip4_addr2(ip_2_ip4(addr)) << 16) |
                        ((u32)ip4_addr3(ip_2_ip4(addr)) << 8) |
                        (u32)ip4_addr4(ip_2_ip4(addr));
    } else
#endif
    { ep->remote_ip = 0; }
    ep->remote_port = port;
    pbuf_free(p);
}

/* ---------------- public kernel AFD API ---------------- */
void nt10_afd_init(void)
{
    afd_reset();
}

int nt10_afd_pump(void)
{
    int n = 0;
    u32 i;
    afd_ensure();
    netif_poll_all();
    sys_check_timeouts();
    for (i = 0; i < AFD_MAX_ENDPOINTS; i++) {
        if (g_afd[i].in_use && g_afd[i].state == AFD_STATE_CONNECTED)
            g_afd[i].flags |= AFD_FLAG_WRITABLE;
    }
    n = 1;
    return n;
}

u32 nt10_afd_wait_flags(u64 handle)
{
    afd_ep_t *ep;
    afd_ensure();
    ep = afd_get(handle);
    return ep ? ep->flags : 0;
}

int nt10_afd_wait(u64 handle, u32 want, u32 max_iters)
{
    u32 i;
    afd_ep_t *ep;
    afd_ensure();
    for (i = 0; i < max_iters; i++) {
        ep = afd_get(handle);
        if (!ep) return 0;
        if (ep->flags & want) return (int)(ep->flags & want);
        nt10_afd_pump();
    }
    ep = afd_get(handle);
    return ep ? (int)(ep->flags & want) : 0;
}

int nt10_afd_socket(u32 domain, u32 type, u32 proto, u64 *out_handle)
{
    u64 h;
    afd_ep_t *ep;
    afd_ensure();
    if (!out_handle || domain != AFD_AF_INET || proto != 0 ||
        (type != AFD_SOCK_STREAM && type != AFD_SOCK_DGRAM))
        return AFD_ERR_INVALID;
    h = afd_alloc_ep();
    if (!h) return AFD_ERR_NOMEM;
    ep = afd_get(h);
    ep->type = type;
    if (type == AFD_SOCK_DGRAM) {
        ep->udp = udp_new();
        if (!ep->udp) {
            ep->in_use = 0;
            return AFD_ERR_NOMEM;
        }
        udp_recv(ep->udp, afd_on_udp_recv, afd_arg(ep));
        ep->state = AFD_STATE_OPEN;
        *out_handle = h;
        return 0;
    }
    ep->pcb = tcp_new();
    if (!ep->pcb) {
        ep->in_use = 0;
        return AFD_ERR_NOMEM;
    }
    ep->state = AFD_STATE_OPEN;
    tcp_arg(ep->pcb, afd_arg(ep));
    tcp_err(ep->pcb, afd_on_err);
    *out_handle = h;
    return 0;
}

int nt10_afd_bind(u64 handle, u32 ip4_host, u16 port)
{
    afd_ep_t *ep = afd_get(handle);
    err_t e;
    if (!ep || ep->state != AFD_STATE_OPEN) return AFD_ERR_INVALID;
    if (ep->type == AFD_SOCK_DGRAM) {
        if (!ep->udp) return AFD_ERR_INVALID;
        e = udp_bind(ep->udp, IP_ADDR_ANY, port);
    } else {
        if (!ep->pcb) return AFD_ERR_INVALID;
        e = tcp_bind(ep->pcb, IP_ADDR_ANY, port);
    }
    if (e != ERR_OK) return AFD_ERR_REFUSED;
    ep->local_ip = ip4_host;
    ep->local_port = port;
    ep->state = AFD_STATE_BOUND;
    return 0;
}

int nt10_afd_listen(u64 handle, u32 backlog)
{
    afd_ep_t *ep = afd_get(handle);
    struct tcp_pcb *lpcb;
    afd_ensure();
    if (!ep || !ep->pcb || ep->state != AFD_STATE_BOUND) return AFD_ERR_INVALID;
    if (backlog == 0) backlog = 4;
    if (backlog > 255) backlog = 255;
    lpcb = tcp_listen_with_backlog(ep->pcb, (u8_t)backlog);
    if (!lpcb) return AFD_ERR_NOMEM;
    ep->pcb = lpcb;
    ep->state = AFD_STATE_LISTEN;
    tcp_arg(lpcb, afd_arg(ep));
    tcp_accept(lpcb, afd_on_accept);
    return 0;
}

int nt10_afd_accept(u64 handle, u64 *out_conn)
{
    afd_ep_t *ep = afd_get(handle);
    afd_ensure();
    if (!ep || ep->state != AFD_STATE_LISTEN) return AFD_ERR_INVALID;
    if (!out_conn) return AFD_ERR_INVALID;
    if (!ep->aq_count) return AFD_ERR_WOULDBLOCK;
    *out_conn = ep->accept_q[ep->aq_head];
    ep->aq_head = (ep->aq_head + 1) % AFD_ACCEPT_Q;
    ep->aq_count--;
    if (!ep->aq_count) ep->flags &= ~AFD_FLAG_ACCEPT;
    return 0;
}

int nt10_afd_connect(u64 handle, u32 ip4_host, u16 port)
{
    afd_ep_t *ep = afd_get(handle);
    ip_addr_t dst;
    err_t e;
    afd_ensure();
    if (!ep || !ep->pcb || (ep->state != AFD_STATE_OPEN && ep->state != AFD_STATE_BOUND))
        return AFD_ERR_INVALID;
    IP_ADDR4(&dst, (ip4_host >> 24) & 0xff, (ip4_host >> 16) & 0xff,
             (ip4_host >> 8) & 0xff, ip4_host & 0xff);
    ep->remote_ip = ip4_host;
    ep->remote_port = port;
    ep->state = AFD_STATE_CONNECTING;
    ep->flags &= ~(AFD_FLAG_CONNECTED | AFD_FLAG_WRITABLE | AFD_FLAG_ERROR);
    e = tcp_connect(ep->pcb, &dst, port, afd_on_connected);
    if (e != ERR_OK) {
        ep->state = AFD_STATE_ERROR;
        ep->last_err = (i32)e;
        ep->flags |= AFD_FLAG_ERROR;
        return AFD_ERR_REFUSED;
    }
    return 0;
}

int nt10_afd_send(u64 handle, const void *buf, u32 len)
{
    afd_ep_t *ep = afd_get(handle);
    err_t e;
    afd_ensure();
    if (!ep || !ep->pcb) return AFD_ERR_INVALID;
    if (ep->state != AFD_STATE_CONNECTED) return AFD_ERR_NOTCONN;
    if (!buf || !len) return 0;
    if (len > 65000) len = 65000;
    e = tcp_write(ep->pcb, buf, (u16_t)len, TCP_WRITE_FLAG_COPY);
    if (e == ERR_OK) e = tcp_output(ep->pcb);
    if (e != ERR_OK) {
        ep->last_err = (i32)e;
        return AFD_ERR_NOMEM;
    }
    return (int)len;
}

int nt10_afd_sendto(u64 handle, u32 ip4_host, u16 port, const void *buf, u32 len)
{
    afd_ep_t *ep = afd_get(handle);
    struct pbuf *p;
    ip_addr_t dst;
    err_t e;
    afd_ensure();
    if (!ep || !ep->udp || ep->type != AFD_SOCK_DGRAM) return AFD_ERR_INVALID;
    if (!buf || !len) return 0;
    if (len > 65000) len = 65000;
    p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)len, PBUF_RAM);
    if (!p) return AFD_ERR_NOMEM;
    if (pbuf_take(p, buf, (u16_t)len) != ERR_OK) {
        pbuf_free(p);
        return AFD_ERR_NOMEM;
    }
    IP_ADDR4(&dst, (ip4_host >> 24) & 0xff, (ip4_host >> 16) & 0xff,
             (ip4_host >> 8) & 0xff, ip4_host & 0xff);
    e = udp_sendto(ep->udp, p, &dst, port);
    pbuf_free(p);
    if (e != ERR_OK) {
        ep->last_err = (i32)e;
        return AFD_ERR_NOMEM;
    }
    return (int)len;
}

int nt10_afd_get_peer(u64 handle, u32 *ip4_host, u16 *port)
{
    afd_ep_t *ep = afd_get(handle);
    if (!ep) return AFD_ERR_INVALID;
    if (ip4_host) *ip4_host = ep->remote_ip;
    if (port) *port = ep->remote_port;
    return 0;
}

int nt10_afd_recv(u64 handle, void *buf, u32 len)
{
    afd_ep_t *ep = afd_get(handle);
    u32 n, first;
    afd_ensure();
    if (!ep || !buf) return AFD_ERR_INVALID;
    if (ep->state == AFD_STATE_ERROR) return AFD_ERR_CLOSED;
    if (!ep->rx_len) {
        if (ep->flags & AFD_FLAG_EOF) return 0;
        return AFD_ERR_WOULDBLOCK;
    }
    n = len < ep->rx_len ? len : ep->rx_len;
    first = AFD_RX_SIZE - ep->rx_head;
    if (first > n) first = n;
    memcpy(buf, ep->rx + ep->rx_head, first);
    if (n > first) memcpy((u8 *)buf + first, ep->rx, n - first);
    ep->rx_head = (ep->rx_head + n) % AFD_RX_SIZE;
    ep->rx_len -= n;
    if (!ep->rx_len) ep->flags &= ~AFD_FLAG_READABLE;
    return (int)n;
}

int nt10_afd_close(u64 handle)
{
    afd_ep_t *ep = afd_get(handle);
    u32 i;
    afd_ensure();
    if (!ep) return AFD_ERR_INVALID;
    if (ep->state == AFD_STATE_LISTEN) {
        for (i = 0; i < AFD_ACCEPT_Q; i++) {
            if (ep->accept_q[i]) nt10_afd_close(ep->accept_q[i]);
            ep->accept_q[i] = 0;
        }
        ep->aq_head = ep->aq_tail = ep->aq_count = 0;
    }
    if (ep->udp) {
        udp_recv(ep->udp, NULL, NULL);
        udp_remove(ep->udp);
        ep->udp = NULL;
    }
    if (ep->pcb) {
        afd_ep_clear_callbacks(ep);
        if (tcp_close(ep->pcb) != ERR_OK) tcp_abort(ep->pcb);
        ep->pcb = NULL;
    }
    ep->state = AFD_STATE_CLOSED;
    ep->in_use = 0;
    return 0;
}

i32 nt10_afd_last_error(u64 handle)
{
    afd_ep_t *ep = afd_get(handle);
    return ep ? ep->last_err : -1;
}

/* ---------------- kernel selftest ---------------- */
int reactos_afd_selftest(void)
{
    int ok = 1, i;
    u64 srv = 0, cli = 0, acc = 0, usrv = 0, ucli = 0;
    char buf[16];
    u32 flags, peer_ip = 0;
    u16 peer_port = 0;

    /* lwIP + loopback netif were initialized by reactos_lwip_selftest(). */
    nt10_afd_init();
    if (nt10_afd_socket(AFD_AF_INET, AFD_SOCK_STREAM, 0, &srv) != 0) ok = 0;
    if (ok && nt10_afd_bind(srv, 0x7f000001u, 24711) != 0) ok = 0;
    if (ok && nt10_afd_listen(srv, 2) != 0) ok = 0;
    if (ok && nt10_afd_socket(AFD_AF_INET, AFD_SOCK_STREAM, 0, &cli) != 0) ok = 0;
    if (ok && nt10_afd_connect(cli, 0x7f000001u, 24711) != 0) ok = 0;

    for (i = 0; ok && i < 20000; i++) {
        nt10_afd_pump();
        flags = nt10_afd_wait_flags(srv);
        if ((flags & AFD_FLAG_ACCEPT) &&
            (nt10_afd_wait_flags(cli) & AFD_FLAG_CONNECTED))
            break;
    }
    if (!ok || i >= 20000) ok = 0;
    if (ok && nt10_afd_accept(srv, &acc) != 0) ok = 0;

    /* client -> server "ping" */
    if (ok && nt10_afd_send(cli, "ping", 4) != 4) ok = 0;
    if (ok && !nt10_afd_wait(acc, AFD_FLAG_READABLE, 20000)) ok = 0;
    memset(buf, 0, sizeof(buf));
    if (ok && nt10_afd_recv(acc, buf, sizeof(buf)) != 4) ok = 0;
    if (ok && (buf[0] != 'p' || buf[1] != 'i' || buf[2] != 'n' || buf[3] != 'g')) ok = 0;

    /* server -> client "pong" */
    if (ok && nt10_afd_send(acc, "pong", 4) != 4) ok = 0;
    if (ok && !nt10_afd_wait(cli, AFD_FLAG_READABLE, 20000)) ok = 0;
    memset(buf, 0, sizeof(buf));
    if (ok && nt10_afd_recv(cli, buf, sizeof(buf)) != 4) ok = 0;
    if (ok && (buf[0] != 'p' || buf[1] != 'o' || buf[2] != 'n' || buf[3] != 'g')) ok = 0;

    /* nonblocking recv on empty connected socket returns WOULDBLOCK */
    if (ok && nt10_afd_recv(cli, buf, sizeof(buf)) != AFD_ERR_WOULDBLOCK) ok = 0;

    /* UDP datagram over lwIP loopback: bind + sendto + recv + peer capture */
    if (ok && nt10_afd_socket(AFD_AF_INET, AFD_SOCK_DGRAM, 0, &usrv) != 0) ok = 0;
    if (ok && nt10_afd_bind(usrv, 0x7f000001u, 24712) != 0) ok = 0;
    if (ok && nt10_afd_socket(AFD_AF_INET, AFD_SOCK_DGRAM, 0, &ucli) != 0) ok = 0;
    if (ok && nt10_afd_sendto(ucli, 0x7f000001u, 24712, "udp", 3) != 3) ok = 0;
    if (ok && !nt10_afd_wait(usrv, AFD_FLAG_READABLE, 20000)) ok = 0;
    memset(buf, 0, sizeof(buf));
    if (ok && nt10_afd_recv(usrv, buf, sizeof(buf)) != 3) ok = 0;
    if (ok && (buf[0] != 'u' || buf[1] != 'd' || buf[2] != 'p')) ok = 0;
    if (ok && (nt10_afd_get_peer(usrv, &peer_ip, &peer_port) != 0 ||
               peer_ip != 0x7f000001u || peer_port == 0)) ok = 0;
    if (ucli) nt10_afd_close(ucli);
    if (usrv) nt10_afd_close(usrv);

    /* close server side: client observes EOF and recv returns 0 */
    if (ok && nt10_afd_close(acc) != 0) ok = 0;
    if (ok && !nt10_afd_wait(cli, AFD_FLAG_EOF, 20000)) ok = 0;
    if (ok && nt10_afd_recv(cli, buf, sizeof(buf)) != 0) ok = 0;

    if (ok) {
        nt10_afd_close(cli);
        nt10_afd_close(srv);
    } else {
        if (acc) nt10_afd_close(acc);
        if (cli) nt10_afd_close(cli);
        if (srv) nt10_afd_close(srv);
    }

    kprintf("[reactos-afd] AFD endpoint TCP stream + UDP datagram (socket/bind/listen/accept/connect/sendto/recv/EOF) over lwIP loopback : %s (iters=%d)\n",
            ok ? "PASS" : "FAIL", i);
    return ok ? 0 : 1;
}
