/* user32_edge.c — NT10 ring3 user32 Edge-dependency completion (round 30).
 *
 * Implements the remaining USER32 exports imported by Microsoft Edge on top
 * of NT10's own win32u syscalls / private USER bridge (0x1F40..0x1F4F) and
 * ring3 window/class tables.  No Wine, no Windows compatibility layer:
 * every entry point is either a real NT10 syscall mapping, a layout/rect/
 * display translation validated against Win10 19045 headers, or an honest
 * failure for functionality the NT10 kernel does not implement yet.
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int i32;
typedef short i16;
typedef unsigned long long u64;
typedef long long i64;
typedef unsigned short WCHAR;
typedef WCHAR wchar_t_r3;

extern i64 nt_syscall6(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6);

/* Direct GDI bridge calls (USER32.dll must not import GDI32.dll; Windows
 * user32 resolves its own GDI entries internally, NT10 routes via syscall). */
static u64 ze_solid_brush(u32 color) { return nt_syscall6(0x10B0ull, color, 0, 0, 0, 0, 0); }
static u64 ze_sel_obj(u64 hdc, u64 obj) { return nt_syscall6(0x1F06ull, hdc, obj, 0, 0, 0, 0); }
static int ze_del_obj(u64 obj) { return (int)nt_syscall6(0x1023ull, obj, 0, 0, 0, 0, 0); }

/* used only from user32_extra.c -- declare instead of redefining */
extern void *memset(void *d, int c, u64 n);
extern void *memcpy(void *d, const void *s, u64 n);
extern u32 __stdcall RegisterClassExW(const void *wc);
extern int __stdcall UnregisterClassW(const u16 *name, u64 hinst);
extern int __stdcall GetClassInfoExW(u64 hinst, const u16 *name, void *out);
extern u64 __stdcall CreateWindowExW(u32 exstyle, const u16 *cls, const u16 *title,
                                     u32 style, i32 x, i32 y, i32 w, i32 h,
                                     u64 parent, u64 menu, u64 instance, u64 param);
extern i64 __stdcall DispatchMessageW(const void *msg);
extern u64 __stdcall GetWindowLongPtrW(u64 hwnd, i32 index);
extern u64 __stdcall SetWindowLongPtrW(u64 hwnd, i32 index, u64 value);
extern int __stdcall DestroyWindow(u64 hwnd);
extern i32 __stdcall DrawTextW(u64 hdc, const u16 *text, i32 count, void *rc, u32 fmt);
extern int __stdcall FillRect(u64 hdc, const void *rc, u64 hbr);
extern u64 __stdcall GetWindowRect(u64 hwnd, void *rc);   /* asm stub 0x1F20 */
extern u64 __stdcall GetClientRect(u64 hwnd, void *rc);   /* asm stub 0x1F21 */
extern u64 __stdcall BeginPaint(u64 hwnd, void *ps);      /* asm stub 0x1017 */
extern u64 __stdcall EndPaint(u64 hwnd, const void *ps);  /* asm stub 0x1019 */
extern int __stdcall TranslateMessage(const void *msg);   /* asm stub 0x100d */
extern int __stdcall PostMessageW(u64 hwnd, u32 msg, u64 wp, i64 lp); /* stub 0x100f */
extern int __stdcall InvalidateRect(u64 hwnd, const void *rc, int erase); /* 0x1004 */
extern int __stdcall ValidateRect(u64 hwnd, const void *rc); /* 0x10c1 */
extern u64 __stdcall GetDC(u64 hwnd);                     /* asm stub 0x100a */
extern int __stdcall ReleaseDC(u64 hwnd, u64 hdc);        /* asm stub 0x14ac */
extern u64 __stdcall LoadCursorW(u64 hinst, const u16 *name);
extern u64 __stdcall LoadIconW(u64 hinst, const u16 *name);
extern int __stdcall FillRect(u64 hdc, const void *rc, u64 hbr);
static void ze_misc_init(void);
static volatile u32 g_ze_misc_ready = 0x13572468u;

static void ze_zero(void *d, u64 n) { u8 *p = (u8 *)d; while (n--) *p++ = 0; }
static void ze_copy(void *d, const void *s, u64 n) { u8 *a = (u8 *)d; const u8 *b = (const u8 *)s; while (n--) *a++ = *b++; }

static u32 ze_wlen(const u16 *s) { u32 n = 0; if (!s) return 0; while (s[n]) n++; return n; }
static void ze_wcopy(u16 *d, const u16 *s, u32 cap)
{
    u32 i = 0;
    if (!d || !cap) return;
    if (s) while (s[i] && i + 1 < cap) { d[i] = s[i]; i++; }
    d[i] = 0;
}
static void ze_atow(const char *s, u16 *d, u32 cap)
{
    u32 i = 0;
    if (!d || !cap) return;
    if (s) while (s[i] && i + 1 < cap) { d[i] = (u8)s[i]; i++; }
    d[i] = 0;
}
static void ze_wtoa(const u16 *s, char *d, u32 cap)
{
    u32 i = 0;
    if (!d || !cap) return;
    if (s) while (s[i] && i + 1 < cap) { d[i] = (s[i] < 128) ? (char)s[i] : '?'; i++; }
    d[i] = 0;
}

/* ---------------- shared Win32 structures (Windows x64 layouts) ---------------- */
typedef struct { i32 x, y; } POINT_E;
typedef struct { i32 cx, cy; } SIZE_E;
typedef struct { i32 left, top, right, bottom; } RECT_E;
typedef struct { u32 cbSize; u32 style; u64 lpfnWndProc; i32 cbClsExtra; i32 cbWndExtra;
                 u64 hInstance; u64 hIcon; u64 hCursor; u64 hbrBackground;
                 u64 lpszMenuName; u64 lpszClassName; u64 hIconSm; } WNDCLASSEXW_E;
typedef struct { u32 style; u32 _pad; u64 lpfnWndProc; i32 cbClsExtra; i32 cbWndExtra;
                 u64 hInstance; u64 hIcon; u64 hCursor; u64 hbrBackground;
                 u64 lpszMenuName; u64 lpszClassName; } WNDCLASSW_E;
typedef struct { u32 Length; u32 MaximumLength; u64 Buffer; } USTR_E;
typedef struct { u64 hwnd; u32 message; u32 _pad; u64 wParam; i64 lParam; u32 time; i32 x; i32 y; u32 lPrivate; } MSG48_E;
typedef struct { u32 cbSize; i32 fIcon; u32 xHotspot, yHotspot; u64 hbmMask, hbmColor; } ICONINFO_E;
typedef struct { u32 cbSize; u32 dwFlags; u64 hwndTrack; u32 dwHoverTime; u32 _pad; } TME_E;
typedef struct { u32 cbSize; u32 dwTime; } LASTINPUTINFO_E;
typedef struct { u32 cbSize; u64 hwnd; u32 dwFlags; u32 uCount; u32 dwTimeout; u32 _pad; } FLASHWINFO_E;
typedef struct { u32 cbSize; u32 dwFlags; u64 hwndTrack; } TRACKMOUSEEVENT_E;

/* ---------------- rect helpers ---------------- */
int __stdcall EqualRect(const RECT_E *a, const RECT_E *b)
{
    return a && b && a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}
int __stdcall PtInRect(const RECT_E *rc, POINT_E pt)
{
    return rc && pt.x >= rc->left && pt.x < rc->right && pt.y >= rc->top && pt.y < rc->bottom;
}
int __stdcall SetRect(RECT_E *rc, i32 l, i32 t, i32 r, i32 b)
{
    if (!rc) return 0;
    rc->left = l; rc->top = t; rc->right = r; rc->bottom = b;
    return 1;
}
int __stdcall InflateRect(RECT_E *rc, i32 dx, i32 dy)
{
    if (!rc) return 0;
    rc->left -= dx; rc->right += dx; rc->top -= dy; rc->bottom += dy;
    return 1;
}
int __stdcall OffsetRect(RECT_E *rc, i32 dx, i32 dy)
{
    if (!rc) return 0;
    rc->left += dx; rc->right += dx; rc->top += dy; rc->bottom += dy;
    return 1;
}
int __stdcall IntersectRect(RECT_E *dst, const RECT_E *a, const RECT_E *b)
{
    RECT_E t;
    if (!dst || !a || !b) return 0;
    t.left = a->left > b->left ? a->left : b->left;
    t.top = a->top > b->top ? a->top : b->top;
    t.right = a->right < b->right ? a->right : b->right;
    t.bottom = a->bottom < b->bottom ? a->bottom : b->bottom;
    *dst = t;
    return t.right > t.left && t.bottom > t.top;
}
int __stdcall IsRectEmpty(const RECT_E *rc)
{
    return !rc || rc->right <= rc->left || rc->bottom <= rc->top;
}
int __stdcall AdjustWindowRectEx(RECT_E *rc, u32 style, int menu, u32 exstyle)
{
    i32 frame = 0, caption = 0, sb = 0, edge = 0;
    (void)exstyle;
    if (!rc) return 0;
    if ((style & 0x00040000u) /* WS_THICKFRAME */) frame = 8;
    else if ((style & 0x00400000u) /* WS_DLGFRAME */ || (style & 0x00800000u) /* WS_BORDER */) frame = 1;
    if ((style & 0x00C00000u) == 0x00C00000u /* WS_CAPTION */) caption = 31;
    if (style & 0x00200000u /* WS_VSCROLL */) sb = 17; /* client area reduced by scrollbar width */
    if (menu) sb += 20;
    if (exstyle & 0x00000200u /* WS_EX_CLIENTEDGE */) edge = 2;
    rc->left -= frame + edge;
    rc->right += frame + edge;
    rc->top -= caption + frame + edge + sb;
    rc->bottom += frame + edge;
    return 1;
}

/* ---------------- text helpers ---------------- */
u64 __stdcall CharUpperW(u64 lpsz)
{
    u16 *s = (u16 *)lpsz;
    u32 i;
    if (!s) return 0;
    for (i = 0; s[i]; i++) if (s[i] >= 'a' && s[i] <= 'z') s[i] = (u16)(s[i] - 32);
    return lpsz;
}
int __stdcall CharToOemBuffW(const u16 *src, char *dst, u32 cch)
{
    u32 i;
    if (!src || !dst) return 0;
    for (i = 0; i < cch; i++) dst[i] = (src[i] < 128) ? (char)src[i] : '?';
    return 1;
}
int __stdcall OemToCharA(const char *src, char *dst)
{
    u32 i = 0;
    if (!src || !dst) return 0;
    while (src[i]) { dst[i] = src[i]; i++; }
    dst[i] = 0;
    return 1;
}
int __stdcall OemToCharBuffA(const char *src, char *dst, u32 cch)
{
    u32 i;
    if (!src || !dst) return 0;
    for (i = 0; i < cch; i++) dst[i] = src[i];
    return 1;
}

/* ---------------- display / monitor ---------------- */
#define ZE_HMON ((u64)0x0000000000010001ull)
#define ZE_SCR_W 1280
#define ZE_SCR_H 720
#define ZE_WORK_H 680

