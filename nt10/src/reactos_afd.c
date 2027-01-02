/* reactos_afd.c — NT10 kernel AFD endpoint/socket state machine over the
 * ReactOS lwIP 2.2.0 NO_SYS loopback port.
 *
 * Selective adaptation of ReactOS AFD concepts (drivers/network/afd:
 * endpoint states, bind/listen/accept/connect/send/recv/select semantics)
 * to the NT10 freestanding kernel.  This is a kernel-side endpoint layer:
 * every endpoint owns a lwIP PCB and a receive queue, and exposes
 * non-blocking status plus a select-style readiness query.  Socket calls
 * never block the kernel; callers drive progress with afd_poll_once() or
 * afd_select() (the handoff target for a later ws2_32/NtDeviceIoControlFile
 * bridge).
 */
#include "nt10.h"
#include "reactos_afd.h"
#include "lwip/init.h"
#include "lwip/sys.h"
#include "lwip/netif.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/pbuf.h"
#include "lwip/timeouts.h"
#include "lwip/ip_addr.h"

#ifndef AFD_MAX_ENDPOINTS
#define AFD_MAX_ENDPOINTS 16
#endif
#define AFD_RX_CAP        2048
#define AFD_MAX_ACCEPT_Q  8

enum {
    AFD_ST_FREE = 0,
    AFD_ST_INIT,
    AFD_ST_BOUND,
    AFD_ST_LISTEN,
    AFD_ST_CONNECTING,
    AFD_ST_CONNECTED,
    AFD_ST_CLOSE_WAIT,
    AFD_ST_ERROR
};

typedef struct afd_endpoint {
    int in_use;
    int type;                 /* AFD_SOCK_STREAM / AFD_SOCK_DGRAM */
    int state;
    struct tcp_pcb *tpcb;
    struct udp_pcb *upcb;
    struct tcp_pcb *accept_q[AFD_MAX_ACCEPT_Q];
    unsigned int accept_head;
    unsigned int accept_count;
    unsigned char rx[AFD_RX_CAP];
    unsigned int rx_len;
    int rx_eof;
    int err;
    int listening;
    int connecting;
    int connected;
    unsigned int local_ip;
    unsigned short local_port;
    unsigned int remote_ip;
    unsigned short remote_port;
    unsigned int dgram_src_ip;
    unsigned short dgram_src_port;
    int has_dgram_src;
} afd_endpoint;

static afd_endpoint g_afd[AFD_MAX_ENDPOINTS];
static int g_afd_ready;

static void afd_memcpy(void *dst, const void *src, unsigned int n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
}
static int afd_memeq(const void *a, const void *b, unsigned int n)
{
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    while (n--) { if (*x++ != *y++) return 0; }
    return 1;
}

static void afd_ensure_lwip(void)
{
    if (g_afd_ready) return;
    if (!netif_list) lwip_init();
    g_afd_ready = 1;
}

void afd_poll_once(void)
{
    netif_poll_all();
    sys_check_timeouts();
}

static afd_endpoint *afd_ep(unsigned int h)
{
    afd_endpoint *ep;
    if (h < 1 || h > AFD_MAX_ENDPOINTS) return 0;
    ep = &g_afd[h - 1];
    return ep->in_use ? ep : 0;
}

static unsigned int afd_handle_of(afd_endpoint *ep)
{
    return (unsigned int)(ep - g_afd) + 1;
}

static afd_endpoint *afd_alloc(void)
{
    unsigned int i;
    for (i = 0; i < AFD_MAX_ENDPOINTS; i++) {
        if (!g_afd[i].in_use) {
            afd_endpoint *ep = &g_afd[i];
            unsigned int j;
            for (j = 0; j < sizeof(*ep); j++) ((unsigned char *)ep)[j] = 0;
            ep->in_use = 1;
            ep->state = AFD_ST_INIT;
            return ep;
        }
    }
    return 0;
}

static void afd_ip_from_host(ip_addr_t *out, unsigned int ip_host)
{
    IP_ADDR4(out, (ip_host >> 24) & 0xff, (ip_host >> 16) & 0xff,
             (ip_host >> 8) & 0xff, ip_host & 0xff);
}
static unsigned int afd_ip_to_host(const ip_addr_t *in)
{
    const ip4_addr_t *a = ip_2_ip4(in);
    if (!a) return 0;
    return ((unsigned int)ip4_addr1_16(a) << 24) |
           ((unsigned int)ip4_addr2_16(a) << 16) |
           ((unsigned int)ip4_addr3_16(a) << 8) |
           (unsigned int)ip4_addr4_16(a);
}

