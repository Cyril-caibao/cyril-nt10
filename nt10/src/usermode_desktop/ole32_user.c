/* ole32_user.c — NT10 ring3 OLE32.DLL implementation (Agent-DesktopUser).
 * Real semantics where NT10 can provide them without a COM registry:
 *   - CoInitialize/Ex/Uninitialize reference counting
 *   - CoTaskMemAlloc/Realloc/Free backed by an in-DLL pool with headers
 *   - StringFromGUID2 / CLSIDFromString / IIDFromString real parsing/formatting
 *   - CoCreateGuid using RDTSC-seeded xorshift (version-4 shaped GUID)
 * The remaining COM activation/marshaling entry points report honest
 * REGDB_E_CLASSNOTREG / E_NOTIMPL instead of pretending to have a class table;
 * ProgIDFromCLSID returns REGDB_E_CLASSNOTREG because NT10 has no registry COM
 * class catalog yet.  Freestanding, no imports. */
typedef unsigned char u8;
typedef unsigned int u32;
typedef int i32;
typedef unsigned long long u64;
typedef unsigned short u16;

#define OL_MAGIC 0x0C32A55Au
#define OL_POOL_SIZE 65536u
#define OL_S_OK 0
#define OL_E_NOTIMPL ((i32)0x80004001u)
#define OL_E_INVALIDARG ((i32)0x80070057u)
#define OL_CLASS_E_CLASSNOTAVAILABLE ((i32)0x80040111u)
#define OL_REGDB_E_CLASSNOTREG ((i32)0x80040154u)
#define OL_CO_E_CLASSSTRING ((i32)0x800401f3u)

typedef struct { u32 Data1; u16 Data2; u16 Data3; u8 Data4[8]; } GUID_T;

static u8 g_ol_pool[OL_POOL_SIZE];
static u32 g_ol_used;
static u32 g_ol_init_count;
static volatile u32 g_ol_ready = 0x13572468u;

static void ol_init(void)
{
    u32 i;
    if (g_ol_ready == OL_MAGIC) return;
    for (i = 0; i < OL_POOL_SIZE; i++) g_ol_pool[i] = 0;
    g_ol_used = 0;
    g_ol_init_count = 0;
    g_ol_ready = OL_MAGIC;
}

i32 __stdcall CoInitialize(void *reserved)
{
    (void)reserved;
    ol_init();
    g_ol_init_count++;
    return OL_S_OK;
}

i32 __stdcall CoInitializeEx(void *reserved, u32 coinit)
{
    (void)reserved; (void)coinit;
    ol_init();
    g_ol_init_count++;
    return OL_S_OK;
}

void __stdcall CoUninitialize(void)
{
    ol_init();
    if (g_ol_init_count) g_ol_init_count--;
}

void *__stdcall CoTaskMemAlloc(u64 cb)
{
    u32 off;
    u64 *hdr;
    ol_init();
    if (!cb || cb > 0x7fffffffu) return 0;
    off = (g_ol_used + 15u) & ~15u;
    if ((u64)off + 16u + cb > OL_POOL_SIZE) return 0;
    hdr = (u64 *)(g_ol_pool + off);
    *hdr = cb;
    g_ol_used = off + 16u + (u32)cb;
    return g_ol_pool + off + 16u;
}

void *__stdcall CoTaskMemRealloc(void *pv, u64 cb)
{
    u8 *n;
    u8 *p = (u8 *)pv;
    u64 old, i;
    if (!pv) return CoTaskMemAlloc(cb);
    if (!cb) return 0;
    ol_init();
    if (p < g_ol_pool + 16u || p > g_ol_pool + OL_POOL_SIZE) return 0;
    old = *(u64 *)(p - 16u);
    if ((u64)(p - g_ol_pool) + cb <= OL_POOL_SIZE &&
        (u64)(p - g_ol_pool) + old == g_ol_used) {
        g_ol_used = (u32)((p - g_ol_pool) + cb);
        return p;
    }
    n = (u8 *)CoTaskMemAlloc(cb);
    if (!n) return 0;
    for (i = 0; i < old && i < cb; i++) n[i] = p[i];
    return n;
}