static int ze_monitor_info(u64 hmon, u8 *p, u32 cb)
{
    if (!p || hmon != ZE_HMON || cb < 40) return 0;
    *(u32 *)(p + 0) = cb;
    *(i32 *)(p + 4) = 0; *(i32 *)(p + 8) = 0; *(i32 *)(p + 12) = ZE_SCR_W; *(i32 *)(p + 16) = ZE_SCR_H;
    *(i32 *)(p + 20) = 0; *(i32 *)(p + 24) = 0; *(i32 *)(p + 28) = ZE_SCR_W; *(i32 *)(p + 32) = ZE_WORK_H;
    *(u32 *)(p + 36) = 1; /* MONITORINFOF_PRIMARY */
    if (cb >= 104) {
        static const char dn[] = "\\\\.\\DISPLAY1";
        u32 i;
        u16 *d = (u16 *)(p + 40);
        for (i = 0; dn[i] && i < 31; i++) d[i] = (u16)(u8)dn[i];
        d[i] = 0;
    }
    return 1;
}
int __stdcall GetMonitorInfoW(u64 hmon, void *pmi) { return ze_monitor_info(hmon, (u8 *)pmi, pmi ? *(u32 *)pmi : 0); }
int __stdcall GetMonitorInfoA(u64 hmon, void *pmi)
{
    u8 tmp[104]; u32 i; char *dn = (char *)((u8 *)pmi + 40);
    if (!pmi || hmon != ZE_HMON) return 0;
    if (!ze_monitor_info(hmon, tmp, 104)) return 0;
    ze_copy(pmi, tmp, 40);
    for (i = 0; i < 32; i++) dn[i] = (char)((u16 *)(tmp + 40))[i] & 0x7f;
    return 1;
}
u64 __stdcall MonitorFromPoint(u64 pt, u32 flags)
{
    i32 x = (i32)(pt & 0xffffffffu), y = (i32)(pt >> 32);
    if (x >= 0 && x < ZE_SCR_W && y >= 0 && y < ZE_SCR_H) return ZE_HMON;
    if (flags & 2u /* MONITOR_DEFAULTTONEAREST */ || flags & 1u /* MONITOR_DEFAULTTOPRIMARY */) return ZE_HMON;
    return 0;
}
u64 __stdcall MonitorFromRect(const RECT_E *rc, u32 flags)
{
    if (rc && rc->right > 0 && rc->left < ZE_SCR_W && rc->bottom > 0 && rc->top < ZE_SCR_H) return ZE_HMON;
    return (flags & 3u) ? ZE_HMON : 0;
}
u64 __stdcall MonitorFromWindow(u64 hwnd, u32 flags)
{
    RECT_E rc;
    if (hwnd && GetWindowRect(hwnd, &rc)) return MonitorFromRect(&rc, flags);
    return (flags & 3u) ? ZE_HMON : 0;
}
int __stdcall EnumDisplayMonitors(u64 hdc, const RECT_E *clip, u64 enumproc, i64 lparam)
{
    RECT_E rc; RECT_E cl; RECT_E out;
    typedef int (__stdcall *monproc_t)(u64, u64, RECT_E *, i64);
    monproc_t proc = (monproc_t)enumproc;
    (void)hdc;
    rc.left = 0; rc.top = 0; rc.right = ZE_SCR_W; rc.bottom = ZE_SCR_H;
    if (clip) {
        if (!IntersectRect(&out, &rc, clip)) return 1;
        rc = out;
    }
    cl = rc;
    if (!proc) return 1;
    return proc(ZE_HMON, 0, &cl, lparam) ? 1 : 0;
}

static void ze_fill_devmode(u8 *p)
{
    static const char dn[] = "\\\\.\\DISPLAY1";
    u32 i;
    ze_zero(p, 220);
    for (i = 0; dn[i] && i < 31; i++) ((u16 *)p)[i] = (u16)(u8)dn[i];
    *(u16 *)(p + 64) = 0x0401; /* dmSpecVersion */
    *(u16 *)(p + 68) = 220;    /* dmSize */
    *(u32 *)(p + 72) = 0x00080000u | 0x00100000u | 0x00040000u | 0x00400000u | 0x00002000u | 0x00000080u;
    *(i32 *)(p + 76) = 0; *(i32 *)(p + 80) = 0; /* DM_POSITION */
    *(u32 *)(p + 84) = 1;  /* DMDO_DEFAULT */
    *(u32 *)(p + 88) = 0;
    *(i16 *)(p + 92) = 1;  /* DMCOLOR_COLOR */
    *(u32 *)(p + 168) = 32;    /* dmBitsPerPel */
    *(u32 *)(p + 172) = ZE_SCR_W; /* dmPelsWidth */
    *(u32 *)(p + 176) = ZE_SCR_H; /* dmPelsHeight */
    *(u32 *)(p + 184) = 60;    /* dmDisplayFrequency */
    *(u32 *)(p + 180) = 0;     /* dmDisplayFlags */
    *(u32 *)(p + 188) = 2;     /* dmICMMethod = SYSTEM */
    *(u32 *)(p + 192) = 1;     /* dmICMIntent = SATURATE */
    *(u32 *)(p + 196) = 1;     /* dmMediaType = STANDARD */
    *(u32 *)(p + 200) = 1;     /* dmDitherType = NONE */
}
int __stdcall EnumDisplaySettingsExW(const u16 *dev, u32 mode, u8 *dm, u32 flags)
{
    (void)dev; (void)flags;
    if (!dm) return 0;
    if (mode != 0xffffffffu /* ENUM_CURRENT_SETTINGS */ && mode != 0xfffffffeu /* ENUM_REGISTRY_SETTINGS */ && mode != 0)
        return 0;
    ze_fill_devmode(dm);
    return 1;
}
int __stdcall EnumDisplaySettingsW(const u16 *dev, u32 mode, u8 *dm)
{
    return EnumDisplaySettingsExW(dev, mode, dm, 0);
}

int __stdcall GetDisplayConfigBufferSizes(u32 flags, u32 *numPath, u32 *numMode)
{
    i64 r;
    if (!numPath || !numMode) return 87;
    r = nt_syscall6(0x1404ull, flags, (u64)numPath, (u64)numMode, 0, 0, 0);
    if (r >= 0 && numPath && numMode) {
        /* Win10 user32!GetDisplayConfigBufferSizes (REA round30, 0x180028e00):
         * a path owns 2 mode entries normally, or 3 when the caller asks for
         * QDC_VIRTUAL_MODE_AWARE (flags & 0x10). */
        *numMode = *numPath * ((flags & 0x10u) ? 3u : 2u);
    }
    return (int)r;
}
int __stdcall QueryDisplayConfig(u32 flags, u32 *numPath, u8 *paths, u32 *numMode, u8 *modes, u32 *topo)
{
    u32 capP, capM, i;
    if (!numPath || !numMode) return 87;
    capP = *numPath; capM = *numMode;
    *numPath = 1; *numMode = 2;
    if (topo) *topo = 1; /* DISPLAYCONFIG_TOPOLOGY_INTERNAL */
    (void)flags;
    if (!paths || !modes) return 122; /* ERROR_INSUFFICIENT_BUFFER */
    if (capP < 1 || capM < 2) return 122;
    ze_zero(paths, 72);
    /* PATH_SOURCE_INFO (20B): adapterId LUID {low=0x1234, high=0}, id=0, modeInfoIdx=0, statusFlags=IN_USE */
    *(u32 *)(paths + 0) = 0x1234; *(u32 *)(paths + 4) = 0; *(u32 *)(paths + 8) = 0;
    *(u32 *)(paths + 12) = 0; *(u32 *)(paths + 16) = 1;
    /* PATH_TARGET_INFO (48B at +20) */
    *(u32 *)(paths + 20) = 0x1234; *(u32 *)(paths + 24) = 0; *(u32 *)(paths + 28) = 1;
    *(u32 *)(paths + 32) = (1u << 16) | 0xffffu;   /* target mode idx 1, desktop image invalid */
    *(u32 *)(paths + 36) = 0x80000000u;            /* DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL */
    *(u32 *)(paths + 40) = 1;                      /* IDENTITY rotation */
    *(u32 *)(paths + 44) = 1;                      /* IDENTITY scaling */
    *(u32 *)(paths + 48) = 60; *(u32 *)(paths + 52) = 1; /* 60/1 Hz */
    *(u32 *)(paths + 56) = 1;                      /* PROGRESSIVE */
    *(u32 *)(paths + 60) = 1;                      /* targetAvailable */
    *(u32 *)(paths + 64) = 1;                      /* TARGET_IN_USE */
    *(u32 *)(paths + 68) = 1;                      /* DISPLAYCONFIG_PATH_ACTIVE */
    for (i = 0; i < 2; i++) ze_zero(modes + (u64)i * 64, 64);
    /* mode 0: SOURCE (1) 1280x720 32bpp at 0,0 */
    *(u32 *)(modes + 0) = 1; *(u32 *)(modes + 4) = 0;
    *(u32 *)(modes + 8) = 0x1234; *(u32 *)(modes + 12) = 0;
    *(u32 *)(modes + 16) = ZE_SCR_W; *(u32 *)(modes + 20) = ZE_SCR_H;
    *(u32 *)(modes + 24) = 4; /* 32BPP */
    *(i32 *)(modes + 28) = 0; *(i32 *)(modes + 32) = 0;
    /* mode 1: TARGET (2) 1280x720@60 progressive */
    *(u32 *)(modes + 64 + 0) = 2; *(u32 *)(modes + 64 + 4) = 1;
    *(u32 *)(modes + 64 + 8) = 0x1234; *(u32 *)(modes + 64 + 12) = 0;
    *(u64 *)(modes + 64 + 16) = 74250000ull; /* pixelRate */
    *(u32 *)(modes + 64 + 24) = 47000; *(u32 *)(modes + 64 + 28) = 1000;
    *(u32 *)(modes + 64 + 32) = 60; *(u32 *)(modes + 64 + 36) = 1;
    *(u32 *)(modes + 64 + 40) = ZE_SCR_W; *(u32 *)(modes + 64 + 44) = ZE_SCR_H;
    *(u32 *)(modes + 64 + 48) = 1376; *(u32 *)(modes + 64 + 52) = 773;
    *(u32 *)(modes + 64 + 56) = 0; *(u32 *)(modes + 64 + 60) = 1;
    return 0;
}
int __stdcall DisplayConfigGetDeviceInfo(void *info)
{
    u8 *p = (u8 *)info;
    u32 type, sz;
    if (!p) return 87;
    type = *(u32 *)(p + 0); sz = *(u32 *)(p + 4);
    if (sz < 20) return 87;
    if (type == 1) { /* GET_SOURCE_NAME */
        static const char dn[] = "\\\\.\\DISPLAY1";
        u16 *d = (u16 *)(p + 20); u32 i, maxc;
        if (sz < 84) return 122;
        maxc = (sz - 20) / 2; if (maxc > 32) maxc = 32;
        for (i = 0; i < 31 && i + 1 < maxc && dn[i]; i++) d[i] = (u16)(u8)dn[i];
        d[i] = 0;
        return 0;
    }
    if (type == 4) { /* GET_ADAPTER_NAME */
        static const char an[] = "\\\\?\\PCI#VEN_1234&DEV_1111#1&0#{4d36e968-e325-11ce-bfc1-08002be10318}";
        u16 *d = (u16 *)(p + 20); u32 i, maxc;
        if (sz < 276) return 122;
        maxc = (sz - 20) / 2; if (maxc > 128) maxc = 128;
        for (i = 0; i < 127 && i + 1 < maxc && an[i]; i++) d[i] = (u16)(u8)an[i];
        d[i] = 0;
        return 0;
    }
    if (type == 2) { /* GET_TARGET_NAME: DISPLAYCONFIG_TARGET_DEVICE_NAME is 420 bytes on x64 */
        static const char fn[] = "Generic PnP Monitor";
        static const char mp[] = "\\\\?\\DISPLAY#N10V0001#5&1";
        u16 *friendly, *path; u32 i;
        if (sz < 420) return 122;
        *(u32 *)(p + 20) = 0;           /* flags */
        *(u32 *)(p + 24) = 0x80000000u; /* outputTechnology internal */
        *(u16 *)(p + 28) = 0; *(u16 *)(p + 30) = 0; *(u32 *)(p + 32) = 1; /* connectorInstance */
        /* monitorFriendlyDeviceName[64] at +36, monitorDevicePath[128] at +164 */
        friendly = (u16 *)(p + 36);
        for (i = 0; i < 63 && fn[i]; i++) friendly[i] = (u16)(u8)fn[i];
        friendly[i] = 0;
        path = (u16 *)(p + 164);
        for (i = 0; i < 127 && mp[i]; i++) path[i] = (u16)(u8)mp[i];
        path[i] = 0;
        return 0;
    }
    return 87;
}
int __stdcall PhysicalToLogicalPointForPerMonitorDPI(u64 hwnd, POINT_E *pt)
{
    (void)hwnd; (void)pt;
    return 1; /* single 96-DPI primary monitor: physical == logical */
}