static void afd_rx_append(afd_endpoint *ep, const void *data, unsigned int n)
{
    unsigned int room;
    if (ep->rx_len >= AFD_RX_CAP) return;
    room = AFD_RX_CAP - ep->rx_len;
    if (n > room) n = room;
    afd_memcpy(ep->rx + ep->rx_len, data, n);
    ep->rx_len += n;
}

/* --- lwIP TCP callbacks --- */
static err_t afd_tcp_recv_cb(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    afd_endpoint *ep = (afd_endpoint *)arg;
    if (!ep) { if (p) pbuf_free(p); return ERR_OK; }
    if (!p) {
        ep->rx_eof = 1;
        if (ep->state == AFD_ST_CONNECTED) ep->state = AFD_ST_CLOSE_WAIT;
        return ERR_OK;
    }
    if (err == ERR_OK) {
        unsigned int off = 0, total = p->tot_len;
        unsigned char tmp[128];
        while (off < total) {
            unsigned int chunk = total - off;
            if (chunk > sizeof(tmp)) chunk = sizeof(tmp);
            if (pbuf_copy_partial(p, tmp, (u16_t)chunk, (u16_t)off) != chunk) break;
            afd_rx_append(ep, tmp, chunk);
            off += chunk;
        }
        tcp_recved(pcb, p->tot_len);
    }
    pbuf_free(p);
    return ERR_OK;
}

static err_t afd_tcp_sent_cb(void *arg, struct tcp_pcb *pcb, u16_t len)
{
    (void)arg; (void)pcb; (void)len;
    return ERR_OK;
}

static void afd_tcp_err_cb(void *arg, err_t err)
{
    afd_endpoint *ep = (afd_endpoint *)arg;
    if (!ep) return;
    ep->tpcb = 0;
    ep->err = err;
    ep->rx_eof = 1;
    ep->connected = 0;
    ep->connecting = 0;
    ep->state = AFD_ST_ERROR;
}

static err_t afd_tcp_connected_cb(void *arg, struct tcp_pcb *pcb, err_t err)
{
    afd_endpoint *ep = (afd_endpoint *)arg;
    if (!ep) return ERR_OK;
    ep->connecting = 0;
    if (err == ERR_OK) {
        ep->connected = 1;
        ep->state = AFD_ST_CONNECTED;
        tcp_recv(pcb, afd_tcp_recv_cb);
        tcp_sent(pcb, afd_tcp_sent_cb);
        tcp_err(pcb, afd_tcp_err_cb);
        tcp_arg(pcb, ep);
    } else {
        ep->err = err;
        ep->state = AFD_ST_ERROR;
        ep->rx_eof = 1;
        kprintf("[afd] tcp connect callback err=%d\n", (int)err);
    }
    return ERR_OK;
}

static err_t afd_tcp_accept_cb(void *arg, struct tcp_pcb *newpcb, err_t err)
{
    afd_endpoint *lep = (afd_endpoint *)arg;
    afd_endpoint *aep;
    if (!lep || !newpcb || err != ERR_OK) {
        if (newpcb) tcp_abort(newpcb);
        return ERR_OK;
    }
    aep = afd_alloc();
    if (!aep) { tcp_abort(newpcb); return ERR_OK; }
    aep->type = AFD_SOCK_STREAM;
    aep->state = AFD_ST_CONNECTED;
    aep->connected = 1;
    aep->tpcb = newpcb;
    aep->local_ip = lep->local_ip;
    aep->local_port = lep->local_port ? lep->local_port : newpcb->local_port;
    aep->remote_ip = afd_ip_to_host(&newpcb->remote_ip);
    aep->remote_port = newpcb->remote_port;
    tcp_arg(newpcb, aep);
    tcp_recv(newpcb, afd_tcp_recv_cb);
    tcp_sent(newpcb, afd_tcp_sent_cb);
    tcp_err(newpcb, afd_tcp_err_cb);
    if (lep->accept_count >= AFD_MAX_ACCEPT_Q) {
        afd_close(afd_handle_of(aep));
        return ERR_OK;
    }
    lep->accept_q[(lep->accept_head + lep->accept_count) % AFD_MAX_ACCEPT_Q] = newpcb;
    lep->accept_count++;
    return ERR_OK;
}