void __stdcall CoTaskMemFree(void *pv)
{
    u8 *p = (u8 *)pv;
    ol_init();
    if (!p) return;
    if (p >= g_ol_pool + 16u && p <= g_ol_pool + OL_POOL_SIZE) {
        u64 sz = *(u64 *)(p - 16u);
        if ((u64)(p - g_ol_pool) + sz == g_ol_used)
            g_ol_used = (u32)(p - g_ol_pool - 16u);
    }
}

static void ol_hex(u16 *out, u32 v, int digits)
{
    static const u16 hx[] = {'0','1','2','3','4','5','6','7','8','9','A','B','C','D','E','F'};
    int i;
    for (i = digits - 1; i >= 0; i--) { out[i] = hx[v & 15u]; v >>= 4; }
}

int __stdcall StringFromGUID2(const GUID_T *rguid, u16 *out, i32 cch)
{
    int k = 0, i;
    if (!rguid || !out || cch < 39) return 0;
    out[k++] = '{';
    ol_hex(out + k, rguid->Data1, 8); k += 8; out[k++] = '-';
    ol_hex(out + k, rguid->Data2, 4); k += 4; out[k++] = '-';
    ol_hex(out + k, rguid->Data3, 4); k += 4; out[k++] = '-';
    for (i = 0; i < 2; i++) { ol_hex(out + k, rguid->Data4[i], 2); k += 2; }
    out[k++] = '-';
    for (i = 2; i < 8; i++) { ol_hex(out + k, rguid->Data4[i], 2); k += 2; }
    out[k++] = '}'; out[k] = 0;
    return 39;
}

static int ol_hexval(u16 c)
{
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10);
    return -1;
}

static int ol_parse_hex(const u16 *s, u32 *out, int digits)
{
    int i; u32 v = 0;
    for (i = 0; i < digits; i++) {
        int h = ol_hexval(s[i]);
        if (h < 0) return 0;
        v = (v << 4) | (u32)h;
    }
    *out = v;
    return 1;
}

i32 __stdcall CLSIDFromString(const u16 *s, GUID_T *out)
{
    u32 v;
    int i;
    if (!s || !out) return OL_E_INVALIDARG;
    if (*s == '{') s++;
    if (!ol_parse_hex(s, &out->Data1, 8) || s[8] != '-') return OL_CO_E_CLASSSTRING;
    if (!ol_parse_hex(s + 9, &v, 4) || s[13] != '-') return OL_CO_E_CLASSSTRING;
    out->Data2 = (u16)v;
    if (!ol_parse_hex(s + 14, &v, 4) || s[18] != '-') return OL_CO_E_CLASSSTRING;
    out->Data3 = (u16)v;
    if (!ol_parse_hex(s + 19, &v, 4) || s[23] != '-') return OL_CO_E_CLASSSTRING;
    out->Data4[0] = (u8)(v >> 8); out->Data4[1] = (u8)v;
    if (!ol_parse_hex(s + 24, &v, 4)) return OL_CO_E_CLASSSTRING;
    out->Data4[2] = (u8)(v >> 8); out->Data4[3] = (u8)v;
    if (!ol_parse_hex(s + 28, &v, 8)) return OL_CO_E_CLASSSTRING;
    for (i = 0; i < 4; i++) out->Data4[4 + i] = (u8)(v >> (24 - i * 8));
    if (s[36] == '}') s++;
    if (s[36] != 0) return OL_CO_E_CLASSSTRING;
    return OL_S_OK;
}

i32 __stdcall IIDFromString(const u16 *s, GUID_T *out)
{
    return CLSIDFromString(s, out);
}

i32 __stdcall CLSIDFromProgID(const u16 *progid, GUID_T *clsid)
{
    (void)progid;
    if (clsid) { u8 *p = (u8 *)clsid; u32 i; for (i = 0; i < 16; i++) p[i] = 0; }
    return OL_CO_E_CLASSSTRING; /* no ProgID -> CLSID table in NT10 */
}

i32 __stdcall ProgIDFromCLSID(const GUID_T *clsid, u16 **progid)
{
    (void)clsid;
    if (progid) *progid = 0;
    return OL_REGDB_E_CLASSNOTREG;
}

