/* reactos_afd.h — NT10 kernel AFD endpoint layer (selective AFD semantics
 * adapted from ReactOS drivers/network/afd and sdk/include/reactos/drivers/afd/shared.h).
 * Backed by the ReactOS lwIP 2.2.0 NO_SYS port in reactos_lwip.c. */
#ifndef NT10_REACTOS_AFD_H
#define NT10_REACTOS_AFD_H

#define AFD_AF_INET        2
#define AFD_SOCK_STREAM    1
#define AFD_SOCK_DGRAM     2

#define AFD_MSG_PEEK       0x1u
#define AFD_MSG_DONTWAIT   0x2u

/* ready-event bitmask (compatible with the idea of AFD poll events) */
#define AFD_EVENT_READ     0x0001u
#define AFD_EVENT_WRITE    0x0002u
#define AFD_EVENT_ACCEPT   0x0004u
#define AFD_EVENT_CONNECT  0x0008u
#define AFD_EVENT_CLOSE    0x0010u
#define AFD_EVENT_ERROR    0x0020u

/* negative status codes returned by non-blocking endpoint calls */
#define AFD_STATUS_PENDING (-1001)
#define AFD_STATUS_CLOSED  (-1002)
#define AFD_STATUS_ERROR   (-1003)
#define AFD_STATUS_INVALID (-1004)
#define AFD_STATUS_NOMEM   (-1005)

typedef struct afd_addr {
    unsigned int ip;      /* host order: 127.0.0.1 == 0x7f000001 */
    unsigned short port;  /* host order */
} afd_addr_t;

unsigned int afd_socket(int type, int protocol);
int afd_bind(unsigned int h, unsigned int ip_host, unsigned short port);
int afd_listen(unsigned int h, int backlog);
int afd_accept(unsigned int h, unsigned int *out_handle);
int afd_connect(unsigned int h, unsigned int ip_host, unsigned short port);
int afd_send(unsigned int h, const void *buf, unsigned int len, unsigned int flags);
int afd_recv(unsigned int h, void *buf, unsigned int len, unsigned int flags);
int afd_sendto(unsigned int h, const void *buf, unsigned int len,
               unsigned int ip_host, unsigned short port);
int afd_recvfrom(unsigned int h, void *buf, unsigned int len,
                 unsigned int *ip_host, unsigned short *port, unsigned int flags);
unsigned int afd_get_events(unsigned int h);
int afd_select(unsigned int *handles, const unsigned int *want,
               unsigned int count, unsigned int timeout_ms, unsigned int *revents);
void afd_close(unsigned int h);
void afd_poll_once(void);
int afd_get_peer(unsigned int h, unsigned int *ip_host, unsigned short *port);
int afd_get_local(unsigned int h, unsigned int *ip_host, unsigned short *port);
unsigned int afd_pending_bytes(unsigned int h);
int afd_is_error(unsigned int h);
int afd_socket_type(unsigned int h);
int afd_peek_accept_addr(unsigned int h, unsigned int *ip_host, unsigned short *port);
int afd_partial_disconnect(unsigned int h, unsigned int mode);

#define AFD_DISCONNECT_SEND  0x1u
#define AFD_DISCONNECT_RECV  0x2u
#define AFD_DISCONNECT_ABORT 0x4u

/* kernel_net_afd_native.c: native \Device\Afd + NtDeviceIoControlFile path */
int afd_native_init(void);
int afd_native_selftest(void);

int reactos_afd_selftest(void);

#endif
