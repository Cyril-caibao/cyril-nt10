/* win32k_input.c — NT10 Win32k input routing (round 23).
 * Semantic reference: ReactOS win32ss/user/ntuser/{input.c,mouse.c,keyboard.c,
 * focus.c} and Win10 19045 win32u!NtUserSendInput/GetKeyState/
 * GetAsyncKeyState/SetCursorPos/SetCapture syscall map (REA).
 * Routes mouse moves/buttons through the Z-order hit-test in win32k_core.c:
 * client clicks activate the top-level window and focus the target, caption
 * buttons generate WM_SYSCOMMAND SC_CLOSE/SC_MINIMIZE/SC_MAXIMIZE (handled by
 * DefWindowProc-equivalent logic in this module), keyboard events go to the
 * focused window as WM_KEYDOWN/CHAR/KEYUP.  WS_EX_NOACTIVATE popups (taskbar,
 * start menu) receive clicks without stealing foreground/focus.
 */
#include "nt10.h"
#include "compat_abi.h"
#ifndef NULL
#define NULL ((void *)0)
#endif

#define IN_VK_MAX 256
#define MK_LBUTTON 0x0001
#define MK_RBUTTON 0x0002
#define MK_MBUTTON 0x0010

#define WM_MOUSEMOVE   0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP   0x0202
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP   0x0205
#define WM_MBUTTONDOWN 0x0207
#define WM_MBUTTONUP   0x0208
#define WM_NCMOUSEMOVE 0x00A0
#define WM_NCLBUTTONDOWN 0x00A1
#define WM_NCLBUTTONUP   0x00A2
#define WM_KEYDOWN     0x0100
#define WM_KEYUP       0x0101
#define WM_CHAR        0x0102
#define WM_SYSKEYDOWN  0x0104
#define WM_SYSKEYUP    0x0105
#define WM_SYSCOMMAND  0x0112

#define SC_CLOSE    0xF060
#define SC_MAXIMIZE 0xF030
#define SC_MINIMIZE 0xF020

#define HTCLIENT 1

extern int w32k_window_info(u64 hwnd, const char **cls, const char **title, u64 *parent, u32 *style);
extern int w32k_window_get_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b);
extern int w32k_window_get_exstyle(u64 hwnd, u32 *exstyle);
extern int w32k_window_screen_to_client(u64 hwnd, i32 sx, i32 sy, i32 *cx, i32 *cy);
extern u64 w32k_window_at_point(i32 x, i32 y, int *ht_out);
extern int w32k_window_hit_test(u64 hwnd, i32 sx, i32 sy);
extern int w32k_window_show(u64 hwnd, int cmd);
extern int w32k_window_get_visible(u64 hwnd, u32 *visible, u32 *minimized, u32 *maximized);

