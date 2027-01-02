/* Tiny freestanding ring3 PE64 user32/win32u/gdi32 end-to-end probe.
 * Booted as \compat\python.exe with modules.pak = r3_user32_test.pak, which
 * maps nt10_user32.dll; imports also bind nt10_gdi32.dll and nt10_win32u.dll.
 * Exercises: packed CreateWindowExW -> IsWindow/SetWindowText/GetUpdateRect ->
 * PostMessage/GetQueueStatus/PeekMessage/GetMessage/DispatchMessage ->
 * GetDC + CreateSolidBrush/SelectObject/Rectangle/SetPixel/GetPixel ->
 * NtUserPaintDesktop composite -> primary-DC GetPixel -> DestroyWindow.
 * Round 27 adds: WNDCLASSEXW RegisterClassExW/GetClassInfoExW/UnregisterClassW,
 * ring3 WNDPROC callback via DispatchMessageW/SendMessageW/DefWindowProcW,
 * GWLP_WNDPROC Get/SetWindowLongPtrW, UpdateWindow WM_PAINT -> BeginPaint ->
 * GDI drawing -> EndPaint -> primary surface pixel check.
 */
typedef unsigned char u8;
typedef unsigned int u32;
typedef int i32;
typedef long long i64;
typedef unsigned long long u64;
typedef unsigned short u16;

extern void r3_display(const u16 *chars, u32 len_bytes);
extern void r3_exit(u32 status) __attribute__((noreturn));
extern int r3_main(void);

/* nt10_user32.dll (bridge v1 + packed CreateWindowExW) */
extern u64 CreateWindowExW(u32 exstyle, const u16 *cls, const u16 *title, u32 style,
                           i32 x, i32 y, i32 w, i32 h,
                           u64 parent, u64 menu, u64 inst, u64 param);
extern u64 GetDC(u64 hwnd);
extern u64 ReleaseDC(u64 hwnd, u64 hdc);
extern u64 ValidateRect(u64 hwnd, void *rect);
extern u64 PostMessageW(u64 hwnd, u32 msg, u64 wp, i64 lp);
extern u64 GetQueueStatus(u32 flags);
extern u64 PeekMessageW(void *msg, u64 hwnd, u32 min, u32 max, u32 remove);
extern u64 GetMessageW(void *msg, u64 hwnd, u32 min, u32 max);
extern u64 DispatchMessageW(void *msg);
extern u64 TranslateMessage(void *msg);
extern u64 DestroyWindow(u64 hwnd);
extern u64 IsWindow(u64 hwnd);
extern u64 GetWindowTextW(u64 hwnd, u16 *buf, u32 cap);
extern u64 GetWindowTextLengthW(u64 hwnd);
extern u64 SetWindowTextW(u64 hwnd, const u16 *text);
extern u64 GetUpdateRect(u64 hwnd, i32 *rect, u32 erase);
extern u64 GetDoubleClickTime(void);
extern u32 RegisterClassExW(const void *wc);
extern u64 UnregisterClassW(const u16 *name, u64 hinst);
extern u64 GetClassInfoExW(u64 hinst, const u16 *name, void *out);
extern u64 SendMessageW(u64 hwnd, u32 msg, u64 wp, i64 lp);
extern i64 DefWindowProcW(u64 hwnd, u32 msg, u64 wp, i64 lp);
extern u64 UpdateWindow(u64 hwnd);
extern u64 GetWindowLongPtrW(u64 hwnd, i32 index);
extern u64 SetWindowLongPtrW(u64 hwnd, i32 index, u64 value);
extern u64 BeginPaint(u64 hwnd, void *ps);
extern u64 EndPaint(u64 hwnd, const void *ps);
/* nt10_gdi32.dll */
extern u64 CreateSolidBrush(u32 color);
extern u64 SelectObject(u64 hdc, u64 obj);
extern u64 DeleteObject(u64 obj);
extern i32 Rectangle(u64 hdc, i32 l, i32 t, i32 r, i32 b);
extern u32 SetPixel(u64 hdc, i32 x, i32 y, u32 color);
extern u32 GetPixel(u64 hdc, i32 x, i32 y);
/* round 29 compatibility APIs */
extern u64 CreateCompatibleDC(u64 hdc);
extern u64 CreateCompatibleBitmap(u64 hdc, i32 w, i32 h);
extern u32 SetTextColor(u64 hdc, u32 color);
extern u32 SetBkColor(u64 hdc, u32 color);
extern u64 GetDeviceCaps(u64 hdc, i32 index);
extern i32 TextOutW(u64 hdc, i32 x, i32 y, const u16 *str, i32 count);
extern i32 ExtTextOutW(u64 hdc, i32 x, i32 y, u32 opts, const void *rect,
                       const u16 *str, u32 count, const i32 *dx);