/* --- lwIP UDP callbacks --- */
static void afd_udp_recv_cb(void *arg, struct udp_pcb *pcb, struct pbuf *p,
                            const ip_addr_t *addr, u16_t port)
{
    afd_endpoint *ep = (afd_endpoint *)arg;
    (void)pcb;
    if (!ep || !p) { if (p) pbuf_free(p); return; }
    {
        unsigned int off = 0, total = p->tot_len;
        unsigned char tmp[128];
        while (off < total) {
            unsigned int chunk = total - off;
            if (chunk > sizeof(tmp)) chunk = sizeof(tmp);
            if (pbuf_copy_partial(p, tmp, (u16_t)chunk, (u16_t)off) != chunk) break;
            afd_rx_append(ep, tmp, chunk);
            off += chunk;
        }
    }
    if (addr) ep->dgram_src_ip = afd_ip_to_host(addr);
    ep->dgram_src_port = port;
    ep->has_dgram_src = 1;
    pbuf_free(p);
}

/* --- public endpoint API --- */
unsigned int afd_socket(int type, int protocol)
{
    afd_endpoint *ep;
    (void)protocol;
    afd_ensure_lwip();
    if (type != AFD_SOCK_STREAM && type != AFD_SOCK_DGRAM) return 0;
    ep = afd_alloc();
    if (!ep) return 0;
    ep->type = type;
    if (type == AFD_SOCK_STREAM) {
        ep->tpcb = tcp_new();
        if (!ep->tpcb) { ep->in_use = 0; return 0; }
        tcp_arg(ep->tpcb, ep);
    } else {
        ep->upcb = udp_new();
        if (!ep->upcb) { ep->in_use = 0; return 0; }
        udp_recv(ep->upcb, afd_udp_recv_cb, ep);
    }
    return afd_handle_of(ep);
}

int afd_bind(unsigned int h, unsigned int ip_host, unsigned short port)
{
    afd_endpoint *ep = afd_ep(h);
    ip_addr_t ia;
    err_t er;
    if (!ep) return AFD_STATUS_INVALID;
    if (ip_host == 0) {
        if (ep->type == AFD_SOCK_STREAM) er = tcp_bind(ep->tpcb, IP_ADDR_ANY, port);
        else er = udp_bind(ep->upcb, IP_ADDR_ANY, port);
        ep->local_ip = 0;
    } else {
        afd_ip_from_host(&ia, ip_host);
        if (ep->type == AFD_SOCK_STREAM) er = tcp_bind(ep->tpcb, &ia, port);
        else er = udp_bind(ep->upcb, &ia, port);
        ep->local_ip = ip_host;
    }
    if (er != ERR_OK) return (int)er < 0 ? (int)er : -(int)er;
    ep->local_port = port;
    if (ep->type == AFD_SOCK_STREAM) ep->state = AFD_ST_BOUND;
    return 0;
}

int afd_listen(unsigned int h, int backlog)
{
    afd_endpoint *ep = afd_ep(h);
    struct tcp_pcb *lpcb;
    if (!ep || ep->type != AFD_SOCK_STREAM || !ep->tpcb) return AFD_STATUS_INVALID;
    if (backlog < 1) backlog = 1;
    if (backlog > AFD_MAX_ACCEPT_Q) backlog = AFD_MAX_ACCEPT_Q;
    lpcb = tcp_listen_with_backlog(ep->tpcb, (u8_t)backlog);
    if (!lpcb) return AFD_STATUS_ERROR;
    ep->tpcb = lpcb;
    ep->listening = 1;
    ep->state = AFD_ST_LISTEN;
    tcp_arg(lpcb, ep);
    tcp_accept(lpcb, afd_tcp_accept_cb);
    return 0;
}