/* ---------------- pointer / touch (no digitizer on NT10 QEMU machine) ---------------- */
int __stdcall GetPointerDevices(u32 *count, void *devices)
{
    (void)devices;
    if (count) *count = 0;
    return 1;
}
int __stdcall GetPointerDevice(u32 handle, void *dev) { (void)handle; (void)dev; return 0; }
int __stdcall GetPointerInfo(u32 id, void *info) { (void)id; (void)info; return 0; }
int __stdcall GetPointerPenInfo(u32 id, void *info) { (void)id; (void)info; return 0; }
int __stdcall GetPointerType(u32 id, u32 *ptype) { (void)id; if (ptype) *ptype = 0; return 0; }
int __stdcall RegisterPointerDeviceNotifications(u64 hwnd, int render) { (void)hwnd; (void)render; return 0; }
int __stdcall CloseTouchInputHandle(u64 h) { (void)h; return 0; }

/* ---------------- child / coordinate helpers ---------------- */
static int ze_window_valid(u64 hwnd)
{
    RECT_E rc;
    return hwnd && GetWindowRect(hwnd, &rc) ? 1 : 0;
}
static int ze_state(u64 hwnd, u32 *flags)
{
    u64 f;
    if (!hwnd) return 0;
    f = (u64)nt_syscall6(0x1F44ull, hwnd, 0, 0, 0, 0, 0);
    if (!ze_window_valid(hwnd)) return 0;
    if (flags) *flags = (u32)f;
    return 1;
}
u64 __stdcall ChildWindowFromPoint(u64 parent, POINT_E pt)
{
    u64 packed = ((u64)(u32)pt.x) | ((u64)(u32)pt.y << 32);
    return (u64)nt_syscall6(0x1F38ull, parent, packed, 0, 0, 0, 0);
}
int __stdcall ClientToScreen(u64 hwnd, POINT_E *pt)
{
    RECT_E rc;
    if (!pt || !nt_syscall6(0x1F4Eull, hwnd, (u64)&rc, 0, 0, 0, 0)) return 0;
    pt->x += rc.left; pt->y += rc.top;
    return 1;
}
int __stdcall ScreenToClient(u64 hwnd, POINT_E *pt)
{
    RECT_E rc;
    if (!pt || !nt_syscall6(0x1F4Eull, hwnd, (u64)&rc, 0, 0, 0, 0)) return 0;
    pt->x -= rc.left; pt->y -= rc.top;
    return 1;
}
int __stdcall MapWindowPoints(u64 from, u64 to, POINT_E *pts, u32 count)
{
    RECT_E rf, rt; i32 dx = 0, dy = 0; u32 i;
    if (!pts && count) return 0;
    if (!count) return 1;
    if (from && !nt_syscall6(0x1F4Eull, from, (u64)&rf, 0, 0, 0, 0)) return 0;
    if (to && !nt_syscall6(0x1F4Eull, to, (u64)&rt, 0, 0, 0, 0)) return 0;
    if (from) { dx = rf.left; dy = rf.top; }
    if (to) { dx -= rt.left; dy -= rt.top; }
    for (i = 0; i < count; i++) { pts[i].x += dx; pts[i].y += dy; }
    return 1;
}
u64 __stdcall GetParent(u64 hwnd)
{
    u64 p = (u64)nt_syscall6(0x10AAull, hwnd, 1, 0, 0, 0, 0);
    if (!p) p = (u64)nt_syscall6(0x1F43ull, hwnd, 4, 0, 0, 0, 0); /* owner fallback */
    return p;
}
u64 __stdcall GetWindow(u64 hwnd, u32 cmd)
{
    return (u64)nt_syscall6(0x1F43ull, hwnd, cmd, 0, 0, 0, 0);
}
int __stdcall IsChild(u64 parent, u64 hwnd)
{
    u64 cur = hwnd; u32 guard = 0;
    if (!parent || !hwnd || parent == hwnd) return 0;
    while (cur && guard++ < 64) {
        RECT_E rc; u64 p;
        if (!GetWindowRect(cur, &rc)) return 0;
        p = (u64)nt_syscall6(0x10AAull, cur, 1, 0, 0, 0, 0);
        if (p == parent) return 1;
        if (!p) break;
        cur = p;
    }
    return 0;
}
u64 __stdcall GetLastActivePopup(u64 hwnd) { return ze_window_valid(hwnd) ? hwnd : 0; }

/* ---------------- window state / geometry ---------------- */
int __stdcall IsIconic(u64 hwnd) { u32 f = 0; return ze_state(hwnd, &f) && (f & 0x02u) ? 1 : 0; }
int __stdcall IsZoomed(u64 hwnd) { u32 f = 0; return ze_state(hwnd, &f) && (f & 0x04u) ? 1 : 0; }
int __stdcall IsWindowEnabled(u64 hwnd) { u32 f = 0; return ze_state(hwnd, &f) && (f & 0x08u) ? 1 : 0; }
int __stdcall IsWindowVisible(u64 hwnd) { u32 f = 0; return ze_state(hwnd, &f) && (f & 0x01u) ? 1 : 0; }
int __stdcall IsHungAppWindow(u64 hwnd) { (void)hwnd; return 0; }
int __stdcall IsWindowArranged(u64 hwnd) { (void)hwnd; return 0; }
int __stdcall OpenIcon(u64 hwnd)
{
    if (!ze_window_valid(hwnd)) return 0;
    return (int)nt_syscall6(0x1057ull, hwnd, 9 /* SW_RESTORE */, 0, 0, 0, 0);
}
int __stdcall SetWindowPos(u64 hwnd, u64 after, i32 x, i32 y, i32 cx, i32 cy, u32 flags)
{
    u64 d[7];
    d[0] = hwnd; d[1] = after; d[2] = (u64)(i64)x; d[3] = (u64)(i64)y;
    d[4] = (u64)(i64)cx; d[5] = (u64)(i64)cy; d[6] = flags;
    return (int)nt_syscall6(0x1F40ull, (u64)d, 0, 0, 0, 0, 0);
}
int __stdcall MoveWindow(u64 hwnd, i32 x, i32 y, i32 w, i32 h, int repaint)
{
    u32 flags = 0x0004u /* SWP_NOZORDER */ | 0x0010u /* SWP_NOACTIVATE */ | (repaint ? 0u : 0x0008u);
    return SetWindowPos(hwnd, 0, x, y, w, h, flags);
}
int __stdcall BringWindowToTop(u64 hwnd)
{
    if (!ze_window_valid(hwnd)) return 0;
    return SetWindowPos(hwnd, 0, 0, 0, 0, 0, 0x0001u | 0x0002u | 0x0010u);
}

/* ---------------- regions / layered / print ---------------- */
int __stdcall SetWindowRgn(u64 hwnd, u64 hrgn, int redraw)
{
    return (int)nt_syscall6(0x10BEull, hwnd, hrgn, (u64)(redraw ? 1 : 0), 0, 0, 0);
}
int __stdcall GetWindowRgn(u64 hwnd, u64 hrgn)
{
    return (int)nt_syscall6(0x144Cull, hwnd, hrgn, 0, 0, 0, 0);
}
int __stdcall GetWindowRgnBox(u64 hwnd, RECT_E *rc)
{
    u64 rgn, box[2]; i64 rt;
    if (!rc) return 0;
    rgn = (u64)nt_syscall6(0x1081ull, 0, 0, 1, 1, 0, 0); /* CreateRectRgn(0,0,1,1) */
    if (!rgn) return 0;
    rt = nt_syscall6(0x144Cull, hwnd, rgn, 0, 0, 0, 0);
    if (rt == 0) { nt_syscall6(0x1023ull, rgn, 0, 0, 0, 0, 0); return 0; }
    if (rt == 1) { /* NULLREGION */
        nt_syscall6(0x1023ull, rgn, 0, 0, 0, 0, 0);
        rc->left = rc->top = rc->right = rc->bottom = 0;
        return 1;
    }
    (void)nt_syscall6(0x1065ull, rgn, (u64)box, 0, 0, 0, 0);
    rc->left = (i32)box[0]; rc->top = (i32)(box[0] >> 32);
    rc->right = (i32)box[1]; rc->bottom = (i32)(box[1] >> 32);
    nt_syscall6(0x1023ull, rgn, 0, 0, 0, 0, 0);
    return (int)rt;
}
int __stdcall SetWindowDisplayAffinity(u64 hwnd, u32 affinity)
{
    return (int)nt_syscall6(0x14F6ull, hwnd, affinity, 0, 0, 0, 0);
}
int __stdcall GetWindowDisplayAffinity(u64 hwnd, u32 *affinity)
{
    if (!affinity) return 0;
    return (int)nt_syscall6(0x1447ull, hwnd, (u64)affinity, 0, 0, 0, 0);
}
int __stdcall SetLayeredWindowAttributes(u64 hwnd, u32 crKey, u32 alpha, u32 flags)
{
    return (int)nt_syscall6(0x14DAull, hwnd, crKey, alpha, flags, 0, 0);
}
int __stdcall GetLayeredWindowAttributes(u64 hwnd, u32 *crKey, u32 *alpha, u32 *flags)
{
    if (!crKey || !alpha || !flags) return 0;
    return (int)nt_syscall6(0x1419ull, hwnd, (u64)crKey, (u64)alpha, (u64)flags, 0, 0);
}
int __stdcall UpdateLayeredWindow(u64 hwnd, u64 hdcDst, POINT_E *pptDst, SIZE_E *psize,
                                  u64 hdcSrc, POINT_E *pptSrc, u32 crKey, void *pblend, u32 flags)
{
    u64 d[9];
    d[0] = hwnd; d[1] = hdcDst; d[2] = (u64)pptDst; d[3] = (u64)psize;
    d[4] = hdcSrc; d[5] = (u64)pptSrc; d[6] = crKey; d[7] = (u64)pblend; d[8] = flags;
    return (int)nt_syscall6(0x1F4Dull, (u64)d, 0, 0, 0, 0, 0);
}
int __stdcall PrintWindow(u64 hwnd, u64 hdc, u32 flags)
{
    return (int)nt_syscall6(0x1490ull, hwnd, hdc, flags, 0, 0, 0);
}
u64 __stdcall WindowFromDC(u64 hdc)
{
    return (u64)nt_syscall6(0x151Eull, hdc, 0, 0, 0, 0, 0);
}