static u64 g_ol_seed = 0x9E3779B97F4A7C15ULL;
static u64 ol_rand64(void)
{
    u64 x = g_ol_seed;
    u32 lo, hi;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    x ^= ((u64)hi << 32) | lo;
    x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
    g_ol_seed = x;
    return x * 0x2545F4914F6CDD1DULL;
}

i32 __stdcall CoCreateGuid(GUID_T *g)
{
    u64 a, b;
    if (!g) return OL_E_INVALIDARG;
    a = ol_rand64(); b = ol_rand64();
    g->Data1 = (u32)a;
    g->Data2 = (u16)(a >> 32);
    g->Data3 = (u16)(((a >> 48) & 0x0FFFu) | 0x4000u); /* version 4 */
    g->Data4[0] = (u8)(((b >> 8) & 0x3Fu) | 0x80u);    /* RFC 4122 variant */
    g->Data4[1] = (u8)b;
    g->Data4[2] = (u8)(b >> 16); g->Data4[3] = (u8)(b >> 24);
    g->Data4[4] = (u8)(b >> 32); g->Data4[5] = (u8)(b >> 40);
    g->Data4[6] = (u8)(b >> 48); g->Data4[7] = (u8)(b >> 56);
    return OL_S_OK;
}

/* ---- COM activation / marshaling: honest not-implemented results ---- */
i32 __stdcall CoCreateFreeThreadedMarshaler(void *punk, void **ppunk) {
    if (ppunk) *ppunk = 0; (void)punk; return OL_CLASS_E_CLASSNOTAVAILABLE;
}
i32 __stdcall CoRevokeInitializeSpy(u64 cookie) { (void)cookie; return OL_S_OK; }
i32 __stdcall CoRegisterInitializeSpy(u64 rev, u64 *cookie) {
    (void)rev; if (cookie) *cookie = 0; return OL_E_NOTIMPL;
}
i32 __stdcall CoGetContextToken(u64 *token) {
    if (token) *token = 0; return OL_E_NOTIMPL;
}
i32 __stdcall CoGetObjectContext(const GUID_T *riid, void **ppv) {
    (void)riid; if (ppv) *ppv = 0; return OL_E_NOTIMPL;
}
i32 __stdcall CoGetClassObject(const GUID_T *clsid, u32 ctx, void *svc, const GUID_T *riid, void **ppv) {
    (void)clsid; (void)ctx; (void)svc; (void)riid; if (ppv) *ppv = 0;
    return OL_REGDB_E_CLASSNOTREG;
}
i32 __stdcall CoUnmarshalInterface(void *stream, const GUID_T *riid, void **ppv) {
    (void)stream; (void)riid; if (ppv) *ppv = 0; return OL_E_NOTIMPL;
}
i32 __stdcall CoMarshalInterface(void *stream, const GUID_T *riid, void *unk, u32 dest, void *ctx, u32 mshlflags) {
    (void)stream; (void)riid; (void)unk; (void)dest; (void)ctx; (void)mshlflags;
    return OL_E_NOTIMPL;
}
i32 __stdcall CoGetMarshalSizeMax(u32 *size, const GUID_T *riid, void *unk, u32 dest, void *ctx, u32 mshlflags) {
    (void)riid; (void)unk; (void)dest; (void)ctx; (void)mshlflags;
    if (size) *size = 0; return OL_E_NOTIMPL;
}
i32 __stdcall CoReleaseMarshalData(void *stream) { (void)stream; return OL_E_NOTIMPL; }
i32 __stdcall CoWaitForMultipleHandles(u32 flags, u32 timeout, u32 count, void *handles, u32 *index) {
    (void)flags; (void)timeout; (void)count; (void)handles; if (index) *index = 0;
    return OL_E_NOTIMPL;
}
i32 __stdcall CreateStreamOnHGlobal(void *hglobal, i32 delete_on_release, void **stream) {
    (void)hglobal; (void)delete_on_release; if (stream) *stream = 0;
    return OL_E_NOTIMPL;
}
