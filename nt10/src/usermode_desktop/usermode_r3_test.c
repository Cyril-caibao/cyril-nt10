/* usermode_r3_test.c — Round 31 ring3 verification of NT10's new freestanding
 * user-mode DLLs: SHELL32 (folder paths), SHLWAPI (string/path helpers),
 * OLEAUT32 (BSTR/SafeArray/Variant) and OLE32 (COM init, CoTaskMem, GUID).
 * Booted as \compat\python.exe with these DLLs in modules.pak. */
typedef unsigned char u8;
typedef unsigned int u32;
typedef int i32;
typedef long long i64;
typedef unsigned long long u64;
typedef unsigned short u16;

extern void r3_display(const u16 *chars, u32 len_bytes);
extern void r3_exit(u32 status) __attribute__((noreturn));
extern int r3_main(void);

/* shlwapi */
extern int StrCmpIW(const u16 *a, const u16 *b);
extern int StrCmpNIW(const u16 *a, const u16 *b, i32 n);
extern u16 *StrStrIW(const u16 *hay, const u16 *needle);
extern int PathMatchSpecW(const u16 *file, const u16 *spec);
extern int PathIsRelativeW(const u16 *path);
extern u16 *PathFindFileNameW(const u16 *path);
extern int PathRemoveFileSpecW(u16 *path);
extern int PathCombineW(u16 *dst, const u16 *dir, const u16 *file);
extern int PathAppendW(u16 *path, const u16 *more);
extern int PathIsFileSpecW(const u16 *path);
/* shell32 */
extern i32 SHGetFolderPathW(u64 hwnd, i32 csidl, u64 token, u32 flags, u16 *path);
extern void *CommandLineToArgvW(const u16 *cmd, i32 *argc);
/* oleaut32 */
extern u16 *SysAllocString(const u16 *s);
extern u16 *SysAllocStringLen(const u16 *s, u32 len);
extern u16 *SysAllocStringByteLen(const char *s, u32 len);
extern void SysFreeString(u16 *b);
extern u32 SysStringLen(u16 *b);
extern u32 SysStringByteLen(u16 *b);
extern int SysReAllocString(u16 **pb, const u16 *s);
extern void *SafeArrayCreateVector(u16 vt, i32 lbound, u32 count);
extern u32 SafeArrayGetDim(void *psa);
extern u32 SafeArrayGetElemsize(void *psa);
extern i32 SafeArrayGetVartype(void *psa, u16 *pvt);
extern i32 SafeArrayGetLBound(void *psa, u32 dim, i32 *b);
extern i32 SafeArrayGetUBound(void *psa, u32 dim, i32 *b);
extern i32 SafeArrayPutElement(void *psa, i32 *idx, void *pv);
extern i32 SafeArrayDestroy(void *psa);
extern void VariantInit(void *pv);
extern i32 VariantClear(void *pv);
extern i32 LoadTypeLibEx(const u16 *f, i32 k, void **p);
extern i32 CreateErrorInfo(void **p);
/* ole32 */
extern i32 CoInitializeEx(void *r, u32 mode);
extern void CoUninitialize(void);
extern void *CoTaskMemAlloc(u64 cb);
extern void *CoTaskMemRealloc(void *p, u64 cb);
extern void CoTaskMemFree(void *p);
extern i32 CLSIDFromString(const u16 *s, void *guid);
extern int StringFromGUID2(const void *guid, u16 *out, i32 cch);
extern i32 CoCreateGuid(void *guid);
extern i32 ProgIDFromCLSID(const void *guid, u16 **prog);
extern i32 CreateStreamOnHGlobal(void *h, i32 del, void **stream);

static int sw_eq(const u16 *a, const u16 *b)
{
    u32 i = 0;
    while (a[i] && b[i]) { if (a[i] != b[i]) return 0; i++; }
    return a[i] == b[i];
}

static void out(const u16 *s)
{
    u32 n = 0;
    while (s[n]) n++;
    r3_display(s, n * 2);
}

static const u16 S_PASS[] = {'R','3','1','_','U','M','_','R','3','_','P','A','S','S','\r','\n',0};
static const u16 S_FAIL[] = {'R','3','1','_','U','M','_','R','3','_','F','A','I','L','\r','\n',0};

