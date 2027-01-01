/* compat_more_hal.c — remaining Hal/Po/Tm/Whea/Hvl/Hvi/Em/Kse/Sk/Lsa/Kd/Io/misc exports. */
#include "compat_abi.h"
#define EXPORT __declspec(dllexport)
#pragma code_seg("PAGE")

/* ---------------- Hal ---------------- */
EXPORT u32 HalAcpiGetTableEx(void *a, char *sig, void **out) { (void)a; (void)sig; if (out) *out = 0; return STATUS_NOT_FOUND; }
EXPORT u32 HalAdjustResourceList(void *a, u32 b) { (void)a; (void)b; return 0; }
EXPORT void HalAllProcessorsStarted(void) { }
EXPORT u32 HalAllocateAdapterChannel(void *a, void *b, u32 c, void *d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 HalAllocateCrashDumpRegisters(void *a, u32 *b) { (void)a; if (b) *b = 0; return 0; }
EXPORT u32 HalAssignSlotResources(void *a, void *b, void *c, void *d, u32 e, u32 f, void *g, void **h)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; if (h) *h = 0; return STATUS_NOT_SUPPORTED; }
EXPORT void HalBugCheckSystem(void *a, u32 b) { (void)a; (void)b; }
EXPORT u32 HalCalibratePerformanceCounter(void *a, u64 b) { (void)a; (void)b; return 0; }
EXPORT u8 HalConvertDeviceIdtToIrql(u32 a) { (void)a; return 0; }
EXPORT void HalDisableInterrupt(u32 a) { (void)a; }
EXPORT u32 HalDmaAllocateCrashDumpRegistersEx(void *a, u32 *b, u32 c) { (void)a; if (b) *b = 0; (void)c; return 0; }
EXPORT void HalDmaFreeCrashDumpRegistersEx(void *a) { (void)a; }
EXPORT void HalEnableInterrupt(u32 a) { (void)a; }
EXPORT u32 HalEnumerateEnvironmentVariablesEx(void *a, void *b, u64 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 HalExamineMBR(void *dev, u32 a, u32 b, void *out) { (void)dev; (void)a; (void)b; if (out) *(u32 *)out = 0; return 0; }
EXPORT void HalFlushCommonBuffer(void *a, u32 b, u64 c, void *d, u64 e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
EXPORT u32 HalGetBusData(u32 a, u32 b, u32 c, void *d, u32 e) { (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
EXPORT u32 HalGetInterruptTargetInformation(u32 a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 HalGetMemoryCachingRequirements(void *a, void *b, u32 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 HalGetMessageRoutingInfo(void *a, u32 b) { (void)a; (void)b; return 0; }
EXPORT u32 HalGetVectorInput(u32 a, u32 b, u32 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT u32 HalHandleMcheck(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void HalInitSystem(u32 a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT void HalInitializeBios(void) { }
EXPORT void HalInitializeOnResume(void) { }
EXPORT u32 HalReadDmaCounter(void *a) { (void)a; return 0; }
EXPORT void HalRegisterErrataCallbacks(void) { }
EXPORT void HalReportResourceUsage(void) { }
EXPORT void HalRequestDeferredRecoveryServiceInterrupt(void) { }
EXPORT u32 HalRequestIpiSpecifyVector(u32 a, u64 b, u8 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void HalSendNMI(void *a) { (void)a; }
EXPORT u32 HalSetBusData(u32 a, u32 b, u32 c, void *d, u32 e) { (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
EXPORT u32 HalSetProfileInterval(u64 a) { (void)a; return 0; }
EXPORT u32 HalStartNextProcessor(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void HalStartProfileInterrupt(u32 a) { (void)a; }
EXPORT void HalStopProfileInterrupt(u32 a) { (void)a; }
EXPORT void HalSystemVectorDispatchEntry(u32 a, u32 b, void *c) { (void)a; (void)b; (void)c; }
EXPORT u32 HalWheaUpdateCmciPolicy(void) { return 0; }

/* ---------------- Po ---------------- */
static u64 g_po_state[16];
EXPORT u32 PoCancelDeviceNotify(void *a) { (void)a; return 0; }
EXPORT u8 PoCpuIdledSinceLastCallImprecise(u32 a) { (void)a; return 0; }
EXPORT u32 PoCreateThermalRequest(void **a, void *b, void *c, u32 d) { (void)b; (void)c; (void)d; if (a) *a = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u32 PoDeleteThermalRequest(void *a) { (void)a; return 0; }
EXPORT void PoDirectedDripsClearDeviceFlags(void *a, u32 b) { (void)a; (void)b; }
EXPORT void PoDirectedDripsSetDeviceFlags(void *a, u32 b) { (void)a; (void)b; }
EXPORT u32 PoDisableSleepStates(u32 a) { (void)a; return 0; }
EXPORT void PoEndDeviceBusy(u64 *a) { (void)a; }
EXPORT u8 PoEnergyEstimationEnabled(void) { return 0; }
EXPORT u32 PoFxActivateComponent(void *a, u32 b, u32 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void PoFxCompleteDevicePowerNotRequired(void *a) { (void)a; }
EXPORT void PoFxCompleteDirectedPowerDown(void *a) { (void)a; }
EXPORT void PoFxCompleteIdleCondition(void *a, u32 b) { (void)a; (void)b; }
EXPORT void PoFxCompleteIdleState(void *a, u32 b) { (void)a; (void)b; }
EXPORT void PoFxEnableDStateReporting(void *a, u32 b) { (void)a; (void)b; }
EXPORT void PoFxIdleComponent(void *a, u32 b, u32 c) { (void)a; (void)b; (void)c; }
EXPORT u32 PoFxIssueComponentPerfStateChange(void *a, u32 b, u32 c, void *d, void *e) { (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
EXPORT u32 PoFxIssueComponentPerfStateChangeMultiple(void *a, u32 b, u32 c, void *d, u32 e, void *f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return 0; }
EXPORT void PoFxNotifySurprisePowerOn(void *a) { (void)a; }
EXPORT u32 PoFxPowerControl(void *a, void *b, u32 c, void *d, u32 e, void *f, u32 g, u32 *h) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; if (h) *h = 0; return 0; }
EXPORT u32 PoFxPowerOnCrashdumpDevice(void *a) { (void)a; return 0; }
EXPORT u32 PoFxProcessorNotification(void *a, u32 b, void *c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 PoFxQueryCurrentComponentPerfState(void *a, u32 b, u32 c, void *d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 PoFxRegisterComponentPerfStates(void *a, u32 b, u32 c, void *d, void *e) { (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
EXPORT u32 PoFxRegisterCoreDevice(u32 a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 PoFxRegisterCrashdumpDevice(void *a) { (void)a; return 0; }
EXPORT u32 PoFxRegisterDevice(void *a, void *b, void **c) { (void)a; (void)b; if (c) *c = (void *)&g_po_state[0]; return 0; }
EXPORT void PoFxRegisterDripsWatchdogCallback(void *a, void *b) { (void)a; (void)b; }
EXPORT u32 PoFxRegisterPlugin(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 PoFxRegisterPluginEx(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 PoFxRegisterPrimaryDevice(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void PoFxReportDevicePoweredOn(void *a) { (void)a; }
EXPORT void PoFxSetComponentLatency(void *a, u32 b, u64 c) { (void)a; (void)b; (void)c; }
EXPORT void PoFxSetComponentResidency(void *a, u32 b, u64 c) { (void)a; (void)b; (void)c; }
EXPORT void PoFxSetComponentWake(void *a, u32 b, u8 c) { (void)a; (void)b; (void)c; }
EXPORT void PoFxSetDeviceIdleTimeout(void *a, u64 b) { (void)a; (void)b; }
EXPORT void PoFxSetTargetDripsDevicePowerState(void *a, u32 b) { (void)a; (void)b; }
EXPORT void PoFxStartDevicePowerManagement(void *a) { (void)a; }
EXPORT void PoFxUnregisterDevice(void *a) { (void)a; }
EXPORT u32 PoGetProcessorIdleAccounting(u32 a, void *b) { (void)a; (void)b; return 0; }
EXPORT u8 PoGetThermalRequestSupport(void *a, u32 b) { (void)a; (void)b; return 0; }
EXPORT void PoInitiateProcessorWake(u32 a) { (void)a; }
EXPORT void PoLatencySensitivityHint(u32 a) { (void)a; }
EXPORT void PoNotifyMediaBuffering(void) { }
EXPORT void PoNotifyVSyncChange(u32 a) { (void)a; }
EXPORT void PoQueueShutdownWorkItem(void *a) { (void)a; }
EXPORT void PoReenableSleepStates(void) { }
EXPORT u32 PoRegisterCoalescingCallback(void *a, void *b, void *c, void **d) { (void)a; (void)b; (void)c; if (d) *d = 0; return 0; }
EXPORT u32 PoRegisterDeviceForIdleDetection(void *a, u32 b, u32 c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 PoRegisterDeviceNotify(void *a, u64 b, u64 c, void *d, void *e) { (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
EXPORT void *PoRequestShutdownEvent(void *a) { (void)a; return 0; }
EXPORT void PoSetDeviceBusyEx(u64 *a) { (void)a; }
EXPORT void PoSetFixedWakeSource(u32 a) { (void)a; }
EXPORT u32 PoSetHiberRange(void *a, u32 b, void *c, u64 d, u32 e) { (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
EXPORT void PoSetPowerButtonHoldState(u8 a) { (void)a; }
EXPORT void PoSetSystemWakeDevice(void *a) { (void)a; }
EXPORT u32 PoSetThermalActiveCooling(void *a, u8 b) { (void)a; (void)b; return 0; }
EXPORT u32 PoSetThermalPassiveCooling(void *a, u8 b) { (void)a; (void)b; return 0; }
EXPORT void PoShutdownBugCheck(u32 a, u32 b, u32 c, u64 d, u32 e, u64 f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; }
EXPORT void PoStartDeviceBusy(u64 *a) { (void)a; }
EXPORT void PoUnregisterCoalescingCallback(void *a, void *b) { (void)a; (void)b; }

/* ---------------- Tm ---------------- */
EXPORT u32 TmCancelPropagationRequest(void *a) { (void)a; return 0; }
EXPORT u32 TmCommitComplete(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmCommitEnlistment(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmCommitTransaction(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmCreateEnlistment(void *a, void *b, void *c, void *d, u32 e, u32 f, void *g)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; return STATUS_NOT_IMPLEMENTED; }
EXPORT void *TmCurrentTransaction(void *a) { (void)a; return 0; }
EXPORT void TmDereferenceEnlistmentKey(void *a) { (void)a; }
EXPORT u32 TmEnableCallbacks(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 TmEndPropagationRequest(void *a) { (void)a; return 0; }
EXPORT u32 TmFreezeTransactions(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmGetTransactionId(void *a, void *b) { (void)a; if (b) memset(b, 0, 16); return 0; }
EXPORT void TmInitSystem(void) { }
EXPORT void TmInitSystemPhase2(void) { }
EXPORT u32 TmInitializeTransactionManager(void *a, void *b, void *c, u32 d) { (void)a; (void)b; (void)c; (void)d; return STATUS_NOT_IMPLEMENTED; }
EXPORT u8 TmIsKTMCommitCoordinator(void) { return 0; }
EXPORT u8 TmIsTransactionActive(void *a) { (void)a; return 0; }
EXPORT u32 TmPrePrepareComplete(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmPrePrepareEnlistment(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmPrepareComplete(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmPrepareEnlistment(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmPropagationComplete(void *a, void *b, u32 c, u32 d) { (void)a; (void)b; (void)c; (void)d; return STATUS_NOT_IMPLEMENTED; }
EXPORT void TmPropagationFailed(void *a, u32 b, u32 c) { (void)a; (void)b; (void)c; }
EXPORT u32 TmReadOnlyEnlistment(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmRecoverEnlistment(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmRecoverResourceManager(void *a, void *b) { (void)a; (void)b; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmRecoverTransactionManager(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT void *TmReferenceEnlistmentKey(void *a) { (void)a; return 0; }
EXPORT u32 TmRenameTransactionManager(UNICODE_STRING *a, void *b) { (void)a; (void)b; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmRequestOutcomeEnlistment(void *a, u32 b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT void TmRollbackComplete(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT u32 TmRollbackEnlistment(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmRollbackTransaction(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT void TmSetCurrentTransaction(void *a) { (void)a; }
EXPORT u32 TmSinglePhaseReject(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 TmThawTransactions(void) { return STATUS_NOT_IMPLEMENTED; }

/* ---------------- Whea ---------------- */
static u64 g_whea_seq = 0x57484541;
EXPORT u32 WheaAddErrorSource(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 WheaAddErrorSourceDeviceDriver(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 WheaAddErrorSourceDeviceDriverV1(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void *WheaAddHwErrorReportSectionDeviceDriver(void *a, u32 b, u32 c, void **d)
{ (void)a; (void)b; (void)c; if (d) *d = 0; return 0; }
EXPORT u32 WheaAttemptClearPoison(void *a) { (void)a; return 0; }
EXPORT u8 WheaAttemptPhysicalPageOffline(u64 a, u64 b, void *c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 WheaConfigureErrorSource(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 WheaCreateHwErrorReportDeviceDriver(void *a, u32 b, void *c, void *d, void *e)
{ (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
EXPORT void WheaDeferredRecoveryService(void) { }
EXPORT u32 WheaGetErrorSource(u32 a, void **b) { (void)a; if (b) *b = 0; return 0; }
EXPORT u32 WheaHighIrqlLogSelEventHandlerRegister(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void WheaHighIrqlLogSelEventHandlerUnregister(void) { }
EXPORT void WheaHwErrorReportAbandonDeviceDriver(void *a) { (void)a; }
EXPORT void *WheaHwErrorReportGetLogDataBufferDeviceDriver(void *a) { (void)a; return 0; }
EXPORT void WheaHwErrorReportMarkAsCriticalDeviceDriver(void *a) { (void)a; }
EXPORT void WheaHwErrorReportSetFatalSeverityDeviceDriver(void *a, u32 b, u64 c) { (void)a; (void)b; (void)c; }
EXPORT void WheaHwErrorReportSetSectionNameDeviceDriver(void *a, char *b) { (void)a; (void)b; }
EXPORT void WheaHwErrorReportSetSeverityDeviceDriver(void *a, u32 b, u64 c) { (void)a; (void)b; (void)c; }
EXPORT void WheaHwErrorReportSubmitDeviceDriver(void *a) { (void)a; }
EXPORT void WheaInitializeDeferredRecoveryObject(void) { }
EXPORT void WheaInitializeRecordHeader(void *h) { if (h) memset(h, 0, 0x80); }
EXPORT void WheaLogInternalEvent(void *a) { (void)a; }
EXPORT u32 WheaRegisterInUsePageOfflineNotification(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 WheaRemoveErrorSource(u32 a) { (void)a; return 0; }
EXPORT u32 WheaRemoveErrorSourceDeviceDriver(void *a) { (void)a; return 0; }
EXPORT u32 WheaReportFatalHwErrorDeviceDriverEx(void *a, void *b, void *c, void *d, u8 e, u64 f)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return 0; }
EXPORT u32 WheaReportHwError(void *a) { (void)a; return 0; }
EXPORT u32 WheaReportHwErrorDeviceDriver(void *a, void *b, void *c, u8 d, u64 e) { (void)a; (void)b; (void)c; (void)d; (void)e; return 0; }
EXPORT u32 WheaReportHwErrorDeviceDriverEx(void *a, void *b, void *c, u8 d, u64 e, void *f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return 0; }
EXPORT void WheaRequestDeferredRecovery(void *a) { (void)a; }
EXPORT u32 WheaUnconfigureErrorSource(u32 a) { (void)a; return 0; }
EXPORT void WheaUnregisterInUsePageOfflineNotification(void *a) { (void)a; }
u32 WheaGetSavedErrorSourceConfig(void *a) { (void)a; return g_whea_seq ? 0 : 0; }

/* ---------------- Hvl / Hvi ---------------- */
EXPORT u32 HvlGetLpIndexFromApicId(u32 a) { (void)a; return 0; }
EXPORT u32 HvlGetLpIndexFromProcessorIndex(u32 a) { (void)a; return a; }
EXPORT u64 HvlInvokeFastExtendedHypercall(u64 a, u64 b, u64 c, u64 d, u64 e) { (void)a; (void)b; (void)c; (void)d; (void)e; return (u64)STATUS_NOT_SUPPORTED; }
EXPORT u64 HvlInvokeHypercall(u64 a, u64 b, u64 c, u64 d, u64 e) { return HvlInvokeFastExtendedHypercall(a, b, c, d, e); }
EXPORT void HvlPerformEndOfInterrupt(u32 a) { (void)a; }
EXPORT u32 HvlQueryActiveHypervisorProcessorCount(void) { return 0; }
EXPORT u32 HvlQueryActiveProcessors(void) { return 1; }
EXPORT u32 HvlQueryConnection(u32 a, u64 *b) { (void)a; if (b) *b = 0; return 0; }
EXPORT u32 HvlQueryHypervisorProcessorNodeNumber(u32 a, u32 *b) { (void)a; if (b) *b = 0; return 0; }
EXPORT u32 HvlQueryNumaDistance(u32 a, u32 b, u32 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT u32 HvlQueryProcessorTopology(u32 a, u32 *b, u32 *c) { (void)a; if (b) *b = 0; if (c) *c = 0; return 0; }
EXPORT u32 HvlQueryProcessorTopologyCount(void) { return 0; }
EXPORT u32 HvlQueryProcessorTopologyEx(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 HvlQueryProcessorTopologyHighestId(u32 *a) { if (a) *a = 0; return 0; }
EXPORT u32 HvlQueryStartedProcessors(void) { return 1; }
EXPORT u64 HvlReadPerformanceStateCounters(u32 a) { (void)a; return 0; }
EXPORT u32 HvlRegisterInterruptCallback(void *a, u32 b, u32 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT u32 HvlRegisterWheaErrorNotification(void *a) { (void)a; return 0; }
EXPORT u32 HvlUnregisterInterruptCallback(u32 a) { (void)a; return 0; }
EXPORT u32 HvlUnregisterWheaErrorNotification(void *a) { (void)a; return 0; }
EXPORT void HvlUpdatePerformanceStateCountersForLp(u32 a) { (void)a; }

EXPORT u32 HviGetDebugDeviceOptions(void *a) { (void)a; return 0; }
EXPORT void HviGetEnlightenmentInformation(void *out) { if (out) memset(out, 0, 0x40); }
EXPORT u32 HviGetHardwareFeatures(u32 a, void *out) { (void)a; if (out) memset(out, 0, 0x20); return 0; }
EXPORT u32 HviGetHypervisorFeatures(void) { return 0; }
EXPORT u32 HviGetHypervisorInterface(void *out) { if (out) memset(out, 0, 16); return 0; }
EXPORT u32 HviGetHypervisorVendorAndMaxFunction(void *a, void *b) { if (a) memset(a, 0, 16); if (b) *(u32 *)b = 0; return 0; }
EXPORT u32 HviGetHypervisorVersion(u32 *a) { if (a) *a = 0; return 0; }
EXPORT u32 HviGetImplementationLimits(void *out) { if (out) memset(out, 0, 0x20); return 0; }
EXPORT u8 HviIsAnyHypervisorPresent(void) { return 0; }
EXPORT u8 HviIsHypervisorMicrosoftCompatible(void) { return 0; }
EXPORT u8 HviIsHypervisorVendorMicrosoft(void) { return 0; }
EXPORT u8 HviIsIommuInUse(void) { return 0; }
u32 HviGetHypervisorProcessorFeatures(u32 a, void *out) { (void)a; if (out) memset(out, 0, 0x20); return 0; }

/* ---------------- Em / Kse / Sk / Lsa / Pcw / Bgk / Pfx / Nls ---------------- */
EXPORT u32 EmClientQueryRuleState(void *a, u32 *b) { (void)a; if (b) *b = 0; return 0; }
EXPORT u32 EmClientRuleDeregisterNotification(void *a) { (void)a; return 0; }
EXPORT u32 EmClientRuleEvaluate(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 EmClientRuleRegisterNotification(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 EmProviderDeregister(void *a) { (void)a; return 0; }
EXPORT u32 EmProviderDeregisterEntry(void *a) { (void)a; return 0; }
EXPORT u32 EmProviderRegister(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 EmProviderRegisterEntry(void *a, void *b, u32 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 EmpProviderRegister(void *a, void *b) { return EmProviderRegister(a, b); }

EXPORT u32 KseQueryDeviceData(void *a, void *b, u32 *c) { (void)a; (void)b; if (c) *c = 0; return STATUS_NOT_FOUND; }
EXPORT u32 KseQueryDeviceDataList(void *a, void *b, u32 *c) { (void)a; (void)b; if (c) *c = 0; return STATUS_NOT_FOUND; }
EXPORT u32 KseQueryDeviceFlags(void *a, void *b, u32 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT u32 KseRegisterShim(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 KseRegisterShimEx(void *a, void *b, u32 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 KseSetDeviceFlags(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 KseUnregisterShim(void *a) { (void)a; return 0; }

static volatile u32 g_sk_lock[4];
EXPORT void SkAcquirePushLockExclusive(u32 *l) { volatile u32 *p = &g_sk_lock[((u64)l >> 4) & 3]; while (__atomic_exchange_n(p, 1, __ATOMIC_ACQUIRE)) {} }
EXPORT void SkReleasePushLockExclusive(u32 *l) { __atomic_store_n(&g_sk_lock[((u64)l >> 4) & 3], 0, __ATOMIC_RELEASE); }
EXPORT void *SkAllocatePool(u32 a, u64 size, u32 tag) { (void)a; (void)tag; return kmalloc(size); }
EXPORT void SkFreePool(void *p) { if (p) kfree(p); }
EXPORT void SkInitializePushLock(u32 *l) { if (l) *l = 0; }
EXPORT u8 SkIsSecureKernel(void) { return 0; }
EXPORT u32 SkQuerySecureKernelInformation(u32 a, void *b, u32 c) { (void)a; (void)b; (void)c; return STATUS_NOT_SUPPORTED; }

EXPORT u32 LsaCallAuthenticationPackage(void *a, u32 b, void *c, u32 d, void **e, u32 *f, u32 *g)
{ (void)a; (void)b; (void)c; (void)d; if (e) *e = 0; if (f) *f = 0; if (g) *g = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 LsaDeregisterLogonProcess(void *a) { (void)a; return 0; }
EXPORT u32 LsaFreeReturnBuffer(void *a) { if (a) kfree(a); return 0; }
EXPORT u32 LsaLogonUser(void *a, void *b, u32 c, u32 d, void *e, u32 f, void *g, void *h, void *i, void *j, void **k, u32 *l, u32 *m)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; if (k) *k = 0; if (l) *l = 0; if (m) *m = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 LsaLookupAuthenticationPackage(void *a, void *b, u32 *c) { (void)a; (void)b; if (c) *c = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 LsaRegisterLogonProcess(void *a, void **b, void **c) { (void)a; if (b) *b = 0; if (c) *c = 0; return STATUS_NOT_IMPLEMENTED; }

EXPORT u32 PcwAddInstance(void *reg, void *name, u32 id, u64 c) { (void)reg; (void)name; (void)id; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT void PcwCloseInstance(void *inst) { (void)inst; }
EXPORT u32 PcwCreateInstance(void **out, void *reg, void *name, u32 id, u64 c) { (void)reg; (void)name; (void)id; (void)c; if (out) *out = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 PcwRegister(void **reg, void *info) { (void)info; if (reg) *reg = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT void PcwUnregister(void *reg) { (void)reg; }

EXPORT u32 BgkDisplayCharacter(WCHAR c, u32 a, u32 b) { (void)c; (void)a; (void)b; return 0; }
EXPORT u32 BgkGetConsoleState(void *out) { if (out) memset(out, 0, 32); return 0; }
EXPORT u32 BgkGetCursorState(void *out) { if (out) memset(out, 0, 16); return 0; }
EXPORT u32 BgkSetCursor(u32 a) { (void)a; return 0; }

EXPORT u32 PfxFindPrefix(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_FOUND; }
EXPORT u32 PfxInitialize(void *a) { if (a) memset(a, 0, 32); return 1; }
EXPORT u32 PfxInsertPrefix(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 PfxRemovePrefix(void *a, void *b) { (void)a; (void)b; return 0; }

EXPORT u8 NlsLeadByteInfo(u8 c) { return c >= 0x81 && c <= 0x9f ? 1 : 0; }
EXPORT u8 NlsOemLeadByteInfo(u8 c) { return c >= 0x81 && c <= 0x9f ? 1 : 0; }

/* ---------------- Kd ---------------- */
static volatile u32 g_kd_lock;
static u32 g_kd_notpresent = 1;
EXPORT void KdAcquireDebuggerLock(void **l) { while (__atomic_exchange_n(&g_kd_lock, 1, __ATOMIC_ACQUIRE)) {} if (l) *l = 0; }
EXPORT void KdReleaseDebuggerLock(void) { __atomic_store_n(&g_kd_lock, 0, __ATOMIC_RELEASE); }
EXPORT u32 KdChangeOption(u32 a, void *b) { (void)a; (void)b; return STATUS_NOT_SUPPORTED; }
EXPORT void KdDeregisterPowerHandler(void) { }
EXPORT u32 KdDisableDebugger(void) { return 0; }
EXPORT u32 KdEnableDebugger(void) { return 0; }
EXPORT void *KdGetDebugDevice(void) { return 0; }
EXPORT void KdLogDbgPrint(void) { }
EXPORT u8 KdPollBreakIn(void) { return 0; }
EXPORT void KdPowerTransition(u32 a) { (void)a; }
EXPORT void KdPowerTransitionEx(u32 a, u32 b) { (void)a; (void)b; }
EXPORT u8 KdRefreshDebuggerNotPresent(void) { return (u8)g_kd_notpresent; }
EXPORT void KdRegisterPowerHandler(void *a) { (void)a; }
EXPORT void KdSetEventLoggingPresent(u8 a) { (void)a; }
EXPORT u32 KdSystemDebugControl(u32 a, void *b, u32 c, void *d, u32 e, u64 *f)
{ (void)a; (void)b; (void)c; (void)d; (void)e; if (f) *f = 0; return STATUS_NOT_SUPPORTED; }

/* ---------------- Ke remaining ---------------- */
EXPORT u32 KeAllocateProcessorProfileStructures(u32 a, void *b, u64 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void KeAttachProcess(void *p) { (void)p; }
EXPORT void KeDetachProcess(void) { }
EXPORT u8 KeIsAttachedProcess(void) { return 0; }
EXPORT void KeReenterRetpolinedCode(u64 a) { (void)a; }
EXPORT void KeRemoveProcessorAffinityEx(void *a) { (void)a; }
EXPORT void KeRemoveProcessorGroupAffinity(u16 a, u32 b) { (void)a; (void)b; }
EXPORT void KeReportCacheIncoherentDevice(void) { }
EXPORT void KeSaveStateForHibernate(void *a) { (void)a; }
EXPORT void KeSetDmaIoCoherency(u32 a) { (void)a; }
EXPORT void KeSetLastBranchRecordInUse(u8 a) { (void)a; }
EXPORT u32 KeStackAttachProcess(void *p, void *state) { (void)p; if (state) memset(state, 0, 16); return 0; }
EXPORT void KeUnstackDetachProcess(void *state) { (void)state; }
EXPORT u32 KeStartDynamicProcessor(u32 a, void *b) { (void)a; (void)b; return 0; }
EXPORT void KeSynchronizeTimeToQpc(void) { }

/* ---------------- Io remaining ---------------- */
EXPORT u32 IoAdjustStackSizeForRedirection(void *a, u32 b, u32 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void *IoAllocateMiniCompletionPacket(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void IoFreeMiniCompletionPacket(void *a) { (void)a; }
EXPORT u32 IoAllocateSfioStreamIdentifier(void *a, u32 b, u32 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT u32 IoFreeSfioStreamIdentifier(void *a, u32 b) { (void)a; (void)b; return 0; }
EXPORT u32 IoGetSfioStreamIdentifier(void *a, u32 b) { (void)a; (void)b; return 0; }
EXPORT void IoApplyPriorityInfoThread(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT u32 IoAssignResources(void *a, void *b, void *c, void *d) { (void)a; (void)b; (void)c; (void)d; return STATUS_NOT_SUPPORTED; }
EXPORT void IoBoostThreadIo(void *a, u32 b, u8 c) { (void)a; (void)b; (void)c; }
EXPORT u32 IoCheckRedirectionTrustLevel(void *a, void *b, u32 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT u32 IoComputeRedirectionTrustLevel(void *a, void *b, u32 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT u32 IoConvertFileHandleToKernelHandle(void *a, void *b) { (void)a; (void)b; return STATUS_NOT_IMPLEMENTED; }
EXPORT void IoCopyDeviceObjectHint(void *a, void *b) { (void)a; (void)b; }
EXPORT u32 IoCreateArcName(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 IoCreateDisk(void *a, void *b, void **c) { (void)a; (void)b; if (c) *c = 0; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoCreateFile(void **out, u32 access, void *oa, void *iosb, u64 alloc, u32 attrs, u32 share, u32 disp, u32 opts, void *ea, u32 ealen, u32 unk)
{ (void)access; (void)oa; (void)iosb; (void)alloc; (void)attrs; (void)share; (void)disp; (void)opts; (void)ea; (void)ealen; (void)unk; if (out) *out = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 IoCreateFileEx(void **out, u32 access, void *oa, void *iosb, u64 alloc, u32 attrs, u32 share, u32 disp, u32 opts, void *ea, u32 ealen, void *ctx, u32 unk)
{ (void)ctx; return IoCreateFile(out, access, oa, iosb, alloc, attrs, share, disp, opts, ea, ealen, unk); }
EXPORT u32 IoCreateFileSpecifyDeviceObjectHint(void **out, u32 access, void *oa, void *iosb, u64 alloc, u32 attrs, u32 share, u32 disp, u32 opts, void *ea, u32 ealen, void *dev, u32 unk)
{ (void)dev; return IoCreateFile(out, access, oa, iosb, alloc, attrs, share, disp, opts, ea, ealen, unk); }
EXPORT void *IoCreateStreamFileObject(void *a) { (void)a; return 0; }
EXPORT void *IoCreateStreamFileObjectEx(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT void *IoCreateStreamFileObjectEx2(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void *IoCreateStreamFileObjectLite(void *a) { (void)a; return 0; }
EXPORT u32 IoDuplicateDependency(void *a, void *b, u64 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT u32 IoEnumerateDeviceObjectList(void *a, void **list, u32 len, u32 *out) { (void)a; (void)list; (void)len; if (out) *out = 0; return 0; }
EXPORT u32 IoEnumerateRegisteredFiltersList(void *list, u32 len, u32 *out) { (void)list; (void)len; if (out) *out = 0; return 0; }
EXPORT u32 IoFastQueryNetworkAttributes(void *a, void *b, void *c, u32 *d) { (void)a; (void)b; (void)c; if (d) *d = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT void IoInitializeMiniCompletionPacket(void *a, void *b) { (void)a; (void)b; }
EXPORT u32 IoInvalidateDeviceRelations(void *a, u32 b) { (void)a; (void)b; return 0; }
EXPORT u32 IoInvalidateDeviceState(void *a) { (void)a; return 0; }
EXPORT u32 IoLoadCrashDumpDriver(void *a) { (void)a; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoGetDeviceInterfaceAlias(void *a, GUID *b, GUID *c, void **d) { (void)a; (void)b; (void)c; if (d) *d = 0; return STATUS_NOT_FOUND; }
EXPORT u32 IoGetDeviceInterfacePropertyData(void *a, void *b, u32 c, u32 d, void *e, u32 f, u32 *g) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; if (g) *g = 0; return STATUS_NOT_FOUND; }
EXPORT u32 IoGetDeviceInterfaces(void *a, void *b, u32 c, void **d) { (void)a; (void)b; (void)c; if (d) *d = 0; return 0; }
EXPORT u32 IoGetDeviceNumaNode(void *a, u16 *b) { (void)a; if (b) *b = 0; return 0; }
EXPORT void *IoGetIoAttributionHandle(void *a) { (void)a; return 0; }
EXPORT u32 IoGetIommuInterface(u32 a, void *b) { (void)a; (void)b; return STATUS_NOT_SUPPORTED; }
EXPORT u32 IoOpenDeviceInterfaceRegistryKey(UNICODE_STRING *a, u32 b, void **c) { (void)a; (void)b; if (c) *c = 0; return STATUS_NOT_FOUND; }
EXPORT u32 IoOpenDeviceRegistryKey(void *a, u32 b, u32 c, void **d) { (void)a; (void)b; (void)c; if (d) *d = 0; return STATUS_NOT_FOUND; }
EXPORT u32 IoOpenDriverRegistryKey(void *a, u32 b, u32 c, void **d) { (void)a; (void)b; (void)c; if (d) *d = 0; return STATUS_NOT_FOUND; }
EXPORT u32 IoPageRead(void *a, void *b, void *c, void *d, void *e) { (void)a; (void)b; (void)c; (void)d; (void)e; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 IoPropagateIrpExtension(void *a, void *b, u16 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 IoPropagateIrpExtensionEx(void *a, void *b, u16 c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 IoQueryDeviceDescription(void *a, void *b, void *c, void *d, void *e, void *f, void *g)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; return STATUS_NOT_FOUND; }
EXPORT u32 IoQueryFileDosDeviceName(void *a, void **b) { (void)a; if (b) *b = 0; return STATUS_NOT_FOUND; }
EXPORT u32 IoQueryFileInformation(void *a, u32 b, void *c, u32 d, u32 *e) { (void)a; (void)b; (void)c; (void)d; if (e) *e = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 IoQueryFullDriverPath(void *a, void *b) { (void)a; (void)b; return STATUS_NOT_FOUND; }
EXPORT u32 IoQueryInformationByName(void *a, void *b, void *c, u32 d, u32 *e) { (void)a; (void)b; (void)c; (void)d; if (e) *e = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 IoQueryInterface(void *a, GUID *b, void *c, u32 d, void *e) { (void)a; (void)b; (void)c; (void)d; (void)e; return STATUS_NOT_FOUND; }
EXPORT u32 IoQueryVolumeInformation(void *a, u32 b, void *c, u32 d, u32 *e) { (void)a; (void)b; (void)c; (void)d; if (e) *e = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT void IoRaiseHardError(void *a, void *b, void *c) { (void)a; (void)b; (void)c; }
EXPORT u8 IoRaiseInformationalHardError(u32 a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 IoRecordIoAttribution(void *a, void *b) { (void)a; (void)b; return 0; }
EXPORT u32 IoRegisterDeviceInterface(void *a, GUID *b, void *c, UNICODE_STRING *d) { (void)a; (void)b; (void)c; if (d) memset(d, 0, sizeof(*d)); return 0; }
EXPORT u32 IoReplaceFileObjectName(void *a, void *b, u32 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 IoReserveDependency(void *a, void *b, u64 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT u32 IoResolveDependency(void *a, void *b, u64 *c) { (void)a; (void)b; if (c) *c = 0; return 0; }
EXPORT u32 IoRetrievePriorityInfo(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 IoSetCompletionRoutineEx(void *dev, void *irp, void *rtn, void *ctx, u8 inv, u8 succ, u8 err)
{ (void)dev; (void)irp; (void)rtn; (void)ctx; (void)inv; (void)succ; (void)err; return 0; }
EXPORT u32 IoSetDependency(void *a, void *b, u64 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT u32 IoSetDeviceInterfacePropertyData(void *a, void *b, u32 c, u32 d, void *e, u32 f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return 0; }
EXPORT u32 IoSetDeviceInterfaceState(UNICODE_STRING *a, u8 b) { (void)a; (void)b; return 0; }
EXPORT u32 IoSetDevicePropertyData(void *a, void *b, u32 c, u32 d, void *e, u32 f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return 0; }
EXPORT void IoSetHardErrorOrVerifyDevice(void *a, void *b) { (void)a; (void)b; }
EXPORT u32 IoSetInformation(void *a, u32 b, void *c, u32 d) { (void)a; (void)b; (void)c; (void)d; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 IoSetIoAttributionIrp(void *a, void *b, u32 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void IoSetStartIoAttributes(void *a, u8 b, u8 c) { (void)a; (void)b; (void)c; }
EXPORT u32 IoSteerInterrupt(void *a, u32 b) { (void)a; (void)b; return 0; }
EXPORT u32 IoSynchronousPageWrite(void *a, void *b, void *c, void *d, void *e) { (void)a; (void)b; (void)c; (void)d; (void)e; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 IoTestDependency(void *a) { (void)a; return 0; }
EXPORT u32 IoTranslateBusAddress(void *a, u64 b, u64 c, u32 *d, u64 *e) { (void)a; (void)b; (void)c; if (d) *d = 0; if (e) *e = b; return 0; }
EXPORT u8 IoTryQueueWorkItem(void *a, u32 b) { (void)a; (void)b; return 0; }
EXPORT u8 IoValidateDeviceIoControlAccess(void *a, u32 b) { (void)a; (void)b; return 1; }
EXPORT u32 IoVerifyVolume(void *a, u8 b) { (void)a; (void)b; return 0; }

/* ---------------- misc kernel/other ---------------- */
EXPORT void InitializeSListHead(void *h) { if (h) memset(h, 0, 16); }
EXPORT void *FirstEntrySList(void *h) { return h ? *(void **)h : 0; }
EXPORT void *InterlockedPushListSList(void *h, void *list, void *tail, u32 count)
{ u8 *b = (u8 *)h; void *old; (void)tail; (void)count; if (!b) return 0; old = *(void **)(b + 8); *(void **)(b + 8) = list; *(void **)b = old; return old; }
EXPORT void ProbeForRead(const void *addr, u64 len, u32 align)
{ if ((len && !addr) || ((u64)addr & (align - 1))) __builtin_trap(); }
EXPORT void ProbeForWrite(void *addr, u64 len, u32 align)
{ if ((len && !addr) || ((u64)addr & (align - 1))) __builtin_trap(); }
EXPORT u64 VerSetConditionMask(u64 mask, u32 type, u8 cond)
{ u32 sh = (type & 0x1f) * 3; u64 m = (u64)(cond & 7) << sh; mask &= ~(7ull << sh); return mask | m; }
EXPORT u32 LpcReplyWaitReplyPort(void *a, void *b) { (void)a; (void)b; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 LpcRequestPort(void *a, void *b) { (void)a; (void)b; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 LpcRequestWaitReplyPort(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 LpcRequestWaitReplyPortEx(void *a, void *b, void *c) { (void)a; (void)b; (void)c; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 LpcSendWaitReceivePort(void *a, u32 b, void *c, void *d, void *e, void *f, void *g) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; return STATUS_NOT_IMPLEMENTED; }
EXPORT void PfFileInfoNotify(void *a, u32 b) { (void)a; (void)b; }
EXPORT void TtmNotifyDeviceArrival(void) { }
EXPORT void TtmNotifyDeviceDeparture(void) { }
EXPORT void TtmNotifyDeviceInput(void) { }
EXPORT u32 VslCreateSecureSection(u32 a, void *b, u32 c, u32 d) { (void)a; (void)b; (void)c; (void)d; return STATUS_NOT_SUPPORTED; }
EXPORT u32 VslDeleteSecureSection(u32 a) { (void)a; return STATUS_NOT_SUPPORTED; }
EXPORT u32 VslExchangeEntropy(void *a, u32 b) { (void)a; (void)b; return 0; }
EXPORT u32 VslGetSecurePciDeviceAlternateFunctionNumberForVtl0Dma(u32 a, u32 b) { (void)a; (void)b; return 0; }
EXPORT u32 VslGetSecurePciEnabled(u32 a, u32 *b) { (void)a; if (b) *b = 0; return 0; }
EXPORT u32 VslQuerySecureDevice(u32 a, u32 b, void *c, u32 d) { (void)a; (void)b; (void)c; (void)d; return 0; }
EXPORT u32 VslRetrieveMailbox(u32 a, void *b, u32 c) { (void)a; (void)b; (void)c; return 0; }
EXPORT void XIPDispatch(void) { }
EXPORT void HeadlessDispatch(u32 a) { (void)a; }
EXPORT u32 x86BiosAllocateBuffer(u32 size, u16 *seg, u16 *off) { (void)size; if (seg) *seg = 0; if (off) *off = 0; return 0; }
EXPORT u32 x86BiosFreeBuffer(u16 seg, u16 off) { (void)seg; (void)off; return 0; }
EXPORT u32 x86BiosReadMemory(u16 seg, u16 off, void *buf, u32 len) { (void)seg; (void)off; if (buf && len) memset(buf, 0, len); return 0; }
EXPORT u32 x86BiosWriteMemory(u16 seg, u16 off, void *buf, u32 len) { (void)seg; (void)off; (void)buf; (void)len; return 0; }
EXPORT u32 x86BiosCall(u32 a, void *b) { (void)a; (void)b; return 0; }