int afd_accept(unsigned int h, unsigned int *out_handle)
{
    afd_endpoint *lep = afd_ep(h);
    afd_endpoint *aep;
    struct tcp_pcb *pcb;
    if (!lep || !out_handle) return AFD_STATUS_INVALID;
    if (lep->type != AFD_SOCK_STREAM || !lep->listening) return AFD_STATUS_INVALID;
    if (lep->accept_count == 0) return AFD_STATUS_PENDING;
    pcb = lep->accept_q[lep->accept_head];
    lep->accept_q[lep->accept_head] = 0;
    lep->accept_head = (lep->accept_head + 1) % AFD_MAX_ACCEPT_Q;
    lep->accept_count--;
    /* find the endpoint wrapping pcb */
    aep = 0;
    {
        unsigned int i;
        for (i = 0; i < AFD_MAX_ENDPOINTS; i++) {
            if (g_afd[i].in_use && g_afd[i].tpcb == pcb) { aep = &g_afd[i]; break; }
        }
    }
    if (!aep) return AFD_STATUS_ERROR;
    *out_handle = afd_handle_of(aep);
    return 0;
}

int afd_connect(unsigned int h, unsigned int ip_host, unsigned short port)
{
    afd_endpoint *ep = afd_ep(h);
    ip_addr_t ia;
    err_t er;
    if (!ep) return AFD_STATUS_INVALID;
    afd_ip_from_host(&ia, ip_host);
    ep->remote_ip = ip_host;
    ep->remote_port = port;
    if (ep->type == AFD_SOCK_DGRAM) {
        er = udp_connect(ep->upcb, &ia, port);
        if (er != ERR_OK) return (int)er;
        ep->connected = 1;
        ep->state = AFD_ST_CONNECTED;
        return 0;
    }
    if (!ep->tpcb) return AFD_STATUS_INVALID;
    er = tcp_connect(ep->tpcb, &ia, port, afd_tcp_connected_cb);
    if (er != ERR_OK) return (int)er;
    ep->connecting = 1;
    ep->state = AFD_ST_CONNECTING;
    return AFD_STATUS_PENDING;
}

int afd_send(unsigned int h, const void *buf, unsigned int len, unsigned int flags)
{
    afd_endpoint *ep = afd_ep(h);
    (void)flags;
    if (!ep || !buf) return AFD_STATUS_INVALID;
    if (ep->type == AFD_SOCK_DGRAM) {
        struct pbuf *p;
        err_t er;
        if (!ep->upcb || len > 0xffffu) return AFD_STATUS_INVALID;
        p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)len, PBUF_RAM);
        if (!p) return AFD_STATUS_NOMEM;
        pbuf_take(p, buf, (u16_t)len);
        er = udp_send(ep->upcb, p);
        pbuf_free(p);
        return er == ERR_OK ? (int)len : (int)er;
    }
    if (!ep->tpcb || !ep->connected) return AFD_STATUS_PENDING;
    if (len > 0xffffu) len = 0xffffu;
    if (len > tcp_sndbuf(ep->tpcb)) {
        if (tcp_sndbuf(ep->tpcb) == 0) return AFD_STATUS_PENDING;
        len = tcp_sndbuf(ep->tpcb);
    }
    {
        err_t er = tcp_write(ep->tpcb, buf, (u16_t)len, TCP_WRITE_FLAG_COPY);
        if (er != ERR_OK) return (int)er == ERR_MEM ? AFD_STATUS_PENDING : (int)er;
        tcp_output(ep->tpcb);
    }
    return (int)len;
}

int afd_sendto(unsigned int h, const void *buf, unsigned int len,
               unsigned int ip_host, unsigned short port)
{
    afd_endpoint *ep = afd_ep(h);
    ip_addr_t dst;
    struct pbuf *p;
    err_t er;
    if (!ep || ep->type != AFD_SOCK_DGRAM || !ep->upcb || !buf) return AFD_STATUS_INVALID;
    if (len > 0xffffu) return AFD_STATUS_INVALID;
    afd_ip_from_host(&dst, ip_host);
    p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)len, PBUF_RAM);
    if (!p) return AFD_STATUS_NOMEM;
    pbuf_take(p, buf, (u16_t)len);
    er = udp_sendto(ep->upcb, p, &dst, port);
    pbuf_free(p);
    return er == ERR_OK ? (int)len : (int)er;
}

static int afd_recv_common(afd_endpoint *ep, void *buf, unsigned int len,
                           unsigned int flags, unsigned int *src_ip,
                           unsigned short *src_port)
{
    unsigned int n;
    if (!ep || !buf) return AFD_STATUS_INVALID;
    if (src_ip) *src_ip = ep->dgram_src_ip;
    if (src_port) *src_port = ep->dgram_src_port;
    if (ep->rx_len == 0) {
        if (ep->rx_eof) return 0;
        if (ep->state == AFD_ST_ERROR) return AFD_STATUS_ERROR;
        return AFD_STATUS_PENDING;
    }
    n = ep->rx_len < len ? ep->rx_len : len;
    afd_memcpy(buf, ep->rx, n);
    if (!(flags & AFD_MSG_PEEK)) {
        unsigned int i;
        for (i = n; i < ep->rx_len; i++) ep->rx[i - n] = ep->rx[i];
        ep->rx_len -= n;
    }
    return (int)n;
}