int r3_main(void)
{
    /* shlwapi strings/paths */
    {
        const u16 s1[] = {'a','b','c',0};
        const u16 s2[] = {'A','B','C',0};
        const u16 s3[] = {'a','b','c','d','e','f',0};
        const u16 s4[] = {'A','B','C','x','y','z',0};
        const u16 hay[] = {'H','e','l','l','o',' ','W','o','r','l','d',0};
        const u16 nd[] = {'w','O','R','L','D',0};
        const u16 f1[] = {'r','e','p','o','r','t','.','t','x','t',0};
        const u16 sp1[] = {'*','.','T','X','T',0};
        const u16 sp2[] = {'*','.','d','l','l',0};
        const u16 rel[] = {'f','o','o','\\','b','a','r',0};
        const u16 abs[] = {'C',':','\\','f','o','o',0};
        const u16 p1[] = {'C',':','\\','d','i','r','\\','f','i','l','e','.','t','x','t',0};
        const u16 fspec[] = {'f','i','l','e','.','t','x','t',0};
        u16 path[128], dst[128];
        u32 i;
        if (StrCmpIW(s1, s2) != 0) return 1;
        if (StrCmpNIW(s3, s4, 3) != 0) return 2;
        if (StrCmpNIW(s3, s4, 4) == 0) return 3;
        if (StrStrIW(hay, nd) != hay + 6) return 4;
        if (StrStrIW(hay, s1) != 0) return 5;
        if (!PathMatchSpecW(f1, sp1)) return 6;
        if (PathMatchSpecW(f1, sp2)) return 7;
        if (!PathIsRelativeW(rel)) return 8;
        if (PathIsRelativeW(abs)) return 9;
        if (!sw_eq(PathFindFileNameW(p1), fspec)) return 10;
        for (i = 0; i < 128; i++) path[i] = 0;
        for (i = 0; p1[i]; i++) path[i] = p1[i];
        if (!PathRemoveFileSpecW(path) || !sw_eq(path, (const u16[]){'C',':','\\','d','i','r',0})) return 11;
        if (!PathCombineW(dst, path, fspec) || !sw_eq(dst, p1)) return 12;
        if (!PathAppendW(dst, (const u16[]){'s','u','b',0})) return 13;
        if (!sw_eq(dst, (const u16[]){'C',':','\\','d','i','r','\\','f','i','l','e','.','t','x','t','\\','s','u','b',0})) return 14;
        if (!PathIsFileSpecW(fspec) || PathIsFileSpecW(abs)) return 15;
    }
    /* shell32 folder paths */
    {
        u16 buf[64];
        u32 i;
        for (i = 0; i < 64; i++) buf[i] = 0;
        if (SHGetFolderPathW(0, 0x1c, 0, 0, buf) != 0) return 16;
        if (!sw_eq(buf, (const u16[]){'C',':','\\','U','s','e','r','s','\\','U','s','e','r','\\','A','p','p','D','a','t','a','\\','L','o','c','a','l',0})) return 17;
        if (SHGetFolderPathW(0, 0x7e, 0, 0, buf) == 0) return 18;
    }
    /* shell32 CommandLineToArgvW from PEB ProcessParameters (default python cmd) */
    {
        i32 argc = 0;
        u16 **argv = (u16 **)CommandLineToArgvW(0, &argc);
        if (!argv || argc != 3) return 54;
        if (argv[1][0] != '-' || argv[1][1] != 'c' || argv[1][2] != 0) return 55;
        if (argv[0][0] != 'C' || argv[0][1] != ':' || argv[0][2] != '\\') return 56;
        if (argv[2][0] != 'i' || argv[2][1] != 'm' || argv[2][2] != 'p') return 57;
        if (argv[3] != 0) return 58;
    }
    /* oleaut32 BSTRs */
    {
        const u16 hello[] = {'h','e','l','l','o',0};
        const u16 world[] = {'w','o','r','l','d',0};
        u16 *b = SysAllocString(hello);
        u16 *b2;
        u32 i;
        if (!b) return 19;
        if (SysStringLen(b) != 5 || SysStringByteLen(b) != 10) return 20;
        if (!sw_eq(b, hello)) return 21;
        if (!SysReAllocString(&b, world)) return 22;
        if (SysStringLen(b) != 5 || !sw_eq(b, world)) return 23;
        b2 = SysAllocStringLen(0, 4);
        if (!b2 || SysStringLen(b2) != 4) return 24;
        for (i = 0; i < 4; i++) if (b2[i] != 0) return 25;
        SysFreeString(b2);
        b2 = SysAllocStringByteLen("xyz", 3);
        if (!b2 || SysStringByteLen(b2) != 3) return 26;
        SysFreeString(b2);
        SysFreeString(b);
    }
    /* oleaut32 SafeArray / Variant / TypeLib */
    {
        void *sa = SafeArrayCreateVector(3 /* VT_I4 */, 2, 4);
        u16 vt = 0; i32 lb = 0, ub = 0, idx = 3, val = 0x12345678, *pdata;
        u8 var[24];
        u32 i;
        if (!sa) return 27;
        if (SafeArrayGetDim(sa) != 1 || SafeArrayGetElemsize(sa) != 4) return 28;
        if (SafeArrayGetVartype(sa, &vt) != 0 || vt != 3) return 29;
        if (SafeArrayGetLBound(sa, 1, &lb) != 0 || lb != 2) return 30;
        if (SafeArrayGetUBound(sa, 1, &ub) != 0 || ub != 5) return 31;
        if (SafeArrayPutElement(sa, &idx, &val) != 0) return 32;
        pdata = *(i32 **)((u8 *)sa + 16);
        if (!pdata || pdata[1] != 0x12345678) return 33;
        if (SafeArrayDestroy(sa) != 0) return 34;
        for (i = 0; i < 24; i++) var[i] = 0xAA;
        VariantInit(var);
        for (i = 0; i < 24; i++) if (var[i] != 0) return 35;
        if (VariantClear(var) != 0) return 36;
        if (LoadTypeLibEx(0, 0, 0) != (i32)0x80029c4au) return 37;
        if (CreateErrorInfo(0) != (i32)0x80004001u) return 38;
    }
    /* ole32 COM init / task memory / GUID */
    {
        u8 *p = (u8 *)CoTaskMemAlloc(100);
        u8 *q;
        u32 i;
        struct { u32 d1; u16 d2, d3; u8 d4[8]; } g, g2;
        u16 str[64], out2[64];
        const u16 gs[] = {'{','1','2','3','4','5','6','7','8','-','1','2','3','4','-','5','6','7','8','-','9','A','B','C','-','D','E','F','0','1','2','3','4','5','6','7','8','}',0};
        const u16 gs_up[] = {'{','1','2','3','4','5','6','7','8','-','1','2','3','4','-','5','6','7','8','-','9','A','B','C','-','D','E','F','0','1','2','3','4','5','6','7','8','}',0};
        void *stream = (void *)0x1234;
        if (CoInitializeEx(0, 0) != 0) return 39;
        if (!p) return 40;
        for (i = 0; i < 100; i++) p[i] = (u8)(i ^ 0x5A);
        q = (u8 *)CoTaskMemRealloc(p, 200);
        if (!q) return 41;
        for (i = 0; i < 100; i++) if (q[i] != (u8)(i ^ 0x5A)) return 42;
        CoTaskMemFree(q);
        if (CLSIDFromString(gs, &g) != 0) return 43;
        if (g.d1 != 0x12345678u || g.d2 != 0x1234 || g.d3 != 0x5678) return 44;
        if (g.d4[0] != 0x9A || g.d4[1] != 0xBC || g.d4[7] != 0x78) return 45;
        for (i = 0; i < 64; i++) { str[i] = 0; out2[i] = 0; }
        if (StringFromGUID2(&g, str, 64) != 39) return 46;
        if (!sw_eq(str, gs_up)) return 47;
        if (CoCreateGuid(&g2) != 0) return 48;
        if ((g2.d3 & 0xF000u) != 0x4000u) return 49;
        if ((g2.d4[0] & 0xC0u) != 0x80u) return 50;
        if (StringFromGUID2(&g2, out2, 64) != 39) return 51;
        if (ProgIDFromCLSID(&g, 0) != (i32)0x80040154u) return 52;
        if (CreateStreamOnHGlobal(0, 0, &stream) != (i32)0x80004001u || stream != 0) return 53;
        CoUninitialize();
    }
    out(S_PASS);
    r3_exit(0);
    return 0;
}
