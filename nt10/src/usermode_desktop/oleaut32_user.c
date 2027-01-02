/* oleaut32_user.c — NT10 ring3 OLEAUT32.DLL implementation (Agent-DesktopUser).
 * Real BSTR allocation/copy/length semantics backed by a small in-DLL pool;
 * no CRT or KERNEL32 imports. */
typedef unsigned char u8;
typedef unsigned int u32;
typedef int i32;
typedef long long i64;
typedef unsigned long long u64;
typedef unsigned short u16;

#define OA_POOL_SIZE 65536u
#define OA_MAGIC 0x5A17C0DEu
static u8 g_oa_pool[OA_POOL_SIZE];
static u32 g_oa_used;
static volatile u32 g_oa_ready = 0x13572468u;

static void oa_init(void)
{
    u32 i;
    if (g_oa_ready == OA_MAGIC) return;
    for (i = 0; i < OA_POOL_SIZE; i++) g_oa_pool[i] = 0;
    g_oa_used = 0;
    g_oa_ready = OA_MAGIC;
}

static u32 oa_wlen(const u16 *s)
{
    u32 n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static void *oa_alloc(u32 cb)
{
    u32 off;
    oa_init();
    off = (g_oa_used + 7u) & ~7u;
    if (off + cb < off || off + cb > OA_POOL_SIZE) return 0;
    g_oa_used = off + cb;
    return g_oa_pool + off;
}

u16 *__stdcall SysAllocStringLen(const u16 *psz, u32 len)
{
    u8 *raw;
    u32 *prefix;
    u16 *out;
    u32 i;
    if (len > 0x0fffffffu) return 0;
    raw = (u8 *)oa_alloc(4u + (len + 1u) * 2u);
    if (!raw) return 0;
    prefix = (u32 *)raw;
    *prefix = len * 2u;
    out = (u16 *)(raw + 4);
    for (i = 0; i < len; i++) out[i] = psz ? psz[i] : 0;
    out[len] = 0;
    return out;
}

u16 *__stdcall SysAllocString(const u16 *psz)
{
    if (!psz) return 0;
    return SysAllocStringLen(psz, oa_wlen(psz));
}

u16 *__stdcall SysAllocStringByteLen(const char *psz, u32 len)
{
    u8 *raw;
    u32 *prefix;
    u16 *out;
    u32 i;
    if (len > 0x0fffffffu) return 0;
    raw = (u8 *)oa_alloc(4u + len + 2u);
    if (!raw) return 0;
    prefix = (u32 *)raw;
    *prefix = len;
    out = (u16 *)(raw + 4);
    for (i = 0; i < len; i++) ((u8 *)out)[i] = psz ? (u8)psz[i] : 0;
    ((u8 *)out)[len] = 0;
    ((u8 *)out)[len + 1] = 0;
    return out;
}

void __stdcall SysFreeString(u16 *bstr)
{
    /* LIFO reclaim for the most recent allocation; older blocks are kept in
     * the pool (acceptable for short-lived processes, no double free). */
    u8 *raw;
    oa_init();
    if (!bstr) return;
    raw = (u8 *)bstr - 4;
    if (raw >= g_oa_pool && raw < g_oa_pool + OA_POOL_SIZE) {
        u32 len = *(u32 *)raw;
        u32 off = (u32)(raw - g_oa_pool);
        u32 end = off + 4u + len + 2u;
        if (end == g_oa_used) g_oa_used = off;
    }
}

u32 __stdcall SysStringLen(u16 *bstr)
{
    if (!bstr) return 0;
    return (*(u32 *)((u8 *)bstr - 4)) / 2u;
}

u32 __stdcall SysStringByteLen(u16 *bstr)
{
    if (!bstr) return 0;
    return *(u32 *)((u8 *)bstr - 4);
}

int __stdcall SysReAllocString(u16 **pbstr, const u16 *psz)
{
    u16 *n;
    if (!pbstr) return 0;
    n = psz ? SysAllocString(psz) : 0;
    if (psz && !n) return 0;
    if (*pbstr) SysFreeString(*pbstr);
    *pbstr = n;
    return 1;
}

int __stdcall SysReAllocStringLen(u16 **pbstr, const u16 *psz, u32 len)
{
    u16 *n;
    if (!pbstr) return 0;
    n = SysAllocStringLen(psz, len);
    if (!n) return 0;
    if (*pbstr) SysFreeString(*pbstr);
    *pbstr = n;
    return 1;
}

i32 __stdcall GetErrorInfo(u32 reserved, void **pperrinfo)
{
    (void)reserved;
    if (pperrinfo) *pperrinfo = 0;
    return 1; /* S_FALSE: no per-thread error object */
}

i32 __stdcall SetErrorInfo(u32 reserved, void *perrinfo)
{
    (void)reserved; (void)perrinfo;
    return 0; /* S_OK: system has no per-thread info slot to update */
}

/* ---- Variant / SafeArray / TypeLib (Round 31: coreclr static imports) ---- */
#define OA_S_OK 0
#define OA_E_NOTIMPL ((i32)0x80004001u)
#define OA_E_INVALIDARG ((i32)0x80070057u)
#define OA_E_POINTER ((i32)0x80004003u)
#define OA_DISP_E_TYPEMISMATCH ((i32)0x80020005u)
#define OA_DISP_E_BADINDEX ((i32)0x8002000bu)
#define OA_TYPE_E_CANTLOADLIBRARY ((i32)0x80029c4au)

typedef struct { u32 cElements; i32 lLbound; } OA_BOUND;
typedef struct {
    u16 cDims;
    u16 fFeatures;
    u32 cbElements;
    u32 cLocks;
    void *pvData;
    OA_BOUND rgsabound[1];
} OA_SAFEARRAY;

static u32 oa_elemsize(u16 vt)
{
    switch (vt) {
    case 0: case 1: case 16: case 17: case 24: return 1; /* EMPTY/NULL/I1/UI1/VOID */
    case 2: case 11: case 18: return 2;                 /* I2/BOOL/UI2 */
    case 3: case 4: case 10: case 19: case 22: case 23: return 4; /* I4/R4/ERROR/UI4/INT/UINT */
    case 5: case 6: case 7: case 8: case 9: case 13: case 20: case 21: return 8;
    case 14: return 16;                                 /* DECIMAL */
    case 12: return 24;                                 /* VARIANT */
    default: return 0;
    }
}

static u32 oa_elemsize_variant(u16 vt)
{
    if (vt == 12) return 24; /* VT_VARIANT */
    return oa_elemsize(vt);
}

static void *SafeArrayCreateVectorEx(u16 vt, i32 lLbound, u32 cElements, void *extra);

static void *SafeArrayCreateVectorEx(u16 vt, i32 lLbound, u32 cElements, void *extra)
{
    OA_SAFEARRAY *psa;
    (void)extra;
    if (vt == 0 || vt > 36) return 0;
    if (cElements > 0x0FFFFFFFu) return 0;
    psa = (OA_SAFEARRAY *)oa_alloc(sizeof(OA_SAFEARRAY));
    if (!psa) return 0;
    /* oa_alloc does not zero memory; clear descriptor explicitly. */
    { u8 *b = (u8 *)psa; u32 i; for (i = 0; i < sizeof(*psa); i++) b[i] = 0; }
    psa->cDims = 1;
    psa->fFeatures = (u16)(0x0080u | ((u16)(vt & 0xFu) << 12)); /* FADF_HAVEVARTYPE */
    psa->cbElements = oa_elemsize_variant(vt);
    psa->rgsabound[0].cElements = cElements;
    psa->rgsabound[0].lLbound = lLbound;
    if (cElements && psa->cbElements) {
        u64 bytes = (u64)cElements * psa->cbElements;
        if (bytes > 0x7FFFFFFFu) return 0;
        psa->pvData = oa_alloc((u32)bytes);
        if (!psa->pvData) return 0;
        { u8 *b = (u8 *)psa->pvData; u64 i; for (i = 0; i < bytes; i++) b[i] = 0; }
    }
    return psa;
}

void *__stdcall SafeArrayCreateVector(u16 vt, i32 lLbound, u32 cElements)
{
    return SafeArrayCreateVectorEx(vt, lLbound, cElements, 0);
}

i32 __stdcall SafeArrayAllocDescriptorEx(u16 vt, u32 cDims, void **ppsa)
{
    OA_SAFEARRAY *psa;
    u32 sz, i;
    if (!ppsa) return OA_E_POINTER;
    *ppsa = 0;
    if (cDims < 1 || cDims > 64) return OA_E_INVALIDARG;
    sz = (u32)(sizeof(OA_SAFEARRAY) + (cDims - 1) * sizeof(OA_BOUND));
    psa = (OA_SAFEARRAY *)oa_alloc(sz);
    if (!psa) return OA_E_NOTIMPL;
    { u8 *b = (u8 *)psa; for (i = 0; i < sz; i++) b[i] = 0; }
    psa->cDims = (u16)cDims;
    psa->fFeatures = (u16)(0x0080u | ((u16)(vt & 0xFu) << 12));
    psa->cbElements = oa_elemsize_variant(vt);
    *ppsa = psa;
    return OA_S_OK;
}

i32 __stdcall SafeArrayAllocData(void *psa)
{
    OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa;
    u64 total = 0; u32 i, bytes;
    if (!sa) return OA_E_POINTER;
    for (i = 0; i < sa->cDims; i++) {
        u32 n = sa->rgsabound[i].cElements;
        if (!n) { total = 0; break; }
        if (total == 0) total = n;
        else if (n > 0x7FFFFFFFu / total) return OA_E_INVALIDARG;
        else total *= n;
    }
    if (!sa->cbElements || total > 0x7FFFFFFFu / (sa->cbElements ? sa->cbElements : 1))
        return OA_E_INVALIDARG;
    bytes = (u32)(total * sa->cbElements);
    if (bytes) {
        u8 *b;
        sa->pvData = oa_alloc(bytes);
        if (!sa->pvData) return OA_E_NOTIMPL;
        b = (u8 *)sa->pvData;
        for (i = 0; i < bytes; i++) b[i] = 0;
    }
    return OA_S_OK;
}

i32 __stdcall SafeArrayDestroy(void *psa)
{
    if (!psa) return OA_S_OK;
    /* Pool lifetime reclaim (LIFO) is done by the allocator; descriptor and
     * data remain readable until pool reset at process exit. */
    return OA_S_OK;
}

u32 __stdcall SafeArrayGetDim(void *psa)
{
    OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa;
    return sa ? sa->cDims : 0;
}

u32 __stdcall SafeArrayGetElemsize(void *psa)
{
    OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa;
    return sa ? sa->cbElements : 0;
}

i32 __stdcall SafeArrayGetVartype(void *psa, u16 *pvt)
{
    OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa;
    if (!pvt) return OA_E_POINTER;
    *pvt = 0;
    if (!sa) return OA_E_INVALIDARG;
    if (sa->fFeatures & 0x0080u) *pvt = (u16)((sa->fFeatures >> 12) & 0xFu);
    else *pvt = 0;
    return OA_S_OK;
}

i32 __stdcall SafeArrayGetLBound(void *psa, u32 dim, i32 *bound)
{
    OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa;
    if (!bound) return OA_E_POINTER;
    if (!sa || dim < 1 || dim > sa->cDims) return OA_DISP_E_BADINDEX;
    *bound = sa->rgsabound[dim - 1].lLbound;
    return OA_S_OK;
}

i32 __stdcall SafeArrayGetUBound(void *psa, u32 dim, i32 *bound)
{
    OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa;
    if (!bound) return OA_E_POINTER;
    if (!sa || dim < 1 || dim > sa->cDims) return OA_DISP_E_BADINDEX;
    *bound = sa->rgsabound[dim - 1].lLbound + (i32)sa->rgsabound[dim - 1].cElements - 1;
    return OA_S_OK;
}

i32 __stdcall SafeArrayPutElement(void *psa, i32 *idx, void *pv)
{
    OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa;
    i64 off;
    u32 i;
    if (!sa || !idx || !pv) return OA_E_POINTER;
    if (sa->cDims != 1 || !sa->pvData) return OA_DISP_E_BADINDEX;
    off = (i64)idx[0] - sa->rgsabound[0].lLbound;
    if (off < 0 || off >= (i64)sa->rgsabound[0].cElements) return OA_DISP_E_BADINDEX;
    {
        u8 *dst = (u8 *)sa->pvData + (u64)off * sa->cbElements;
        const u8 *src = (const u8 *)pv;
        for (i = 0; i < sa->cbElements; i++) dst[i] = src[i];
    }
    return OA_S_OK;
}

i32 __stdcall SafeArraySetRecordInfo(void *psa, void *prinfo) { (void)psa; (void)prinfo; return OA_E_NOTIMPL; }
i32 __stdcall GetRecordInfoFromTypeInfo(void *ptinfo, void **ppri) {
    (void)ptinfo; if (ppri) *ppri = 0; return OA_E_NOTIMPL;
}

void __stdcall VariantInit(void *pv)
{
    u8 *b = (u8 *)pv; u32 i;
    if (!b) return;
    for (i = 0; i < 24; i++) b[i] = 0;
}

i32 __stdcall VariantClear(void *pv)
{
    u8 *b = (u8 *)pv;
    u16 vt;
    if (!b) return OA_E_POINTER;
    vt = *(u16 *)b;
    if (vt == 8 && *(u16 **)(b + 8)) SysFreeString(*(u16 **)(b + 8));
    VariantInit(b);
    return OA_S_OK;
}

i32 __stdcall VariantChangeType(void *dst, void *src, u16 flags, u16 vt)
{
    (void)dst; (void)src; (void)flags; (void)vt;
    return OA_DISP_E_TYPEMISMATCH;
}
i32 __stdcall VariantChangeTypeEx(void *dst, void *src, u32 lcid, u16 flags, u16 vt)
{
    (void)dst; (void)src; (void)lcid; (void)flags; (void)vt;
    return OA_DISP_E_TYPEMISMATCH;
}
i32 __stdcall VarCyFromDec(void *dec, i64 *cy) {
    (void)dec; if (cy) *cy = 0; return OA_DISP_E_TYPEMISMATCH;
}
i32 __stdcall CreateErrorInfo(void **ppcei) {
    if (ppcei) *ppcei = 0; return OA_E_NOTIMPL;
}
i32 __stdcall LoadTypeLibEx(const u16 *file, i32 kind, void **ptlib) {
    (void)file; (void)kind; if (ptlib) *ptlib = 0; return OA_TYPE_E_CANTLOADLIBRARY;
}
i32 __stdcall QueryPathOfRegTypeLib(const void *guid, u16 maj, u16 min, u32 lcid, u16 **path) {
    (void)guid; (void)maj; (void)min; (void)lcid; if (path) *path = 0;
    return OA_TYPE_E_CANTLOADLIBRARY;
}
i32 __stdcall LoadRegTypeLib(const void *guid, u16 maj, u16 min, u32 lcid, void **ptlib) {
    (void)guid; (void)maj; (void)min; (void)lcid; if (ptlib) *ptlib = 0;
    return OA_TYPE_E_CANTLOADLIBRARY;
}

/* Round 29k: oleaut32 ordinal 35 (ReactOS spec: GetActiveObject) */
i32 __stdcall GetActiveObject(const void *clsid, void *reserved, void **obj)
{
    (void)clsid; (void)reserved;
    if (obj) *obj = 0;
    return (i32)0x800401E3u; /* MK_E_UNAVAILABLE */
}

/* Round 29n: Chromium 按 ordinal 取的一批 SafeArray/Variant 导出 */
void *__stdcall SafeArrayCreate(u16 vt, u32 cDims, void *rgsabound)
{
    OA_BOUND *b = (OA_BOUND *)rgsabound;
    if (cDims != 1 || !b) return 0;
    return SafeArrayCreateVector(vt, b[0].lLbound, b[0].cElements);
}
i32 __stdcall SafeArrayLock(void *psa) { OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa; if (!sa) return OA_E_POINTER; sa->cLocks++; return OA_S_OK; }
i32 __stdcall SafeArrayUnlock(void *psa) { OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa; if (!sa) return OA_E_POINTER; if (sa->cLocks) sa->cLocks--; return OA_S_OK; }
i32 __stdcall SafeArrayAccessData(void *psa, void **ppv)
{
    OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa;
    if (!sa || !ppv) return OA_E_POINTER;
    *ppv = sa->pvData;
    sa->cLocks++;
    return OA_S_OK;
}
i32 __stdcall SafeArrayUnaccessData(void *psa) { OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa; if (!sa) return OA_E_POINTER; if (sa->cLocks) sa->cLocks--; return OA_S_OK; }
i32 __stdcall SafeArrayGetElement(void *psa, i32 *idx, void *pv)
{
    OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa;
    i64 off; u32 i;
    if (!sa || !idx || !pv) return OA_E_POINTER;
    if (sa->cDims != 1 || !sa->pvData) return OA_DISP_E_BADINDEX;
    off = (i64)idx[0] - sa->rgsabound[0].lLbound;
    if (off < 0 || off >= (i64)sa->rgsabound[0].cElements) return OA_DISP_E_BADINDEX;
    { const u8 *src = (const u8 *)sa->pvData + (u64)off * sa->cbElements; u8 *dst = (u8 *)pv;
      for (i = 0; i < sa->cbElements; i++) dst[i] = src[i]; }
    return OA_S_OK;
}
i32 __stdcall SafeArrayCopy(void *psa, void **ppsa)
{
    OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa; OA_SAFEARRAY *n; u32 i, nbytes;
    if (!sa || !ppsa) return OA_E_POINTER;
    *ppsa = 0;
    n = (OA_SAFEARRAY *)SafeArrayCreateVectorEx(0, sa->rgsabound[0].lLbound, sa->rgsabound[0].cElements, 0);
    if (!n) return OA_E_INVALIDARG;
    n->cbElements = sa->cbElements;
    nbytes = sa->cbElements * sa->rgsabound[0].cElements;
    if (sa->pvData && n->pvData) for (i = 0; i < nbytes; i++) ((u8 *)n->pvData)[i] = ((const u8 *)sa->pvData)[i];
    *ppsa = n;
    return OA_S_OK;
}
i32 __stdcall SafeArrayDestroyDescriptor(void *psa) { (void)psa; return OA_S_OK; }
i32 __stdcall SafeArrayDestroyData(void *psa) { OA_SAFEARRAY *sa = (OA_SAFEARRAY *)psa; if (!sa) return OA_E_POINTER; sa->pvData = 0; return OA_S_OK; }
i32 __stdcall SafeArrayRedim(void *psa, void *pb) { (void)psa; (void)pb; return OA_E_NOTIMPL; }
i32 __stdcall VariantCopy(void *dst, void *src)
{
    u8 *d = (u8 *)dst; const u8 *s2 = (const u8 *)src; u32 i;
    if (!d || !s2) return OA_E_POINTER;
    VariantClear(d);
    for (i = 0; i < 24; i++) d[i] = s2[i];
    if (*(const u16 *)s2 == 8 && *(u16 *const *)(s2 + 8)) {
        u16 *b = *(u16 *const *)(s2 + 8);
        u16 *nb = SysAllocStringLen(b, SysStringLen(b));
        if (!nb) return OA_E_POINTER;
        *(u16 **)(d + 8) = nb;
    }
    return OA_S_OK;
}
i32 __stdcall VariantCopyInd(void *dst, void *src)
{
    if (!src) return OA_E_POINTER;
    if (*(const u16 *)src != 0x4009u /* VT_BYREF|VT_VARIANT */) return VariantCopy(dst, src);
    return VariantCopy(dst, *(void *const *)((const u8 *)src + 8));
}
i32 __stdcall VariantTimeToDosDateTime(u64 t, u16 *d, u16 *tm) { (void)t; if (d) *d = 0; if (tm) *tm = 0; return 0; }
i32 __stdcall DosDateTimeToVariantTime(u16 d, u16 t, u64 *out) { (void)d; (void)t; if (out) *out = 0; return 0; }

i32 __stdcall VarBstrCmp(const u16 *a, const u16 *b, u32 lcid, u32 flags)
{
    u32 i = 0; int ci = (flags & 1u) != 0; /* NORM_IGNORECASE */
    (void)lcid;
    if (!a || !b) return 3; /* VARCMP_NULL */
    while (a[i] && b[i]) {
        u16 ca = a[i], cb = b[i];
        if (ci) { if (ca >= 'A' && ca <= 'Z') ca += 32; if (cb >= 'A' && cb <= 'Z') cb += 32; }
        if (ca != cb) return ca < cb ? 0 : 2;
        i++;
    }
    if (a[i] == b[i]) return 1;
    return a[i] ? 2 : 0;
}
i32 __stdcall VarBstrCat(const u16 *a, const u16 *b, u16 **out)
{
    u32 la, lb, i; u16 *r;
    if (!out) return OA_E_POINTER;
    *out = 0;
    la = SysStringLen(a); lb = SysStringLen(b);
    r = SysAllocStringLen(0, la + lb);
    if (!r) return OA_E_POINTER;
    for (i = 0; i < la; i++) r[i] = a[i];
    for (i = 0; i < lb; i++) r[la + i] = b[i];
    r[la + lb] = 0;
    *out = r;
    return OA_S_OK;
}
i32 __stdcall VarCat(void *a, void *b, void *out) { (void)a; (void)b; (void)out; return OA_E_NOTIMPL; }
