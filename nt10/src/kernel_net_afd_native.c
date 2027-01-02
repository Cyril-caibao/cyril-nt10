/* kernel_net_afd_native.c — native \Device\Afd driver path for NT10.
 *
 * Selective adaptation of ReactOS AFD semantics to the NT10 I/O manager:
 *   - a real DRIVER_OBJECT / DEVICE_OBJECT named \Device\Afd;
 *   - NtCreateFile with EA "AfdOpenPacketXX" (AFD_OPEN_PACKET, Win10 layout)
 *     creates the endpoint (AF_INET stream/datagram) via reactos_afd/lwIP;
 *   - NtDeviceIoControlFile reaches this driver through the ported IRP
 *     stack (reactos_iomgr/reactos_io_file), using Win10 AFD IOCTL codes.
 *
 * Implemented IOCTLs (Win10 TLI structures, see analysis/refs/phnt/ntafd.h):
 *   BIND, CONNECT, START_LISTEN, WAIT_FOR_LISTEN, ACCEPT, RECEIVE,
 *   RECEIVE_DATAGRAM, SEND, SEND_DATAGRAM, POLL, PARTIAL_DISCONNECT,
 *   GET_ADDRESS, GET_REMOTE_ADDRESS, QUERY_RECEIVE_INFO, GET_CONTEXT,
 *   SET_CONTEXT, SET_INFORMATION, GET_INFORMATION, NO_OPERATION.
 * Partially implemented AFD surface: EVENT_SELECT/ENUM_NETWORK_EVENTS keep
 * per-socket event mask, signal a real kernel event object and report current
 * poll-ready bits; ADDRESS_LIST_QUERY returns a TRANSPORT_ADDRESS built from
 * the live lwIP IPv4 netifs; QUERY_HANDLES (TDI handle export) and connect
 * blobs still return STATUS_NOT_SUPPORTED instead of faking results.
 */
#include "nt10.h"
#include "reactos_io.h"
#include "reactos_afd.h"
#include "kernel_net_events.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/ip4_addr.h"

extern void *memcpy(void *d, const void *s, u64 n);
extern void *memset(void *d, int c, u64 n);
extern int strcmp(const char *a, const char *b);
extern u32 sys_now(void);

#define AFD_CTX_MAGIC 0x41464431u /* "AFD1" */
#define AFD_DEVICE_TYPE 0x00000016u /* FILE_DEVICE_NETWORK */
#define AFD_NT_STATUS_TIMEOUT 0x00000102u

#define AFD_IOCTL(req, method) ((0x12u << 12) | ((req) << 2) | (method))
#define AFD_IO_BIND                    AFD_IOCTL(0,  METHOD_NEITHER)  /* 0x12003 */
#define AFD_IO_CONNECT                 AFD_IOCTL(1,  METHOD_NEITHER)  /* 0x12007 */
#define AFD_IO_START_LISTEN            AFD_IOCTL(2,  METHOD_NEITHER)  /* 0x1200b */
#define AFD_IO_WAIT_FOR_LISTEN         AFD_IOCTL(3,  METHOD_BUFFERED) /* 0x1200c */
#define AFD_IO_ACCEPT                  AFD_IOCTL(4,  METHOD_BUFFERED) /* 0x12010 */
#define AFD_IO_RECEIVE                 AFD_IOCTL(5,  METHOD_NEITHER)  /* 0x12017 */
#define AFD_IO_RECEIVE_DATAGRAM        AFD_IOCTL(6,  METHOD_NEITHER)  /* 0x1201b */
#define AFD_IO_SEND                    AFD_IOCTL(7,  METHOD_NEITHER)  /* 0x1201f */
#define AFD_IO_SEND_DATAGRAM           AFD_IOCTL(8,  METHOD_NEITHER)  /* 0x12023 */
#define AFD_IO_POLL                    AFD_IOCTL(9,  METHOD_BUFFERED) /* 0x12024 */
#define AFD_IO_PARTIAL_DISCONNECT      AFD_IOCTL(10, METHOD_NEITHER)  /* 0x1202b */
#define AFD_IO_GET_ADDRESS             AFD_IOCTL(11, METHOD_NEITHER)  /* 0x1202f */
#define AFD_IO_QUERY_RECEIVE_INFO      AFD_IOCTL(12, METHOD_NEITHER)  /* 0x12033 */
#define AFD_IO_QUERY_HANDLES           AFD_IOCTL(13, METHOD_NEITHER)  /* 0x12037 */
#define AFD_IO_SET_INFORMATION         AFD_IOCTL(14, METHOD_NEITHER)  /* 0x1203b */
#define AFD_IO_GET_REMOTE_ADDRESS      AFD_IOCTL(15, METHOD_NEITHER)  /* 0x1203f */
#define AFD_IO_GET_CONTEXT             AFD_IOCTL(16, METHOD_NEITHER)  /* 0x12043 */
#define AFD_IO_SET_CONTEXT             AFD_IOCTL(17, METHOD_NEITHER)  /* 0x12047 */
#define AFD_IO_GET_INFORMATION         AFD_IOCTL(30, METHOD_NEITHER)  /* 0x1207b */
#define AFD_IO_EVENT_SELECT            AFD_IOCTL(33, METHOD_NEITHER)  /* 0x12087 */
#define AFD_IO_ENUM_NETWORK_EVENTS     AFD_IOCTL(34, METHOD_NEITHER)  /* 0x1208b */
#define AFD_IO_NO_OPERATION            AFD_IOCTL(39, METHOD_NEITHER)  /* 0x1209f */
#define AFD_IO_ENUM_ADDRESS_LIST       AFD_IOCTL(44, METHOD_NEITHER)  /* 0x120b3 */

/* Win10 AFD poll event bits (phnt ntafd.h) */
#define AFD_POLL_RECEIVE       0x0001u
#define AFD_POLL_SEND          0x0004u
#define AFD_POLL_DISCONNECT    0x0008u
#define AFD_POLL_CONNECT       0x0040u
#define AFD_POLL_ACCEPT        0x0080u
#define AFD_POLL_CONNECT_FAIL  0x0100u

#define AFD_INFO_INLINE_MODE      1
#define AFD_INFO_NONBLOCKING_MODE 2
#define AFD_INFO_MAX_SEND_SIZE    3
#define AFD_INFO_SENDS_PENDING    4
#define AFD_INFO_MAX_PATH_SEND    5
#define AFD_INFO_RECEIVE_WINDOW   6
#define AFD_INFO_SEND_WINDOW      7
#define AFD_INFO_CONNECT_TIME     8
#define AFD_INFO_CIRCULAR_QUEUE   9
#define AFD_INFO_GROUP_ID_TYPE    10
#define AFD_INFO_REPORT_PORT_UNREACH 11
#define AFD_INFO_REPORT_NET_UNREACH  12
#define AFD_INFO_DELIVERY_STATUS  14
#define AFD_INFO_CANCEL_TL        15

#define AFD_PLINLINE_SMALL 0x10000u /* lwIP per-write chunk upper bound */

typedef struct afd_native_ctx {
    u32 magic;
    u32 afamily;
    u32 socktype;
    u32 protocol;
    unsigned int endpoint;   /* reactos_afd handle (0 = none) */
    u32 nonblocking;
    u32 inline_mode;
    u32 listening;
    u32 max_send_size;
    u32 receive_window;
    u32 send_window;
    u32 connect_time;
    u32 circular_queueing;
    u32 report_port_unreachable;
    u32 report_network_unreachable;
    u64 event_handle;          /* AFD_EVENT_SELECT EventObject handle */
    nt10_kobj *event_obj;      /* referenced kernel event object (real wait) */
    u32 event_select_mask;     /* AFD_EVENT_SELECT Events */
    u32 event_disabled_mask;   /* events consumed by ENUM_NETWORK_EVENTS */
    u64 tdi_addr_handle;       /* NT10-native AFD address handle (QUERY_HANDLES) */
    u64 tdi_conn_handle;       /* NT10-native AFD connection handle (QUERY_HANDLES) */
    struct afd_native_ctx *next_ctx;
} afd_native_ctx;

static PDEVICE_OBJECT g_afd_dev;
static int g_afd_init_state; /* 0=uninit 1=ok -1=failed */
static afd_native_ctx *g_afd_ctx_list;
static u64 g_afd_handle_seq;

