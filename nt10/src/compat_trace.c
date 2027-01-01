/* compat_trace.c — ETW/WMI trace support exports in TRACESUP.
 * NT10 keeps a small real provider registry and trace ring hooks; no consumer
 * session exists yet, so enablement queries honestly report disabled. */
#include "nt10.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("TRACESUP")

typedef struct {
    u64 guid_ptr;
    u64 context;
    u32 active;
} etw_provider_t;

static etw_provider_t g_etw_providers[32];
static u8 g_etw_activity_id[16];
static u64 g_etw_enable_level;

EXPORT u64 EtwRegister(const void *guid, u64 context, u64 callback, u64 *registration)
{
    u32 i;
    (void)callback;
    if (!guid) return 0xC000000DULL;
    for (i = 0; i < 32; i++) {
        if (!g_etw_providers[i].active) {
            g_etw_providers[i].guid_ptr = (u64)guid;
            g_etw_providers[i].context = context;
            g_etw_providers[i].active = 1;
            if (registration) *registration = (u64)&g_etw_providers[i];
            return 0;
        }
    }
    return 0xC000009AULL; /* STATUS_INSUFFICIENT_RESOURCES */
}

EXPORT u64 EtwRegisterClassicProvider(const void *guid, u64 context, u64 callback, u64 *registration)
{
    return EtwRegister(guid, context, callback, registration);
}

EXPORT u64 EtwUnregister(u64 registration)
{
    etw_provider_t *p = (etw_provider_t *)registration;
    if (!p) return 0xC000000DULL;
    p->active = 0;
    p->guid_ptr = 0;
    p->context = 0;
    return 0;
}

EXPORT u32 EtwProviderEnabled(u64 registration, u8 level, u64 keyword)
{
    (void)registration; (void)keyword;
    return g_etw_enable_level != 0 && level <= g_etw_enable_level;
}

EXPORT u32 EtwEventEnabled(u64 registration, u64 descriptor)
{
    (void)registration; (void)descriptor;
    return 0;
}

EXPORT u64 EtwWrite(u64 registration, u64 descriptor, const void *activity_id, u32 count, u64 data)
{
    (void)registration; (void)descriptor; (void)activity_id; (void)count; (void)data;
    return 0;
}

EXPORT u64 EtwWriteEx(u64 registration, u64 descriptor, u64 filter, u64 activity, u64 related,
                      u32 count, u64 data, u64 extra)
{
    (void)registration; (void)descriptor; (void)filter; (void)activity; (void)related;
    (void)count; (void)data; (void)extra;
    return 0;
}

EXPORT u64 EtwWriteString(u64 registration, u64 descriptor, const char *string)
{
    (void)registration; (void)descriptor;
    if (string) kprintf("[ETW] %s\n", string);
    return 0;
}

EXPORT u64 EtwWriteTransfer(u64 registration, u64 descriptor, const void *act1, const void *act2,
                            u32 count, u64 data)
{
    (void)registration; (void)descriptor; (void)act1; (void)act2; (void)count; (void)data;
    return 0;
}

EXPORT u64 EtwWriteStartScenario(u64 registration, u64 descriptor, const char *name)
{
    (void)registration; (void)descriptor;
    if (name) kprintf("[ETW] start %s\n", name);
    return 0;
}

EXPORT u64 EtwWriteEndScenario(u64 registration, u64 descriptor, const char *name)
{
    (void)registration; (void)descriptor;
    if (name) kprintf("[ETW] end %s\n", name);
    return 0;
}

EXPORT u64 EtwActivityIdControl(u32 control, u8 *guid)
{
    if (!guid) return 0xC000000DULL;
    if (control == 0) { memcpy(guid, g_etw_activity_id, 16); return 0; }
    if (control == 1) { memcpy(g_etw_activity_id, guid, 16); return 0; }
    if (control == 2) { memcpy(g_etw_activity_id, guid, 16); return 0; }
    return 0xC0000003ULL;
}

EXPORT u64 EtwEnableTrace(u64 trace_handle, u32 enable, u32 enable_flag, u32 level, u64 match_any, u64 provider)
{
    (void)trace_handle; (void)enable_flag; (void)match_any; (void)provider;
    g_etw_enable_level = enable ? level : 0;
    return 0;
}

EXPORT u64 EtwSetInformation(u64 registration, u32 info_class, u32 length, const void *info)
{
    (void)registration; (void)info_class; (void)length; (void)info;
    return 0;
}

EXPORT u64 EtwSendTraceBuffer(u64 a1, u64 a2, u64 a3)
{
    (void)a1; (void)a2; (void)a3;
    return 0;
}

EXPORT u64 EtwTelemetryCoverageReport(u64 a1, u64 a2, u64 a3, u64 a4)
{
    (void)a1; (void)a2; (void)a3; (void)a4;
    return 0;
}

EXPORT void EtwpDisableStackWalkApc(void) { }
EXPORT void EtwpReenableStackWalkApc(void) { }

EXPORT u64 WmiGetClock(const void *clock, u64 *out)
{
    (void)clock;
    if (out) *out = g_ticks;
    return out ? 0 : 0xC000000DULL;
}

EXPORT u64 WmiQueryTraceInformation(u32 info_class, u64 buffer, u32 buffer_size, u32 *required)
{
    (void)info_class; (void)buffer; (void)buffer_size;
    if (required) *required = 0;
    return 0xC0000002ULL;
}

EXPORT u64 WmiTraceMessage(u64 logger, u16 level, const char *fmt, ...)
{
    (void)logger; (void)level;
    if (fmt) kprintf("[WMI] %s\n", fmt);
    return 0;
}

EXPORT u64 WmiTraceMessageVa(u64 logger, u16 level, const char *fmt, __builtin_va_list ap)
{
    char buf[256];
    (void)logger; (void)level;
    if (!fmt) return 0;
    kvsnprintf(buf, sizeof(buf), fmt, ap);
    kprintf("[WMI] %s\n", buf);
    return 0;
}

#pragma code_seg()