extern i32 GetTextExtentPoint32W(u64 hdc, const u16 *str, i32 count, void *size);
extern int FillRect(u64 hdc, const void *rc, u64 hbr);
extern i32 DrawTextW(u64 hdc, const u16 *str, i32 count, void *rc, u32 fmt);
extern i32 GetSystemMetrics(i32 index);
extern u64 LoadCursorW(u64 hinst, const u16 *name);
extern u64 LoadIconW(u64 hinst, const u16 *name);
extern i32 GetWindowLongW(u64 hwnd, i32 index);
extern u64 SetWindowLongW(u64 hwnd, i32 index, u64 value);
/* round 30 Edge USER32/GDI32 export completion */
extern int GetDisplayConfigBufferSizes(u32 flags, u32 *numPath, u32 *numMode);
extern int QueryDisplayConfig(u32 flags, u32 *numPath, u8 *paths, u32 *numMode, u8 *modes, u32 *topo);
extern int DisplayConfigGetDeviceInfo(void *info);
extern u64 GetKeyboardLayout(u32 tid);
extern int GetKeyboardLayoutNameW(u16 *name);
extern int GetCaretBlinkTime(void);
extern u32 GetGuiResources(u64 hproc, u32 flags);
extern u64 GetCursor(void);
extern u64 SetCursor(u64 hcur);
extern u32 RegisterWindowMessageW(const u16 *str);
extern u32 GetRawInputDeviceList(void *list, u32 *num, u32 cb);
extern u32 GetRawInputDeviceInfoW(u64 hdev, u32 cmd, void *data, u32 *pcb);
extern int GetLastInputInfo(void *lii);
extern u64 MonitorFromPoint(u64 pt, u32 flags);
extern int GetMonitorInfoW(u64 hmon, void *pmi);
extern int OpenClipboard(u64 hwnd);
extern int CloseClipboard(void);
extern int EmptyClipboard(void);
extern u32 RegisterClipboardFormatW(const u16 *name);
extern u64 SetClipboardData(u32 fmt, u64 mem);
extern u64 GetClipboardData(u32 fmt);
extern int IsClipboardFormatAvailable(u32 fmt);
extern u32 GetClipboardSequenceNumber(void);
extern u32 EnumClipboardFormats(u32 fmt);
extern int GetClipboardFormatNameW(u32 fmt, u16 *out, int cch);
extern u64 CreateRectRgnIndirect(const void *rc);
extern u64 CreateRectRgn(i32 l, i32 t, i32 r, i32 b);
extern int EqualRgn(u64 a, u64 b);
extern int SetRectRgn(u64 hrgn, i32 l, i32 t, i32 r, i32 b);
extern int GetRgnBox(u64 hrgn, void *box);
extern u32 GetRegionData(u64 hrgn, u32 cb, void *out);
extern int BeginPath(u64 hdc);
extern int EndPath(u64 hdc);
extern int CloseFigure(u64 hdc);
extern int FillPath(u64 hdc);
extern int StrokePath(u64 hdc);
extern int StrokeAndFillPath(u64 hdc);
extern int PolyBezierTo(u64 hdc, const i32 *pts, u32 count);
extern u32 GetObjectType(u64 hobj);
extern int GetObjectW(u64 hobj, i32 cb, void *out);
extern u64 GetCurrentObject(u64 hdc, u32 type);
extern u64 ExtCreatePen(u32 style, u32 width, const void *lb, u32 count, const u32 *dashes);
extern u64 CreateFontIndirectW(const void *lf);
extern u64 CreateDCW(const u16 *driver, const u16 *device, const u16 *output, const void *devmode);
extern int DeleteDC(u64 hdc);
extern int SetWorldTransform(u64 hdc, const void *xform);
extern int GetWorldTransform(u64 hdc, void *xform);
extern int ModifyWorldTransform(u64 hdc, const void *xform, u32 mode);
extern int GetCharWidthW(u64 hdc, u32 first, u32 last, i32 *widths);
extern i32 GetTextFaceA(u64 hdc, i32 count, char *name);
extern i32 LineTo(u64 hdc, i32 x, i32 y);
extern i32 MoveToEx(u64 hdc, i32 x, i32 y, void *oldpt);
/* nt10_win32u.dll (direct real Win10 win32u stubs) */
extern u64 NtUserGetDoubleClickTime(void);
extern u64 NtUserPaintDesktop(u64 hdc);
extern u64 NtUserWindowFromPoint(i32 x, i32 y);
extern u32 NtGdiGetPixel(u64 hdc, i32 x, i32 y);

static const u16 s_pass[] = u"WIN32U_R3_PASS\n";
static const u16 s_fail[] = u"WIN32U_R3_FAIL\n";
static const u16 cls_name[] = u"R3TestCls";
static const u16 win_title[] = u"R3 Win";
static const u16 win_title2[] = u"R3 Done";
static const u16 cls_wnd[] = u"R3WndCls";
static const u16 cls_wnd2[] = u"R3WndCls2";
static const u16 wnd_title[] = u"R3 Callback";
static const u16 s_hello[] = u"Hello";
static const u16 s_hello_world[] = u"Hello World";

/* round 27: ring3 WNDPROC state (proves callbacks execute at CPL3) */
typedef struct {
    u32 cbSize;
    u32 style;
    u64 lpfnWndProc;
    i32 cbClsExtra;
    i32 cbWndExtra;
    u64 hInstance;
    u64 hIcon;
    u64 hCursor;
    u64 hbrBackground;
    u64 lpszMenuName;
    u64 lpszClassName;
    u64 hIconSm;
} WNDCLASSEXW_R3;
typedef struct {
    u64 hwnd;
    u32 message;
    u32 _pad;
    u64 wParam;
    i64 lParam;
    u32 time;
    i32 x;
    i32 y;
    u32 lPrivate;
} MSG48_R3;
typedef struct {
    u64 hdc;
    u32 fErase;
    i32 left, top, right, bottom;
    u32 fRestore, fIncUpdate;
    u8 rgb[32];
} PAINTSTRUCT_R3;
typedef struct { i32 left, top, right, bottom; } RECT_I32;
typedef struct { i32 cx, cy; } SIZE_I32;

static u32 wnd_create_cnt, wnd_show_cnt, wnd_size_cnt, wnd_paint_cnt;
static u32 wnd_destroy_cnt, wnd_ncdestroy_cnt, wnd_user_cnt, wnd_user2_cnt;
static u32 wnd_def_cnt, wnd_alt_cnt;
static u64 wnd_seen_hwnd, wnd_last_wp, wnd_last_lp, wnd_paint_hdc;
static i32 wnd_paint_rc[4];