int afd_recv(unsigned int h, void *buf, unsigned int len, unsigned int flags)
{
    afd_endpoint *ep = afd_ep(h);
    if (!ep) return AFD_STATUS_INVALID;
    return afd_recv_common(ep, buf, len, flags, 0, 0);
}

int afd_recvfrom(unsigned int h, void *buf, unsigned int len,
                 unsigned int *ip_host, unsigned short *port, unsigned int flags)
{
    afd_endpoint *ep = afd_ep(h);
    if (!ep) return AFD_STATUS_INVALID;
    if (ep->type != AFD_SOCK_DGRAM) {
        return afd_recv_common(ep, buf, len, flags, ip_host, port);
    }
    if (!ep->has_dgram_src) {
        if (ip_host) *ip_host = 0;
        if (port) *port = 0;
    }
    {
        int r = afd_recv_common(ep, buf, len, flags, ip_host, port);
        if (r >= 0 && !(flags & AFD_MSG_PEEK)) ep->has_dgram_src = 0;
        return r;
    }
}

unsigned int afd_get_events(unsigned int h)
{
    afd_endpoint *ep = afd_ep(h);
    unsigned int ev = 0;
    if (!ep) return 0;
    if (ep->rx_len > 0 || ep->rx_eof) ev |= AFD_EVENT_READ;
    if (ep->state == AFD_ST_CONNECTED || ep->connecting) {
        if (ep->type == AFD_SOCK_STREAM && ep->connected && ep->tpcb && tcp_sndbuf(ep->tpcb) > 0)
            ev |= AFD_EVENT_WRITE;
        if (ep->type == AFD_SOCK_DGRAM) ev |= AFD_EVENT_WRITE;
    }
    if (ep->type == AFD_SOCK_DGRAM && ep->upcb && ep->state != AFD_ST_ERROR)
        ev |= AFD_EVENT_WRITE;
    if (ep->type == AFD_SOCK_STREAM && ep->listening && ep->accept_count > 0)
        ev |= AFD_EVENT_ACCEPT;
    if (ep->connected) ev |= AFD_EVENT_CONNECT;
    if (ep->state == AFD_ST_CLOSE_WAIT || ep->state == AFD_ST_ERROR || ep->rx_eof)
        ev |= AFD_EVENT_CLOSE;
    if (ep->state == AFD_ST_ERROR) ev |= AFD_EVENT_ERROR;
    return ev;
}

int afd_select(unsigned int *handles, const unsigned int *want,
               unsigned int count, unsigned int timeout_ms, unsigned int *revents)
{
    unsigned int start = sys_now();
    unsigned int i;
    if (!handles || !want || !revents || count == 0) return AFD_STATUS_INVALID;
    for (;;) {
        unsigned int ready = 0;
        afd_poll_once();
        for (i = 0; i < count; i++) {
            unsigned int ev = afd_get_events(handles[i]) & want[i];
            revents[i] = ev;
            if (ev) ready++;
        }
        if (ready) return (int)ready;
        if ((unsigned int)(sys_now() - start) >= timeout_ms) return 0;
    }
}

int afd_get_peer(unsigned int h, unsigned int *ip_host, unsigned short *port)
{
    afd_endpoint *ep = afd_ep(h);
    if (!ep) return AFD_STATUS_INVALID;
    if (ep->remote_ip == 0 && ep->tpcb) ep->remote_ip = afd_ip_to_host(&ep->tpcb->remote_ip);
    if (ep->remote_port == 0 && ep->tpcb) ep->remote_port = ep->tpcb->remote_port;
    if (ip_host) *ip_host = ep->remote_ip;
    if (port) *port = ep->remote_port;
    return 0;
}