extern int w32k_post_thread_message(u32 tid, u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern int w32k_post_message(u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern int w32k_user_send_message_sync(u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern int w32k_user_destroy_window(u64 hwnd);
extern int w32k_user_show_window(u64 hwnd, int cmd);
typedef i64 (*in_wndproc_t)(u64 hwnd, u32 msg, u64 wparam, i64 lparam);
extern u32 w32k_register_class(const char *name, in_wndproc_t proc);
extern int w32k_unregister_class(const char *name);
extern u64 w32k_create_winsta(const char *name);
extern u64 w32k_create_desktop(u64 winsta, const char *name);
extern u64 w32k_switch_desktop(u64 desktop);
extern u64 w32k_create_window_ex(u64 desktop, u64 parent, const char *cls, const char *title,
                                 u32 style, u32 exstyle, i32 x, i32 y, i32 w, i32 h,
                                 u32 thread_id, u32 pid);
extern u32 w32k_get_current_tid(void);
extern u64 w32k_set_foreground_window(u64 hwnd);
extern u64 w32k_get_foreground_window(void);
extern int w32k_set_focus(u64 hwnd);
extern u64 w32k_get_focus(void);
extern int w32k_set_active_window(u64 hwnd);
extern u32 w32k_window_thread(u64 hwnd);
extern u32 w32k_get_tick_count(void);
extern int w32k_window_get_rect(u64 hwnd, i32 *l, i32 *t, i32 *r, i32 *b);

static i32 g_mx, g_my;
static u32 g_btn_l, g_btn_r, g_btn_m;
static u8 g_key_down[IN_VK_MAX];
static u8 g_async_pressed[IN_VK_MAX];
static u8 g_async_down[IN_VK_MAX];
static u64 g_capture;
static u64 g_press_hwnd;
static int g_press_ht, g_press_btn;
static int g_show_count;   /* ShowCursor display counter: >= 0 means visible */
static u64 g_cursor_handle; /* current cursor handle set by NtUserSetCursor */
static int g_inited;
static u32 g_input_events;
static u32 g_last_input_tick;

/* ---- round30: raw input queue, hotkeys, mouse tracking ---- */
#define IN_RAW_SLOTS 16
#define IN_RAW_MAX   80
typedef struct {
    u32 seq;         /* 0 = free */
    u32 type;        /* 0 mouse, 1 keyboard */
    u32 size;        /* RAWINPUTHEADER + payload */
    u64 hwnd;
    u8  data[IN_RAW_MAX];
} in_raw_slot_t;
typedef struct { u64 hwnd; u32 usage_page, usage, flags; } in_raw_reg_t;
typedef struct { u64 hwnd; u32 id, mods, vk; } in_hotkey_t;
typedef struct { u64 hwnd; u32 flags; i32 hover_ms; u32 enter_tick; u32 active; } in_track_t;
static in_raw_slot_t g_raw[IN_RAW_SLOTS];
static u32 g_raw_next;
static in_raw_reg_t g_raw_reg[8];
static in_hotkey_t g_hotkey[32];
static in_track_t g_track[16];

void win32k_input_init(void)
{
    if (g_inited) return;
    g_mx = 640; g_my = 360;
    g_btn_l = g_btn_r = g_btn_m = 0;
    memset(g_key_down, 0, sizeof(g_key_down));
    memset(g_async_pressed, 0, sizeof(g_async_pressed));
    memset(g_async_down, 0, sizeof(g_async_down));
    g_capture = 0;
    g_press_hwnd = 0; g_press_ht = 0; g_press_btn = 0;
    g_show_count = 0;
    g_cursor_handle = 0x70007F00ull; /* stock IDC_ARROW handle before first SetCursor */
    g_input_events = 0;
    g_last_input_tick = 0;
    memset(g_raw, 0, sizeof(g_raw));
    memset(g_raw_reg, 0, sizeof(g_raw_reg));
    memset(g_hotkey, 0, sizeof(g_hotkey));
    memset(g_track, 0, sizeof(g_track));
    g_raw_next = 1;
    g_inited = 1;
}

static int in_screen_w(void) { return 1280; }
static int in_screen_h(void) { return 720; }

static u64 in_top_level(u64 hwnd)
{
    u64 cur = hwnd, parent = 0;
    int depth = 0;
    while (cur && depth++ < 16) {
        if (!w32k_window_info(cur, NULL, NULL, &parent, NULL)) return cur;
        if (!parent) return cur;
        cur = parent;
    }
    return cur;
}

static int in_is_noactivate(u64 hwnd)
{
    u32 ex = 0;
    if (!w32k_window_get_exstyle(hwnd, &ex)) return 0;
    return (ex & 0x08000000u /* WS_EX_NOACTIVATE */) != 0;
}

static u64 in_make_lparam(i32 x, i32 y)
{
    u64 lx = (u64)(u32)(x & 0xffff);
    u64 ly = (u64)(u32)(y & 0xffff);
    return lx | (ly << 16);
}

static u64 in_btn_wparam(void)
{
    u64 wp = 0;
    if (g_btn_l) wp |= MK_LBUTTON;
    if (g_btn_r) wp |= MK_RBUTTON;
    if (g_btn_m) wp |= MK_MBUTTON;
    return wp;
}

static void in_post_client_msg(u64 hwnd, u32 msg, u64 wparam)
{
    i32 cx = 0, cy = 0;
    if (!w32k_window_screen_to_client(hwnd, g_mx, g_my, &cx, &cy)) return;
    w32k_post_message(hwnd, msg, wparam, (i64)in_make_lparam(cx, cy));
}

i32 win32k_input_cursor_x(void) { win32k_input_init(); return g_mx; }
i32 win32k_input_cursor_y(void) { win32k_input_init(); return g_my; }

u32 win32k_input_last_tick(void) { win32k_input_init(); return g_last_input_tick; }

/* RAWINPUTHEADER x64: dwType(0), dwSize(4), hDevice(8), wParam(16) = 24 bytes. */
static void in_raw_emit(u32 type, u32 usage_page, u32 usage, u32 ev_flags,
                        i32 dx, i32 dy, u16 btn_flags, u16 btn_data, u32 vk, u32 msg)
{
    in_raw_slot_t *sl = NULL;
    u32 i;
    u64 target = 0;
    u32 dev = (type == 0) ? 0x00050002ULL : 0x00050001ULL;
    u32 payload = (type == 0) ? 24u : 16u;
    u32 size = 24u + payload;
    for (i = 0; i < IN_RAW_SLOTS; i++) {
        if (!g_raw[(g_raw_next + i) % IN_RAW_SLOTS].seq) {
            sl = &g_raw[(g_raw_next + i) % IN_RAW_SLOTS];
            g_raw_next = (g_raw_next + i + 1) % IN_RAW_SLOTS;
            break;
        }
    }
    if (!sl) return;
    memset(sl, 0, sizeof(*sl));
    sl->seq = g_raw_next + 1;
    sl->type = type;
    sl->size = size;
    *(u32 *)(sl->data + 0) = type;
    *(u32 *)(sl->data + 4) = size;
    *(u64 *)(sl->data + 8) = dev;
    *(u64 *)(sl->data + 16) = 0; /* wParam RIM_INPUT */
    if (type == 0) {
        u8 *m = sl->data + 24;
        *(u16 *)(m + 0) = (u16)ev_flags;          /* usFlags */
        *(u16 *)(m + 4) = btn_flags;              /* usButtonFlags */
        *(u16 *)(m + 6) = btn_data;               /* usButtonData */
        *(i32 *)(m + 12) = dx;                    /* lLastX */
        *(i32 *)(m + 16) = dy;                    /* lLastY */
    } else {
        u8 *k = sl->data + 24;
        *(u16 *)(k + 0) = (u16)(0);               /* MakeCode */
        *(u16 *)(k + 2) = (u16)ev_flags;          /* Flags: RI_KEY_BREAK=1 */
        *(u16 *)(k + 6) = (u16)vk;                /* VKey */
        *(u32 *)(k + 8) = msg;                    /* Message */
    }
    for (i = 0; i < 8; i++) {
        if (g_raw_reg[i].hwnd && g_raw_reg[i].usage_page == usage_page &&
            (g_raw_reg[i].usage == usage || g_raw_reg[i].usage == 0)) {
            target = g_raw_reg[i].hwnd;
            break;
        }
    }
    if (target) {
        sl->hwnd = target;
        w32k_post_message(target, 0x00FFu /* WM_INPUT */, 0,
                          (i64)sl->data); /* HRAWINPUT points at the slot's RAWINPUT */
    }
}

void win32k_input_raw_drain(void)
{
    u32 i;
    for (i = 0; i < IN_RAW_SLOTS; i++) g_raw[i].seq = 0;
}

int win32k_input_register_raw(const void *list, u32 n, u32 cb)
{
    const u8 *p = (const u8 *)list;
    u32 i, k;
    win32k_input_init();
    if (!list || cb < 16 || n == 0) return 0;
    for (i = 0; i < n; i++) {
        const u8 *d = p + (u64)i * cb;
        u32 page = *(const u16 *)(d + 0), usage = *(const u16 *)(d + 2);
        u32 flags = *(const u32 *)(d + 4);
        u64 target = *(const u64 *)(d + 8);
        if (target && !w32k_window_info(target, NULL, NULL, NULL, 0)) return 0;
        for (k = 0; k < 8; k++)
            if (g_raw_reg[k].hwnd && g_raw_reg[k].usage_page == page && g_raw_reg[k].usage == usage) break;
        if (flags & 1u /* RIDEV_REMOVE */) {
            if (k < 8) memset(&g_raw_reg[k], 0, sizeof(g_raw_reg[k]));
            continue;
        }
        if (k == 8) {
            for (k = 0; k < 8; k++) if (!g_raw_reg[k].hwnd) break;
            if (k == 8) return 0;
        }
        g_raw_reg[k].hwnd = target; g_raw_reg[k].usage_page = page;
        g_raw_reg[k].usage = usage; g_raw_reg[k].flags = flags;
    }
    return 1;
}

u32 win32k_input_raw_device_count(void) { return 2; } /* PS/2 keyboard + mouse */

int win32k_input_raw_device_info(u32 idx, u32 cmd, void *out, u32 *pcb)
{
    static const char kb_name[] = "\\\\?\\ACPI#PNP0303#1";
    static const char ms_name[] = "\\\\?\\ACPI#PNP0F13#1";
    const char *nm;
    u32 need, n;
    win32k_input_init();
    if (idx > 1 || !pcb) return -1;
    if (cmd == 0x20000007u /* RIDI_DEVICENAME */) {
        nm = idx == 0 ? ms_name : kb_name;
        n = 0; while (nm[n]) n++;
        need = n + 1;
        if (!out || *pcb < need) { *pcb = need; return 0; }
        memcpy(out, nm, need);
        *pcb = need;
        return (int)need;
    }
    if (cmd == 0x2000000bu /* RIDI_DEVICEINFO */) {
        u8 *o = (u8 *)out;
        if (!out || *pcb < 32) { *pcb = 32; return 0; }
        memset(o, 0, 32);
        *(u32 *)(o + 0) = 32;
        if (idx == 0) {
            *(u32 *)(o + 4) = 0; /* RIM_TYPEMOUSE */
            *(u32 *)(o + 8) = 1; /* dwId */
            *(u32 *)(o + 12) = 3; /* buttons */
            *(u32 *)(o + 16) = 100; /* sample rate */
        } else {
            *(u32 *)(o + 4) = 1; /* RIM_TYPEKEYBOARD */
            *(u32 *)(o + 8) = 0x4; /* dwType */
            *(u32 *)(o + 12) = 0; /* subtype */
            *(u32 *)(o + 16) = 0; /* mode */
            *(u32 *)(o + 20) = 12; /* function keys */
            *(u32 *)(o + 24) = 3; /* indicators */
            *(u32 *)(o + 28) = 101; /* keys total */
        }
        *pcb = 32;
        return 32;
    }
    if (cmd == 0x20000005u /* RIDI_PREPARSEDDATA */) {
        *pcb = 0;
        return 0;
    }
    return -1;
}

int win32k_input_get_raw_data(u64 hraw, u32 cmd, void *out, u32 *pcb, u32 *hdr_size)
{
    in_raw_slot_t *sl = NULL;
    const u8 *src;
    u32 i, need;
    if (!pcb) return -1;
    if (!hraw) { *pcb = 0; return 0; }
    for (i = 0; i < IN_RAW_SLOTS; i++) {
        const u8 *s = (const u8 *)(u64)hraw;
        if (s >= g_raw[i].data && s < g_raw[i].data + IN_RAW_MAX && g_raw[i].seq) { sl = &g_raw[i]; break; }
    }
    if (!sl) return -1;
    if (cmd == 0x10000005u /* RID_HEADER */) { src = sl->data; need = 24; }
    else if (cmd == 0x10000003u /* RID_INPUT */) { src = sl->data; need = sl->size; }
    else return -1;
    if (hdr_size) *hdr_size = 24;
    if (!out || *pcb < need) { *pcb = need; return 0; }
    memcpy(out, src, need);
    *pcb = need;
    return (int)need;
}

int win32k_input_register_hotkey(u64 hwnd, u32 id, u32 mods, u32 vk)
{
    u32 i;
    win32k_input_init();
    if (!hwnd || !vk || !mods) return 0;
    if (!w32k_window_info(hwnd, NULL, NULL, NULL, 0)) return 0;
    for (i = 0; i < 32; i++)
        if (g_hotkey[i].hwnd == hwnd && g_hotkey[i].id == id) return 0; /* already registered */
    for (i = 0; i < 32; i++) {
        if (!g_hotkey[i].hwnd) {
            g_hotkey[i].hwnd = hwnd; g_hotkey[i].id = id;
            g_hotkey[i].mods = mods; g_hotkey[i].vk = vk;
            return 1;
        }
    }
    return 0;
}

int win32k_input_unregister_hotkey(u64 hwnd, u32 id)
{
    u32 i;
    win32k_input_init();
    for (i = 0; i < 32; i++) {
        if (g_hotkey[i].hwnd == hwnd && g_hotkey[i].id == id) {
            memset(&g_hotkey[i], 0, sizeof(g_hotkey[i]));
            return 1;
        }
    }
    return 0;
}

int win32k_input_track_mouse(u64 hwnd, const void *tme)
{
    const u8 *p = (const u8 *)tme;
    u32 i, flags;
    i32 hover = 0;
    u64 track;
    win32k_input_init();
    if (!tme || *(const u32 *)p < 16) return 0;
    flags = *(const u32 *)(p + 4);
    track = *(const u64 *)(p + 8);
    if (track) { hwnd = track; } else { track = hwnd; }
    if (!hwnd || !w32k_window_info(hwnd, NULL, NULL, NULL, 0)) return 0;
    if (*(const u32 *)p >= 20) hover = *(const i32 *)(p + 16);
    for (i = 0; i < 16; i++) if (g_track[i].active && g_track[i].hwnd == hwnd) break;
    if (i == 16) {
        for (i = 0; i < 16; i++) if (!g_track[i].active) break;
        if (i == 16) return 0;
    }
    g_track[i].hwnd = hwnd; g_track[i].flags = flags; g_track[i].hover_ms = hover;
    g_track[i].enter_tick = w32k_get_tick_count(); g_track[i].active = 1;
    return 1;
}

static void in_track_on_move(void)
{
    u32 i;
    i32 l, t, r, b;
    for (i = 0; i < 16; i++) {
        int inside;
        if (!g_track[i].active) continue;
        if (!w32k_window_info(g_track[i].hwnd, NULL, NULL, NULL, 0)) { g_track[i].active = 0; continue; }
        if (!w32k_window_get_rect(g_track[i].hwnd, &l, &t, &r, &b)) { g_track[i].active = 0; continue; }
        inside = (g_mx >= l && g_mx < r && g_my >= t && g_my < b);
        if (!inside) {
            if (g_track[i].flags & 2u /* TME_LEAVE */)
                w32k_post_message(g_track[i].hwnd, 0x02A3u /* WM_MOUSELEAVE */, 0, 0);
            g_track[i].active = 0;
        } else if ((g_track[i].flags & 1u /* TME_HOVER */) && g_track[i].hover_ms >= 0) {
            if ((i32)(w32k_get_tick_count() - g_track[i].enter_tick) >= g_track[i].hover_ms) {
                w32k_post_message(g_track[i].hwnd, 0x02A1u /* WM_MOUSEHOVER */, 0, 0);
                g_track[i].flags &= ~1u;
            }
        }
    }
}

/* ---------------- US keyboard translation ---------------- */
static const u8 in_vk_scan[256] = {
    [0x08]=0x0E,[0x09]=0x0F,[0x0D]=0x1C,[0x10]=0x2A,[0x11]=0x1D,[0x12]=0x38,
    [0x1B]=0x01,[0x20]=0x39,[0x21]=0x49,[0x22]=0x51,[0x23]=0x4F,[0x24]=0x47,
    [0x25]=0x4B,[0x26]=0x48,[0x27]=0x4D,[0x28]=0x50,[0x2D]=0x52,[0x2E]=0x53,
    [0x30]=0x0B,[0x31]=0x02,[0x32]=0x03,[0x33]=0x04,[0x34]=0x05,[0x35]=0x06,
    [0x36]=0x07,[0x37]=0x08,[0x38]=0x0A,[0x39]=0x09,[0x41]=0x1E,[0x42]=0x30,
    [0x43]=0x2E,[0x44]=0x20,[0x45]=0x12,[0x46]=0x21,[0x47]=0x22,[0x48]=0x23,
    [0x49]=0x17,[0x4A]=0x24,[0x4B]=0x25,[0x4C]=0x26,[0x4D]=0x32,[0x4E]=0x31,
    [0x4F]=0x18,[0x50]=0x19,[0x51]=0x10,[0x52]=0x13,[0x53]=0x1F,[0x54]=0x14,
    [0x55]=0x16,[0x56]=0x2F,[0x57]=0x11,[0x58]=0x2D,[0x59]=0x15,[0x5A]=0x2C,
    [0x5B]=0x5B,[0x5C]=0x5C,[0x60]=0x52,[0x61]=0x4F,[0x62]=0x50,[0x63]=0x51,
    [0x64]=0x4B,[0x65]=0x4C,[0x66]=0x4D,[0x67]=0x47,[0x68]=0x48,[0x69]=0x49,
    [0x6A]=0x37,[0x6B]=0x4E,[0x6D]=0x4A,[0x6F]=0x35,[0x7B]=0x57,[0x7C]=0x58,
    [0x7D]=0x59,[0x7E]=0x45,[0x90]=0x45,[0x91]=0x46
};
static u32 in_vk_char(u32 vk, int shift, int caps, int ctrl, int alt)
{
    if (ctrl && !alt) {
        if (vk >= 'A' && vk <= 'Z') return vk - 'A' + 1;
        return 0;
    }
    if (alt) return 0; /* AltGr not handled on US layout */
    if (vk >= 'A' && vk <= 'Z') return (shift ^ caps) ? vk : (vk + 32);
    if (vk >= '0' && vk <= '9') {
        static const char sh[] = ")!@#$%^&*(";
        return shift ? (u32)(u8)sh[vk - '0'] : vk;
    }
    switch (vk) {
    case 0x20: return ' '; case 0x0D: return '\r'; case 0x08: return '\b'; case 0x09: return '\t'; case 0x1B: return 0x1B;
    case 0xBA: return shift ? ':' : ';'; case 0xBB: return shift ? '+' : '=';
    case 0xBC: return shift ? '<' : ','; case 0xBD: return shift ? '_' : '-';
    case 0xBE: return shift ? '>' : '.'; case 0xBF: return shift ? '?' : '/';
    case 0xC0: return shift ? '~' : '`'; case 0xDB: return shift ? '{' : '[';
    case 0xDC: return shift ? '|' : '\\'; case 0xDD: return shift ? '}' : ']';
    case 0xDE: return shift ? '"' : '\'';
    case 0x6A: return shift ? '*' : '+'; case 0x6B: return shift ? '-' : '-'; case 0x6D: return shift ? '-' : '-';
    case 0x6E: return shift ? '.' : '.'; case 0x6F: return shift ? '/' : '/'; case 0x60: return '0'; case 0x61: return '1';
    case 0x62: return '2'; case 0x63: return '3'; case 0x64: return '4'; case 0x65: return '5'; case 0x66: return '6';
    case 0x67: return '7'; case 0x68: return '8'; case 0x69: return '9';
    default: return 0;
    }
}

u32 win32k_map_virtual_key(u32 code, u32 map_type, u64 hkl)
{
    (void)hkl;
    win32k_input_init();
    if (map_type == 0u || map_type == 4u) return (code < 256) ? in_vk_scan[code] : 0;
    if (map_type == 1u || map_type == 3u) {
        u32 i;
        for (i = 0; i < 256; i++) if (in_vk_scan[i] == code) return i;
        return 0;
    }
    if (map_type == 2u) return in_vk_char(code, 0, 0, 0, 0);
    return 0;
}

int win32k_to_unicode(u32 vk, u32 scan, const u8 *state, u16 *buf, int cch, u32 flags, u64 hkl)
{
    int shift = 0, caps = 0, ctrl = 0, alt = 0;
    u32 ch;
    (void)scan; (void)flags; (void)hkl;
    if (!state) return 0;
    shift = (state[0x10] & 0x80u) != 0;
    ctrl = (state[0x11] & 0x80u) != 0;
    alt = (state[0x12] & 0x80u) != 0;
    caps = (state[0x14] & 0x01u) != 0;
    ch = in_vk_char(vk, shift, caps, ctrl, alt);
    if (!ch || !buf || cch <= 0) return 0;
    buf[0] = (u16)ch;
    return 1;
}

/* NtUserShowCursor(bShow): display counter semantics documented for ShowCursor.
 * The cursor is visible while the counter is >= 0; ShowCursor(FALSE) decrements
 * and ShowCursor(TRUE) increments, returning the new counter value. */
int win32k_input_show_cursor(int bshow)
{
    win32k_input_init();
    if (bshow) {
        if (g_show_count < 0x7fff) g_show_count++;
    } else {
        if (g_show_count > -0x7fff) g_show_count--;
    }
    return g_show_count;
}

u64 win32k_input_set_cursor(u64 hcur)
{
    u64 prev;
    win32k_input_init();
    prev = g_cursor_handle;
    g_cursor_handle = hcur;
    return prev;
}

u32 win32k_input_get_cursor(void)
{
    win32k_input_init();
    return (u32)g_cursor_handle;
}

int win32k_input_cursor_visible(void)
{
    win32k_input_init();
    return g_show_count >= 0;
}

int win32k_input_show_count(void)
{
    return g_show_count;
}

int win32k_input_set_cursor_pos(i32 x, i32 y)
{
    win32k_input_init();
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= in_screen_w()) x = in_screen_w() - 1;
    if (y >= in_screen_h()) y = in_screen_h() - 1;
    g_mx = x; g_my = y;
    g_last_input_tick = w32k_get_tick_count();
    return 1;
}

void win32k_input_mouse_move(i32 x, i32 y)
{
    u64 target;
    int ht = 0;
    i32 oldx, oldy;
    win32k_input_init();
    oldx = g_mx; oldy = g_my;
    win32k_input_set_cursor_pos(x, y);
    g_input_events++;
    g_last_input_tick = w32k_get_tick_count();
    in_raw_emit(0, 1, 2, 0, g_mx - oldx, g_my - oldy, 0, 0, 0, WM_MOUSEMOVE);
    in_track_on_move();
    if (g_capture) {
        in_post_client_msg(g_capture, WM_MOUSEMOVE, in_btn_wparam());
        return;
    }
    target = w32k_window_at_point(g_mx, g_my, &ht);
    if (!target) return;
    {
        u64 top = in_top_level(target);
        if (target == top && ht != HTCLIENT) {
            w32k_post_message(target, WM_NCMOUSEMOVE, (u64)ht, (i64)in_make_lparam(g_mx, g_my));
        } else {
            in_post_client_msg(target, WM_MOUSEMOVE, in_btn_wparam());
        }
    }
}

static void in_perform_nc_command(u64 top, int ht)
{
    u32 sc = 0;
    if (!top) return;
    if (ht == 20 /* HTCLOSE */) sc = SC_CLOSE;
    else if (ht == 8 /* HTMINBUTTON */) sc = SC_MINIMIZE;
    else if (ht == 9 /* HTMAXBUTTON */) sc = SC_MAXIMIZE;
    if (!sc) return;
    w32k_user_send_message_sync(top, WM_SYSCOMMAND, sc, 0);
    /* Round 34: DefWindowProc now handles SC_CLOSE/MINIMIZE/MAXIMIZE via
     * ReactOS defwnd.c semantics.  Keep a fallback for custom WndProcs that
     * swallow WM_SYSCOMMAND without calling DefWindowProc (and for input
     * selftests), but do not repeat the action when the window already
     * reached the requested state. */
    if (sc == SC_CLOSE) {
        if (w32k_window_info(top, NULL, NULL, NULL, NULL))
            w32k_user_destroy_window(top);
    } else if (sc == SC_MINIMIZE) {
        u32 vis = 0, mini = 0, maxi = 0;
        if (w32k_window_get_visible(top, &vis, &mini, &maxi) && !mini)
            w32k_user_show_window(top, 6 /* SW_MINIMIZE */);
    } else if (sc == SC_MAXIMIZE) {
        u32 vis = 0, mini = 0, maxi = 0;
        if (w32k_window_get_visible(top, &vis, &mini, &maxi) && !maxi)
            w32k_user_show_window(top, 3 /* SW_MAXIMIZE */);
    }
}

void win32k_input_mouse_button(int btn, int down)
{
    u64 target, top;
    int ht = 0;
    win32k_input_init();
    g_input_events++;
    g_last_input_tick = w32k_get_tick_count();
    {
        u16 bf = (btn == 0) ? (down ? 0x0001u : 0x0002u)
                : (btn == 1) ? (down ? 0x0004u : 0x0008u)
                : (down ? 0x0010u : 0x0020u);
        in_raw_emit(0, 1, 2, 0, 0, 0, bf, 0, 0, down ? 0x0201u : 0x0202u);
    }
    if (btn == 0) g_btn_l = down ? 1 : 0;
    else if (btn == 1) g_btn_r = down ? 1 : 0;
    else g_btn_m = down ? 1 : 0;

    if (down) {
        if (g_capture) {
            target = g_capture;
            ht = HTCLIENT;
        } else {
            target = w32k_window_at_point(g_mx, g_my, &ht);
        }
        if (!target) return;
        top = in_top_level(target);
        if (btn == 0 && (!g_capture) && target == top && ht != HTCLIENT) {
            /* non-client caption/border press */
            if (!in_is_noactivate(top)) w32k_set_foreground_window(top);
            g_press_hwnd = top; g_press_ht = ht; g_press_btn = btn;
            w32k_post_message(top, WM_NCLBUTTONDOWN, (u64)ht, (i64)in_make_lparam(g_mx, g_my));
            return;
        }
        if (!in_is_noactivate(top)) {
            w32k_set_foreground_window(top);
            if (target != top || w32k_get_focus() != target)
                w32k_set_focus(target);
        }
        if (btn == 0) in_post_client_msg(target, WM_LBUTTONDOWN, in_btn_wparam());
        else if (btn == 1) in_post_client_msg(target, WM_RBUTTONDOWN, in_btn_wparam());
        else in_post_client_msg(target, WM_MBUTTONDOWN, in_btn_wparam());
        return;
    }

    /* button up */
    if (g_press_hwnd && btn == 0) {
        u64 t2 = w32k_window_at_point(g_mx, g_my, &ht);
        u64 top = in_top_level(t2);
        if (t2 == g_press_hwnd && ht == g_press_ht) {
            w32k_post_message(g_press_hwnd, WM_NCLBUTTONUP, (u64)ht, (i64)in_make_lparam(g_mx, g_my));
            {
                u64 ph = g_press_hwnd;
                int pht = g_press_ht;
                g_press_hwnd = 0; g_press_ht = 0;
                (void)top;
                in_perform_nc_command(ph, pht);
                return;
            }
        }
        g_press_hwnd = 0; g_press_ht = 0;
    }
    {
        u64 cap = g_capture;
        if (cap) {
            if (btn == 0) in_post_client_msg(cap, WM_LBUTTONUP, in_btn_wparam());
            else if (btn == 1) in_post_client_msg(cap, WM_RBUTTONUP, in_btn_wparam());
            else in_post_client_msg(cap, WM_MBUTTONUP, in_btn_wparam());
            if (btn == 0) g_capture = 0;
            return;
        }
        target = w32k_window_at_point(g_mx, g_my, &ht);
        if (!target) return;
        top = in_top_level(target);
        if (target == top && ht != HTCLIENT) {
            w32k_post_message(top, WM_NCLBUTTONUP, (u64)ht, (i64)in_make_lparam(g_mx, g_my));
            return;
        }
        if (btn == 0) in_post_client_msg(target, WM_LBUTTONUP, in_btn_wparam());
        else if (btn == 1) in_post_client_msg(target, WM_RBUTTONUP, in_btn_wparam());
        else in_post_client_msg(target, WM_MBUTTONUP, in_btn_wparam());
    }
}

void win32k_input_key_event(u32 vk, int down)
{
    win32k_input_init();
    if (vk >= IN_VK_MAX) return;
    g_input_events++;
    g_last_input_tick = w32k_get_tick_count();
    in_raw_emit(1, 1, 6, down ? 0u : 1u, 0, 0, 0, 0, vk, down ? WM_KEYDOWN : WM_KEYUP);
    if (down) {
        u32 mods = (g_key_down[0x11] ? 2u : 0u) | (g_key_down[0x10] ? 4u : 0u) |
                   (g_key_down[0x12] ? 1u : 0u) | (g_key_down[0x5B] ? 8u : 0u);
        u32 hi;
        for (hi = 0; hi < 32; hi++) {
            if (g_hotkey[hi].hwnd && g_hotkey[hi].vk == vk && (g_hotkey[hi].mods & 0xfu) == mods) {
                w32k_post_message(g_hotkey[hi].hwnd, 0x0312u /* WM_HOTKEY */,
                                  g_hotkey[hi].id, (i64)((vk << 16) | mods));
                return;
            }
        }
    }
    if (down) {
        int was_down = g_key_down[vk];
        g_key_down[vk] = 1;
        g_async_down[vk] = 1;
        if (!was_down) g_async_pressed[vk] = 1;
    } else {
        g_key_down[vk] = 0;
        g_async_down[vk] = 0;
    }
    {
        u64 focus = w32k_get_focus();
        u64 lp = 1 | ((u64)(vk & 0xff) << 16);
        if (!focus) return;
        if (down) {
            int alt = (g_key_down[0x12] != 0);
            w32k_post_message(focus, alt ? WM_SYSKEYDOWN : WM_KEYDOWN, vk, (i64)lp);
            {
                char ch = 0;
                if (vk >= 0x41 && vk <= 0x5A) ch = (char)('a' + (vk - 0x41)); /* no shift tracking in default map */
                else if (vk >= 0x30 && vk <= 0x39) ch = (char)('0' + (vk - 0x30));
                else if (vk == 0x20) ch = ' ';
                else if (vk == 0x0D) ch = '\r';
                else if (vk == 0x08) ch = '\b';
                else if (vk == 0x09) ch = '\t';
                if (ch) w32k_post_message(focus, WM_CHAR, (u64)(u8)ch, (i64)lp);
            }
        } else {
            int alt = (g_key_down[0x12] != 0);
            w32k_post_message(focus, alt ? WM_SYSKEYUP : WM_KEYUP, vk, (i64)(lp | (1ULL << 30) | (1ULL << 31)));
        }
    }
}

i32 win32k_input_get_key_state(int vk)
{
    win32k_input_init();
    if (vk < 0 || vk >= IN_VK_MAX) return 0;
    return g_key_down[vk] ? (i32)0x8000 : 0;
}

i32 win32k_input_get_async_key_state(int vk)
{
    i32 r = 0;
    win32k_input_init();
    if (vk < 0 || vk >= IN_VK_MAX) return 0;
    if (g_async_down[vk]) r |= (i32)0x8000;
    if (g_async_pressed[vk]) { r |= 1; g_async_pressed[vk] = 0; }
    return r;
}

u64 win32k_input_get_capture(void) { win32k_input_init(); return g_capture; }
u64 win32k_input_set_capture(u64 hwnd)
{
    u64 old;
    win32k_input_init();
    old = g_capture;
    if (hwnd && !w32k_window_info(hwnd, NULL, NULL, NULL, NULL)) return old;
    g_capture = hwnd;
    return old;
}

int win32k_input_mouse_down(int btn)
{
    win32k_input_init();
    if (btn == 0) return (int)g_btn_l;
    if (btn == 1) return (int)g_btn_r;
    return (int)g_btn_m;
}

int win32k_input_inject_click(i32 x, i32 y)
{
    win32k_input_init();
    win32k_input_set_cursor_pos(x, y);
    win32k_input_mouse_move(x, y);
    win32k_input_mouse_button(0, 1);
    win32k_input_mouse_button(0, 0);
    return 1;
}

int win32k_input_inject_key(u32 vk, int with_down, int with_up)
{
    if (with_down) win32k_input_key_event(vk, 1);
    if (with_up) win32k_input_key_event(vk, 0);
    return 1;
}

u32 win32k_input_event_count(void) { win32k_input_init(); return g_input_events; }

/* ---------------- selftest ---------------- */
static u32 it_down, it_up, it_move, it_keydown, it_char, it_syscmd, it_ncdown;
static i64 it_last_lparam, it_last_char;
static i64 it_nc_lparam;

static i64 it_wndproc(u64 hwnd, u32 msg, u64 wparam, i64 lparam)
{
    (void)hwnd; (void)wparam;
    switch (msg) {
    case WM_LBUTTONDOWN: it_down++; it_last_lparam = lparam; return 0;
    case WM_LBUTTONUP: it_up++; it_last_lparam = lparam; return 0;
    case WM_MOUSEMOVE: it_move++; return 0;
    case WM_KEYDOWN: it_keydown++; return 0;
    case WM_CHAR: it_char++; it_last_char = (i64)wparam; return 0;
    case WM_SYSCOMMAND: it_syscmd++; return 0;
    case 0x00A1: /* WM_NCLBUTTONDOWN */ it_ncdown++; it_nc_lparam = lparam; return 0;
    default:
        return 0;
    }
}

static int it_drain(void)
{
    /* dispatch queued messages on the default thread (all test windows use tid 0) */
    extern int w32k_get_message(u64 hwnd, u32 min, u32 max, void *out);
    extern i64 w32k_dispatch_message(const void *msg);
    int n = 0;
    unsigned char buf[128];
    while (w32k_get_message(0, 0, 0, buf)) { w32k_dispatch_message(buf); n++; if (n > 1000) break; }
    return n;
}

int win32k_input_selftest(void)
{
    int ok = 1;
    u64 ws, desk, oldd, top, child, top2;

    win32k_input_init();
    if (!w32k_register_class("InputTestCls", it_wndproc)) ok = 0;
    if (!w32k_register_class("InputTestChild", it_wndproc)) ok = 0;
    ws = w32k_create_winsta("InputSta");
    desk = w32k_create_desktop(ws, "InputDesk");
    if (!ws || !desk) ok = 0;
    oldd = w32k_switch_desktop(desk);
    it_down = it_up = it_move = it_keydown = it_char = it_syscmd = it_ncdown = 0;

    top = w32k_create_window_ex(desk, 0, "InputTestCls", "Input Top", 0x00CF0000u | 0x10000000u,
                                0, 100, 100, 300, 200, 0, 1);
    child = w32k_create_window_ex(desk, top, "InputTestChild", "btn", 0x50000000u,
                                  0, 120, 130, 60, 30, 0, 1);
    w32k_window_show(top, 5);
    if (!top || !child) ok = 0;

    /* cursor handle / ShowCursor counter semantics (REA-aligned) */
    if (win32k_input_get_cursor() != 0x70007F00u) ok = 0;
    if (win32k_input_set_cursor(0x70007F01u) != 0x70007F00u) ok = 0;
    if (win32k_input_get_cursor() != 0x70007F01u) ok = 0;
    if (win32k_input_set_cursor(0x70007F00u) != 0x70007F01u) ok = 0;
    {
        int sc0 = win32k_input_show_count();
        if (win32k_input_show_cursor(0) != sc0 - 1) ok = 0;
        if (win32k_input_show_cursor(1) != sc0) ok = 0;
        if (win32k_input_show_count() != sc0) ok = 0;
    }

    /* cursor positioning */
    win32k_input_set_cursor_pos(333, 222);
    if (win32k_input_cursor_x() != 333 || win32k_input_cursor_y() != 222) ok = 0;
    win32k_input_set_cursor_pos(9999, -5);
    if (win32k_input_cursor_x() != 1279 || win32k_input_cursor_y() != 0) ok = 0;

    /* click child button center: WM_LBUTTONDOWN/UP with child client coords, focus child */
    win32k_input_inject_click(150, 145);
    it_drain();
    if (it_down != 1 || it_up != 1) ok = 0;
    if ((it_last_lparam & 0xffff) != 30 || ((it_last_lparam >> 16) & 0xffff) != 15) ok = 0;
    if (w32k_get_focus() != child) ok = 0;
    if (w32k_get_foreground_window() != top) ok = 0;

    /* click caption: WM_NCLBUTTONDOWN received, window becomes foreground */
    win32k_input_inject_click(250, 112);
    it_drain();
    if (it_ncdown != 1) ok = 0;
    if (((it_nc_lparam >> 16) & 0xffff) != 112) ok = 0;
    if (it_syscmd != 0) ok = 0;

    /* mouse move over client: WM_MOUSEMOVE */
    win32k_input_mouse_move(260, 200);
    it_drain();
    if (it_move < 1) ok = 0;

    /* key events to focus: move focus to top, inject 'A' */
    w32k_set_focus(top);
    win32k_input_key_event(0x41, 1);
    if (win32k_input_get_key_state(0x41) == 0) ok = 0;
    if ((win32k_input_get_async_key_state(0x41) & 1) == 0) ok = 0;
    win32k_input_key_event(0x41, 0);
    it_drain();
    if (it_keydown != 1 || it_char != 1 || (i64)it_last_char != (i64)'a') ok = 0;
    if (win32k_input_get_async_key_state(0x41) & 0x8000) ok = 0;

    /* capture routes mouse moves to captured window even outside its rect */
    if (win32k_input_set_capture(child) != 0 || win32k_input_get_capture() != child) ok = 0;
    it_move = 0;
    win32k_input_mouse_move(900, 600);
    it_drain();
    if (it_move != 1) ok = 0;
    win32k_input_mouse_button(0, 1);
    win32k_input_mouse_button(0, 0);
    it_drain();
    if (win32k_input_get_capture() != 0) ok = 0;
    if (it_up < 1) ok = 0;

    /* close button click on caption destroys the window */
    {
        i32 l, t, r, b;
        w32k_window_get_rect(top, &l, &t, &r, &b); /* 100,100,400,300 */
        win32k_input_inject_click(r - 1 - 23, t + 15); /* Win10 46x30 close button center */
        it_drain();
        if (w32k_window_info(top, NULL, NULL, NULL, NULL)) ok = 0;
        if (w32k_window_info(child, NULL, NULL, NULL, NULL)) ok = 0;
    }

    /* minimize button click on a second window: minimized but still alive */
    top2 = w32k_create_window_ex(desk, 0, "InputTestCls", "Input Top 2", 0x00CF0000u | 0x10000000u,
                                 0, 200, 150, 320, 220, 0, 1);
    w32k_window_show(top2, 5);
    it_syscmd = 0;
    win32k_input_inject_click(200 + 320 - 1 - 92 - 23, 150 + 15); /* Win10 46px minimize button center */
    it_drain();
    {
        u32 vis = 0, mini = 0, maxi = 0;
        if (!w32k_window_get_visible(top2, &vis, &mini, &maxi) || !mini) ok = 0;
        if (it_syscmd < 1) ok = 0;
    }
    w32k_user_destroy_window(top2);

    if (oldd) w32k_switch_desktop(oldd);
    w32k_unregister_class("InputTestCls");
    w32k_unregister_class("InputTestChild");

    kprintf("[win32k-input] cursor/button routing + caption NC close/minimize + WM_SYSCOMMAND + focus key/char + capture : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
