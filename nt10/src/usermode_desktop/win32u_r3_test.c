/* Tiny freestanding ring3 PE64 user32/win32u/gdi32 end-to-end probe.
 * Booted as \compat\python.exe with modules.pak = r3_user32_test.pak, which
 * maps nt10_user32.dll; imports also bind nt10_gdi32.dll and nt10_win32u.dll.
 * Exercises: packed CreateWindowExW -> IsWindow/SetWindowText/GetUpdateRect ->
 * PostMessage/GetQueueStatus/PeekMessage/GetMessage/DispatchMessage ->
 * GetDC + CreateSolidBrush/SelectObject/Rectangle/SetPixel/GetPixel ->
 * NtUserPaintDesktop composite -> primary-DC GetPixel -> DestroyWindow.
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
/* nt10_gdi32.dll */
extern u64 CreateSolidBrush(u32 color);
extern u64 SelectObject(u64 hdc, u64 obj);
extern u64 DeleteObject(u64 obj);
extern i32 Rectangle(u64 hdc, i32 l, i32 t, i32 r, i32 b);
extern u32 SetPixel(u64 hdc, i32 x, i32 y, u32 color);
extern u32 GetPixel(u64 hdc, i32 x, i32 y);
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
static const u16 text_buf[16];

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

    r3_display(s_pass, (u32)(sizeof(s_pass) - 2));
    r3_exit(0);
}