int afd_get_local(unsigned int h, unsigned int *ip_host, unsigned short *port)
{
    afd_endpoint *ep = afd_ep(h);
    if (!ep) return AFD_STATUS_INVALID;
    if (ep->local_port == 0 && ep->tpcb) ep->local_port = ep->tpcb->local_port;
    if (ep->local_ip == 0 && ep->tpcb) ep->local_ip = afd_ip_to_host(&ep->tpcb->local_ip);
    if (ip_host) *ip_host = ep->local_ip;
    if (port) *port = ep->local_port;
    return 0;
}

unsigned int afd_pending_bytes(unsigned int h)
{
    afd_endpoint *ep = afd_ep(h);
    return ep ? ep->rx_len : 0;
}

int afd_is_error(unsigned int h)
{
    afd_endpoint *ep = afd_ep(h);
    return ep && ep->state == AFD_ST_ERROR;
}

int afd_socket_type(unsigned int h)
{
    afd_endpoint *ep = afd_ep(h);
    return ep ? ep->type : 0;
}

int afd_peek_accept_addr(unsigned int h, unsigned int *ip_host, unsigned short *port)
{
    afd_endpoint *lep = afd_ep(h);
    struct tcp_pcb *pcb;
    if (!lep || !lep->listening) return AFD_STATUS_INVALID;
    if (lep->accept_count == 0) return AFD_STATUS_PENDING;
    pcb = lep->accept_q[lep->accept_head];
    if (!pcb) return AFD_STATUS_ERROR;
    if (ip_host) *ip_host = afd_ip_to_host(&pcb->remote_ip);
    if (port) *port = pcb->remote_port;
    return 0;
}

int afd_partial_disconnect(unsigned int h, unsigned int mode)
{
    afd_endpoint *ep = afd_ep(h);
    if (!ep) return AFD_STATUS_INVALID;
    if (ep->type == AFD_SOCK_STREAM && ep->tpcb) {
        if (mode & AFD_DISCONNECT_ABORT) {
            struct tcp_pcb *pcb = ep->tpcb;
            tcp_abort(pcb);
            return 0;
        }
        {
            err_t er = tcp_shutdown(ep->tpcb,
                                    (mode & AFD_DISCONNECT_RECV) ? 1 : 0,
                                    (mode & AFD_DISCONNECT_SEND) ? 1 : 0);
            if (er != ERR_OK) return (int)er;
        }
    }
    return 0;
}

void afd_close(unsigned int h)
{
    afd_endpoint *ep = afd_ep(h);
    if (!ep) return;
    if (ep->type == AFD_SOCK_STREAM) {
        struct tcp_pcb *pcb = ep->tpcb;
        unsigned int i;
        for (i = 0; i < ep->accept_count; i++) {
            struct tcp_pcb *apcb = ep->accept_q[(ep->accept_head + i) % AFD_MAX_ACCEPT_Q];
            if (apcb) {
                tcp_arg(apcb, 0); tcp_recv(apcb, 0); tcp_sent(apcb, 0); tcp_err(apcb, 0);
                tcp_abort(apcb);
            }
        }
        ep->accept_count = 0;
        ep->tpcb = 0;
        if (pcb) {
            tcp_arg(pcb, 0);
            tcp_recv(pcb, 0);
            tcp_sent(pcb, 0);
            tcp_err(pcb, 0);
            if (tcp_close(pcb) != ERR_OK) tcp_abort(pcb);
        }
    } else if (ep->upcb) {
        udp_recv(ep->upcb, 0, 0);
        udp_remove(ep->upcb);
        ep->upcb = 0;
    }
    ep->in_use = 0;
    ep->state = AFD_ST_FREE;
}

