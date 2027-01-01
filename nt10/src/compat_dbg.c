/* compat_dbg.c — kernel debugger print/filter exports in PAGEKD */
#include "nt10.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("PAGEKD")

static u32 g_dbg_filter_level;
static u64 g_dbg_print_callback;

EXPORT u32 DbgQueryDebugFilterState(u32 component_id, u32 level)
{
    (void)component_id;
    return level <= g_dbg_filter_level;
}

EXPORT u32 DbgSetDebugFilterState(u32 component_id, u32 level, u32 enable)
{
    (void)component_id;
    if (enable) {
        if (level >= g_dbg_filter_level) g_dbg_filter_level = level;
    } else {
        if (level <= g_dbg_filter_level) g_dbg_filter_level = level ? level - 1 : 0;
    }
    return 0;
}

EXPORT u32 DbgSetDebugPrintCallback(u64 callback, u32 enable)
{
    (void)enable;
    g_dbg_print_callback = callback;
    return 0;
}

static void dbg_vprint(const char *fmt, __builtin_va_list ap)
{
    char buf[512];
    int n = kvsnprintf(buf, sizeof(buf), fmt, ap);
    if (n < 0) return;
    console_puts("[KD] ");
    console_puts(buf);
    if (buf[0] && buf[strlen(buf) - 1] != '\n') console_puts("\n");
}

EXPORT u64 DbgPrint(const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    if (g_dbg_print_callback) {
        /* Callback signature: ULONG (*)(PSTR, va_list) */
        typedef u64 (*cb_t)(const char *, __builtin_va_list);
        ((cb_t)g_dbg_print_callback)(fmt, ap);
    } else {
        dbg_vprint(fmt, ap);
    }
    __builtin_va_end(ap);
    return 0;
}

EXPORT u64 DbgPrintEx(u32 component_id, u32 level, const char *fmt, ...)
{
    __builtin_va_list ap;
    (void)component_id;
    if (level > g_dbg_filter_level && level != 0) return 0;
    __builtin_va_start(ap, fmt);
    dbg_vprint(fmt, ap);
    __builtin_va_end(ap);
    return 0;
}

EXPORT u64 DbgPrintReturnControlC(const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    dbg_vprint(fmt, ap);
    __builtin_va_end(ap);
    return 0;
}

EXPORT void DbgBreakPoint(void)
{
    __asm__ __volatile__("int3");
}

EXPORT void DbgBreakPointWithStatus(u64 status)
{
    kprintf("[KD] DbgBreakPointWithStatus %llx\n", status);
    __asm__ __volatile__("int3");
}

EXPORT u64 DbgCommandString(const char *str)
{
    if (str) { console_puts("[KD] "); console_puts(str); console_puts("\n"); }
    return 0;
}

EXPORT u64 DbgPrompt(const char *prompt, char *out, u32 out_len)
{
    if (prompt) console_puts(prompt);
    if (out && out_len) out[0] = 0;
    return 0;
}

EXPORT u64 DbgLoadImageSymbols(const char *name, u64 base, u64 image_size, u64 arg4)
{
    (void)image_size; (void)arg4;
    kprintf("[KD] load symbols %s base=%llx\n", name ? name : "?", base);
    return 0;
}

EXPORT u64 DbgkLkmdRegisterCallback(u64 callback, u64 context)
{
    (void)callback; (void)context;
    return 0;
}

EXPORT u64 DbgkLkmdUnregisterCallback(u64 callback)
{
    (void)callback;
    return 0;
}

EXPORT u64 DbgkWerCaptureLiveKernelDump(u64 a1, u64 a2)
{
    (void)a1; (void)a2;
    return 0;
}

#pragma code_seg()
