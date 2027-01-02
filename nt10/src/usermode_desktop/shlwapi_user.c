/* shlwapi_user.c — NT10 ring3 SHLWAPI.DLL implementation (Agent-DesktopUser).
 * Real case-insensitive string and path helpers, freestanding (no imports). */
typedef unsigned int u32;
typedef int i32;
typedef unsigned long long u64;
typedef unsigned short u16;

static u16 sw_lower(u16 c)
{
    if (c >= 'A' && c <= 'Z') return (u16)(c + 32);
    return c;
}

static u32 sw_len(const u16 *s)
{
    u32 n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static int sw_is_sep(u16 c) { return c == '\\' || c == '/' || c == ':'; }

int __stdcall StrCmpIW(const u16 *a, const u16 *b)
{
    u32 i = 0;
    if (a == b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    for (;;) {
        u16 ca = sw_lower(a[i]), cb = sw_lower(b[i]);
        if (ca != cb) return ca < cb ? -1 : 1;
        if (!ca) return 0;
        i++;
    }
}

int __stdcall StrCmpNIW(const u16 *a, const u16 *b, i32 count)
{
    i32 i;
    if (a == b || count <= 0) return 0;
    if (!a) return -1;
    if (!b) return 1;
    for (i = 0; i < count; i++) {
        u16 ca = sw_lower(a[i]), cb = sw_lower(b[i]);
        if (ca != cb) return ca < cb ? -1 : 1;
        if (!ca) return 0;
    }
    return 0;
}

u16 *__stdcall StrStrIW(const u16 *hay, const u16 *needle)
{
    u32 i, j, nlen;
    if (!hay || !needle) return 0;
    nlen = sw_len(needle);
    if (!nlen) return (u16 *)hay;
    for (i = 0; hay[i]; i++) {
        for (j = 0; j < nlen; j++) {
            if (!hay[i + j] || sw_lower(hay[i + j]) != sw_lower(needle[j])) break;
        }
        if (j == nlen) return (u16 *)(hay + i);
    }
    return 0;
}

u16 *__stdcall StrStrW(const u16 *hay, const u16 *needle)
{
    u32 i, j, nlen;
    if (!hay || !needle) return 0;
    nlen = sw_len(needle);
    if (!nlen) return (u16 *)hay;
    for (i = 0; hay[i]; i++) {
        for (j = 0; j < nlen; j++) {
            if (hay[i + j] != needle[j]) break;
        }
        if (j == nlen) return (u16 *)(hay + i);
    }
    return 0;
}

/* PathMatchSpec wildcard matcher: '*' any sequence, '?' one character,
 * case-insensitive, DOS_STAR/DOS_QM semantics not needed here. */
static int sw_match(const u16 *s, const u16 *p)
{
    const u16 *star = 0, *ss = 0;
    while (*s) {
        if (*p == '*') { star = p++; ss = s; continue; }
        if (*p == '?' || sw_lower(*p) == sw_lower(*s)) { p++; s++; continue; }
        if (star) { p = star + 1; s = ++ss; continue; }
        return 0;
    }
    while (*p == '*') p++;
    return *p == 0;
}

int __stdcall PathMatchSpecW(const u16 *file, const u16 *spec)
{
    if (!file || !spec) return 0;
    return sw_match(file, spec);
}

int __stdcall PathMatchSpecA(const char *file, const char *spec)
{
    if (!file || !spec) return 0;
    for (;;) {
        unsigned char p = (unsigned char)*spec++;
        if (p == '*') {
            while (*spec == '*') spec++;
            if (!*spec) return 1;
            while (*file) { if (PathMatchSpecA(file, (const char *)spec)) return 1; file++; }
            return 0;
        }
        if (p == '?') {
            if (!*file) return 0;
            file++;
            continue;
        }
        if (p >= 'A' && p <= 'Z') p = (unsigned char)(p + 32);
        {
            unsigned char c = (unsigned char)*file++;
            if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
            if (p != c) return 0;
        }
        if (!p) return 1;
    }
}

int __stdcall PathIsRelativeW(const u16 *path)
{
    if (!path || !path[0]) return 1;
    if (path[0] == '\\' || path[0] == '/') return 0;
    if (path[0] && path[1] == ':') return 0;
    return 1;
}

u16 *__stdcall PathFindFileNameW(const u16 *path)
{
    u32 i, last = 0xffffffffu;
    if (!path) return 0;
    for (i = 0; path[i]; i++) {
        if (path[i] == '\\' || path[i] == '/' || path[i] == ':') last = i;
    }
    if (last == 0xffffffffu) return (u16 *)path;
    return (u16 *)(path + last + 1);
}

int __stdcall PathRemoveFileSpecW(u16 *path)
{
    u32 i, cut = 0xffffffffu;
    if (!path) return 0;
    for (i = 0; path[i]; i++) {
        if (path[i] == '\\' || path[i] == '/') cut = i;
    }
    if (cut == 0xffffffffu) return 0;
    /* Keep the root slash for "C:\file" / "\file" (cut at 2 or 0). */
    if (cut == 2 && path[1] == ':') cut = 3;
    else if (cut == 0) cut = 1;
    path[cut] = 0;
    return 1;
}

int __stdcall PathCombineW(u16 *dst, const u16 *dir, const u16 *file)
{
    u32 n = 0, i = 0;
    if (!dst) return 0;
    if (file && (file[0] == '\\' || file[0] == '/' || (file[0] && file[1] == ':'))) {
        /* absolute file replaces dir */
        while (file[i] && i < 259) { dst[i] = file[i]; i++; }
        dst[i] = 0;
        return 1;
    }
    if (dir) {
        while (dir[n] && n < 258) { dst[n] = dir[n]; n++; }
    }
    if (n && dst[n - 1] != '\\' && dst[n - 1] != '/' && n < 259) dst[n++] = '\\';
    if (file) {
        while (file[i] && n + i < 259) { dst[n + i] = file[i]; i++; }
    }
    dst[n + i] = 0;
    return 1;
}

int __stdcall PathAppendW(u16 *path, const u16 *more)
{
    u32 n, i = 0;
    if (!path || !more) return 0;
    n = sw_len(path);
    if (n && path[n - 1] != '\\' && path[n - 1] != '/' && n < 259) path[n++] = '\\';
    while (more[i] && n + i < 259) { path[n + i] = more[i]; i++; }
    path[n + i] = 0;
    return 1;
}

int __stdcall PathFileExistsW(const u16 *path)
{
    /* No KERNEL32 file APIs imported into this DLL yet. */
    (void)path;
    return 0;
}

int __stdcall PathIsDirectoryW(const u16 *path)
{
    (void)path;
    return 0;
}

int __stdcall PathIsFileSpecW(const u16 *path)
{
    if (!path) return 0;
    return !(path[0] == '\\' || (path[0] && path[1] == ':'));
}