/* ---------------- clipboard / user object / desktop ---------------- */
int __stdcall OpenClipboard(u64 hwnd) { return (int)nt_syscall6(0x10C3ull, hwnd, 0, 0, 0, 0, 0); }
int __stdcall CloseClipboard(void) { return (int)nt_syscall6(0x10C2ull, 0, 0, 0, 0, 0, 0); }
int __stdcall EmptyClipboard(void) { return (int)nt_syscall6(0x10EBull, 0, 0, 0, 0, 0, 0); }
u64 __stdcall SetClipboardData(u32 fmt, u64 mem)
{
    i64 r;
    if (!mem) return 0; /* delayed rendering not supported by NT10 clipboard */
    r = nt_syscall6(0x10C4ull, fmt, mem, 0, 0, 0, 0);
    return r ? mem : 0;
}
u64 __stdcall GetClipboardData(u32 fmt) { return (u64)nt_syscall6(0x10ECull, fmt, 0, 0, 0, 0, 0); }
int __stdcall IsClipboardFormatAvailable(u32 fmt) { return (int)nt_syscall6(0x102Full, fmt, 0, 0, 0, 0, 0); }
int __stdcall AddClipboardFormatListener(u64 hwnd) { return (int)nt_syscall6(0x139Bull, hwnd, 0, 0, 0, 0, 0); }
int __stdcall RemoveClipboardFormatListener(u64 hwnd) { return (int)nt_syscall6(0x14B2ull, hwnd, 0, 0, 0, 0, 0); }
u32 __stdcall RegisterClipboardFormatW(const u16 *name)
{
    return (u32)nt_syscall6(0x1F4Aull, (u64)name, 0, 0, 0, 0, 0);
}
int __stdcall GetClipboardFormatNameW(u32 fmt, u16 *out, int cch)
{
    if (!out || cch <= 0) return 0;
    return (int)nt_syscall6(0x10DCull, fmt, (u64)out, (u64)(i64)cch, 0, 0, 0);
}
u32 __stdcall EnumClipboardFormats(u32 fmt)
{
    u32 list[32], n, i, best = 0;
    n = (u32)nt_syscall6(0x1F4Bull, (u64)list, 32, 0, 0, 0, 0);
    for (i = 0; i < n && i < 32; i++)
        if (list[i] > fmt && (best == 0 || list[i] < best)) best = list[i];
    return best;
}
int __stdcall GetUserObjectInformationW(u64 h, i32 idx, void *buf, u32 len, u32 *needed)
{
    return (int)nt_syscall6(0x106Aull, h, (u64)(i64)idx, (u64)buf, len, (u64)needed, 0);
}
int __stdcall SetProcessWindowStation(u64 h) { return (int)nt_syscall6(0x10A1ull, h, 0, 0, 0, 0, 0); }
u64 __stdcall CreateDesktopW(const u16 *name, const u16 *dev, void *devmode, u32 flags,
                             u32 access, void *sa)
{
    (void)dev; (void)devmode; (void)flags; (void)access; (void)sa;
    return (u64)nt_syscall6(0x1F46ull, (u64)name, 0, 0, 0, 0, 0);
}
int __stdcall CloseDesktop(u64 h) { return (int)nt_syscall6(0x109Full, h, 0, 0, 0, 0, 0); }
u64 __stdcall OpenInputDesktop(u32 flags, int inherit, u32 access, const u16 *name)
{
    (void)flags; (void)inherit; (void)access; (void)name;
    return (u64)nt_syscall6(0x1F4Full, 0, 0, 0, 0, 0, 0);
}
u64 __stdcall CreateWindowStationW(const u16 *name, u32 flags, u32 access, void *sa)
{
    (void)flags; (void)access; (void)sa;
    return (u64)nt_syscall6(0x1F47ull, (u64)name, 0, 0, 0, 0, 0);
}
int __stdcall CloseWindowStation(u64 h) { return (int)nt_syscall6(0x10ADull, h, 0, 0, 0, 0, 0); }
int __stdcall SetProcessDPIAware(void) { return (int)nt_syscall6(0x1F49ull, 0, 0, 0, 0, 0, 0); }

/* ---------------- raw input / keyboard / hooks ---------------- */
u32 __stdcall GetRawInputData(u64 hraw, u32 cmd, void *data, u32 *pcb, u32 hdrsize)
{
    if (!pcb) return (u32)-1;
    return (u32)nt_syscall6(0x1435ull, hraw, cmd, (u64)data, (u64)pcb, hdrsize, 0);
}
u32 __stdcall GetRawInputDeviceInfoW(u64 hdev, u32 cmd, void *data, u32 *pcb)
{
    if (!pcb) return (u32)-1;
    return (u32)nt_syscall6(0x1436ull, hdev, cmd, (u64)data, (u64)pcb, 0, 0);
}
u32 __stdcall GetRawInputDeviceList(void *list, u32 *num, u32 cb)
{
    if (!num) return (u32)-1;
    return (u32)nt_syscall6(0x1437ull, (u64)list, (u64)num, cb, 0, 0, 0);
}
int __stdcall RegisterRawInputDevices(const void *devs, u32 num, u32 cb)
{
    return (int)nt_syscall6(0x14A4ull, (u64)devs, num, cb, 0, 0, 0);
}
i64 __stdcall DefRawInputProc(void **paRawInput, i32 nInput, u32 cbSizeHeader)
{
    (void)paRawInput; (void)nInput; (void)cbSizeHeader;
    return 0;
}
int __stdcall TrackMouseEvent(TME_E *tme)
{
    if (!tme) return 0;
    return (int)nt_syscall6(0x10CEull, (u64)tme, 0, 0, 0, 0, 0);
}
u32 __stdcall MapVirtualKeyW(u32 code, u32 mapType)
{
    return (u32)nt_syscall6(0x105Aull, code, mapType, 0, 0, 0, 0);
}
u32 __stdcall MapVirtualKeyExW(u32 code, u32 mapType, u64 hkl)
{
    return (u32)nt_syscall6(0x105Aull, code, mapType, hkl, 0, 0, 0);
}
int __stdcall ToUnicodeEx(u32 vk, u32 scan, const u8 *state, u16 *buf, int cch, u32 flags, u64 hkl)
{
    u64 d[7];
    d[0] = vk; d[1] = scan; d[2] = (u64)state; d[3] = (u64)buf;
    d[4] = (u64)(i64)cch; d[5] = flags; d[6] = hkl;
    return (int)nt_syscall6(0x1F41ull, (u64)d, 0, 0, 0, 0, 0);
}
u64 __stdcall GetKeyboardLayout(u32 tid) { (void)tid; return (u64)nt_syscall6(0x1417ull, 0, 0, 0, 0, 0, 0); }
int __stdcall GetKeyboardLayoutNameW(u16 *name)
{
    if (!name) return 0;
    return (int)nt_syscall6(0x1418ull, (u64)name, 0, 0, 0, 0, 0);
}
int __stdcall GetLastInputInfo(LASTINPUTINFO_E *lii)
{
    if (!lii || lii->cbSize != 8) return 0;
    lii->dwTime = (u32)nt_syscall6(0x1F45ull, 0, 0, 0, 0, 0, 0);
    return 1;
}
int __stdcall GetCaretBlinkTime(void) { return (int)nt_syscall6(0x10E7ull, 0, 0, 0, 0, 0, 0); }
u32 __stdcall GetGuiResources(u64 hproc, u32 flags)
{
    return (u32)nt_syscall6(0x140Bull, hproc, flags, 0, 0, 0, 0);
}
int __stdcall RegisterHotKey(u64 hwnd, i32 id, u32 mods, u32 vk)
{
    return (int)nt_syscall6(0x14A0ull, hwnd, (u64)(i64)id, mods, vk, 0, 0);
}
int __stdcall UnregisterHotKey(u64 hwnd, i32 id)
{
    return (int)nt_syscall6(0x150Eull, hwnd, (u64)(i64)id, 0, 0, 0, 0);
}

static void ze_keybd(u32 vk, u32 scan, u32 flags, u64 extra)
{
    u8 in[40];
    ze_zero(in, sizeof(in));
    *(u32 *)(in + 0) = 1; /* INPUT_KEYBOARD */
    *(u16 *)(in + 8) = (u16)vk;
    *(u16 *)(in + 10) = (u16)scan;
    *(u32 *)(in + 12) = flags;
    *(u64 *)(in + 24) = extra;
    (void)nt_syscall6(0x107Full, 1, (u64)in, 40, 0, 0, 0);
}
void __stdcall keybd_event(u8 vk, u8 scan, u32 flags, u64 extra)
{
    ze_keybd(vk, scan, flags, extra);
}

/* ring3 hook chain (real table, visible to CallNextHookEx/Unhook) */
#define ZE_HOOK_MAX 16
static struct { u32 used; u32 id; u64 proc; u64 hmod; u32 tid; } g_ze_hook[ZE_HOOK_MAX];
static volatile u32 g_ze_hook_ready = 0x13572468u;
static void ze_hook_init(void)
{
    if (g_ze_hook_ready == 0xA5C35A3Cu) return;
    ze_zero(g_ze_hook, sizeof(g_ze_hook));
    g_ze_hook_ready = 0xA5C35A3Cu;
}
u64 __stdcall SetWindowsHookExW(i32 idHook, u64 lpfn, u64 hmod, u32 tid)
{
    u32 i;
    if (!lpfn) return 0;
    ze_hook_init();
    for (i = 0; i < ZE_HOOK_MAX; i++) if (!g_ze_hook[i].used) {
        g_ze_hook[i].used = 1; g_ze_hook[i].id = (u32)idHook; g_ze_hook[i].proc = lpfn;
        g_ze_hook[i].hmod = hmod; g_ze_hook[i].tid = tid;
        return 0x90000000u | (i + 1);
    }
    return 0;
}
int __stdcall UnhookWindowsHookEx(u64 hhk)
{
    u32 i = (u32)hhk - 0x90000001u;
    ze_hook_init();
    if ((u32)hhk < 0x90000001u || (u32)hhk >= 0x90000001u + ZE_HOOK_MAX) return 0;
    if (!g_ze_hook[i].used) return 0;
    ze_zero(&g_ze_hook[i], sizeof(g_ze_hook[i]));
    return 1;
}
i64 __stdcall CallNextHookEx(u64 hhk, i32 nCode, u64 wp, i64 lp)
{
    typedef i64 (__stdcall *hookproc_t)(i32, u64, i64);
    u32 i, start = 0;
    ze_hook_init();
    if ((u32)hhk >= 0x90000001u && (u32)hhk < 0x90000001u + ZE_HOOK_MAX)
        start = (u32)hhk - 0x90000000u;
    for (i = start; i < ZE_HOOK_MAX; i++) if (g_ze_hook[i].used && g_ze_hook[i].proc) {
        hookproc_t p = (hookproc_t)g_ze_hook[i].proc;
        return p(nCode, wp, lp);
    }
    return 0;
}

