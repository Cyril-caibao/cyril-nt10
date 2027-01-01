/* lwipopts.h — NT10 freestanding NO_SYS port of ReactOS lwIP 2.2.0 */
#ifndef NT10_LWIPOPTS_H
#define NT10_LWIPOPTS_H

#define NO_SYS                          1
#define SYS_LIGHTWEIGHT_PROT            0
#define LWIP_NETCONN                    0
#define LWIP_SOCKET                     0
#define LWIP_IPV6                       0
#define LWIP_IPV4                       1
#define LWIP_UDP                        1
#define LWIP_TCP                        1
#define LWIP_RAW                        1
#define LWIP_DHCP                       0
#define LWIP_AUTOIP                     0
#define LWIP_DNS                        0
#define LWIP_IGMP                       0
#define LWIP_ICMP                       1
#define LWIP_STATS                      0
#define LWIP_NETIF_LOOPBACK             1
#define LWIP_HAVE_LOOPIF                1
#define LWIP_NETIF_LOOPBACK_MULTITHREADING 0
#define LWIP_NETIF_STATUS_CALLBACK      0
#define LWIP_NETIF_LINK_CALLBACK        0
#define LWIP_NETIF_API                  0
#define LWIP_NETIF_HOSTNAME             0
#define LWIP_NETIF_TX_SINGLE_PBUF       0
#define LWIP_COMPAT_MUTEX               0
#define LWIP_TCPIP_CORE_LOCKING         0
#define LWIP_TIMERS                     1
#define LWIP_TIMERS_CUSTOM              0

#define MEM_ALIGNMENT                   8
#define MEM_SIZE                        65536
#define MEMP_NUM_TCP_PCB                8
#define MEMP_NUM_TCP_PCB_LISTEN         4
#define MEMP_NUM_TCP_SEG                32
#define MEMP_NUM_PBUF                   32
#define MEMP_NUM_UDP_PCB                4
#define MEMP_NUM_RAW_PCB                4
#define TCP_MSS                         1460
#define TCP_WND                         (4 * TCP_MSS)
#define TCP_SND_BUF                     (4 * TCP_MSS)
#define PBUF_POOL_SIZE                  16
#define PBUF_POOL_BUFSIZE               1600

#define LWIP_PROVIDE_ERRNO              1
#define LWIP_NOASSERT                   1
#define LWIP_DEBUG                      0
#endif
