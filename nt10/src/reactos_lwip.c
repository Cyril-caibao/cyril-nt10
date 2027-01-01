/* reactos_lwip.c — lwIP 2.2.0 NO_SYS port + loopback TCP selftest.
 * lwIP source imported from ReactOS drivers/network/tcpip/lwip (BSD-3-Clause).
 * This file is the NT10 freestanding platform glue (sys_now/diag/rand) and a
 * kernel selftest that performs a real TCP connect + bidirectional data over
 * the 127.0.0.1 loopback netif.  No NIC driver / socket API yet.
 */
#include "nt10.h"
#include "lwip/init.h"
#include "lwip/sys.h"
#include "lwip/netif.h"
#include "lwip/tcp.h"
#include "lwip/pbuf.h"
#include "lwip/timeouts.h"
#include "lwip/ip_addr.h"

extern u64 KeQueryPerformanceCounter(u64 *freq);
int errno;

u32_t sys_now(void)
{
    u64 freq = 0, ctr = KeQueryPerformanceCounter(&freq);
    if (!freq) freq = 1000;
    return (u32_t)((ctr / 10000ULL) & 0xFFFFFFFFULL);
}
u32_t sys_jiffies(void) { return sys_now(); }
void sys_init(void) {}

void lwip_port_diag(const char *fmt, ...)
{
    kprintf("[lwip] %s", fmt);
}
void lwip_port_assert(const char *msg, int line, const char *file)
{
    kprintf("[lwip] ASSERT %s at %s:%d\n", msg, file, line);
}
static u32_t g_lwip_rand = 0x12345678u;
unsigned int lwip_port_rand(void)
{
    g_lwip_rand ^= g_lwip_rand << 13;
    g_lwip_rand ^= g_lwip_rand >> 17;
    g_lwip_rand ^= g_lwip_rand << 5;
    return g_lwip_rand;
}

static volatile int lw_srv_got, lw_cli_got, lw_done;
static char lw_srv_buf[16], lw_cli_buf[16];

static err_t lw_on_recv_srv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    u16_t n;
    (void)arg; (void)err;
    if (!p) return ERR_OK;
    n = p->tot_len;
    if (n > sizeof(lw_srv_buf)) n = sizeof(lw_srv_buf);
    pbuf_copy_partial(p, lw_srv_buf, n, 0);
    lw_srv_got = n;
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    if (tcp_write(pcb, "world", 5, TCP_WRITE_FLAG_COPY) == ERR_OK)
        tcp_output(pcb);
    return ERR_OK;
}
static err_t lw_on_recv_cli(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    u16_t n;
    (void)arg; (void)err;
    if (!p) { lw_done = 1; return ERR_OK; }
    n = p->tot_len;
    if (n > sizeof(lw_cli_buf)) n = sizeof(lw_cli_buf);
    pbuf_copy_partial(p, lw_cli_buf, n, 0);
    lw_cli_got = n;
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    lw_done = 1;
    return ERR_OK;
}
static err_t lw_on_connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
    (void)arg;
    if (err != ERR_OK) return ERR_OK;
    tcp_recv(pcb, lw_on_recv_cli);
    if (tcp_write(pcb, "hello", 5, TCP_WRITE_FLAG_COPY) == ERR_OK)
        tcp_output(pcb);
    return ERR_OK;
}
static err_t lw_on_accept(void *arg, struct tcp_pcb *pcb, err_t err)
{
    (void)arg;
    if (err != ERR_OK) return ERR_OK;
    tcp_recv(pcb, lw_on_recv_srv);
    return ERR_OK;
}

int reactos_lwip_selftest(void)
{
    struct tcp_pcb *srv, *listen, *cli;
    ip_addr_t dst;
    int i, ok = 1;

    lwip_init();
    srv = tcp_new();
    if (!srv) { kprintf("[reactos-port] lwIP loopback TCP : FAIL (tcp_new srv)\n"); return 1; }
    if (tcp_bind(srv, IP_ADDR_ANY, 24680) != ERR_OK) ok = 0;
    listen = ok ? tcp_listen(srv) : 0;
    if (!listen) ok = 0;
    if (ok) tcp_accept(listen, lw_on_accept);
    cli = ok ? tcp_new() : 0;
    if (!cli) ok = 0;
    if (ok) {
        IP_ADDR4(&dst, 127, 0, 0, 1);
        if (tcp_connect(cli, &dst, 24680, lw_on_connected) != ERR_OK) ok = 0;
    }
    for (i = 0; ok && i < 20000 && !(lw_srv_got == 5 && lw_cli_got == 5); i++) {
        netif_poll_all();
        sys_check_timeouts();
    }
    if (!(lw_srv_got == 5 && lw_cli_got == 5 && lw_srv_buf[0] == 'h' &&
          lw_srv_buf[4] == 'o' && lw_cli_buf[0] == 'w' && lw_cli_buf[4] == 'd'))
        ok = 0;
    kprintf("[reactos-port] lwIP 2.2.0 loopback TCP (connect/hello/world/%d iters) : %s\n",
            i, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
