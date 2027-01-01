/* compat_bgfx.c — boot video / Inbv display ABI in PAGEBGFX, backed by NT10 console */
#include "nt10.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("PAGEBGFX")

static u32 g_inbv_owner;
static u32 g_inbv_display_enabled = 1;
static u32 g_inbv_boot_driver;
static u32 g_inbv_text_color = 0x07;
static u64 g_inbv_filter;
static u32 g_inbv_scroll_top, g_inbv_scroll_bottom = 25;
static u64 g_inbv_framebuffer;

EXPORT void InbvAcquireDisplayOwnership(void) { g_inbv_owner = 1; }
EXPORT u32 InbvCheckDisplayOwnership(void) { return g_inbv_owner; }
EXPORT void InbvNotifyDisplayOwnershipChange(void) { g_inbv_owner = 1; }
EXPORT void InbvNotifyDisplayOwnershipLost(void) { g_inbv_owner = 0; }

EXPORT void InbvDisplayString(const char *str)
{
    if (!g_inbv_display_enabled || !str) return;
    if (g_inbv_filter) {
        typedef u32 (*filter_t)(const char *);
        if (!((filter_t)g_inbv_filter)(str)) return;
    }
    console_puts(str);
}

EXPORT void InbvEnableDisplayString(u32 enable) { g_inbv_display_enabled = enable ? 1 : 0; }
EXPORT void InbvEnableBootDriver(u32 enable) { g_inbv_boot_driver = enable ? 1 : 0; }
EXPORT u32 InbvIsBootDriverInstalled(void) { return g_inbv_boot_driver; }
EXPORT void InbvInstallDisplayStringFilter(u64 filter) { g_inbv_filter = filter; }

EXPORT void InbvResetDisplay(void)
{
    console_puts("\n");
    g_inbv_scroll_top = 0;
    g_inbv_scroll_bottom = 25;
}

EXPORT void InbvSetScrollRegion(u32 top, u32 bottom)
{
    g_inbv_scroll_top = top;
    g_inbv_scroll_bottom = bottom;
}

EXPORT void InbvSetTextColor(u32 color) { g_inbv_text_color = color; }

EXPORT void InbvSetVirtualFrameBuffer(u64 va, u32 width, u32 height, u32 stride, u32 bpp)
{
    (void)width; (void)height; (void)stride; (void)bpp;
    g_inbv_framebuffer = va;
}

EXPORT void InbvSolidColorFill(u64 left, u64 top, u64 right, u64 bottom, u32 color)
{
    (void)left; (void)top; (void)right; (void)bottom; (void)color;
}

#pragma code_seg()