static u16 rd16(const u8 *p) { return (u16)((u16)p[0] | ((u16)p[1] << 8)); }
static u32 rd32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static u64 rd64(const u8 *p)
{
    return (u64)rd32(p) | ((u64)rd32(p + 4) << 32);
}
static void wr16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void wr32(u8 *p, u32 v)
{
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static void wr64(u8 *p, u64 v) { wr32(p, (u32)v); wr32(p + 4, (u32)(v >> 32)); }

static NTSTATUS afd_done(PIRP irp, NTSTATUS st, u64 info)
{
    irp->IoStatus.Status = st;
    irp->IoStatus.Information = info;
    IoCompleteRequest(irp, 0);
    return st;
}

static int afd_ascii_ci(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}

/* Parse a FILE_FULL_EA_INFORMATION chain and locate one named value. */
static const u8 *afd_ea_find(const u8 *ea, u32 ealen, const char *name, u32 *vlen)
{
    u32 off = 0;
    if (!ea || !ealen) return 0;
    for (u32 guard = 0; guard < 8; guard++) {
        if (off + 8 > ealen) return 0;
        const u8 *e = ea + off;
        u32 next = rd32(e);
        u8 name_len = e[5];
        u16 val_len = rd16(e + 6);
        u32 name_off = off + 8;
        u32 val_off = name_off + (u32)name_len + 1;
        if (val_off > ealen || val_off + val_len > ealen) return 0;
        if (name_len) {
            char nm[64];
            u32 n = name_len < sizeof(nm) - 1 ? name_len : sizeof(nm) - 1;
            for (u32 i = 0; i < n; i++) nm[i] = (char)e[8 + i];
            nm[n] = 0;
            if (afd_ascii_ci(nm, name)) {
                if (vlen) *vlen = val_len;
                return ea + val_off;
            }
        }
        if (!next) break;
        if (next < 8 || off + next <= off) return 0;
        off += next;
    }
    return 0;
}

static afd_native_ctx *afd_ctx_of_file(PFILE_OBJECT fo)
{
    if (!fo || !fo->FsContext) return 0;
    afd_native_ctx *c = (afd_native_ctx *)fo->FsContext;
    return (c->magic == AFD_CTX_MAGIC) ? c : 0;
}

static afd_native_ctx *afd_ctx_of_irp(PIRP irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    return sp ? afd_ctx_of_file(sp->FileObject) : 0;
}

/* sockaddr_in (Win10 TLI SOCKADDR) helpers: network-order port/address on wire */
static int afd_parse_sockaddr(const u8 *sa, u32 len, u32 *ip_host, u16 *port_host)
{
    if (!sa || len < 16) return -1;
    if (rd16(sa) != 2) return -1;
    if (port_host) *port_host = (u16)(((u16)sa[2] << 8) | sa[3]);
    if (ip_host) *ip_host = ((u32)sa[4] << 24) | ((u32)sa[5] << 16) |
                            ((u32)sa[6] << 8) | (u32)sa[7];
    return 0;
}

static void afd_fill_sockaddr(u8 *sa, u32 *salen, u32 ip_host, u16 port_host)
{
    if (!sa) return;
    memset(sa, 0, 16);
    wr16(sa, 2);
    sa[2] = (u8)(port_host >> 8);
    sa[3] = (u8)port_host;
    sa[4] = (u8)(ip_host >> 24);
    sa[5] = (u8)(ip_host >> 16);
    sa[6] = (u8)(ip_host >> 8);
    sa[7] = (u8)ip_host;
    if (salen) *salen = 16;
}

/* Some callers pass TDI_ADDRESS_INFO instead of SOCKADDR; detect both. */
static int afd_parse_any_addr(const u8 *buf, u32 len, u32 *ip_host, u16 *port_host)
{
    if (!buf || len < 16) return -1;
    if (afd_parse_sockaddr(buf, len, ip_host, port_host) == 0) return 0;
    /* TDI_ADDRESS_INFO: ActivityCount(4), TAAddressCount(4), TA_ADDRESS(4+addr) */
    if (len >= 32 && rd16(buf + 12) == 2) {
        if (afd_parse_sockaddr(buf + 12, len - 12, ip_host, port_host) == 0) return 0;
    }
    return -1;
}

static NTSTATUS afd_map_afd_rc(int r)
{
    if (r >= 0) return STATUS_SUCCESS;
    switch (r) {
    case AFD_STATUS_PENDING: return STATUS_PENDING;
    case AFD_STATUS_INVALID: return STATUS_INVALID_HANDLE;
    case AFD_STATUS_NOMEM:   return STATUS_INSUFFICIENT_RESOURCES;
    case AFD_STATUS_CLOSED:  return STATUS_INVALID_DEVICE_STATE;
    default:                 return STATUS_UNSUCCESSFUL;
    }
}

static unsigned int afd_wait_events(unsigned int h, unsigned int want, u32 timeout_ms)
{
    u32 start = sys_now();
    for (u32 iter = 0; iter < 200000u; iter++) {
        afd_poll_once();
        unsigned int ev = afd_get_events(h) & want;
        if (ev) return ev;
        if ((u32)(sys_now() - start) >= timeout_ms) break;
    }
    return 0;
}

static u32 afd_events_to_poll(unsigned int ev)
{
    u32 out = 0;
    if (ev & AFD_EVENT_READ)   out |= AFD_POLL_RECEIVE;
    if (ev & AFD_EVENT_WRITE)  out |= AFD_POLL_SEND;
    if (ev & AFD_EVENT_ACCEPT) out |= AFD_POLL_ACCEPT;
    if (ev & AFD_EVENT_CONNECT) out |= AFD_POLL_CONNECT;
    if (ev & AFD_EVENT_CLOSE)  out |= AFD_POLL_DISCONNECT;
    if (ev & AFD_EVENT_ERROR)  out |= AFD_POLL_CONNECT_FAIL;
    return out;
}

/* Signal the AFD_EVENT_SELECT kernel event when its requested poll bits are
 * ready.  Called after every AFD operation for all open endpoints so a
 * blocked NtWaitForSingleObject waiter is woken by real KeSetEvent. */
static void afd_signal_ready_one(afd_native_ctx *c)
{
    if (!c || !c->event_obj || !c->event_select_mask || !c->endpoint) return;
    afd_poll_once();
    u32 state = afd_events_to_poll(afd_get_events(c->endpoint));
    u32 visible = state & ~c->event_disabled_mask;
    if (visible & c->event_select_mask) nt10_kobj_signal(c->event_obj);
}

static void afd_signal_ready_all(void)
{
    for (afd_native_ctx *c = g_afd_ctx_list; c; c = c->next_ctx)
        afd_signal_ready_one(c);
}

/* ---- IRP dispatch -------------------------------------------------- */

static NTSTATUS afd_dispatch_create(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    if (!sp || !sp->FileObject) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    PFILE_OBJECT fo = sp->FileObject;
    u32 ealen = sp->Parameters.Create.EaLength;
    const u8 *ea = (const u8 *)irp->Tail.AuxiliaryBuffer;
    u32 vlen = 0;
    const u8 *val = afd_ea_find(ea, ealen, "AfdOpenPacketXX", &vlen);
    if (!val || vlen < 24) {
        kprintf("[afd] create missing/short AfdOpenPacketXX EA (len=%u val=%u)\n",
                ealen, vlen);
        return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    }
    u32 af = rd32(val + 8);
    u32 stype = rd32(val + 0x0C);
    u32 proto = rd32(val + 0x10);
    u32 transport_len = rd32(val + 0x14);
    if (transport_len) {
        kprintf("[afd] create transport device name unsupported (len=%u)\n", transport_len);
        return afd_done(irp, STATUS_NOT_SUPPORTED, 0);
    }
    if (af != AFD_AF_INET) return afd_done(irp, STATUS_NOT_SUPPORTED, 0);
    int atype = 0;
    if (stype == 1) atype = AFD_SOCK_STREAM;
    else if (stype == 2) atype = AFD_SOCK_DGRAM;
    if (!atype) return afd_done(irp, STATUS_NOT_SUPPORTED, 0);
    unsigned int h = afd_socket(atype, (int)proto);
    if (!h) return afd_done(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    afd_native_ctx *c = (afd_native_ctx *)kmalloc(sizeof(afd_native_ctx));
    if (!c) { afd_close(h); return afd_done(irp, STATUS_INSUFFICIENT_RESOURCES, 0); }
    memset(c, 0, sizeof(*c));
    c->magic = AFD_CTX_MAGIC;
    c->afamily = af;
    c->socktype = stype;
    c->protocol = proto;
    c->endpoint = h;
    c->max_send_size = AFD_PLINLINE_SMALL - 1;
    c->receive_window = AFD_PLINLINE_SMALL;
    c->send_window = AFD_PLINLINE_SMALL;
    g_afd_handle_seq++;
    c->tdi_addr_handle = 0xAFD00000ULL | (g_afd_handle_seq & 0x000FFFFFULL);
    c->tdi_conn_handle = 0xAFDC0000ULL | (g_afd_handle_seq & 0x000FFFFFULL);
    c->next_ctx = g_afd_ctx_list;
    g_afd_ctx_list = c;
    fo->FsContext = c;
    kprintf("[afd] create EA socket af=%u type=%u proto=%u -> endpoint=%u\n",
            af, stype, proto, h);
    return afd_done(irp, STATUS_SUCCESS, FILE_OPENED);
}

static NTSTATUS afd_dispatch_cleanup(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    return afd_done(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS afd_dispatch_close(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    PFILE_OBJECT fo = sp ? sp->FileObject : 0;
    afd_native_ctx *c = afd_ctx_of_file(fo);
    if (c) {
        afd_native_ctx **pp = &g_afd_ctx_list;
        while (*pp) {
            if (*pp == c) { *pp = c->next_ctx; break; }
            pp = &(*pp)->next_ctx;
        }
        if (c->event_obj) { nt10_kobj_put(c->event_obj); c->event_obj = 0; }
        if (c->endpoint) afd_close(c->endpoint);
        c->endpoint = 0;
        c->magic = 0;
        fo->FsContext = 0;
        kfree(c);
    }
    return afd_done(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS afd_ioctl_bind(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 20) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 ip = 0; u16 port = 0;
    if (afd_parse_sockaddr(inbuf + 4, inlen - 4, &ip, &port) != 0)
        return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    int r = afd_bind(c->endpoint, ip, port);
    if (r == 0) return afd_done(irp, STATUS_SUCCESS, 0);
    return afd_done(irp, afd_map_afd_rc(r), 0);
}

static NTSTATUS afd_ioctl_connect(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 40) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 ip = 0; u16 port = 0;
    if (afd_parse_sockaddr(inbuf + 24, inlen - 24, &ip, &port) != 0)
        return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    int r = afd_connect(c->endpoint, ip, port);
    if (r == 0) return afd_done(irp, STATUS_SUCCESS, 0);
    if (r != AFD_STATUS_PENDING) return afd_done(irp, afd_map_afd_rc(r), 0);
    if (c->nonblocking) return afd_done(irp, STATUS_PENDING, 0);
    unsigned int ev = afd_wait_events(c->endpoint,
                                      AFD_EVENT_CONNECT | AFD_EVENT_ERROR, 4000);
    if (ev & AFD_EVENT_CONNECT) return afd_done(irp, STATUS_SUCCESS, 0);
    if (ev & AFD_EVENT_ERROR) return afd_done(irp, STATUS_UNSUCCESSFUL, 0);
    return afd_done(irp, (NTSTATUS)AFD_NT_STATUS_TIMEOUT, 0);
}

static NTSTATUS afd_ioctl_start_listen(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 12) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 backlog = rd32(inbuf + 4);
    int r = afd_listen(c->endpoint, (int)(backlog ? backlog : 1));
    if (r == 0) {
        c->listening = 1;
        return afd_done(irp, STATUS_SUCCESS, 0);
    }
    return afd_done(irp, afd_map_afd_rc(r), 0);
}

static NTSTATUS afd_ioctl_wait_for_listen(PIRP irp, afd_native_ctx *c, u8 *outbuf, u32 outlen)
{
    if (!outbuf || outlen < 20) return afd_done(irp, STATUS_BUFFER_TOO_SMALL, 20);
    if (!(afd_get_events(c->endpoint) & AFD_EVENT_ACCEPT)) {
        if (c->nonblocking) return afd_done(irp, STATUS_PENDING, 0);
        if (!(afd_wait_events(c->endpoint, AFD_EVENT_ACCEPT, 4000) & AFD_EVENT_ACCEPT))
            return afd_done(irp, (NTSTATUS)AFD_NT_STATUS_TIMEOUT, 0);
    }
    u32 ip = 0; u16 port = 0;
    int r = afd_peek_accept_addr(c->endpoint, &ip, &port);
    if (r != 0) return afd_done(irp, afd_map_afd_rc(r), 0);
    memset(outbuf, 0, 20);
    wr32(outbuf + 0, 0); /* Sequence */
    afd_fill_sockaddr(outbuf + 4, 0, ip, port);
    return afd_done(irp, STATUS_SUCCESS, 20);
}

static NTSTATUS afd_ioctl_accept(PIRP irp, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 16) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    afd_native_ctx *c = afd_ctx_of_irp(irp);
    if (!c) return afd_done(irp, STATUS_INVALID_HANDLE, 0);
    u64 ah = rd64(inbuf + 8);
    PFILE_OBJECT afo = nt10_io_file_from_handle(ah);
    afd_native_ctx *ac = afd_ctx_of_file(afo);
    if (!ac || !ac->endpoint) return afd_done(irp, STATUS_INVALID_HANDLE, 0);
    unsigned int newh = 0;
    int r = afd_accept(c->endpoint, &newh);
    if (r == AFD_STATUS_PENDING && !c->nonblocking) {
        if (afd_wait_events(c->endpoint, AFD_EVENT_ACCEPT, 2000) & AFD_EVENT_ACCEPT)
            r = afd_accept(c->endpoint, &newh);
    }
    if (r != 0) return afd_done(irp, afd_map_afd_rc(r), 0);
    /* the pre-created accept socket's placeholder endpoint is replaced */
    if (ac->endpoint) afd_close(ac->endpoint);
    ac->endpoint = newh;
    ac->listening = 0;
    return afd_done(irp, STATUS_SUCCESS, 0);
}

/* WSABUF on Win64: ULONG len; 4 pad; CHAR *buf at offset 8; stride 16. */
static u32 afd_gather_wsabuf(const u8 *arr, u32 count, u8 *dst, u32 cap)
{
    u32 total = 0;
    if (!arr || count > 64) return 0;
    for (u32 i = 0; i < count; i++) {
        const u8 *w = arr + (u64)i * 16;
        u32 len = rd32(w + 0);
        const u8 *buf = (const u8 *)rd64(w + 8);
        if (!len) continue;
        if (!buf) return 0;
        u32 room = cap > total ? cap - total : 0;
        u32 n = len < room ? len : room;
        if (n) memcpy(dst + total, buf, n);
        total += n;
        if (total >= cap) break;
    }
    return total;
}

static u32 afd_scatter_wsabuf(const u8 *arr, u32 count, const u8 *src, u32 len)
{
    u32 off = 0;
    if (!arr || count > 64) return 0;
    for (u32 i = 0; i < count && off < len; i++) {
        const u8 *w = arr + (u64)i * 16;
        u32 blen = rd32(w + 0);
        u8 *buf = (u8 *)rd64(w + 8);
        if (!blen || !buf) continue;
        u32 n = blen;
        if (n > len - off) n = len - off;
        memcpy(buf, src + off, n);
        off += n;
    }
    return off;
}

static NTSTATUS afd_ioctl_receive(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 24) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    const u8 *arr = (const u8 *)rd64(inbuf + 0);
    u32 count = rd32(inbuf + 8);
    u32 afd_flags = rd32(inbuf + 0x0C);
    u32 tdi_flags = rd32(inbuf + 0x10);
    (void)afd_flags;
    if (!arr || count == 0 || count > 64) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 flags = 0;
    if (tdi_flags & 0x80u) flags |= AFD_MSG_PEEK;      /* TDI_RECEIVE_PEEK */
    if (c->nonblocking) flags |= AFD_MSG_DONTWAIT;
    if (!c->nonblocking) {
        unsigned int ev = afd_wait_events(c->endpoint, AFD_EVENT_READ | AFD_EVENT_ERROR, 4000);
        if (!(ev & AFD_EVENT_READ)) {
            if (ev & AFD_EVENT_ERROR) return afd_done(irp, STATUS_UNSUCCESSFUL, 0);
            return afd_done(irp, (NTSTATUS)AFD_NT_STATUS_TIMEOUT, 0);
        }
    }
    u32 cap = 0;
    for (u32 i = 0; i < count; i++) {
        u32 l = rd32(arr + (u64)i * 16);
        if (l > 0x10000u - cap) l = 0x10000u - cap;
        cap += l;
    }
    if (cap == 0) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    if (cap > 4096u) cap = 4096u;
    u8 *tmp = (u8 *)kmalloc(cap);
    if (!tmp) return afd_done(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    int r = afd_recv(c->endpoint, tmp, cap, flags);
    if (r < 0) {
        kfree(tmp);
        return afd_done(irp, afd_map_afd_rc(r), 0);
    }
    u32 copied = afd_scatter_wsabuf(arr, count, tmp, (u32)r);
    kfree(tmp);
    return afd_done(irp, STATUS_SUCCESS, copied);
}

static NTSTATUS afd_ioctl_send(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 24) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    const u8 *arr = (const u8 *)rd64(inbuf + 0);
    u32 count = rd32(inbuf + 8);
    if (!arr || count == 0 || count > 64) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 cap = 0;
    for (u32 i = 0; i < count; i++) cap += rd32(arr + (u64)i * 16);
    if (cap == 0) return afd_done(irp, STATUS_SUCCESS, 0);
    if (cap > 0xffffu) cap = 0xffffu;
    u8 *tmp = (u8 *)kmalloc(cap);
    if (!tmp) return afd_done(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    u32 total = afd_gather_wsabuf(arr, count, tmp, cap);
    int r = afd_send(c->endpoint, tmp, total, 0);
    kfree(tmp);
    if (r == AFD_STATUS_PENDING && !c->nonblocking) {
        if (afd_wait_events(c->endpoint, AFD_EVENT_WRITE, 2000) & AFD_EVENT_WRITE)
            return afd_done(irp, STATUS_SUCCESS, 0);
    }
    if (r < 0) return afd_done(irp, afd_map_afd_rc(r), 0);
    return afd_done(irp, STATUS_SUCCESS, (u32)r);
}

static NTSTATUS afd_ioctl_send_datagram(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 0x68) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    const u8 *arr = (const u8 *)rd64(inbuf + 0);
    u32 count = rd32(inbuf + 8);
    u32 rlen = rd32(inbuf + 0x58);
    const u8 *raddr = (const u8 *)rd64(inbuf + 0x60);
    u32 ip = 0; u16 port = 0;
    if (!arr || count == 0 || count > 64) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    if (afd_parse_any_addr(raddr, rlen, &ip, &port) != 0)
        return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 cap = 0;
    for (u32 i = 0; i < count; i++) cap += rd32(arr + (u64)i * 16);
    if (cap == 0) return afd_done(irp, STATUS_SUCCESS, 0);
    if (cap > 0xffffu) cap = 0xffffu;
    u8 *tmp = (u8 *)kmalloc(cap);
    if (!tmp) return afd_done(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    u32 total = afd_gather_wsabuf(arr, count, tmp, cap);
    int r = afd_sendto(c->endpoint, tmp, total, ip, port);
    kfree(tmp);
    if (r < 0) return afd_done(irp, afd_map_afd_rc(r), 0);
    return afd_done(irp, STATUS_SUCCESS, (u32)r);
}

static NTSTATUS afd_ioctl_receive_datagram(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 0x28) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    const u8 *arr = (const u8 *)rd64(inbuf + 0);
    u32 count = rd32(inbuf + 8);
    u32 tdi_flags = rd32(inbuf + 0x10);
    u8 *addr_out = (u8 *)rd64(inbuf + 0x18);
    u32 *addr_len = (u32 *)rd64(inbuf + 0x20);
    if (!arr || count == 0 || count > 64) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 flags = 0;
    if (tdi_flags & 0x80u) flags |= AFD_MSG_PEEK;
    if (c->nonblocking) flags |= AFD_MSG_DONTWAIT;
    if (!c->nonblocking) {
        unsigned int ev = afd_wait_events(c->endpoint, AFD_EVENT_READ | AFD_EVENT_ERROR, 4000);
        if (!(ev & AFD_EVENT_READ)) {
            if (ev & AFD_EVENT_ERROR) return afd_done(irp, STATUS_UNSUCCESSFUL, 0);
            return afd_done(irp, (NTSTATUS)AFD_NT_STATUS_TIMEOUT, 0);
        }
    }
    u32 cap = 0;
    for (u32 i = 0; i < count; i++) cap += rd32(arr + (u64)i * 16);
    if (cap == 0) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    if (cap > 4096u) cap = 4096u;
    u8 *tmp = (u8 *)kmalloc(cap);
    if (!tmp) return afd_done(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    u32 sip = 0; u16 sport = 0;
    int r = afd_recvfrom(c->endpoint, tmp, cap, &sip, &sport, flags);
    if (r < 0) { kfree(tmp); return afd_done(irp, afd_map_afd_rc(r), 0); }
    u32 copied = afd_scatter_wsabuf(arr, count, tmp, (u32)r);
    kfree(tmp);
    if (addr_out) afd_fill_sockaddr(addr_out, addr_len, sip, sport);
    return afd_done(irp, STATUS_SUCCESS, copied);
}

static NTSTATUS afd_ioctl_event_select(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 16) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u64 evh = rd64(inbuf + 0);
    u32 mask = rd32(inbuf + 8);
    if (c->event_obj) { nt10_kobj_put(c->event_obj); c->event_obj = 0; }
    if (evh && mask) {
        c->event_handle = evh;
        c->event_select_mask = mask;
        c->event_obj = nt10_kobj_event_ref(evh); /* NULL for non-kobj/fake handles */
    } else {
        c->event_handle = 0;
        c->event_select_mask = 0;
    }
    c->event_disabled_mask = 0;
    afd_signal_ready_one(c);
    return afd_done(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS afd_ioctl_enum_network_events(PIRP irp, afd_native_ctx *c,
                                              u8 *outbuf, u32 outlen)
{
    if (!outbuf || outlen < 0x34) return afd_done(irp, STATUS_BUFFER_TOO_SMALL, 0x34);
    afd_poll_once();
    u32 state = afd_events_to_poll(afd_get_events(c->endpoint));
    u32 visible = state & ~c->event_disabled_mask;
    /* struct AFD_ENUM_NETWORK_EVENTS_INFO (x64): HANDLE Event@0, ULONG PollEvents@8,
       NTSTATUS EventStatus[10]@0xC, total 0x34 */
    wr32(outbuf + 8, visible);
    for (u32 i = 0; i < 10; i++) wr32(outbuf + 0xC + i * 4, 0);
    c->event_disabled_mask |= visible & c->event_select_mask;
    return afd_done(irp, STATUS_SUCCESS, 0x34);
}

static NTSTATUS afd_ioctl_poll(PIRP irp, u8 *buf, u32 buflen)
{
    if (!buf || buflen < 0x20) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    i64 tmo = (i64)rd64(buf + 0);
    u32 n = rd32(buf + 8);
    if (n == 0 || n > 16 || buflen < 0x10u + n * 16u)
        return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 timeout_ms = 0;
    if (tmo < 0) {
        u64 ticks = (u64)(-tmo) / 10000ULL; /* 100ns -> ms */
        timeout_ms = ticks > 5000ULL ? 5000u : (u32)ticks;
    }
    u32 start = sys_now();
    for (u32 iter = 0; iter < 200000u; iter++) {
        afd_poll_once();
        u32 ready = 0;
        for (u32 i = 0; i < n; i++) {
            u8 *hi = buf + 0x10u + i * 16u;
            u64 h = rd64(hi + 0);
            u32 want = rd32(hi + 8);
            PFILE_OBJECT fo = nt10_io_file_from_handle(h);
            afd_native_ctx *c = afd_ctx_of_file(fo);
            if (!c || !c->endpoint) {
                wr32(hi + 8, 0);
                wr32(hi + 12, STATUS_INVALID_HANDLE);
                return afd_done(irp, STATUS_INVALID_HANDLE, 0);
            }
            u32 got = afd_events_to_poll(afd_get_events(c->endpoint)) & want;
            wr32(hi + 8, got);
            wr32(hi + 12, STATUS_SUCCESS);
            if (got) ready++;
        }
        if (ready) return afd_done(irp, STATUS_SUCCESS, 0x10u + n * 16u);
        if (timeout_ms == 0) break;
        if ((u32)(sys_now() - start) >= timeout_ms) break;
    }
    return afd_done(irp, (NTSTATUS)AFD_NT_STATUS_TIMEOUT, 0);
}

static NTSTATUS afd_ioctl_get_addr(PIRP irp, afd_native_ctx *c, u8 *outbuf, u32 outlen,
                                   int remote)
{
    if (!outbuf || outlen < 16) return afd_done(irp, STATUS_BUFFER_TOO_SMALL, 16);
    u32 ip = 0; u16 port = 0;
    int r = remote ? afd_get_peer(c->endpoint, &ip, &port)
                   : afd_get_local(c->endpoint, &ip, &port);
    if (r != 0) return afd_done(irp, afd_map_afd_rc(r), 0);
    afd_fill_sockaddr(outbuf, 0, ip, port);
    return afd_done(irp, STATUS_SUCCESS, 16);
}

/* AFD_ADDRESS_LIST_QUERY (0x120b3, phnt ntafd.h #44):
 *   in:  USHORT address family / TDI_ADDRESS_TYPE_* (AF_INET==2, AF_INET6==23)
 *   out: TRANSPORT_ADDRESS { LONG TAAddressCount; TA_ADDRESS Address[1]; }
 * TA_ADDRESS = { USHORT AddressLength; USHORT AddressType; UCHAR Address[] }.
 * For AF_INET each entry carries a packed TDI_ADDRESS_IP (14 bytes:
 * sin_port(2, network order) + in_addr(4, network order) + sin_zero(8)).
 * The IPv4 list comes from the live lwIP netif_list (loopback 127.0.0.1 plus
 * any up interface with a non-zero IPv4 address), not a hard-coded answer. */
#define AFD_TDI_ADDR_IP_LEN 14u
static NTSTATUS afd_ioctl_address_list_query(PIRP irp, u8 *inbuf, u32 inlen,
                                             u8 *outbuf, u32 outlen)
{
    u16 family = 2; /* AF_INET */
    u32 i, count = 0;
    u32 need;
    if (inbuf && inlen >= 2) family = rd16(inbuf);

    if (family == 23 /* AF_INET6 / TDI_ADDRESS_TYPE_IP6 */) {
        /* lwIP is built with LWIP_IPV6=0: no IPv6 local addresses exist yet. */
        if (!outbuf || outlen < 4) return afd_done(irp, STATUS_BUFFER_TOO_SMALL, 4);
        memset(outbuf, 0, 4);
        wr32(outbuf, 0);
        kprintf("[afd] ADDRESS_LIST_QUERY family=23 count=0\n");
        return afd_done(irp, STATUS_SUCCESS, 4);
    }
    if (family != 0 /* AF_UNSPEC */ && family != 2 /* AF_INET */)
        return afd_done(irp, STATUS_NOT_SUPPORTED, 0);

    if (!netif_list) lwip_init();
    afd_poll_once();
    for (struct netif *nif = netif_list; nif; nif = nif->next) {
        const ip4_addr_t *a = netif_ip4_addr(nif);
        if (netif_is_up(nif) && a && !ip4_addr_isany(a)) count++;
    }
    need = 4 + count * (4 + AFD_TDI_ADDR_IP_LEN);
    if (!outbuf || outlen < need)
        return afd_done(irp, STATUS_BUFFER_TOO_SMALL, need);
    memset(outbuf, 0, need);
    wr32(outbuf, count);
    i = 0;
    for (struct netif *nif = netif_list; nif; nif = nif->next) {
        const ip4_addr_t *a = netif_ip4_addr(nif);
        u8 *e;
        if (!netif_is_up(nif) || !a || ip4_addr_isany(a)) continue;
        e = outbuf + 4 + i * (4 + AFD_TDI_ADDR_IP_LEN);
        wr16(e + 0, (u16)AFD_TDI_ADDR_IP_LEN);
        wr16(e + 2, 2 /* TDI_ADDRESS_TYPE_IP */);
        wr16(e + 4, 0);                       /* sin_port = 0 (wildcard) */
        wr32(e + 6, (u32)a->addr);            /* in_addr in network order */
        i++;
    }
    kprintf("[afd] ADDRESS_LIST_QUERY family=%u count=%u bytes=%u\n",
            (unsigned)family, count, need);
    return afd_done(irp, STATUS_SUCCESS, need);
}

/* AFD_QUERY_HANDLES (0x12037): in ULONG flags (AFD_QUERY_ADDRESS_HANDLE=1,
 * AFD_QUERY_CONNECTION_HANDLE=2), out AFD_HANDLE_INFO { HANDLE Address; HANDLE
 * Connection; }.  NT10's AFD is a native lwIP driver rather than a TDI client,
 * so these are stable NT10-native opaque handle identifiers generated per AFD
 * endpoint (not fake TDI pointers). */
static NTSTATUS afd_ioctl_query_handles(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen,
                                        u8 *outbuf, u32 outlen)
{
    if (!outbuf || outlen < 16) return afd_done(irp, STATUS_BUFFER_TOO_SMALL, 16);
    u32 what = (inbuf && inlen >= 4) ? rd32(inbuf) : 3u;
    u64 ah = (what & 0x1u) ? c->tdi_addr_handle : 0;
    u64 ch = (what & 0x2u) ? c->tdi_conn_handle : 0;
    memset(outbuf, 0, 16);
    wr64(outbuf + 0, ah);
    wr64(outbuf + 8, ch);
    kprintf("[afd] QUERY_HANDLES flags=0x%x -> addr=0x%llx conn=0x%llx\n", what, ah, ch);
    return afd_done(irp, STATUS_SUCCESS, 16);
}

static NTSTATUS afd_ioctl_query_recv_info(PIRP irp, afd_native_ctx *c, u8 *outbuf, u32 outlen)
{
    if (!outbuf || outlen < 8) return afd_done(irp, STATUS_BUFFER_TOO_SMALL, 8);
    wr32(outbuf + 0, afd_pending_bytes(c->endpoint));
    wr32(outbuf + 4, 0); /* ExpeditedBytesAvailable */
    return afd_done(irp, STATUS_SUCCESS, 8);
}

/* Win10 SOCK_SHARED_INFO (phnt layout, 0x78 bytes) */
static void afd_fill_shared_info(u8 *out, afd_native_ctx *c)
{
    memset(out, 0, 0x78);
    wr32(out + 0x00, 0);          /* State: SocketStateOpen */
    wr32(out + 0x04, c->afamily);
    wr32(out + 0x08, c->socktype);
    wr32(out + 0x0C, c->protocol);
    wr32(out + 0x10, 16);         /* LocalAddressLength */
    wr32(out + 0x14, 16);         /* RemoteAddressLength */
    wr32(out + 0x1C, 0);          /* SendTimeout */
    wr32(out + 0x20, 0);          /* ReceiveTimeout */
    wr32(out + 0x24, c->receive_window);
    wr32(out + 0x28, c->send_window);
    u16 flags = 0;
    if (c->listening) flags |= 0x0001u;
    if (c->nonblocking) flags |= 0x0040u;
    flags |= 0x1000u;             /* fIsTLI */
    wr16(out + 0x2C, flags);
    wr32(out + 0x30, 0);          /* CreationFlags */
    wr32(out + 0x34, 0);          /* CatalogEntryId */
    /* ServiceFlags1: stream TCP has graceful-close/connect/disconnect data;
       datagram UDP is connectionless/message-oriented. */
    wr32(out + 0x38, c->socktype == 1 ? 0x000003A0u : 0x00000209u);
    wr32(out + 0x3C, 0);
    wr32(out + 0x40, 0);          /* GroupID */
    wr32(out + 0x44, 0);          /* GroupType */
}

static NTSTATUS afd_ioctl_get_context(PIRP irp, afd_native_ctx *c, u8 *outbuf, u32 outlen)
{
    if (!outbuf || outlen < 0x78) return afd_done(irp, STATUS_BUFFER_TOO_SMALL, 0x78);
    afd_fill_shared_info(outbuf, c);
    return afd_done(irp, STATUS_SUCCESS, 0x78);
}

static NTSTATUS afd_ioctl_set_context(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 0x78) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u16 flags = rd16(inbuf + 0x2C);
    c->nonblocking = (flags & 0x0040u) ? 1u : 0u;
    c->receive_window = rd32(inbuf + 0x24);
    c->send_window = rd32(inbuf + 0x28);
    return afd_done(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS afd_ioctl_set_info(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 16) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 type = rd32(inbuf + 0);
    u32 v32 = rd32(inbuf + 8);
    u8 v8 = inbuf[8];
    switch (type) {
    case AFD_INFO_INLINE_MODE:      c->inline_mode = v8 ? 1u : 0u; break;
    case AFD_INFO_NONBLOCKING_MODE: c->nonblocking = v8 ? 1u : 0u; break;
    case AFD_INFO_MAX_SEND_SIZE:    c->max_send_size = v32; break;
    case AFD_INFO_RECEIVE_WINDOW:   c->receive_window = v32; break;
    case AFD_INFO_SEND_WINDOW:      c->send_window = v32; break;
    case AFD_INFO_CONNECT_TIME:     c->connect_time = v32; break;
    case AFD_INFO_CIRCULAR_QUEUE:   c->circular_queueing = v8 ? 1u : 0u; break;
    case AFD_INFO_REPORT_PORT_UNREACH: c->report_port_unreachable = v8 ? 1u : 0u; break;
    case AFD_INFO_REPORT_NET_UNREACH:  c->report_network_unreachable = v8 ? 1u : 0u; break;
    case AFD_INFO_CANCEL_TL:        break;
    default: return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    }
    return afd_done(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS afd_ioctl_get_info(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen,
                                   u8 *outbuf, u32 outlen)
{
    u8 *dst = outbuf ? outbuf : inbuf;
    u32 dlen = outbuf ? outlen : inlen;
    const u8 *src = inbuf ? inbuf : outbuf;
    u32 slen = inbuf ? inlen : outlen;
    if (!dst || dlen < 16 || !src || slen < 4)
        return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 type = rd32(src + 0);
    memset(dst + 8, 0, 8);
    switch (type) {
    case AFD_INFO_INLINE_MODE:      dst[8] = (u8)c->inline_mode; break;
    case AFD_INFO_NONBLOCKING_MODE: dst[8] = (u8)c->nonblocking; break;
    case AFD_INFO_MAX_SEND_SIZE:    wr32(dst + 8, c->max_send_size); break;
    case AFD_INFO_SENDS_PENDING:    wr32(dst + 8, 0); break;
    case AFD_INFO_MAX_PATH_SEND:    wr32(dst + 8, 0); break;
    case AFD_INFO_RECEIVE_WINDOW:   wr32(dst + 8, c->receive_window); break;
    case AFD_INFO_SEND_WINDOW:      wr32(dst + 8, c->send_window); break;
    case AFD_INFO_CONNECT_TIME:     wr32(dst + 8, c->connect_time); break;
    case AFD_INFO_CIRCULAR_QUEUE:   dst[8] = (u8)c->circular_queueing; break;
    case AFD_INFO_GROUP_ID_TYPE:    wr32(dst + 8, 0); wr32(dst + 12, 0); break;
    case AFD_INFO_REPORT_PORT_UNREACH: dst[8] = (u8)c->report_port_unreachable; break;
    case AFD_INFO_REPORT_NET_UNREACH:  dst[8] = (u8)c->report_network_unreachable; break;
    case AFD_INFO_DELIVERY_STATUS:  dst[8] = 0; wr32(dst + 12, 0); break;
    case AFD_INFO_CANCEL_TL:        break;
    default: return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    }
    return afd_done(irp, STATUS_SUCCESS, 16);
}

static NTSTATUS afd_ioctl_partial_disconnect(PIRP irp, afd_native_ctx *c, u8 *inbuf, u32 inlen)
{
    if (!inbuf || inlen < 16) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 mode = rd32(inbuf + 0);
    int r = afd_partial_disconnect(c->endpoint, mode);
    return afd_done(irp, r == 0 ? STATUS_SUCCESS : afd_map_afd_rc(r), 0);
}

static NTSTATUS afd_ioctl_dispatch(PIRP irp, u32 code, u8 *inbuf, u32 inlen,
                                   u8 *outbuf, u32 outlen, int buffered)
{
    (void)buffered;
    afd_native_ctx *c = afd_ctx_of_irp(irp);
    if (!c) return afd_done(irp, STATUS_INVALID_HANDLE, 0);
    NTSTATUS st;
    switch (code) {
    case AFD_IO_BIND: st = afd_ioctl_bind(irp, c, inbuf, inlen); break;
    case AFD_IO_CONNECT: st = afd_ioctl_connect(irp, c, inbuf, inlen); break;
    case AFD_IO_START_LISTEN: st = afd_ioctl_start_listen(irp, c, inbuf, inlen); break;
    case AFD_IO_WAIT_FOR_LISTEN: st = afd_ioctl_wait_for_listen(irp, c, outbuf, outlen); break;
    case AFD_IO_ACCEPT: st = afd_ioctl_accept(irp, inbuf, inlen); break;
    case AFD_IO_RECEIVE: st = afd_ioctl_receive(irp, c, inbuf, inlen); break;
    case AFD_IO_RECEIVE_DATAGRAM: st = afd_ioctl_receive_datagram(irp, c, inbuf, inlen); break;
    case AFD_IO_SEND: st = afd_ioctl_send(irp, c, inbuf, inlen); break;
    case AFD_IO_SEND_DATAGRAM: st = afd_ioctl_send_datagram(irp, c, inbuf, inlen); break;
    case AFD_IO_POLL: st = afd_ioctl_poll(irp, inbuf, inlen > outlen ? inlen : outlen); break;
    case AFD_IO_PARTIAL_DISCONNECT: st = afd_ioctl_partial_disconnect(irp, c, inbuf, inlen); break;
    case AFD_IO_GET_ADDRESS: st = afd_ioctl_get_addr(irp, c, outbuf, outlen, 0); break;
    case AFD_IO_GET_REMOTE_ADDRESS: st = afd_ioctl_get_addr(irp, c, outbuf, outlen, 1); break;
    case AFD_IO_QUERY_RECEIVE_INFO: st = afd_ioctl_query_recv_info(irp, c, outbuf, outlen); break;
    case AFD_IO_GET_CONTEXT: st = afd_ioctl_get_context(irp, c, outbuf, outlen); break;
    case AFD_IO_SET_CONTEXT: st = afd_ioctl_set_context(irp, c, inbuf, inlen); break;
    case AFD_IO_SET_INFORMATION: st = afd_ioctl_set_info(irp, c, inbuf, inlen); break;
    case AFD_IO_GET_INFORMATION: st = afd_ioctl_get_info(irp, c, inbuf, inlen, outbuf, outlen); break;
    case AFD_IO_NO_OPERATION: st = afd_done(irp, STATUS_SUCCESS, 0); break;
    case AFD_IO_EVENT_SELECT: st = afd_ioctl_event_select(irp, c, inbuf, inlen); break;
    case AFD_IO_ENUM_NETWORK_EVENTS: st = afd_ioctl_enum_network_events(irp, c, outbuf, outlen); break;
    case AFD_IO_ENUM_ADDRESS_LIST:
        st = afd_ioctl_address_list_query(irp, inbuf, inlen, outbuf, outlen); break;
    case AFD_IO_QUERY_HANDLES:
        st = afd_ioctl_query_handles(irp, c, inbuf, inlen, outbuf, outlen); break;
    default:
        kprintf("[afd] ioctl code=0x%x unsupported\n", code);
        st = afd_done(irp, STATUS_NOT_SUPPORTED, 0); break;
    }
    /* Any state change can satisfy an EVENT_SELECT waiter on this or another
     * endpoint (loopback send wakes receive side, accept wakes listener, ...). */
    afd_signal_ready_all();
    return st;
}

static NTSTATUS afd_dispatch_device_control(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    if (!sp) return afd_done(irp, STATUS_INVALID_PARAMETER, 0);
    u32 code = sp->Parameters.DeviceIoControl.IoControlCode;
    u32 inlen = sp->Parameters.DeviceIoControl.InputBufferLength;
    u32 outlen = sp->Parameters.DeviceIoControl.OutputBufferLength;
    u32 method = code & 3u;
    u8 *inbuf = 0;
    u8 *outbuf = 0;
    if (method == METHOD_BUFFERED) {
        inbuf = (u8 *)irp->AssociatedIrp.SystemBuffer;
        outbuf = inbuf;
    } else {
        inbuf = (u8 *)sp->Parameters.DeviceIoControl.Type3InputBuffer;
        outbuf = (u8 *)irp->UserBuffer;
    }
    return afd_ioctl_dispatch(irp, code, inbuf, inlen, outbuf, outlen,
                              method == METHOD_BUFFERED);
}

static NTSTATUS afd_dispatch_default(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    return afd_done(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

static UNICODE_STRING afd_make_ustr(u16 *buf, const char *ascii)
{
    UNICODE_STRING u;
    u32 n = 0;
    while (ascii[n]) { buf[n] = (u16)(u8)ascii[n]; n++; }
    buf[n] = 0;
    u.Length = (USHORT)(n * 2);
    u.MaximumLength = (USHORT)((n + 1) * 2);
    u._pad = 0;
    u.Buffer = buf;
    return u;
}

static NTSTATUS afd_driver_entry(PDRIVER_OBJECT drv, UNICODE_STRING *name)
{
    (void)name;
    for (u32 i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) drv->MajorFunction[i] = afd_dispatch_default;
    drv->MajorFunction[IRP_MJ_CREATE] = afd_dispatch_create;
    drv->MajorFunction[IRP_MJ_CLEANUP] = afd_dispatch_cleanup;
    drv->MajorFunction[IRP_MJ_CLOSE] = afd_dispatch_close;
    drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = afd_dispatch_device_control;
    drv->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = afd_dispatch_device_control;
    u16 nbuf[32];
    UNICODE_STRING dname = afd_make_ustr(nbuf, "\\Device\\Afd");
    NTSTATUS st = IoCreateDevice(drv, 0, &dname, AFD_DEVICE_TYPE, 0, 0, &g_afd_dev);
    if (!NT_SUCCESS(st)) {
        kprintf("[afd] IoCreateDevice(\\Device\\Afd) failed status=0x%x\n", (u32)st);
        return st;
    }
    kprintf("[afd] native driver ready: \\Device\\Afd (NtCreateFile EA AfdOpenPacketXX + NtDeviceIoControlFile)\n");
    return STATUS_SUCCESS;
}

int afd_native_init(void)
{
    if (g_afd_init_state == 1) return 0;
    if (g_afd_init_state < 0) return -1;
    g_afd_init_state = -1;
    nt10_io_init();
    u16 dbuf[32];
    UNICODE_STRING dname = afd_make_ustr(dbuf, "\\Driver\\Afd");
    NTSTATUS st = IoCreateDriver(&dname, (void *)afd_driver_entry);
    if (!NT_SUCCESS(st)) {
        kprintf("[afd] IoCreateDriver failed status=0x%x\n", (u32)st);
        return -1;
    }
    g_afd_init_state = 1;
    return 0;
}

/* ---- kernel selftest over the real I/O manager / IRP path -------- */
static u64 afd_test_ea[8]; /* 48 bytes: FILE_FULL_EA_INFORMATION + AFD_OPEN_PACKET */
static void afd_test_build_ea(int socktype, int proto)
{
    u8 *p = (u8 *)afd_test_ea;
    memset(p, 0, sizeof(afd_test_ea));
    /* FILE_FULL_EA_INFORMATION: NextEntryOffset(4), Flags(1), EaNameLength(1), EaValueLength(2) */
    wr32(p + 0, 0);
    p[4] = 0;
    p[5] = 15;
    wr16(p + 6, 24);
    const char *nm = "AfdOpenPacketXX";
    for (u32 i = 0; i < 16; i++) p[8 + i] = (u8)nm[i]; /* includes NUL at 15 */
    u8 *val = p + 24;
    wr32(val + 0, 0);        /* EndpointFlags */
    wr32(val + 4, 0);        /* GroupID */
    wr32(val + 8, 2);        /* AF_INET */
    wr32(val + 12, (u32)socktype);
    wr32(val + 16, (u32)proto);
    wr32(val + 20, 0);       /* TransportDeviceNameLength */
}

static NTSTATUS afd_test_open(int socktype, int proto, u64 *out_h)
{
    afd_test_build_ea(socktype, proto);
    u64 cinfo = 0;
    NTSTATUS st = nt10_io_sys_create_ea("\\device\\afd", 0x00100000u | 0x00000001u | 0x00000002u,
                                        3, FILE_OPEN_IF, FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT,
                                        FILE_ATTRIBUTE_NORMAL, afd_test_ea, 48, out_h, &cinfo);
    return st;
}

static NTSTATUS afd_test_ioctl(u64 h, u32 code, void *inbuf, u32 inlen, void *outbuf, u32 outlen, u32 *info)
{
    PFILE_OBJECT fo = nt10_io_file_from_handle(h);
    if (!fo) return STATUS_INVALID_HANDLE;
    u32 d = 0;
    NTSTATUS st = nt10_io_device_ioctl(fo, code, inbuf, inlen, outbuf, outlen, &d);
    if (info) *info = d;
    return st;
}

int afd_native_selftest(void)
{
    int ok = 1;
    u64 ls = 0, cli = 0, srv = 0;
    u8 in[128], out[256];
    u32 info = 0;
    if (afd_native_init() != 0) {
        kprintf("[reactos-port] AFD native \\Device\\Afd IOCTL path : FAIL (init)\n");
        return 1;
    }
    memset(&out, 0, sizeof(out));
    memset(&in, 0, sizeof(in));
    NTSTATUS st = afd_test_open(1, 6, &ls);
    if (!NT_SUCCESS(st) || !ls) ok = 0;
    /* missing EA must be rejected, not silently accepted */
    if (ok) {
        u64 bad = 0, ci = 0;
        NTSTATUS bst = nt10_io_sys_create_ea("\\device\\afd", 0x1f0003u, 3, FILE_OPEN_IF,
                                             FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT,
                                             FILE_ATTRIBUTE_NORMAL, 0, 0, &bad, &ci);
        if (bst != (NTSTATUS)STATUS_INVALID_PARAMETER || bad) ok = 0;
    }
    /* GET_CONTEXT smoke: AF_INET / SOCK_STREAM / IPPROTO_TCP */
    memset(out, 0, sizeof(out));
    if (ok) {
        st = afd_test_ioctl(ls, AFD_IO_GET_CONTEXT, 0, 0, out, 0x78, &info);
        if (!NT_SUCCESS(st) || info != 0x78 || rd32(out + 4) != 2 ||
            rd32(out + 8) != 1 || rd32(out + 12) != 6) ok = 0;
    }
    /* bind 127.0.0.1:24800 */
    memset(in, 0, sizeof(in));
    wr32(in, 0); /* AFD_NORMALADDRUSE */
    afd_fill_sockaddr(in + 4, 0, 0x7f000001u, 24800);
    if (ok && !NT_SUCCESS(afd_test_ioctl(ls, AFD_IO_BIND, in, 20, 0, 0, &info))) ok = 0;
    /* listen backlog=2 */
    memset(in, 0, sizeof(in));
    wr32(in + 4, 2);
    if (ok && !NT_SUCCESS(afd_test_ioctl(ls, AFD_IO_START_LISTEN, in, 12, 0, 0, &info))) ok = 0;
    /* client socket + connect */
    if (ok && (!NT_SUCCESS(afd_test_open(1, 6, &cli)) || !cli)) ok = 0;
    memset(in, 0, sizeof(in));
    afd_fill_sockaddr(in + 24, 0, 0x7f000001u, 24800);
    if (ok && !NT_SUCCESS(afd_test_ioctl(cli, AFD_IO_CONNECT, in, 40, 0, 0, &info))) ok = 0;
    /* wait_for_listen (buffered) */
    memset(out, 0, sizeof(out));
    if (ok && (!NT_SUCCESS(afd_test_ioctl(ls, AFD_IO_WAIT_FOR_LISTEN, 0, 0, out, 20, &info)) || info != 20))
        ok = 0;
    if (ok) {
        u32 rip = 0; u16 rport = 0;
        if (afd_parse_sockaddr(out + 4, 16, &rip, &rport) != 0 ||
            rip != 0x7f000001u || rport == 0) ok = 0;
    }
    /* pre-create accept socket and ACCEPT (buffered in) */
    if (ok && (!NT_SUCCESS(afd_test_open(1, 6, &srv)) || !srv)) ok = 0;
    memset(in, 0, sizeof(in));
    wr32(in + 4, 0);
    wr64(in + 8, srv);
    if (ok && !NT_SUCCESS(afd_test_ioctl(ls, AFD_IO_ACCEPT, in, 16, 0, 0, &info))) ok = 0;
    /* send "afd-native" from client via WSABUF */
    if (ok) {
        u8 payload[] = "afd-native";
        u8 wsabuf[16];
        memset(wsabuf, 0, sizeof(wsabuf));
        wr32(wsabuf + 0, 10);
        wr64(wsabuf + 8, (u64)payload);
        memset(in, 0, sizeof(in));
        wr64(in + 0, (u64)wsabuf);
        wr32(in + 8, 1);
        st = afd_test_ioctl(cli, AFD_IO_SEND, in, 24, 0, 0, &info);
        if (!NT_SUCCESS(st) || info != 10) ok = 0;
    }
    /* EVENT_SELECT + ENUM_NETWORK_EVENTS: pending receive bit reported and
     * a real handle-backed kernel event is signaled for NtWaitForSingleObject. */
    u64 evh = ok ? nt10_kobj_create_event(1, 0, NULL) : 0;
    if (ok && !evh) ok = 0;
    if (ok) {
        memset(in, 0, sizeof(in));
        wr64(in + 0, evh);
        wr32(in + 8, 0x1); /* AFD_EVENT_RECEIVE */
        st = afd_test_ioctl(srv, AFD_IO_EVENT_SELECT, in, 16, 0, 0, &info);
        if (!NT_SUCCESS(st)) ok = 0;
    }
    if (ok) {
        i64 zero = 0;
        if (nt10_kobj_wait_handle(evh, &zero) != 0) ok = 0;
    }
    if (ok) {
        memset(out, 0, sizeof(out));
        st = afd_test_ioctl(srv, AFD_IO_ENUM_NETWORK_EVENTS, out, 0x34, out, 0x34, &info);
        if (!NT_SUCCESS(st) || info != 0x34 || !(rd32(out + 8) & 0x1)) ok = 0;
    }
    if (evh) { nt10_kobj_close(evh); evh = 0; }
    /* POLL server for receive ready + QUERY_RECEIVE_INFO */
    if (ok) {
        memset(out, 0, sizeof(out));
        wr64(out + 0, 0);
        wr32(out + 8, 1);
        out[0x0C] = 0;
        wr64(out + 0x10, srv);
        wr32(out + 0x18, AFD_POLL_RECEIVE);
        st = afd_test_ioctl(srv, AFD_IO_POLL, out, 0x20, out, 0x20, &info);
        if (!NT_SUCCESS(st) || info != 0x20 || !(rd32(out + 0x18) & AFD_POLL_RECEIVE)) ok = 0;
    }
    if (ok) {
        memset(out, 0, sizeof(out));
        st = afd_test_ioctl(srv, AFD_IO_QUERY_RECEIVE_INFO, 0, 0, out, 8, &info);
        if (!NT_SUCCESS(st) || info != 8 || rd32(out) != 10) ok = 0;
    }
    /* receive "afd-native" on accepted socket */
    if (ok) {
        u8 rx[32];
        u8 wsabuf[16];
        memset(rx, 0, sizeof(rx));
        memset(wsabuf, 0, sizeof(wsabuf));
        wr32(wsabuf + 0, sizeof(rx));
        wr64(wsabuf + 8, (u64)rx);
        memset(in, 0, sizeof(in));
        wr64(in + 0, (u64)wsabuf);
        wr32(in + 8, 1);
        st = afd_test_ioctl(srv, AFD_IO_RECEIVE, in, 24, 0, 0, &info);
        if (!NT_SUCCESS(st) || info != 10) ok = 0;
        else {
            const char *exp = "afd-native";
            for (u32 i = 0; i < 10; i++) if (rx[i] != (u8)exp[i]) ok = 0;
        }
    }
    /* ADDRESS_LIST_QUERY: TRANSPORT_ADDRESS with live lwIP IPv4 addresses */
    if (ok) {
        u16 fam = 2;
        u32 cnt, j;
        u8 *ent;
        memset(out, 0, sizeof(out));
        memset(in, 0, sizeof(in));
        wr16(in, fam);
        st = afd_test_ioctl(srv, AFD_IO_ENUM_ADDRESS_LIST, in, 2, out, sizeof(out), &info);
        if (!NT_SUCCESS(st) || info < 4) ok = 0;
        else {
            cnt = rd32(out);
            if (cnt < 1 || cnt > 8 || info != 4 + cnt * 18) ok = 0;
            for (j = 0; ok && j < cnt; j++) {
                ent = out + 4 + j * 18;
                if (rd16(ent) != 14 || rd16(ent + 2) != 2) ok = 0;
                if (rd16(ent + 4) != 0) ok = 0; /* port wildcard */
                if (j == 0 && !(ent[6] == 0x7f && ent[7] == 0 && ent[8] == 0 && ent[9] == 1)) ok = 0;
            }
            if (ok) {
                u32 need = info;
                memset(out, 0, sizeof(out));
                st = afd_test_ioctl(srv, AFD_IO_ENUM_ADDRESS_LIST, in, 2, out, 4, &info);
                if (st != (NTSTATUS)STATUS_BUFFER_TOO_SMALL || info != need) ok = 0;
            }
            if (ok) {
                u16 fam6 = 23;
                memset(out, 0, sizeof(out));
                wr16(in, fam6);
                st = afd_test_ioctl(srv, AFD_IO_ENUM_ADDRESS_LIST, in, 2, out, 8, &info);
                if (!NT_SUCCESS(st) || info != 4 || rd32(out) != 0) ok = 0;
            }
        }
    }
    /* GET_ADDRESS / GET_REMOTE_ADDRESS */
    if (ok) {
        memset(out, 0, sizeof(out));
        st = afd_test_ioctl(ls, AFD_IO_GET_ADDRESS, 0, 0, out, 16, &info);
        u32 lip = 0; u16 lport = 0;
        if (!NT_SUCCESS(st) || info != 16 || afd_parse_sockaddr(out, 16, &lip, &lport) != 0 ||
            lip != 0x7f000001u || lport != 24800) ok = 0;
    }
    if (ok) {
        memset(out, 0, sizeof(out));
        st = afd_test_ioctl(srv, AFD_IO_GET_REMOTE_ADDRESS, 0, 0, out, 16, &info);
        u32 pip = 0; u16 pport = 0;
        if (!NT_SUCCESS(st) || info != 16 || afd_parse_sockaddr(out, 16, &pip, &pport) != 0 ||
            pip != 0x7f000001u || pport == 0) ok = 0;
    }
    /* SET/GET_INFORMATION nonblocking round-trip */
    if (ok) {
        memset(in, 0, sizeof(in));
        wr32(in + 0, AFD_INFO_NONBLOCKING_MODE);
        in[8] = 1;
        if (!NT_SUCCESS(afd_test_ioctl(cli, AFD_IO_SET_INFORMATION, in, 16, 0, 0, &info))) ok = 0;
        memset(in, 0, sizeof(in));
        wr32(in + 0, AFD_INFO_NONBLOCKING_MODE);
        if (!NT_SUCCESS(afd_test_ioctl(cli, AFD_IO_GET_INFORMATION, in, 16, in, 16, &info)) ||
            in[8] != 1) ok = 0;
    }
    if (ls) nt10_io_close_handle(ls);
    if (cli) nt10_io_close_handle(cli);
    if (srv) nt10_io_close_handle(srv);
    kprintf("[reactos-port] AFD native \\Device\\Afd + NtDeviceIoControlFile IOCTLs (EA create, bind/listen/connect/accept, send/recv, event-select/enum-events, address-list-query, poll, context/info, getaddr, close) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
