/* compat_misc.c — HAL, configuration manager, power manager, loader resource exports. */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)

extern u32 IoCallDriver(void *dev, void *irp);

/* ---------------- HAL ---------------- */
EXPORT void HalDisplayString(const char *str) { if (str) console_puts(str); }
EXPORT u8 HalMakeBeep(u32 freq) { (void)freq; return 0; }
EXPORT void HalReturnToFirmware(u32 reboot_type)
{
    kprintf("[HAL] HalReturnToFirmware(%llu)\n", reboot_type);
    qemu_exit(reboot_type == 1 ? 1 : 0);
}
EXPORT u8 HalInitializeProcessor(u32 proc_num, u64 a2) { (void)proc_num; (void)a2; return 1; }
EXPORT u32 HalEnumerateProcessors(u32 *count, void *procs)
{
    if (count) *count = 1;
    if (procs) memset(procs, 0, 8);
    return 1;
}
EXPORT u32 HalQueryMaximumProcessorCount(void) { return 1; }
EXPORT u8 HalIsHyperThreadingEnabled(void) { return 0; }
EXPORT u32 HalGetProcessorIdByNtNumber(u32 number, u32 *id) { (void)number; if (id) *id = 0; return 0; }
EXPORT u32 HalGetEnvironmentVariable(const WCHAR *name, u16 *buf, u32 len) { (void)name; (void)buf; (void)len; return 0; }
EXPORT u32 HalSetEnvironmentVariable(const WCHAR *name, void *buf, u32 len) { (void)name; (void)buf; (void)len; return STATUS_NOT_SUPPORTED; }
EXPORT u32 HalGetEnvironmentVariableEx(const WCHAR *name, u64 vendor, u16 *buf, u32 len, u32 *attrs) { (void)name; (void)vendor; (void)buf; (void)len; if (attrs) *attrs = 0; return STATUS_NOT_FOUND; }
EXPORT u32 HalSetEnvironmentVariableEx(const WCHAR *name, u64 vendor, void *buf, u32 len, u32 attrs, u64 a6) { (void)name; (void)vendor; (void)buf; (void)len; (void)attrs; (void)a6; return STATUS_NOT_SUPPORTED; }
EXPORT u32 HalQueryEnvironmentVariableInfoEx(u32 a1, u64 a2, u64 a3) { (void)a1; (void)a2; (void)a3; return STATUS_NOT_SUPPORTED; }
EXPORT u32 HalQueryRealTimeClock(void *rtc_time) { if (rtc_time) memset(rtc_time, 0, 16); return 0; }
EXPORT u32 HalSetRealTimeClock(void *rtc_time) { (void)rtc_time; return 0; }
EXPORT u32 HalGetBusDataByOffset(u32 bus_type, u32 bus_num, u32 slot, void *buf, u32 offset, u32 len)
{
    (void)bus_type; (void)bus_num; (void)slot; (void)buf; (void)offset; (void)len;
    return 0;
}
EXPORT u32 HalSetBusDataByOffset(u32 bus_type, u32 bus_num, u32 slot, void *buf, u32 offset, u32 len)
{
    (void)bus_type; (void)bus_num; (void)slot; (void)buf; (void)offset; (void)len;
    return 0;
}
EXPORT u8 HalTranslateBusAddress(u32 interface_type, u32 bus_num, u64 bus_addr, u32 *addr_space, u64 *translated)
{
    (void)interface_type; (void)bus_num;
    if (addr_space) *addr_space = 0;
    if (translated) *translated = bus_addr;
    return 1;
}
EXPORT u8 HalRequestSoftwareInterrupt(u8 vector) { (void)vector; return 0; }
EXPORT void HalClearSoftwareInterrupt(u8 vector) { (void)vector; }
EXPORT u32 HalSendSoftwareInterrupt(u32 proc, u8 vector) { (void)proc; (void)vector; return 0; }
EXPORT u32 HalRequestIpi(u32 mask) { (void)mask; return 0; }
EXPORT u32 HalRequestClockInterrupt(u32 a1, u32 a2) { (void)a1; (void)a2; return 0; }
EXPORT void HalPerformEndOfInterrupt(u8 vector) { (void)vector; }
EXPORT u8 HalHandleNMI(u64 context) { (void)context; return 0; }
EXPORT void HalAcquireDisplayOwnership(void) { }
EXPORT u32 HalQueryDisplayParameters(u32 *a1, u32 *a2, u32 *a3, u32 *a4) { if (a1) *a1 = 0; if (a2) *a2 = 0; if (a3) *a3 = 80; if (a4) *a4 = 25; return 0; }
EXPORT u32 HalSetDisplayParameters(void *params) { (void)params; return 0; }
EXPORT void HalProcessorIdle(void) { __asm__ __volatile__("hlt"); }
EXPORT u32 HalGetInterruptVector(u32 bus, u32 bus_num, u32 bus_irq, u8 *irql, u8 *vector)
{
    (void)bus; (void)bus_num;
    if (irql) *irql = 0;
    if (vector) *vector = (u8)bus_irq;
    return bus_irq;
}
EXPORT u64 HalAllocateHardwareCounters(void *a1, u64 a2, u64 *a3) { (void)a1; (void)a2; if (a3) *a3 = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u64 HalFreeHardwareCounters(u64 a1) { (void)a1; return 0; }
EXPORT u64 HalAllocateCommonBuffer(u64 a1, u32 a2, u64 *a3, u8 a4) { (void)a1; (void)a2; (void)a4; if (a3) *a3 = 0; return 0; }
EXPORT void HalFreeCommonBuffer(u64 a1, u32 a2, u64 a3, void *a4, u8 a5) { (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; }
EXPORT u64 HalGetAdapter(void *a1, u32 *a2) { (void)a1; if (a2) *a2 = 0; return 0; }
EXPORT u64 HalRegisterDynamicProcessor(u32 a1, u32 a2) { (void)a1; (void)a2; return 0; }
EXPORT u64 HalStartDynamicProcessor(u32 a1, u64 a2, u32 a3, u32 a4) { (void)a1; (void)a2; (void)a3; (void)a4; return 0; }

/* ---------------- configuration manager callbacks ---------------- */
typedef struct { u64 function; u64 context; u64 driver; u32 active; u32 pad; } cm_cb_t;
static cm_cb_t g_cm_callbacks[8];

EXPORT u32 CmRegisterCallback(u64 function, u64 context, u64 *handle)
{
    for (u32 i = 0; i < 8; i++) {
        if (!g_cm_callbacks[i].active) {
            g_cm_callbacks[i].function = function;
            g_cm_callbacks[i].context = context;
            g_cm_callbacks[i].driver = 0;
            g_cm_callbacks[i].active = 1;
            if (handle) *handle = (u64)&g_cm_callbacks[i];
            return 0;
        }
    }
    return STATUS_INSUFFICIENT_RESOURCES;
}
EXPORT u32 CmRegisterCallbackEx(u64 function, UNICODE_STRING *driver_name, u64 driver, u64 context,
                                u64 reserved, u64 *handle)
{
    u32 st;
    (void)driver_name; (void)reserved;
    st = CmRegisterCallback(function, context, handle);
    if (st == 0 && handle) ((cm_cb_t *)*handle)->driver = driver;
    return st;
}
EXPORT u32 CmUnRegisterCallback(u64 handle)
{
    cm_cb_t *cb = (cm_cb_t *)handle;
    if (!cb) return STATUS_INVALID_PARAMETER;
    cb->active = 0; cb->function = 0; cb->context = 0;
    return 0;
}
EXPORT u32 CmCallbackGetKeyObjectID(u64 cookie, void *object, u64 *id, UNICODE_STRING **name)
{
    (void)cookie; (void)object;
    if (id) *id = 0;
    if (name) *name = 0;
    return STATUS_NOT_FOUND;
}
EXPORT u32 CmCallbackGetKeyObjectIDEx(u64 cookie, void *object, u64 *id, UNICODE_STRING **name, u32 flags)
{
    (void)flags;
    return CmCallbackGetKeyObjectID(cookie, object, id, name);
}
EXPORT void CmCallbackReleaseKeyObjectIDEx(UNICODE_STRING *name) { (void)name; }
EXPORT u32 CmGetCallbackVersion(u32 *major, u32 *minor)
{
    if (major) *major = 1;
    if (minor) *minor = 0;
    return 0;
}
EXPORT u32 CmGetBoundTransaction(u64 cookie, void *object, u64 *tx)
{
    (void)cookie; (void)object;
    if (tx) *tx = 0;
    return 0;
}
EXPORT u32 CmRegisterMachineHiveLoadedNotification(u64 routine, u64 context)
{
    (void)routine; (void)context;
    return 0;
}
EXPORT u32 CmUnregisterMachineHiveLoadedNotification(u64 routine)
{
    (void)routine;
    return 0;
}

/* ---------------- power manager ---------------- */
EXPORT u32 PoCallDriver(void *dev, void *irp) { return IoCallDriver(dev, irp); }
EXPORT void PoStartNextPowerIrp(void *irp) { (void)irp; }
EXPORT u32 PoSetPowerState(void *dev, u32 type, u64 state)
{
    (void)dev; (void)type;
    return (u32)(state & 0xffffffffu);
}
EXPORT u32 PoRequestPowerIrp(void *dev, u8 minor, u32 power_state, u64 callback, void *context, void **irp)
{
    (void)dev; (void)minor; (void)power_state; (void)callback; (void)context;
    if (irp) *irp = 0;
    return STATUS_NOT_SUPPORTED;
}
EXPORT u32 PoRegisterPowerSettingCallback(void *dev, const GUID *setting, u64 callback,
                                          void *context, void **handle)
{
    (void)dev; (void)setting; (void)callback; (void)context;
    if (handle) *handle = 0;
    return STATUS_NOT_SUPPORTED;
}
EXPORT u32 PoUnregisterPowerSettingCallback(void *handle) { (void)handle; return 0; }
EXPORT u32 PoSetSystemState(u32 flags, u32 a2, u32 a3) { (void)flags; (void)a2; (void)a3; return 0; }
EXPORT u32 PoClearPowerRequest(void *handle, u32 flags) { (void)handle; (void)flags; return 0; }
EXPORT u32 PoSetPowerRequest(void *handle, u32 type) { (void)handle; (void)type; return 0; }
EXPORT u32 PoCreatePowerRequest(void **handle, void *dev, void *context)
{
    (void)dev; (void)context;
    if (handle) *handle = 0;
    return STATUS_NOT_SUPPORTED;
}
EXPORT void PoDeletePowerRequest(void *handle) { (void)handle; }
EXPORT u32 PoRegisterSystemState(void *handle, u32 flags) { (void)handle; (void)flags; return 0; }
EXPORT void PoUnregisterSystemState(void *handle) { (void)handle; }
EXPORT u32 PoSetUserPresent(u32 a1, u32 a2, u32 a3) { (void)a1; (void)a2; (void)a3; return 0; }
EXPORT u32 PoUserShutdownInitiated(u32 flags) { (void)flags; return 0; }
EXPORT u32 PoUserShutdownCancelled(void) { return 0; }
EXPORT u32 PoQueryWatchdogTime(u32 a1, u32 *a2) { (void)a1; if (a2) *a2 = 0; return 0; }
EXPORT u32 PoGetSystemWake(u32 *wake) { if (wake) *wake = 0; return 0; }
EXPORT u32 PoSetSystemWake(u32 *wake) { if (wake) *wake = 0; return 0; }

/* ---------------- loader resource helpers (not implemented for NT10 images) ---------------- */
EXPORT u32 LdrFindResource_U(u64 base, void *info, u32 level, void **out)
{
    (void)base; (void)info; (void)level;
    if (out) *out = 0;
    return STATUS_NOT_FOUND;
}
EXPORT u32 LdrFindResourceEx_U(u32 flags, u64 base, void *info, u32 level, void **out)
{
    (void)flags;
    return LdrFindResource_U(base, info, level, out);
}
EXPORT u32 LdrFindResourceDirectory_U(u64 base, void *info, u32 level, void **out)
{
    (void)base; (void)info; (void)level;
    if (out) *out = 0;
    return STATUS_NOT_FOUND;
}
EXPORT u32 LdrAccessResource(u64 base, void *data_entry, void **addr, u32 *size)
{
    (void)base; (void)data_entry;
    if (addr) *addr = 0;
    if (size) *size = 0;
    return STATUS_NOT_FOUND;
}
EXPORT u32 LdrEnumResources(u64 base, void *info, u32 level, u32 *count, void *entries)
{
    (void)base; (void)info; (void)level; (void)entries;
    if (count) *count = 0;
    return STATUS_NOT_FOUND;
}
EXPORT u32 LdrResFindResource(u64 base, u64 info, u32 level, u64 out, u64 a5)
{
    (void)base; (void)info; (void)level; (void)a5;
    if (out) *(u64 *)out = 0;
    return STATUS_NOT_FOUND;
}
EXPORT u32 LdrResFindResourceDirectory(u64 base, u64 info, u32 level, u64 out, u64 a5)
{
    return LdrResFindResource(base, info, level, out, a5);
}
EXPORT u32 LdrResSearchResource(u64 base, u64 info, u32 level, u64 out, u64 a5, u64 a6)
{
    (void)a6;
    return LdrResFindResource(base, info, level, out, a5);
}

EXPORT void KitLogFeatureUsage(u64 a1, u64 a2, u64 a3) { (void)a1; (void)a2; (void)a3; }

/* Nt10SvcUnimplemented — central target for syscall numbers with no NT10 wrapper. */
u64 Nt10SvcUnimplemented(u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return STATUS_NOT_IMPLEMENTED;
}