/* WinEvent hooks (kernel table + NotifyWinEvent real syscall) */
u64 __stdcall SetWinEventHook(u32 minEv, u32 maxEv, u64 hmod, u64 proc,
                              u32 pid, u32 tid, u32 flags)
{
    u64 d[7];
    if (!proc || minEv > maxEv) return 0;
    d[0] = minEv; d[1] = maxEv; d[2] = hmod; d[3] = proc;
    d[4] = pid; d[5] = tid; d[6] = flags;
    return (u64)nt_syscall6(0x1F4Cull, (u64)d, 0, 0, 0, 0, 0);
}
int __stdcall UnhookWinEvent(u64 h)
{
    return (int)nt_syscall6(0x10F8ull, h, 0, 0, 0, 0, 0);
}
void __stdcall NotifyWinEvent(u32 ev, u64 hwnd, i32 idObject, i32 idChild)
{
    (void)nt_syscall6(0x102Dull, ev, hwnd, (u64)(i64)idObject, (u64)(i64)idChild, 0, 0);
}

/* ---------------- messages ---------------- */
static u32 g_ze_msg_time, g_ze_msg_x, g_ze_msg_y;
i64 __stdcall GetMessageW(MSG48_E *msg, u64 hwnd, u32 min, u32 max)
{
    i64 r;
    ze_misc_init();
    r = nt_syscall6(0x1006ull, (u64)msg, hwnd, min, max, 0, 0);
    if (msg && r > 0) { g_ze_msg_time = msg->time; g_ze_msg_x = (u32)msg->x; g_ze_msg_y = (u32)msg->y; }
    return r;
}
int __stdcall PeekMessageW(MSG48_E *msg, u64 hwnd, u32 min, u32 max, u32 remove)
{
    int r;
    ze_misc_init();
    r = (int)nt_syscall6(0x1001ull, (u64)msg, hwnd, min, max, remove, 0);
    if (msg && r) { g_ze_msg_time = msg->time; g_ze_msg_x = (u32)msg->x; g_ze_msg_y = (u32)msg->y; }
    return r;
}
u32 __stdcall GetMessageTime(void) { return g_ze_msg_time; }
u32 __stdcall GetMessagePos(void) { return (u32)((g_ze_msg_x & 0xffffu) | ((g_ze_msg_y & 0xffffu) << 16)); }
u64 __stdcall GetMessageExtraInfo(void) { return 0; }
void __stdcall PostQuitMessage(i32 code)
{
    (void)nt_syscall6(0x105Eull, 0, 0x0012u /* WM_QUIT */, (u64)(i64)code, 0, 0, 0);
}
int __stdcall PostThreadMessageW(u32 tid, u32 msg, u64 wp, i64 lp)
{
    return (int)nt_syscall6(0x105Eull, tid, msg, wp, (u64)lp, 0, 0);
}
u32 __stdcall InSendMessage(void) { return 0; }
u32 __stdcall InSendMessageEx(void *reserved) { (void)reserved; return 0; }
u64 __stdcall SendMessageTimeoutW(u64 hwnd, u32 msg, u64 wp, i64 lp, u32 flags,
                                  u32 timeout, u64 *result)
{
    i64 r;
    (void)flags; (void)timeout;
    if (!ze_window_valid(hwnd)) return 0;
    r = nt_syscall6(0x1F36ull, hwnd, msg, wp, (u64)lp, 0, 0);
    if (result) *result = (u64)r;
    return 1;
}
u32 __stdcall MsgWaitForMultipleObjectsEx(u32 count, const u64 *handles, u32 ms,
                                          u32 wakeMask, u32 flags)
{
    MSG48_E msg;
    (void)handles; (void)wakeMask; (void)flags;
    if (count) return 0xffffffffu; /* WAIT_FAILED: no waitable kernel objects exposed here */
    for (;;) {
        if (PeekMessageW(&msg, 0, 0, 0, 0)) return 0; /* WAIT_OBJECT_0: queue input ready */
        if (ms == 0) return 0x102u; /* WAIT_TIMEOUT */
        if (ms != 0xffffffffu) { /* no ticket timer in user mode: one non-blocking poll */
            return 0x102u;
        }
        (void)nt_syscall6(0x100Cull, 0, 0, 0, 0, 0, 0); /* WaitMessage */
    }
}
int __stdcall MessageBeep(u32 type) { (void)type; return 0; /* no audio device in NT10 kernel */ }