static u64 __stdcall r3_wndproc(u64 hwnd, u32 msg, u64 wp, i64 lp)
{
    switch (msg) {
    case 0x0001u: /* WM_CREATE */
        wnd_create_cnt++; wnd_seen_hwnd = hwnd; return 0;
    case 0x0018u: /* WM_SHOWWINDOW */
        wnd_show_cnt++; return 0;
    case 0x0005u: /* WM_SIZE */
        wnd_size_cnt++; return 0;
    case 0x000Fu: { /* WM_PAINT */
        PAINTSTRUCT_R3 ps;
        u64 hdc, br;
        u32 i;
        for (i = 0; i < sizeof(ps); i++) ((u8 *)&ps)[i] = 0;
        hdc = BeginPaint(hwnd, &ps);
        wnd_paint_cnt++;
        wnd_paint_hdc = hdc;
        wnd_paint_rc[0] = ps.left; wnd_paint_rc[1] = ps.top;
        wnd_paint_rc[2] = ps.right; wnd_paint_rc[3] = ps.bottom;
        if (hdc) {
            br = CreateSolidBrush(0x00445566u);
            if (br) {
                SelectObject(hdc, br);
                Rectangle(hdc, 5, 5, 45, 35);
                SetPixel(hdc, 12, 12, 0x00778899u);
                DeleteObject(br);
            }
            EndPaint(hwnd, &ps);
        }
        return 1;
    }
    case 0x0002u: wnd_destroy_cnt++; return 0;
    case 0x0082u: wnd_ncdestroy_cnt++; return 0;
    case 0x0801u:
        wnd_user_cnt++; wnd_last_wp = wp; wnd_last_lp = (u64)lp; return 0x55AAu;
    case 0x0802u:
        wnd_user2_cnt++; wnd_last_wp = wp; wnd_last_lp = (u64)lp; return 0x66BBu;
    default:
        wnd_def_cnt++;
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static u64 __stdcall r3_wndproc2(u64 hwnd, u32 msg, u64 wp, i64 lp)
{
    (void)hwnd; (void)wp; (void)lp;
    if (msg == 0x0803u) { wnd_alt_cnt++; return 0x777u; }
    return 0;
}

static void fail(u32 code) __attribute__((noreturn));
static void fail(u32 code)
{
    r3_display(s_fail, (u32)(sizeof(s_fail) - 2));
    r3_exit(code);
}

static u64 rd64(const u8 *p, u32 off)
{
    return *(const u64 *)(p + off);
}

static int weq_ci(const u16 *a, const u16 *b)
{
    u16 ca, cb;
    if (!a || !b) return 0;
    for (;;) {
        ca = *a++; cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (u16)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (u16)(cb + 32);
        if (ca != cb) return 0;
        if (!ca) return 1;
    }
}

int r3_main(void)
{
    u64 hwnd, dc, brush, pdc, q;
    u8 msg[48];
    i32 rc[4];
    u16 title[32];
    u32 i;

    /* 1. direct win32u.dll stub + user32 bridge */
    if (NtUserGetDoubleClickTime() != 500) fail(1);
    if (GetDoubleClickTime() != 500) fail(2);

    /* 2. window creation through packed 12-arg CreateWindowExW */
    hwnd = CreateWindowExW(0, cls_name, win_title, 0x90000000u /* WS_POPUP|WS_VISIBLE */,
                           200, 120, 120, 80, 0, 0, 0, 0);
    if (!hwnd) fail(3);
    if (!IsWindow(hwnd)) fail(4);
    if (GetWindowTextLengthW(hwnd) != 6) fail(5);
    if (GetWindowTextW(hwnd, title, 32) != 6) fail(6);
    if (title[0] != 'R' || title[1] != '3' || title[2] != ' ' || title[3] != 'W') fail(7);
    if (SetWindowTextW(hwnd, win_title2) != 1) fail(8);
    if (GetWindowTextLengthW(hwnd) != 7) fail(9);

    /* 3. dirty rect state + ValidateRect */
    rc[0] = rc[1] = rc[2] = rc[3] = -1;
    if (GetUpdateRect(hwnd, rc, 0) != 1) fail(10);
    if (rc[0] != 0 || rc[1] != 0 || rc[2] != 120 || rc[3] != 80) fail(11);
    if (!ValidateRect(hwnd, 0)) fail(12);
    if (GetUpdateRect(hwnd, rc, 0) != 0) fail(13);
    if (!NtUserWindowFromPoint(230, 150)) fail(14);
    if (NtUserWindowFromPoint(230, 150) != hwnd) fail(15);

    /* 4. message loop: Post -> GetQueueStatus -> PeekMessage -> Dispatch */
    if (!PostMessageW(hwnd, 0x0407u, 0x1111222233334444ULL, 0x5555666677778888LL)) fail(16);
    if ((GetQueueStatus(0xffu) & 0x0008u) == 0) fail(17);
    for (i = 0; i < 48; i++) msg[i] = 0;
    if (PeekMessageW(msg, hwnd, 0x0407u, 0x0407u, 1 /* PM_REMOVE */) != 1) fail(18);
    if (rd64(msg, 0) != hwnd || rd64(msg, 8) != 0x0407u ||
        rd64(msg, 16) != 0x1111222233334444ULL ||
        rd64(msg, 24) != 0x5555666677778888ULL) fail(19);
    if (DispatchMessageW(msg) != 0) fail(20);
    if (PeekMessageW(msg, hwnd, 0, 0, 0) != 0) fail(21);

    /* second loop turn via blocking GetMessageW on a posted message */
    if (!PostMessageW(hwnd, 0x0408u, 0xAAAAULL, 0xBBBBLL)) fail(22);
    for (i = 0; i < 48; i++) msg[i] = 0;
    if (GetMessageW(msg, hwnd, 0, 0) != 1) fail(23);
    if (rd64(msg, 0) != hwnd || rd64(msg, 8) != 0x0408u ||
        rd64(msg, 16) != 0xAAAAULL || rd64(msg, 24) != 0xBBBBLL) fail(24);
    TranslateMessage(msg);
    if (DispatchMessageW(msg) != 0) fail(25);

    /* 5. GDI drawing into the window DC (gdi32.dll + direct win32u NtGdiGetPixel) */
    dc = GetDC(hwnd);
    if (!dc) fail(26);
    brush = CreateSolidBrush(0x00112233u);
    if (!brush) fail(27);
    SelectObject(dc, brush);
    if (Rectangle(dc, 10, 10, 60, 50) != 1) fail(28);
    if (SetPixel(dc, 20, 20, 0x00AABBCCu) != 0x00AABBCCu) fail(29);
    if (GetPixel(dc, 20, 20) != 0x00AABBCCu) fail(30);
    if (GetPixel(dc, 30, 30) != 0x00112233u) fail(31);
    if (NtGdiGetPixel(dc, 30, 30) != 0x00112233u) fail(32);

    /* 6. composite and verify the primary surface via GetDC(NULL)+GetPixel */
    if (NtUserPaintDesktop(0) != 1) fail(33);
    pdc = GetDC(0);
    if (!pdc) fail(34);
    if (GetPixel(pdc, 200 + 30, 120 + 30) != 0x00112233u) fail(35);
    if (GetPixel(pdc, 200 + 20, 120 + 20) != 0x00AABBCCu) fail(36);
    if (ReleaseDC(hwnd, dc) != 1) fail(37);
    q = DeleteObject(brush);
    if (!q) fail(38);

    /* 7. teardown */
    if (DestroyWindow(hwnd) != 1) fail(39);
    if (IsWindow(hwnd)) fail(40);

    /* 8. round 27: WNDCLASSEXW registration + ring3 WNDPROC callbacks */
    {
        WNDCLASSEXW_R3 wc, ci;
        u64 hwnd2, oldproc, ret;
        u32 k;
        for (k = 0; k < sizeof(wc); k++) ((u8 *)&wc)[k] = 0;
        wc.cbSize = 0x50u;
        wc.style = 0x0023u; /* CS_VREDRAW|CS_HREDRAW|CS_DBLCLKS */
        wc.lpfnWndProc = (u64)&r3_wndproc;
        wc.hInstance = 0x11112222u;
        wc.hIcon = 0x33334444u;
        wc.hCursor = 0x55556666u;
        wc.hbrBackground = 0x77778888u;
        wc.lpszMenuName = 0;
        wc.lpszClassName = (u64)cls_wnd;
        wc.hIconSm = 0x9999AAAAu;
        if (!RegisterClassExW(&wc)) fail(41);
        for (k = 0; k < sizeof(ci); k++) ((u8 *)&ci)[k] = 0;
        if (!GetClassInfoExW(0, cls_wnd, &ci)) fail(42);
        if (ci.cbSize != 0x50u || ci.style != 0x0023u ||
            ci.lpfnWndProc != (u64)&r3_wndproc ||
            ci.hInstance != 0x11112222u || ci.hIcon != 0x33334444u ||
            ci.hCursor != 0x55556666u || ci.hbrBackground != 0x77778888u ||
            ci.hIconSm != 0x9999AAAAu ||
            !weq_ci((const u16 *)ci.lpszClassName, cls_wnd)) fail(43);
        if (RegisterClassExW((const void *)0)) fail(44); /* NULL class rejected */

        hwnd2 = CreateWindowExW(0, cls_wnd, wnd_title,
                                0x90000000u /* WS_POPUP|WS_VISIBLE */,
                                320, 160, 160, 120, 0, 0, 0, 0);
        if (!hwnd2) fail(45);
        if (wnd_create_cnt != 1 || wnd_seen_hwnd != hwnd2) fail(46);
        if (wnd_show_cnt != 1 || wnd_size_cnt != 1) fail(47);
        if (GetWindowLongPtrW(hwnd2, -4) != (u64)&r3_wndproc) fail(48);

        /* posted message dispatched by ring3 DispatchMessageW -> WNDPROC */
        if (!PostMessageW(hwnd2, 0x0801u, 0xCAFEBABEULL, 0x12345678LL)) fail(49);
        for (k = 0; k < 48; k++) msg[k] = 0;
        if (PeekMessageW(msg, hwnd2, 0x0801u, 0x0801u, 1) != 1) fail(50);
        if (((MSG48_R3 *)msg)->hwnd != hwnd2 ||
            ((MSG48_R3 *)msg)->message != 0x0801u) fail(51);
        if ((u64)DispatchMessageW(msg) != 0x55AAu) fail(52);
        if (wnd_user_cnt != 1 || wnd_last_wp != 0xCAFEBABEULL ||
            wnd_last_lp != 0x12345678ULL) fail(53);

        /* synchronous SendMessageW calls ring3 WNDPROC directly */
        if ((u64)SendMessageW(hwnd2, 0x0802u, 0x1111u, 0x2222LL) != 0x66BBu) fail(54);
        if (wnd_user2_cnt != 1 || wnd_last_wp != 0x1111u ||
            wnd_last_lp != 0x2222ULL) fail(55);

        /* unhandled message reaches ring3 DefWindowProcW -> kernel default */
        if ((u64)SendMessageW(hwnd2, 0x0084u /* WM_NCHITTEST */, 0, 0) != 0) fail(56);
        /* ReactOS DefWindowProc WM_NCHITTEST -> GetNCHitEx: point (330,180)
         * is inside hwnd2 (320,160,160x120), so HTCLIENT(1) is returned. */
        if ((u64)SendMessageW(hwnd2, 0x0084u, 0, (180LL << 16) | 330LL) != 1) fail(77);
        /* ReactOS defwnd.c WM_MOUSEACTIVATE: caption LButton -> MA_NOACTIVATE(3),
         * otherwise MA_ACTIVATE(1). */
        if ((u64)SendMessageW(hwnd2, 0x0021u, 0, (0x0201LL << 16) | 2LL) != 3) fail(78);
        if ((u64)SendMessageW(hwnd2, 0x0021u, 0, 0) != 1) fail(79);
        if (wnd_def_cnt == 0) fail(57);

        /* UpdateWindow -> WM_PAINT -> BeginPaint -> GDI -> EndPaint -> composite */
        if (!UpdateWindow(hwnd2)) fail(58);
        if (wnd_paint_cnt != 1 || !wnd_paint_hdc) fail(59);
        if (wnd_paint_rc[0] != 0 || wnd_paint_rc[1] != 0 ||
            wnd_paint_rc[2] != 160 || wnd_paint_rc[3] != 120) fail(60);
        if (GetUpdateRect(hwnd2, rc, 0) != 0) fail(61);
        pdc = GetDC(0);
        if (!pdc) fail(62);
        if (GetPixel(pdc, 320 + 12, 160 + 12) != 0x00778899u) fail(63);
        if (GetPixel(pdc, 320 + 20, 160 + 20) != 0x00445566u) fail(64);

        /* Get/SetWindowLongPtrW(GWLP_WNDPROC) swaps ring3 callback */
        oldproc = GetWindowLongPtrW(hwnd2, -4);
        if (oldproc != (u64)&r3_wndproc) fail(65);
        if (SetWindowLongPtrW(hwnd2, -4, (u64)&r3_wndproc2) != oldproc) fail(66);
        if (GetWindowLongPtrW(hwnd2, -4) != (u64)&r3_wndproc2) fail(67);
        ret = SendMessageW(hwnd2, 0x0803u, 0, 0);
        if (ret != 0x777u || wnd_alt_cnt != 1) fail(68);
        if (SetWindowLongPtrW(hwnd2, -4, oldproc) != (u64)&r3_wndproc2) fail(69);
        if (GetWindowLongPtrW(hwnd2, -4) != (u64)&r3_wndproc) fail(70);

        /* DestroyWindow invokes WM_DESTROY + WM_NCDESTROY on ring3 WNDPROC */
        if (DestroyWindow(hwnd2) != 1) fail(71);
        if (wnd_destroy_cnt != 1 || wnd_ncdestroy_cnt != 1) fail(72);
        if (IsWindow(hwnd2)) fail(73);

        /* UnregisterClassW removes ring3 + kernel class entry */
        if (UnregisterClassW(cls_wnd, 0x11112222u) != 1) fail(74);
        for (k = 0; k < sizeof(ci); k++) ((u8 *)&ci)[k] = 0;
        if (GetClassInfoExW(0, cls_wnd, &ci)) fail(75);
        if (UnregisterClassW(cls_wnd2, 0) != 0) fail(76);
    }

    /* 9. round 29: bottom-up GDI/USER compatibility APIs */
    {
        u64 mdc, mbmp, wbr, cur1, cur2;
        SIZE_I32 sz;
        RECT_I32 rct, calc;
        i32 xx, yy, redcnt, bluecnt, ret;

        pdc = GetDC(0);
        if (!pdc) fail(100);
        if ((i32)GetDeviceCaps(pdc, 8) != 1280) fail(101);
        if ((i32)GetDeviceCaps(pdc, 10) != 720) fail(102);
        if ((i32)GetDeviceCaps(pdc, 12) != 32) fail(103);
        if ((i32)GetDeviceCaps(pdc, 14) != 1) fail(104);
        if ((i32)GetDeviceCaps(pdc, 88) != 96) fail(105);
        if ((i32)GetDeviceCaps(pdc, 90) != 96) fail(106);
        if ((i32)GetDeviceCaps(pdc, 4) != 339) fail(107);
        if ((i32)GetDeviceCaps(pdc, 6) != 191) fail(108);
        if ((i32)GetDeviceCaps(pdc, 28) != 0x1ff) fail(109);
        if ((i32)GetDeviceCaps(pdc, 30) != 0xfe) fail(110);
        if ((i32)GetDeviceCaps(pdc, 32) != 0xff) fail(111);
        if ((i32)GetDeviceCaps(pdc, 34) != 0x5800) fail(112);
        if ((i32)GetDeviceCaps(pdc, 24) != -1) fail(113);
        if ((i32)GetDeviceCaps(pdc, 36) != 1) fail(114);
        if ((i32)GetDeviceCaps(pdc, 106) != 20) fail(115);
        if ((i32)GetDeviceCaps(pdc, 108) != 24) fail(116);
        if ((i32)GetDeviceCaps(pdc, 38) != 1) fail(117);
        if ((i32)GetDeviceCaps(pdc, 116) != 60) fail(118);
        if ((i32)GetDeviceCaps(pdc, 118) != 1280) fail(119);
        if ((i32)GetDeviceCaps(pdc, 117) != 720) fail(120);
        if ((i32)GetDeviceCaps(pdc, 999) != 0) fail(121);
        if ((i32)GetDeviceCaps(0, 8) != 0) fail(122);

        if (GetSystemMetrics(0) != 1280 || GetSystemMetrics(1) != 720) fail(123);
        if (GetSystemMetrics(4) != 31 || GetSystemMetrics(5) != 1) fail(124);
        if (GetSystemMetrics(49) != 16 || GetSystemMetrics(80) != 1 ||
            GetSystemMetrics(75) != 1) fail(125);
        if (GetSystemMetrics(78) != 1280 || GetSystemMetrics(79) != 720) fail(126);
        if (GetSystemMetrics(0x2000) != 0 || GetSystemMetrics(12345) != 0) fail(127);

        cur1 = LoadCursorW(0, (const u16 *)(u64)32512u); /* IDC_ARROW */
        cur2 = LoadCursorW(0, (const u16 *)(u64)32649u); /* IDC_HAND */
        if (!cur1 || !cur2 || cur1 == cur2) fail(128);
        if (LoadCursorW(0, 0) != 0) fail(129);
        if (!LoadIconW(0, (const u16 *)(u64)32512u)) fail(130);
        if (LoadIconW(0, 0) != 0) fail(131);

        mdc = CreateCompatibleDC(0);
        if (!mdc) fail(132);
        mbmp = CreateCompatibleBitmap(pdc, 120, 64);
        if (!mbmp) fail(133);
        if (!SelectObject(mdc, mbmp)) fail(134);
        wbr = CreateSolidBrush(0x00ffffffu);
        if (!wbr) fail(135);
        rct.left = 0; rct.top = 0; rct.right = 120; rct.bottom = 64;
        if (FillRect(mdc, &rct, wbr) != 1) fail(136);
        if (GetPixel(mdc, 0, 0) != 0x00ffffffu) fail(137);
        if (GetPixel(mdc, 119, 63) != 0x00ffffffu) fail(138);
        DeleteObject(wbr);

        SetTextColor(mdc, 0x00ff0000u);
        SetBkColor(mdc, 0x00ffffffu);
        if (TextOutW(mdc, 2, 2, s_hello, 5) != 1) fail(139);
        redcnt = 0;
        for (yy = 0; yy < 20; yy++)
            for (xx = 0; xx < 80; xx++) {
                u32 c = GetPixel(mdc, xx, yy);
                if (((c >> 16) & 0xffu) >= 0xc0u && ((c >> 8) & 0xffu) <= 0x90u && (c & 0xffu) <= 0x90u)
                    redcnt++;
            }
        if (redcnt < 10) fail(140);
        if (GetTextExtentPoint32W(mdc, s_hello, 5, &sz) != 1) fail(141);
        if (sz.cx <= 0 || sz.cx > 100 || sz.cy <= 0) fail(142);

        rct.left = 40; rct.top = 0; rct.right = 100; rct.bottom = 16;
        SetBkColor(mdc, 0x0000ff00u);
        SetTextColor(mdc, 0x000000ffu);
        if (ExtTextOutW(mdc, 42, 2, 0x0002u /* ETO_OPAQUE */, &rct,
                        s_hello, 5, 0) != 1) fail(143);
        if (GetPixel(mdc, 40, 0) != 0x0000ff00u) fail(144);
        if (GetPixel(mdc, 99, 15) != 0x0000ff00u) fail(145);
        bluecnt = 0;
        for (yy = 0; yy < 16; yy++)
            for (xx = 40; xx < 100; xx++) {
                u32 c = GetPixel(mdc, xx, yy);
                if ((c & 0xffu) >= 0xc0u && ((c >> 16) & 0xffu) <= 0x90u && ((c >> 8) & 0xffu) <= 0x90u)
                    bluecnt++;
            }
        if (bluecnt < 5) fail(146);

        SetBkColor(mdc, 0x00ffffffu);
        SetTextColor(mdc, 0x00ff0000u);
        calc.left = 0; calc.top = 0; calc.right = 200; calc.bottom = 100;
        ret = DrawTextW(mdc, s_hello, 5, &calc, 0x0400u | 0x0020u);
        if (ret <= 0) fail(147);
        if (calc.right <= 0 || calc.bottom <= 0) fail(148);
        if (calc.bottom != ret) fail(149);
        rct.left = 4; rct.top = 24; rct.right = 110; rct.bottom = 56;
        ret = DrawTextW(mdc, s_hello, 5, &rct, 0x0020u | 0x0001u | 0x0004u);
        if (ret <= 0) fail(150);
        redcnt = 0;
        for (yy = 24; yy < 56; yy++)
            for (xx = 4; xx < 110; xx++) {
                u32 c = GetPixel(mdc, xx, yy);
                if (((c >> 16) & 0xffu) >= 0xc0u && ((c >> 8) & 0xffu) <= 0x90u && (c & 0xffu) <= 0x90u)
                    redcnt++;
            }
        if (redcnt < 10) fail(151);
        rct.left = 0; rct.top = 20; rct.right = 35; rct.bottom = 64;
        ret = DrawTextW(mdc, s_hello_world, 11, &rct, 0x0010u /* DT_WORDBREAK */);
        if (ret <= sz.cy) fail(152);
        DeleteObject(mbmp);
    }

    /* round 30: Edge USER32/GDI32 export completion exercised end-to-end at CPL3 */
    {
        u32 np, nm, topo, rd, need, fmt, seq;
        i32 gw[2];
        u8 paths[72], modes[128], info[420], mi[104];
        u8 lb[16], lfw[92], lfout[92], rgd[64];
        u16 kln[16], cn[64], rm[16], fname[16], dispn[16];
        u64 hm, hcur0, rg1, rg2, gdc, gbmp, obr, ep, hf, ddc, q;
        i32 bez[3], boxrc[4];
        u32 xf[6], xo[6];
        i32 rrgn[4];

        /* DisplayConfig: buffer sizes, path+mode query, device names */
        np = nm = 0;
        if (GetDisplayConfigBufferSizes(0, &np, &nm) != 0 || np != 1 || nm != 2) fail(160);
        np = nm = 0;
        if (GetDisplayConfigBufferSizes(0x10 /* QDC_VIRTUAL_MODE_AWARE */, &np, &nm) != 0 || np != 1 || nm != 3) fail(160);
        np = 1; nm = 2; topo = 0;
        for (i = 0; i < 72; i++) paths[i] = 0xAA;
        for (i = 0; i < 128; i++) modes[i] = 0xAA;
        if (QueryDisplayConfig(0, &np, paths, &nm, modes, &topo) != 0) fail(161);
        if (np != 1 || nm != 2 || topo != 1) fail(162);
        if (*(u32 *)(paths + 16) != 1 || *(u32 *)(paths + 36) != 0x80000000u ||
            *(u32 *)(paths + 68) != 1) fail(163);
        if (*(u32 *)(modes + 0) != 1 || *(u32 *)(modes + 16) != 1280 ||
            *(u32 *)(modes + 64 + 40) != 1280 || *(u32 *)(modes + 64 + 0) != 2) fail(164);
        for (i = 0; i < 84; i++) info[i] = 0;
        *(u32 *)(info + 0) = 1; *(u32 *)(info + 4) = 84;
        *(u32 *)(info + 8) = 0x1234; *(u32 *)(info + 12) = 0; *(u32 *)(info + 16) = 0;
        if (DisplayConfigGetDeviceInfo(info) != 0) fail(165);
        if (((u16 *)(info + 20))[4] != 'D' || ((u16 *)(info + 20))[11] != '1') fail(166);
        for (i = 0; i < 420; i++) info[i] = 0;
        *(u32 *)(info + 0) = 2; *(u32 *)(info + 4) = 420;
        *(u32 *)(info + 8) = 0x1234; *(u32 *)(info + 12) = 0; *(u32 *)(info + 16) = 1;
        if (DisplayConfigGetDeviceInfo(info) != 0) fail(167);
        if (*(u32 *)(info + 24) != 0x80000000u || *(u32 *)(info + 32) != 1) fail(168);
        if (((u16 *)(info + 36))[0] != 'G' || ((u16 *)(info + 36))[1] != 'e') fail(169);
        if (((u16 *)(info + 164))[0] != '\\' || ((u16 *)(info + 164))[4] != 'D') fail(170);
        for (i = 0; i < 276; i++) info[i] = 0;
        *(u32 *)(info + 0) = 4; *(u32 *)(info + 4) = 276;
        *(u32 *)(info + 8) = 0x1234;
        if (DisplayConfigGetDeviceInfo(info) != 0) fail(171);
        if (((u16 *)(info + 20))[0] != '\\' || ((u16 *)(info + 20))[2] != '?' ||
            ((u16 *)(info + 20))[4] != 'P') fail(172);

        /* monitors */
        hm = MonitorFromPoint(100ull | (100ull << 32), 0);
        if (hm != 0x10001ull) fail(173);
        for (i = 0; i < 104; i++) mi[i] = 0;
        *(u32 *)(mi + 0) = 104;
        if (!GetMonitorInfoW(hm, mi)) fail(174);
        if (*(i32 *)(mi + 12) != 1280 || *(i32 *)(mi + 16) != 720 ||
            *(u32 *)(mi + 36) != 1) fail(175);
        if (((u16 *)(mi + 40))[4] != 'D' || ((u16 *)(mi + 40))[11] != '1') fail(176);

        /* keyboard layout / caret / cursor handle / registered window message */
        if (GetKeyboardLayout(0) != 0x04090409ull) fail(177);
        for (i = 0; i < 16; i++) kln[i] = 0xFFFF;
        if (!GetKeyboardLayoutNameW(kln) || kln[5] != '4' || kln[7] != '9' || kln[8] != 0) fail(178);
        if (GetCaretBlinkTime() != 530) fail(179);
        if (GetRawInputDeviceList(0, &rd, 16) != 2 || rd != 2) fail(180);
        {
            u8 dl[32];
            for (i = 0; i < 32; i++) dl[i] = 0;
            rd = 2;
            if (GetRawInputDeviceList(dl, &rd, 16) != 2 || rd != 2) fail(181);
            if (rd64(dl, 0) != 0x00050001ull || rd64(dl, 16) != 0x00050002ull) fail(182);
            need = 64;
            if (GetRawInputDeviceInfoW(0x50001ull, 0x20000007u, cn, &need) == 0) fail(183);
            if (((char *)cn)[4] != 'A' || ((char *)cn)[5] != 'C') fail(184);
        }
        {
            u8 lii[8];
            *(u32 *)(lii + 0) = 8; *(u32 *)(lii + 4) = 0;
            if (!GetLastInputInfo(lii)) fail(185);
        }
        hcur0 = GetCursor();
        if (hcur0 != 0x70007F00ull) fail(186);
        if (SetCursor(0x1234ull) != hcur0) fail(187);
        if (GetCursor() != 0x1234ull) fail(188);
        if (SetCursor(hcur0) != 0x1234ull || GetCursor() != hcur0) fail(189);
        {
            static const u16 rwm[] = { 'R','3','0','E','d','g','e','M','s','g',0 };
            q = RegisterWindowMessageW(rwm);
            if (q < 0xC000u) fail(190);
            if (RegisterWindowMessageW(rwm) != q) fail(191);
        }

        /* GDI regions: CreateRectRgnIndirect/EqualRgn/SetRectRgn/GetRgnBox/GetRegionData */
        rrgn[0] = 5; rrgn[1] = 7; rrgn[2] = 25; rrgn[3] = 35;
        rg1 = CreateRectRgnIndirect(rrgn);
        rg2 = CreateRectRgnIndirect(rrgn);
        if (!rg1 || !rg2) fail(192);
        if (!EqualRgn(rg1, rg2)) fail(193);
        if (!SetRectRgn(rg2, 6, 7, 25, 35)) fail(194);
        if (EqualRgn(rg1, rg2)) fail(195);
        if (GetRegionData(rg1, 0, 0) != 48) fail(196);
        for (i = 0; i < 64; i++) rgd[i] = 0;
        if (GetRegionData(rg1, 64, rgd) != 48 || *(u32 *)(rgd + 8) != 1) fail(197);
        if (GetRgnBox(rg1, rrgn) != 2) fail(198);
        if (rrgn[0] != 5 || rrgn[1] != 7 || rrgn[2] != 25 || rrgn[3] != 35) fail(199);
        DeleteObject(rg1); DeleteObject(rg2);

        /* GDI DC path recording + PolyBezierTo (private bridge 0x1F73) + FillPath */
        gdc = CreateCompatibleDC(0);
        if (!gdc) fail(200);
        gbmp = CreateCompatibleBitmap(gdc, 96, 96);
        if (!gbmp) fail(201);
        SelectObject(gdc, gbmp);
        if (!BeginPath(gdc)) fail(202);
        if (!MoveToEx(gdc, 4, 4, 0)) fail(203);
        {
            /* PolyBezierTo count is POINT count (Win32 semantics): one cubic
             * segment = 3 points = 6 i32 coordinates. */
            i32 bez6[6];
            bez6[0] = 20; bez6[1] = 4; bez6[2] = 36; bez6[3] = 4; bez6[4] = 40; bez6[5] = 20;
            if (!PolyBezierTo(gdc, bez6, 3)) fail(204);
        }
        if (!LineTo(gdc, 40, 40)) fail(205);
        if (!CloseFigure(gdc)) fail(206);
        if (!EndPath(gdc)) fail(207);
        if (!StrokePath(gdc)) fail(208);

        /* fill a triangle with solid brush and verify real pixels */
        brush = CreateSolidBrush(0x0011AA22u);
        if (!brush) fail(209);
        SelectObject(gdc, brush);
        if (!BeginPath(gdc)) fail(210);
        if (!MoveToEx(gdc, 4, 4, 0) || !LineTo(gdc, 40, 4) || !LineTo(gdc, 40, 40)) fail(211);
        if (!CloseFigure(gdc) || !EndPath(gdc)) fail(212);
        if (!FillPath(gdc)) fail(213);
        if (GetPixel(gdc, 30, 10) != 0x0011AA22u) fail(214);
        if (!BeginPath(gdc)) fail(215);
        if (!MoveToEx(gdc, 2, 60, 0) || !LineTo(gdc, 50, 60) || !LineTo(gdc, 50, 90)) fail(216);
        if (!CloseFigure(gdc) || !EndPath(gdc)) fail(217);
        if (!StrokeAndFillPath(gdc)) fail(218);
        if (GetPixel(gdc, 40, 70) != 0x0011AA22u) fail(219);

        /* GDI object queries / pen / font / display DC / transforms */
        obr = CreateSolidBrush(0x00112233u);
        if (!obr) fail(220);
        if (GetObjectType(obr) != 2) fail(221);
        for (i = 0; i < 16; i++) lb[i] = 0;
        if (GetObjectW(obr, 16, lb) != 16) fail(222);
        if (*(u32 *)(lb + 4) != 0x00112233u) fail(223);
        SelectObject(gdc, obr);
        if (GetCurrentObject(gdc, 2) != obr) fail(224);
        if (GetCurrentObject(gdc, 7) != gbmp) fail(225);
        for (i = 0; i < 16; i++) lb[i] = 0;
        *(u32 *)(lb + 4) = 0x0000FF00u;
        ep = ExtCreatePen(0, 2, lb, 0, 0);
        if (!ep) fail(226);
        if (GetObjectType(ep) != 1) fail(227);
        DeleteObject(ep);
        for (i = 0; i < 92; i++) lfw[i] = 0;
        *(i32 *)(lfw + 0) = -12; *(i32 *)(lfw + 16) = 400;
        lfw[28] = 'N'; lfw[30] = 'T'; lfw[32] = '1'; lfw[34] = '0';
        hf = CreateFontIndirectW(lfw);
        if (!hf) fail(228);
        if (GetObjectType(hf) != 6) fail(229);
        for (i = 0; i < 92; i++) lfout[i] = 0;
        if (GetObjectW(hf, 92, lfout) != 92) fail(230);
        if (*(i32 *)(lfout + 0) != -12 || *(u16 *)(lfout + 28) != 'N') fail(231);
        DeleteObject(hf);
        xf[0] = 0x3F800000u; xf[1] = 0; xf[2] = 0; xf[3] = 0x3F800000u;
        xf[4] = 0x41200000u; xf[5] = 0x41A00000u; /* dx=10, dy=20 */
        if (!SetWorldTransform(gdc, xf)) fail(232);
        for (i = 0; i < 6; i++) xo[i] = 0;
        if (!GetWorldTransform(gdc, xo)) fail(233);
        if (xo[0] != 0x3F800000u || xo[4] != 0x41200000u || xo[5] != 0x41A00000u) fail(234);
        if (!ModifyWorldTransform(gdc, 0, 1 /* MWT_IDENTITY */)) fail(235);
        if (!GetWorldTransform(gdc, xo)) fail(236);
        if (xo[4] != 0 || xo[5] != 0) fail(237);
        if (!GetCharWidthW(gdc, 'A', 'B', gw) || gw[0] <= 0 || gw[1] <= 0) fail(238);
        {
            char face[32];
            for (i = 0; i < 32; i++) face[i] = 0;
            if (GetTextFaceA(gdc, 32, face) <= 0 || face[0] != 'S') fail(239);
        }
        dispn[0] = 'D'; dispn[1] = 'I'; dispn[2] = 'S'; dispn[3] = 'P';
        dispn[4] = 'L'; dispn[5] = 'A'; dispn[6] = 'Y'; dispn[7] = 0;
        ddc = CreateDCW(dispn, 0, 0, 0);
        if (!ddc) fail(240);
        if (!DeleteDC(ddc)) fail(241);

        /* clipboard + user objects + real temp window for GR_USEROBJECTS */
        hwnd = CreateWindowExW(0, cls_name, win_title, 0x90000000u,
                               500, 300, 80, 60, 0, 0, 0, 0);
        if (!hwnd) fail(242);
        if (GetGuiResources((u64)-1, 1) == 0) fail(243);
        if (!OpenClipboard(hwnd)) fail(244);
        if (!EmptyClipboard()) fail(245);
        fname[0] = 'R'; fname[1] = '3'; fname[2] = '0'; fname[3] = 'E'; fname[4] = 'd';
        fname[5] = 'g'; fname[6] = 'e'; fname[7] = 'F'; fname[8] = 'm'; fname[9] = 't'; fname[10] = 0;
        fmt = RegisterClipboardFormatW(fname);
        if (fmt < 0xC000u) fail(246);
        if (SetClipboardData(fmt, 0x1122334455667788ull) != 0x1122334455667788ull) fail(247);
        if (!IsClipboardFormatAvailable(fmt)) fail(248);
        if (GetClipboardData(fmt) != 0x1122334455667788ull) fail(249);
        seq = GetClipboardSequenceNumber();
        if (seq == 0) fail(250);
        if (EnumClipboardFormats(0) != fmt) fail(251);
        for (i = 0; i < 64; i++) cn[i] = 0;
        if (GetClipboardFormatNameW(fmt, cn, 64) <= 0 || cn[0] != 'R' || cn[1] != '3') fail(252);
        if (!CloseClipboard()) fail(253);
        if (!DestroyWindow(hwnd)) fail(254);
        if (IsWindow(hwnd)) fail(255);
        DeleteObject(brush);
        DeleteObject(obr);
        DeleteObject(gbmp);
        DeleteDC(gdc);
        (void)gw; (void)boxrc; (void)rm; (void)seq; (void)mi; (void)paths; (void)modes; (void)info;
    }

    r3_display(s_pass, (u32)(sizeof(s_pass) - 2));
    r3_exit(0);

    r3_display(s_pass, (u32)(sizeof(s_pass) - 2));
    r3_exit(0);
}
