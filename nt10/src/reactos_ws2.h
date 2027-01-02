/* reactos_ws2.h — NT10 kernel WS2_32 bridge over the AFD endpoint layer.
 * User-mode ws2_32.dll stubs issue custom syscall 0x1e0 (op, args[8]) to
 * reactos_ws2_dispatch(), which performs AFD/lwIP operations and records the
 * Winsock last-error value (ReactOS ws2_32 semantic subset). */
#ifndef NT10_REACTOS_WS2_H
#define NT10_REACTOS_WS2_H

#define WS2_OP_STARTUP        1
#define WS2_OP_SOCKET         2
#define WS2_OP_BIND           3
#define WS2_OP_LISTEN         4
#define WS2_OP_ACCEPT         5
#define WS2_OP_CONNECT        6
#define WS2_OP_SEND           7
#define WS2_OP_RECV           8
#define WS2_OP_SENDTO         9
#define WS2_OP_RECVFROM       10
#define WS2_OP_CLOSE          11
#define WS2_OP_SELECT         12
#define WS2_OP_GET_LAST_ERROR 13
#define WS2_OP_SET_LAST_ERROR 14
#define WS2_OP_GETPEER        15
#define WS2_OP_GETSOCKNAME    16
#define WS2_OP_SETSOCKOPT     17
#define WS2_OP_GETSOCKOPT     18
#define WS2_OP_IOCTLSOCKET    19
#define WS2_OP_SHUTDOWN       20

unsigned long long reactos_ws2_dispatch(unsigned int op, const unsigned long long *args);

#endif