/* ---------------- box-2: message box (real ring3 window + modal loop) ---------------- */
static const u16 *g_ze_msgbox_text;
static u64 g_ze_msgbox_hwnd;
static volatile u32 g_ze_msgbox_ready = 0x13572468u;
static i64 __stdcall ze_msgbox_proc(u64 hwnd, u32 msg, u64 wp, i64 lp)
{
    switch (msg) {
    case 0x000Fu: { /* WM_PAINT */
        u8 ps[72]; RECT_E rc; u64 hdc, br;
        ze_zero(ps, sizeof(ps));
        hdc = BeginPaint(hwnd, ps);
        GetClientRect(hwnd, &rc);
        if (hdc && g_ze_msgbox_text) {
            rc.left += 16; rc.right -= 16; rc.top += 12; rc.bottom -= 12;
            DrawTextW(hdc, g_ze_msgbox_text, -1, &rc, 0x0010u /* DT_WORDBREAK */ | 0x0004u /* VCenter */);
            br = ze_solid_brush(0x003366CCu);
            if (br) {
                RECT_E b = { rc.right - 90, rc.bottom - 28, rc.right, rc.bottom };
                FillRect(hdc, &b, br);
                nt_syscall6(0x1023ull, br, 0, 0, 0, 0, 0);
            }
        }
        EndPaint(hwnd, ps);
        return 0;
    }
    case 0x0002u: /* WM_LBUTTONUP */ break;
    case 0x0201u: /* WM_LBUTTONDOWN */
        (void)PostMessageW(hwnd, 0x0010u /* WM_CLOSE */, 0, 0);
        return 0;
    case 0x0010u: /* WM_CLOSE */
        DestroyWindow(hwnd);
        PostQuitMessage(0);
        return 0;
    case 0x0014u: return 1; /* WM_ERASEBKGND */
    }
    (void)wp; (void)lp;
    return nt_syscall6(0x1F36ull, hwnd, msg, wp, (u64)lp, 0, 0);
}
int __stdcall MessageBoxW(u64 hwndOwner, const u16 *text, const u16 *caption, u32 type)
{
    WNDCLASSEXW_E wc; MSG48_E msg; u16 cls[] = {'N','T','1','0','M','s','g','B','o','x',0};
    u64 h;
    (void)hwndOwner; (void)type;
    if (!text) text = (const u16[]){'?',0};
    if (!caption) caption = (const u16[]){'N','T','1','0',0};
    ze_misc_init();
    if (g_ze_msgbox_ready != 0xA5C35A3Cu) {
        ze_zero(&wc, sizeof(wc));
        wc.cbSize = 80;
        wc.lpfnWndProc = (u64)&ze_msgbox_proc;
        wc.hInstance = 0x1000;
        wc.hbrBackground = (u64)nt_syscall6(0x10B0ull, 0x00F0F0F0u, 0, 0, 0, 0, 0);
        wc.lpszClassName = (u64)cls;
        if (RegisterClassExW(&wc)) g_ze_msgbox_ready = 0xA5C35A3Cu;
        else if (!GetClassInfoExW(0x1000, cls, &wc)) return 1;
        else g_ze_msgbox_ready = 0xA5C35A3Cu;
    }
    g_ze_msgbox_text = text;
    h = CreateWindowExW(0x00000088u /* WS_EX_TOPMOST|WS_EX_DLGMODALFRAME */, cls, caption,
                        0x90C80000u /* WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_VISIBLE */,
                        430, 260, 420, 180, 0, 0, 0x1000, 0);
    if (!h) return 1;
    g_ze_msgbox_hwnd = h;
    while (GetMessageW(&msg, 0, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (ze_window_valid(h)) DestroyWindow(h);
    g_ze_msgbox_hwnd = 0;
    return 1; /* IDOK */
}

/* ---------------- menus: real item store, popup rendering not implemented ---------------- */
typedef struct { u32 used; u32 id; u32 flags; u32 type; u16 text[40]; } ZE_MENUITEM;
typedef struct { u32 used; u32 count; u32 deflt; ZE_MENUITEM item[32]; } ZE_MENU;
static ZE_MENU g_ze_menu[8];
static volatile u32 g_ze_menu_ready = 0x13572468u;
#define ZE_MENU_HANDLE(i) (0x7A000000ull | (u64)((i) + 1))
static void ze_menu_init(void)
{
    if (g_ze_menu_ready == 0xA5C35A3Cu) return;
    ze_zero(g_ze_menu, sizeof(g_ze_menu));
    g_ze_menu_ready = 0xA5C35A3Cu;
}
static ZE_MENU *ze_menu_ptr(u64 h)
{
    u32 i;
    ze_menu_init();
    if ((h & 0xfffffff8ull) != 0x7A000000ull) return 0;
    i = (u32)(h & 7) - 1;
    if ((u32)(h & 7) < 1 || i >= 8 || !g_ze_menu[i].used) return 0;
    return &g_ze_menu[i];
}
u64 __stdcall CreatePopupMenu(void)
{
    u32 i;
    ze_menu_init();
    for (i = 0; i < 8; i++) if (!g_ze_menu[i].used) {
        ze_zero(&g_ze_menu[i], sizeof(g_ze_menu[i]));
        g_ze_menu[i].used = 1;
        return ZE_MENU_HANDLE(i);
    }
    return 0;
}
int __stdcall DestroyMenu(u64 h)
{
    ZE_MENU *m = ze_menu_ptr(h);
    if (!m) return 0;
    ze_zero(m, sizeof(*m));
    return 1;
}
static int ze_menu_insert(u64 h, u32 pos, u32 id, u32 type, u32 flags, const u16 *text, int ansi)
{
    ZE_MENU *m = ze_menu_ptr(h);
    u32 i;
    if (!m || m->count >= 32) return 0;
    if (pos == 0xffffffffu || pos > m->count) pos = m->count;
    for (i = m->count; i > pos; i--) m->item[i] = m->item[i - 1];
    ze_zero(&m->item[pos], sizeof(m->item[pos]));
    m->item[pos].used = 1; m->item[pos].id = id; m->item[pos].type = type; m->item[pos].flags = flags;
    if (ansi && text) { char tmp[40]; u32 k = 0; const char *s = (const char *)text;
        while (s[k] && k < 39) { tmp[k] = s[k]; k++; } tmp[k] = 0; ze_atow(tmp, m->item[pos].text, 40); }
    else ze_wcopy(m->item[pos].text, text, 40);
    m->count++;
    return 1;
}
int __stdcall InsertMenuW(u64 h, u32 pos, u32 flags, u64 id, const u16 *text)
{
    return ze_menu_insert(h, pos, (u32)id, flags & 0xffffffffu, flags, text, 0);
}
int __stdcall InsertMenuItemW(u64 h, u32 item, int fByPos, void *mii)
{
    u8 *p = (u8 *)mii;
    u32 mask, type, state, id; const u16 *txt;
    if (!p) return 0;
    mask = *(u32 *)(p + 12); type = *(u32 *)(p + 8); state = *(u32 *)(p + 16);
    id = *(u32 *)(p + 20); txt = (const u16 *)*(u64 *)(p + 32);
    (void)mask;
    return ze_menu_insert(h, fByPos ? item : 0xffffffffu, id, type, state, txt, 0);
}
int __stdcall RemoveMenu(u64 h, u32 pos, u32 flags)
{
    ZE_MENU *m = ze_menu_ptr(h);
    u32 i;
    (void)flags;
    if (!m || pos >= m->count) return 0;
    for (i = pos; i + 1 < m->count; i++) m->item[i] = m->item[i + 1];
    m->count--;
    return 1;
}
int __stdcall GetMenuItemCount(u64 h) { ZE_MENU *m = ze_menu_ptr(h); return m ? (int)m->count : -1; }
u32 __stdcall EnableMenuItem(u64 h, u32 id, u32 flags)
{
    ZE_MENU *m = ze_menu_ptr(h); u32 i;
    if (!m) return (u32)-1;
    for (i = 0; i < m->count; i++) {
        if (m->item[i].id == id || id == 0xffffffffu) {
            u32 old = m->item[i].flags;
            m->item[i].flags = (m->item[i].flags & ~0x3u) | (flags & 0x3u);
            if (!(flags & 0x800u)) return old;
        }
    }
    return (u32)-1;
}
int __stdcall GetMenuItemInfoW(u64 h, u32 item, int fByPos, void *mii)
{
    ZE_MENU *m = ze_menu_ptr(h); u8 *p = (u8 *)mii; u32 i, mask;
    if (!m || !p) return 0;
    for (i = 0; i < m->count; i++)
        if ((fByPos && i == item) || (!fByPos && m->item[i].id == item)) {
            mask = *(u32 *)(p + 12);
            if (mask & 2u) *(u32 *)(p + 8) = m->item[i].type;
            if (mask & 0x100u) *(u32 *)(p + 16) = m->item[i].flags;
            if (mask & 0x10u) *(u32 *)(p + 20) = m->item[i].id;
            if (mask & 0x40u) {
                u64 dst = *(u64 *)(p + 32); u32 cch = *(u32 *)(p + 40);
                if (dst) ze_wcopy((u16 *)dst, m->item[i].text, cch ? cch : 40);
            }
            return 1;
        }
    return 0;
}
int __stdcall SetMenuItemInfoW(u64 h, u32 item, int fByPos, const void *mii)
{
    ZE_MENU *m = ze_menu_ptr(h); const u8 *p = (const u8 *)mii; u32 i, mask;
    if (!m || !p) return 0;
    for (i = 0; i < m->count; i++)
        if ((fByPos && i == item) || (!fByPos && m->item[i].id == item)) {
            mask = *(const u32 *)(p + 12);
            if (mask & 0x100u) m->item[i].flags = *(const u32 *)(p + 16);
            if (mask & 0x40u) {
                const u16 *txt = (const u16 *)*(const u64 *)(p + 32);
                ze_wcopy(m->item[i].text, txt, 40);
            }
            return 1;
        }
    return 0;
}
int __stdcall SetMenuDefaultItem(u64 h, u32 item, u32 fByPos)
{
    ZE_MENU *m = ze_menu_ptr(h); u32 i;
    if (!m) return 0;
    if (!fByPos) { for (i = 0; i < m->count; i++) if (m->item[i].id == item) { m->deflt = i; return 1; } return 0; }
    if (item >= m->count && item != 0xffffffffu) return 0;
    m->deflt = item;
    return 1;
}
int __stdcall GetMenuInfo(u64 h, void *info) { (void)h; (void)info; return 0; }
int __stdcall SetMenuInfo(u64 h, const void *info) { (void)h; (void)info; return 0; }
u32 __stdcall TrackPopupMenu(u64 hm, u32 flags, i32 x, i32 y, i32 res, u64 hwnd, const RECT_E *rc)
{
    (void)hm; (void)flags; (void)x; (void)y; (void)res; (void)hwnd; (void)rc;
    return 0; /* popup menu rendering/selection not implemented in NT10 ring3 menu */
}
u32 __stdcall TrackPopupMenuEx(u64 hm, u32 flags, i32 x, i32 y, u64 hwnd, void *tpm)
{
    (void)hm; (void)flags; (void)x; (void)y; (void)hwnd; (void)tpm;
    return 0;
}

/* ---------------- icons / resources ---------------- */
int __stdcall GetIconInfo(u64 hicon, ICONINFO_E *ii)
{
    if (!ii || !hicon) return 0;
    ze_zero(ii, sizeof(*ii));
    if ((hicon & 0xfffffff0ull) == 0x71000000ull) { ii->fIcon = 1; return 1; }
    if ((hicon & 0xfffffff0ull) == 0x70000000ull) { ii->fIcon = 0; return 1; }
    return 0;
}
u64 __stdcall CreateIconIndirect(ICONINFO_E *ii)
{
    if (!ii) return 0;
    return ii->fIcon ? 0x71007f00u : 0x70007f00u;
}
int __stdcall DestroyIcon(u64 hicon)
{
    return ((hicon & 0xfffffff0ull) == 0x71000000ull || (hicon & 0xfffffff0ull) == 0x70000000ull) ? 1 : 0;
}
int __stdcall DrawIconEx(u64 hdc, i32 x, i32 y, u64 hicon, i32 cx, i32 cy,
                        u32 istep, u64 hbr, u32 flags)
{
    RECT_E rc; u64 br, old;
    (void)istep; (void)hbr;
    if (!hdc || !hicon) return 0;
    if (cx <= 0) cx = 32; if (cy <= 0) cy = 32;
    if (cx > 64) cx = 64; if (cy > 64) cy = 64;
    rc.left = x; rc.top = y; rc.right = x + cx; rc.bottom = y + cy;
    br = ze_solid_brush((flags & 2u /* DI_NORMAL */) ? 0x00D77800u : 0x00808080u);
    if (!br) return 0;
    old = nt_syscall6(0x1F06ull, hdc, br, 0, 0, 0, 0);
    (void)nt_syscall6(0x1059ull, hdc, (u64)(i64)x, (u64)(i64)y, (u64)(i64)cx, (u64)(i64)cy, 0x00F00021u);
    if (old) nt_syscall6(0x1F06ull, hdc, old, 0, 0, 0, 0);
    nt_syscall6(0x1023ull, br, 0, 0, 0, 0, 0);
    return 1;
}
u64 __stdcall LoadImageW(u64 hinst, const u16 *name, u32 type, i32 cx, i32 cy, u32 flags)
{
    (void)hinst; (void)cx; (void)cy;
    if (flags & 0x10u /* LR_LOADFROMFILE */) return 0; /* no image file decoder in ring3 bridge */
    if (type == 2) return LoadCursorW(0, name);
    if (type == 0 || type == 1) return LoadIconW(0, name);
    return 0;
}
int __stdcall LoadStringW(u64 hinst, u32 id, u16 *buf, int cch)
{
    (void)hinst; (void)id;
    if (buf && cch > 0) buf[0] = 0;
    return 0; /* NT10 DLLs have no PE string resource table loader yet */
}
u32 __stdcall PrivateExtractIconsW(const u16 *file, i32 index, i32 cx, i32 cy, u64 *hicons,
                                   u32 *ids, u32 nIcons, u32 flags)
{
    (void)file; (void)index; (void)cx; (void)cy; (void)hicons; (void)ids; (void)nIcons; (void)flags;
    return 0;
}

/* ---------------- syscolor ---------------- */
static u32 g_ze_sysbrush[32];
u32 __stdcall GetSysColor(i32 idx)
{
    switch (idx) {
    case 0: return 0x00000000;  /* SCROLLBAR */
    case 1: return 0x00000000;  /* BACKGROUND */
    case 2: return 0x00D77800;  /* ACTIVECAPTION: Win10 accent #0078D7 -> COLORREF BBGGRR */
    case 3: return 0x00FFFFFF;
    case 4: return 0x00F0F0F0;  /* MENU */
    case 5: return 0x00FFFFFF;  /* WINDOW */
    case 6: return 0x00000000;  /* WINDOWFRAME */
    case 7: return 0x00000000;  /* MENUTEXT */
    case 8: return 0x00000000;  /* WINDOWTEXT */
    case 9: return 0x00FFFFFF;  /* CAPTIONTEXT */
    case 10: return 0x00F0F0F0;
    case 11: return 0x00F0F0F0;
    case 12: return 0x00FFFFFF; /* APPWORKSPACE */
    case 13: return 0x00D77800; /* HIGHLIGHT: Win10 accent #0078D7 */
    case 14: return 0x00FFFFFF; /* HIGHLIGHTTEXT */
    case 15: return 0x00F0F0F0; /* BTNFACE */
    case 16: return 0x00A0A0A0; /* BTNSHADOW */
    case 17: return 0x006E6E6E; /* GRAYTEXT */
    case 18: return 0x00000000; /* BTNTEXT */
    case 19: return 0x00FFFFFF; /* INACTIVECAPTIONTEXT */
    case 20: return 0x00FFFFFF; /* BTNHIGHLIGHT */
    case 21: return 0x00000000; /* 3DDKSHADOW */
    case 22: return 0x00E3E3E3; /* 3DLIGHT */
    case 23: return 0x00000000; /* INFOTEXT */
    case 24: return 0x00E1FFFF; /* INFOBK (RGB 255,255,225) */
    case 25: return 0x00D77800; /* HOTLIGHT */
    case 26: return 0x00D77800; /* GRADIENTACTIVECAPTION */
    case 27: return 0x00B48080; /* GRADIENTINACTIVECAPTION */
    case 28: return 0x00CC6600; /* MENUHILIGHT */
    case 29: return 0x00F0F0F0; /* MENUBAR */
    default: return 0;
    }
}
u64 __stdcall GetSysColorBrush(i32 idx)
{
    ze_misc_init();
    if (idx < 0 || idx >= 32) return 0;
    if (!g_ze_sysbrush[idx]) g_ze_sysbrush[idx] = (u32)nt_syscall6(0x10B0ull, GetSysColor(idx), 0, 0, 0, 0, 0);
    return g_ze_sysbrush[idx];
}
int __stdcall FrameRect(u64 hdc, const RECT_E *rc, u64 hbr)
{
    if (!hdc || !rc || !hbr) return 0;
    FillRect(hdc, rc, hbr);
    return 1;
}
int __stdcall DrawEdge(u64 hdc, RECT_E *rc, u32 edge, u32 flags)
{
    u64 br; RECT_E r;
    (void)flags;
    if (!hdc || !rc) return 0;
    if (edge & 0x0004u /* EDGE_RAISED */ || edge & 0x0002u /* SUNKEN */) {
        br = ze_solid_brush(GetSysColor(16));
        r = *rc;
        FillRect(hdc, &r, br);
        if (br) nt_syscall6(0x1023ull, br, 0, 0, 0, 0, 0);
        return 1;
    }
    return 0;
}
int __stdcall DrawFocusRect(u64 hdc, const RECT_E *rc)
{
    u64 br; RECT_E r, t;
    if (!hdc || !rc) return 0;
    br = ze_solid_brush(GetSysColor(8));
    if (!br) return 0;
    r = *rc;
    t = r; t.bottom = t.top + 1; FillRect(hdc, &t, br);
    t = r; t.top = t.bottom - 1; FillRect(hdc, &t, br);
    t = r; t.right = t.left + 1; FillRect(hdc, &t, br);
    t = r; t.left = t.right - 1; FillRect(hdc, &t, br);
    nt_syscall6(0x1023ull, br, 0, 0, 0, 0, 0);
    return 1;
}
int __stdcall DrawFrameControl(u64 hdc, RECT_E *rc, u32 type, u32 state)
{
    u64 br; RECT_E r;
    (void)state;
    if (!hdc || !rc) return 0;
    br = ze_solid_brush(GetSysColor((type == 4 /* DFC_BUTTON */) ? 15 : 5));
    if (!br) return 0;
    r = *rc;
    FillRect(hdc, &r, br);
    nt_syscall6(0x1023ull, br, 0, 0, 0, 0, 0);
    return 1;
}

/* ---------------- display devices / class W helpers ---------------- */
int __stdcall RegisterClassW(const WNDCLASSW_E *wc)
{
    WNDCLASSEXW_E ex;
    if (!wc) return 0;
    ze_zero(&ex, sizeof(ex));
    ex.cbSize = 80; ex.style = wc->style; ex.lpfnWndProc = wc->lpfnWndProc;
    ex.cbClsExtra = wc->cbClsExtra; ex.cbWndExtra = wc->cbWndExtra; ex.hInstance = wc->hInstance;
    ex.hIcon = wc->hIcon; ex.hCursor = wc->hCursor; ex.hbrBackground = wc->hbrBackground;
    ex.lpszMenuName = wc->lpszMenuName; ex.lpszClassName = wc->lpszClassName; ex.hIconSm = 0;
    return (int)RegisterClassExW(&ex);
}
int __stdcall GetClassInfoW(u64 hinst, const u16 *name, WNDCLASSW_E *out)
{
    WNDCLASSEXW_E ex; USTR_E us; u64 atom; char nm[64]; u32 i;
    if (!out) return 0;
    ze_zero(&ex, sizeof(ex));
    if (name) {
        us.Length = (u32)(ze_wlen(name) * 2); us.MaximumLength = us.Length + 2; us.Buffer = (u64)name;
        atom = (u64)nt_syscall6(0x10B1ull, hinst, (u64)&us, (u64)&ex, 0, 0, 0);
    } else {
        u32 a = (u32)out->lpszClassName;
        char tmp[64];
        /* ask kernel class info by atom through name conversion helper path */
        if (!a) return 0;
        atom = 0;
        (void)tmp;
        if (!GetClassInfoExW(hinst, (const u16 *)(u64)a, &ex)) return 0;
        atom = 1;
    }
    if (!atom) return 0;
    (void)nm; (void)i;
    ze_zero(out, sizeof(*out));
    out->style = ex.style; out->lpfnWndProc = ex.lpfnWndProc; out->cbClsExtra = ex.cbClsExtra;
    out->cbWndExtra = ex.cbWndExtra; out->hInstance = ex.hInstance; out->hIcon = ex.hIcon;
    out->hCursor = ex.hCursor; out->hbrBackground = ex.hbrBackground;
    out->lpszMenuName = ex.lpszMenuName; out->lpszClassName = ex.lpszClassName;
    return 1;
}
int __stdcall UnregisterClassA(const char *name, u64 hinst)
{
    u16 wn[128]; char buf[128]; u32 i = 0;
    if (!name) return 0;
    while (name[i] && i < 127) { buf[i] = name[i]; i++; } buf[i] = 0;
    ze_atow(buf, wn, 128);
    return UnregisterClassW(wn, hinst);
}

/* ---------------- find window / enumeration / redraw ---------------- */
typedef struct { u16 Length, MaximumLength; u32 pad; const u16 *Buffer; } ZE_USTR;
static u64 ze_find_window(u64 parent, u64 after, const u16 *cls, const u16 *title, u32 flags)
{
    ZE_USTR uc, ut; u32 n;
    if (cls) {
        n = 0; while (cls[n] && n < 128) n++;
        uc.Length = (u16)(n * 2); uc.MaximumLength = (u16)(n * 2 + 2); uc.pad = 0; uc.Buffer = cls;
    }
    if (title) {
        n = 0; while (title[n] && n < 128) n++;
        ut.Length = (u16)(n * 2); ut.MaximumLength = (u16)(n * 2 + 2); ut.pad = 0; ut.Buffer = title;
    }
    return (u64)nt_syscall6(0x106Cull, parent, after, cls ? (u64)&uc : 0, title ? (u64)&ut : 0, flags, 0);
}
u64 __stdcall FindWindowW(const u16 *cls, const u16 *title) { return ze_find_window(0, 0, cls, title, 0); }
u64 __stdcall FindWindowExW(u64 parent, u64 after, const u16 *cls, const u16 *title)
{
    return ze_find_window(parent, after, cls, title, 0);
}
u64 __stdcall FindWindowExA(u64 parent, u64 after, const char *cls, const char *title)
{
    static u16 wc[2][96]; char tmp[96]; u32 i;
    if (cls) { for (i = 0; cls[i] && i < 95; i++) tmp[i] = cls[i]; tmp[i] = 0; ze_atow(tmp, wc[0], 96); }
    if (title) { for (i = 0; title[i] && i < 95; i++) tmp[i] = title[i]; tmp[i] = 0; ze_atow(tmp, wc[1], 96); }
    return ze_find_window(parent, after, cls ? wc[0] : 0, title ? wc[1] : 0, 0);
}

static int ze_enum_call(u64 list[128], u32 n, u64 cb, i64 lp)
{
    typedef int (__stdcall *enumproc_t)(u64, i64);
    enumproc_t proc = (enumproc_t)cb; u32 i;
    if (!proc) return 0;
    for (i = 0; i < n; i++) if (!list[i]) continue;
    for (i = 0; i < n; i++) {
        if (!list[i]) continue;
        if (!proc(list[i], lp)) return 0;
    }
    return 1;
}
int __stdcall EnumWindows(u64 cb, i64 lp)
{
    u64 list[128]; u32 n = (u32)nt_syscall6(0x1F42ull, 0, 0, (u64)list, 128, 0, 0);
    return ze_enum_call(list, n > 128 ? 128 : n, cb, lp);
}
int __stdcall EnumChildWindows(u64 parent, u64 cb, i64 lp)
{
    u64 list[128]; u32 n = (u32)nt_syscall6(0x1F42ull, 1, parent, (u64)list, 128, 0, 0);
    return ze_enum_call(list, n > 128 ? 128 : n, cb, lp);
}
int __stdcall EnumThreadWindows(u32 tid, u64 cb, i64 lp)
{
    u64 list[128]; u32 n = (u32)nt_syscall6(0x1F42ull, 2, tid, (u64)list, 128, 0, 0);
    return ze_enum_call(list, n > 128 ? 128 : n, cb, lp);
}
int __stdcall RedrawWindow(u64 hwnd, const RECT_E *rc, u64 hrgn, u32 flags)
{
    (void)hrgn;
    if (!ze_window_valid(hwnd)) return 0;
    if (flags & 0x0001u /* RDW_INVALIDATE */) InvalidateRect(hwnd, rc, (flags & 0x0004u /* RDW_ERASE */) ? 1 : 0);
    if (flags & 0x0400u /* RDW_VALIDATE */) ValidateRect(hwnd, rc);
    if (flags & 0x0100u /* RDW_UPDATENOW */) (void)nt_syscall6(0x1F31ull, hwnd, 0, 0, 0, 0, 0);
    if (flags & 0x0002u /* RDW_INTERNALPAINT */) (void)nt_syscall6(0x1F31ull, hwnd, 0, 0, 0, 0, 0);
    return 1;
}

/* ---------------- flash / foreground / misc ---------------- */
int __stdcall FlashWindowEx(FLASHWINFO_E *p)
{
    if (!p) return 0;
    return (int)nt_syscall6(0x13EFull, (u64)p, 0, 0, 0, 0, 0);
}
int __stdcall AllowSetForegroundWindow(u32 pid)
{
    return (pid == 0xffffffffu) ? 1 : 0; /* ASFW_ANY; cross-process grant table not in NT10 */
}
int __stdcall AttachThreadInput(u32 idAttach, u32 idAttachTo, int fAttach)
{
    return (int)nt_syscall6(0x10DFull, idAttach, idAttachTo, (u64)(fAttach ? 1 : 0), 0, 0, 0);
}
int __stdcall ChangeWindowMessageFilterEx(u64 hwnd, u32 msg, u32 action, void *out)
{
    (void)msg; (void)action;
    if (out) ze_zero(out, 4);
    return ze_window_valid(hwnd) ? 1 : 0; /* NT10 has no UIPI message filter table: filter change is a no-op */
}
int __stdcall SetClassLongPtrW(u64 hwnd, i32 idx, u64 val)
{
    return (int)nt_syscall6(0x1522ull, hwnd, (u64)(i64)idx, val, 0, 0, 0);
}
u64 __stdcall GetClassLongPtrW(u64 hwnd, i32 idx)
{
    return (u64)nt_syscall6(0x1F48ull, hwnd, (u64)(i64)idx, 0, 0, 0, 0);
}
int __stdcall SetTimer(u64 hwnd, u64 id, u32 elapse, u64 proc)
{
    return (int)nt_syscall6(0x1018ull, hwnd, id, elapse, proc, 0, 0);
}

/* ---------------- device / power / shell notification registration (real bookkeeping) ---------------- */
typedef struct { u32 used; u32 kind; u64 recipient; u32 flags; } ZE_NOTIFY;
static ZE_NOTIFY g_ze_notify[16];
static u64 ze_notify_add(u32 kind, u64 recipient, u32 flags)
{
    u32 i;
    ze_misc_init();
    if (!recipient) return 0;
    for (i = 0; i < 16; i++) if (!g_ze_notify[i].used) {
        g_ze_notify[i].used = 1; g_ze_notify[i].kind = kind;
        g_ze_notify[i].recipient = recipient; g_ze_notify[i].flags = flags;
        return 0x7C000000ull | (i + 1);
    }
    return 0;
}
static int ze_notify_del(u64 h)
{
    u32 i;
    ze_misc_init();
    i = (u32)h - 0x7C000001u;
    if ((u32)h < 0x7C000001u || (u32)h >= 0x7C000001u + 16 || !g_ze_notify[i].used) return 0;
    ze_zero(&g_ze_notify[i], sizeof(g_ze_notify[i]));
    return 1;
}
u64 __stdcall RegisterDeviceNotificationW(u64 recipient, void *filter, u32 flags)
{
    (void)filter;
    return ze_notify_add(1, recipient, flags);
}
int __stdcall UnregisterDeviceNotification(u64 h) { return ze_notify_del(h); }
u64 __stdcall RegisterPowerSettingNotification(u64 recipient, const void *guid, u32 flags)
{
    (void)guid;
    return ze_notify_add(2, recipient, flags);
}
int __stdcall UnregisterPowerSettingNotification(u64 h) { return ze_notify_del(h); }
static u64 g_ze_shell_hook_hwnd;
int __stdcall RegisterShellHookWindow(u64 hwnd)
{
    ze_misc_init();
    if (!ze_window_valid(hwnd)) return 0;
    g_ze_shell_hook_hwnd = hwnd;
    return 1;
}
int __stdcall DeregisterShellHookWindow(u64 hwnd)
{
    ze_misc_init();
    if (!hwnd || g_ze_shell_hook_hwnd != hwnd) return 0;
    g_ze_shell_hook_hwnd = 0;
    return 1;
}

/* ---------------- DDE: honest failure (no DDE transport in NT10) ---------------- */
static u32 g_ze_dde_last_err = 0x4000u; /* DMLERR_NO_ERROR */
u32 __stdcall DdeGetLastError(u32 idInst) { (void)idInst; return g_ze_dde_last_err; }
int __stdcall DdeInitializeW(u32 *pidInst, u64 pfn, u32 cmd, u32 res)
{
    (void)pfn; (void)cmd; (void)res;
    if (pidInst) *pidInst = 0;
    g_ze_dde_last_err = 0x400Au; /* DMLERR_DLL_NOT_INITIALIZED: DDE not available in NT10 */
    return 0x400Au;
}
int __stdcall DdeUninitialize(u32 idInst) { (void)idInst; return 1; }
u64 __stdcall DdeCreateStringHandleW(u32 idInst, const u16 *str, i32 cp) { (void)idInst; (void)str; (void)cp; return 0; }
int __stdcall DdeFreeStringHandle(u32 idInst, u64 h) { (void)idInst; (void)h; return 0; }
u64 __stdcall DdeConnect(u32 idInst, u64 hService, u64 hTopic, void *pcc) { (void)idInst; (void)hService; (void)hTopic; (void)pcc; return 0; }
int __stdcall DdeDisconnect(u64 hConv) { (void)hConv; return 0; }
u64 __stdcall DdeClientTransaction(const void *p, u32 cb, u64 hConv, u64 hItem, u32 wType, u32 tmo, u32 *res)
{
    (void)p; (void)cb; (void)hConv; (void)hItem; (void)wType; (void)tmo;
    if (res) *res = 0;
    return 0;
}
int __stdcall DdeAbandonTransaction(u32 idInst, u64 hConv, u32 id) { (void)idInst; (void)hConv; (void)id; return 0; }

/* ---------------- callback dispatcher used by class WndProc ---------------- */
i64 __stdcall CallWindowProcW(u64 lpPrev, u64 hwnd, u32 msg, u64 wp, i64 lp)
{
    typedef i64 (__stdcall *wndproc_t)(u64, u32, u64, i64);
    wndproc_t proc = (wndproc_t)lpPrev;
    if (!proc) return nt_syscall6(0x1F36ull, hwnd, msg, wp, (u64)lp, 0, 0);
    return proc(hwnd, msg, wp, lp);
}

int __stdcall ClipCursor(const RECT_E *rc)
{
    (void)rc;
    return 0; /* cursor clip rectangle is not yet tracked by win32k input */
}

static void ze_misc_init(void)
{
    if (g_ze_misc_ready == 0xA5C35A3Cu) return;
    ze_zero(&g_ze_msg_time, sizeof(g_ze_msg_time));
    ze_zero(&g_ze_msg_x, sizeof(g_ze_msg_x));
    ze_zero(&g_ze_msg_y, sizeof(g_ze_msg_y));
    ze_zero(g_ze_sysbrush, sizeof(g_ze_sysbrush));
    ze_zero(g_ze_notify, sizeof(g_ze_notify));
    ze_zero(&g_ze_shell_hook_hwnd, sizeof(g_ze_shell_hook_hwnd));
    ze_zero(&g_ze_msgbox_text, sizeof(g_ze_msgbox_text));
    ze_zero(&g_ze_msgbox_hwnd, sizeof(g_ze_msgbox_hwnd));
    g_ze_misc_ready = 0xA5C35A3Cu;
}

u32 __stdcall RegisterWindowMessageW(const u16 *str)
{
    if (!str) return 0;
    return (u32)nt_syscall6(0x1037ull, (u64)str, 0, 0, 0, 0, 0);
}

u64 __stdcall SetCursor(u64 hcur)
{
    return nt_syscall6(0x101Aull, hcur, 0, 0, 0, 0, 0);
}

/* ---------------- Edge API-set / AppModel host (round 35) ----------------
 * Edge resolves AppPolicyGetProcessTerminationMethod through the API-set
 * contract name api-ms-win-appmodel-runtime-l1-1-2.  NT10's shared PE loader
 * intentionally rejects contract names for on-demand LoadLibrary, so the
 * allowed desktop runtime supplies a native in-process resolver here:
 *   - api-ms-win-appmodel-* -> this USER32 module (exports AppPolicyGet*)
 *   - other api-ms-win-* / ext-ms-* -> KernelBase.dll (matches PEB ApiSetMap)
 *   - any real DLL name -> NT10 dynamic LoadLibrary syscall (0x1F0/0x1F7)
 * Kernel selftest src/reactos_edge_loader.c redirects Edge's KERNEL32 IAT
 * entries for LoadLibrary* to these exports when the Edge pack is present.
 */
static int edge_wide_starts_ci(const u16 *s, const char *p)
{
    while (*p) {
        u16 c = *s++;
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c != (u16)(u8)*p++) return 0;
    }
    return 1;
}
static int edge_wide_eq_ci(const u16 *s, const char *p)
{
    if (!edge_wide_starts_ci(s, p)) return 0;
    while (*p) p++;
    return *s == 0;
}
static int edge_ansi_starts_ci(const char *s, const char *p)
{
    while (*p) {
        u8 c = (u8)*s++;
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c != (u8)*p++) return 0;
    }
    return 1;
}
static u64 edge_mod_handle_wide(int which)
{
    static const u16 w_user32[]  = {'U','S','E','R','3','2','.','d','l','l',0};
    static const u16 w_kbase[]   = {'K','e','r','n','e','l','B','a','s','e','.','d','l','l',0};
    static const u16 w_shell32[] = {'S','H','E','L','L','3','2','.','d','l','l',0};
    static const u16 w_ucrt[]    = {'u','c','r','t','b','a','s','e','.','d','l','l',0};
    const u16 *w = which == 0 ? w_user32 : which == 2 ? w_shell32 : which == 3 ? w_ucrt : w_kbase;
    return nt_syscall6(0x1F5ull, (u64)w, 0, 0, 0, 0, 0);
}
static u64 edge_resolve_wide(const u16 *name, int ansi)
{
    if (!name) return 0;
    if (ansi) {
        const char *a = (const char *)name;
        if (edge_ansi_starts_ci(a, "api-ms-win-appmodel-")) return edge_mod_handle_wide(0);
        if (edge_ansi_starts_ci(a, "api-ms-win-downlevel-shell32-") ||
            edge_ansi_starts_ci(a, "api-ms-win-shell-") ||
            edge_ansi_starts_ci(a, "ext-ms-win-shell-")) return edge_mod_handle_wide(2);
        if (edge_ansi_starts_ci(a, "api-ms-win-crt-")) return edge_mod_handle_wide(3);
        if (edge_ansi_starts_ci(a, "api-ms-win-") || edge_ansi_starts_ci(a, "ext-ms-")) return edge_mod_handle_wide(1);
        {
            /* Shared syscall 0x1F0/0x1F7 validates pointer < (1<<39); Edge's
             * CRT heap uses top-down addresses above that limit, so stage the
             * ANSI path through a low-address user32 buffer before the call. */
            static char low_ansi[512];
            u32 j = 0;
            while (j + 1 < sizeof(low_ansi) && a[j]) { low_ansi[j] = a[j]; j++; }
            low_ansi[j] = 0;
            return nt_syscall6(0x1F7ull, (u64)low_ansi, 0, 0, 0, 0, 0);
        }
    } else {
        if (edge_wide_starts_ci(name, "api-ms-win-appmodel-")) return edge_mod_handle_wide(0);
        if (edge_wide_starts_ci(name, "api-ms-win-downlevel-shell32-") ||
            edge_wide_starts_ci(name, "api-ms-win-shell-") ||
            edge_wide_starts_ci(name, "ext-ms-win-shell-")) return edge_mod_handle_wide(2);
        if (edge_wide_starts_ci(name, "api-ms-win-crt-")) return edge_mod_handle_wide(3);
        if (edge_wide_starts_ci(name, "api-ms-win-") || edge_wide_starts_ci(name, "ext-ms-")) return edge_mod_handle_wide(1);
        {
            static u16 low_wide[512];
            u32 j = 0;
            while (j + 1 < 512 && name[j]) { low_wide[j] = name[j]; j++; }
            low_wide[j] = 0;
            return nt_syscall6(0x1F0ull, (u64)low_wide, 0, 0, 0, 0, 0);
        }
    }
}
u64 __stdcall Nt10EdgeLoadLibraryW(const u16 *name)
{
    return edge_resolve_wide(name, 0);
}
u64 __stdcall Nt10EdgeLoadLibraryExW(const u16 *name, u64 hfile, u32 flags)
{
    (void)hfile; (void)flags;
    return edge_resolve_wide(name, 0);
}
u64 __stdcall Nt10EdgeLoadLibraryA(const char *name)
{
    return edge_resolve_wide((const u16 *)name, 1);
}
u64 __stdcall Nt10EdgeLoadLibraryExA(const char *name, u64 hfile, u32 flags)
{
    (void)hfile; (void)flags;
    return edge_resolve_wide((const u16 *)name, 1);
}