int reactos_afd_selftest(void)
{
    int ok = 1;
    unsigned int ls = 0, cli = 0, srv = 0, us = 0, uc = 0;
    unsigned int want, rev;
    unsigned int from_ip = 0;
    unsigned short from_port = 0;
    char buf[16];
    int r;

    if (afd_native_init() != 0) ok = 0;
    afd_ensure_lwip();

    /* --- TCP loopback: bind/listen/accept/connect/send/recv/peek/select --- */
    ls = afd_socket(AFD_SOCK_STREAM, 0);
    if (!ls || afd_bind(ls, 0x7f000001u, 24700) != 0 || afd_listen(ls, 2) != 0) ok = 0;
    cli = ok ? afd_socket(AFD_SOCK_STREAM, 0) : 0;
    if (!cli) ok = 0;
    if (ok) {
        r = afd_connect(cli, 0x7f000001u, 24700);
        if (r != AFD_STATUS_PENDING && r != 0) ok = 0;
    }
    if (ok) {
        want = AFD_EVENT_ACCEPT; rev = 0;
        if (afd_select(&ls, &want, 1, 3000, &rev) != 1 || !(rev & AFD_EVENT_ACCEPT)) ok = 0;
    }
    if (ok) {
        r = afd_accept(ls, &srv);
        if (r != 0 || !srv) ok = 0;
    }
    if (ok) {
        want = AFD_EVENT_CONNECT | AFD_EVENT_WRITE; rev = 0;
        if (afd_select(&cli, &want, 1, 3000, &rev) != 1 || !(rev & AFD_EVENT_CONNECT)) ok = 0;
    }
    if (ok && afd_send(cli, "hello", 5, 0) != 5) ok = 0;
    if (ok) {
        want = AFD_EVENT_READ; rev = 0;
        if (afd_select(&srv, &want, 1, 3000, &rev) != 1) ok = 0;
    }
    if (ok) {
        r = afd_recv(srv, buf, sizeof(buf), AFD_MSG_DONTWAIT);
        if (r != 5 || !afd_memeq(buf, "hello", 5)) ok = 0;
    }
    if (ok && afd_send(srv, "world", 5, 0) != 5) ok = 0;
    if (ok) {
        want = AFD_EVENT_READ; rev = 0;
        if (afd_select(&cli, &want, 1, 3000, &rev) != 1) ok = 0;
    }
    if (ok) {
        /* MSG_PEEK must report the bytes without consuming them */
        r = afd_recv(cli, buf, 5, AFD_MSG_PEEK | AFD_MSG_DONTWAIT);
        if (r != 5 || !afd_memeq(buf, "world", 5)) ok = 0;
        if (!(afd_get_events(cli) & AFD_EVENT_READ)) ok = 0;
        r = afd_recv(cli, buf, 5, AFD_MSG_DONTWAIT);
        if (r != 5 || !afd_memeq(buf, "world", 5)) ok = 0;
        r = afd_recv(cli, buf, 5, AFD_MSG_DONTWAIT);
        if (r != AFD_STATUS_PENDING) ok = 0;
    }
    if (ok) {
        unsigned int tmp = 0;
        r = afd_accept(ls, &tmp);
        if (r != AFD_STATUS_PENDING) ok = 0;
    }
    if (cli) afd_close(cli);
    if (srv) afd_close(srv);
    if (ls) afd_close(ls);

    /* --- UDP loopback: bind/sendto/recvfrom/select --- */
    if (ok) {
        us = afd_socket(AFD_SOCK_DGRAM, 0);
        uc = afd_socket(AFD_SOCK_DGRAM, 0);
        if (!us || !uc) ok = 0;
    }
    if (ok) {
        if (afd_bind(us, 0x7f000001u, 24701) != 0) ok = 0;
        if (afd_bind(uc, 0x7f000001u, 24702) != 0) ok = 0;
    }
    if (ok && afd_sendto(uc, "ping", 4, 0x7f000001u, 24701) != 4) ok = 0;
    if (ok) {
        want = AFD_EVENT_READ; rev = 0;
        if (afd_select(&us, &want, 1, 3000, &rev) != 1) ok = 0;
    }
    if (ok) {
        r = afd_recvfrom(us, buf, sizeof(buf), &from_ip, &from_port, AFD_MSG_DONTWAIT);
        if (r != 4 || !afd_memeq(buf, "ping", 4) || from_ip != 0x7f000001u || from_port != 24702) ok = 0;
    }
    if (ok && afd_sendto(us, "pong", 4, from_ip, from_port) != 4) ok = 0;
    if (ok) {
        want = AFD_EVENT_READ; rev = 0;
        if (afd_select(&uc, &want, 1, 3000, &rev) != 1) ok = 0;
    }
    if (ok) {
        r = afd_recvfrom(uc, buf, sizeof(buf), &from_ip, &from_port, AFD_MSG_DONTWAIT);
        if (r != 4 || !afd_memeq(buf, "pong", 4) || from_port != 24701) ok = 0;
    }
    if (us) afd_close(us);
    if (uc) afd_close(uc);

    kprintf("[reactos-port] AFD kernel endpoints over lwIP loopback (TCP listen/accept/connect/send/recv/peek/select nonblocking + UDP sendto/recvfrom) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