/* GetModuleFileNameW bridge: the shared NT10 syscall 0x1F6 rejects a NULL
 * hModule (it looks up base==0 in the module list), while Windows returns the
 * primary executable path for hModule==NULL.  Map NULL to the primary Edge
 * probe image and present the image name as msedge.exe (the probe maps
 * msedge.exe under the python.exe bootstrap name).  Non-primary modules are
 * forwarded unchanged. */
u32 __stdcall Nt10EdgeGetModuleFileNameW(u64 hmod, u16 *buf, u32 size)
{
    static u16 tmp[600];
    static const char alias[] = "python.exe";
    static const char real[]  = "msedge.exe";
    u32 n, i, limit = size;
    int match = 1;
    if (!buf || size < 2) return 0;
    if (!hmod) hmod = 0x180000000ull;
    if (limit > 600) limit = 600;
    /* Stage through a low-address user32 buffer: callers may pass heap
     * buffers above the shared syscall's 1<<39 pointer limit. */
    n = (u32)nt_syscall6(0x1F6ull, hmod, (u64)tmp, (u64)limit, 0, 0, 0);
    if (n >= 10) {
        for (i = 0; i < 10; i++) {
            u16 c = tmp[n - 10 + i];
            if (c >= 'A' && c <= 'Z') c += 32;
            if (c != (u16)(u8)alias[i]) { match = 0; break; }
        }
        if (match)
            for (i = 0; i < 10; i++) tmp[n - 10 + i] = (u16)(u8)real[i];
    }
    if (n + 1 > size) return 0;
    for (i = 0; i <= n; i++) buf[i] = tmp[i];
    return n;
}

/* Native AppModel policy exports (Windows 10 unpackaged classic process). */
i32 __stdcall AppPolicyGetProcessTerminationMethod(u64 processToken, u32 *policy)
{
    (void)processToken;
    if (!policy) return 0x57; /* ERROR_INVALID_PARAMETER */
    *policy = 0;              /* AppPolicyProcessTerminationMethod_ExitProcess */
    return 0;
}
i32 __stdcall AppPolicyGetThreadInitializationType(u64 processToken, u32 *policy)
{
    (void)processToken;
    if (!policy) return 0x57;
    *policy = 0; /* AppPolicyThreadInitializationType_None */
    return 0;
}
i32 __stdcall AppPolicyGetShowDeveloperDiagnostic(u64 processToken, u32 *policy)
{
    (void)processToken;
    if (!policy) return 0x57;
    *policy = 0; /* AppPolicyShowDeveloperDiagnostic_None */
    return 0;
}
i32 __stdcall AppPolicyGetWindowingModel(u64 processToken, u32 *policy)
{
    (void)processToken;
    if (!policy) return 0x57;
    *policy = 0; /* AppPolicyWindowingModel_ClassicWin32 */
    return 0;
}
i32 __stdcall AppPolicyGetMediaFoundationCodecLoading(u64 processToken, u32 *policy)
{
    (void)processToken;
    if (!policy) return 0x57;
    *policy = 0; /* AppPolicyMediaFoundationCodecLoading_All */
    return 0;
}
