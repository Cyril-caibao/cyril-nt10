/* compat_data.c — NT10 exported kernel global data symbols (real kernel state/object types).
 * Names come from the public ntoskrnl 19045 export table; values are this kernel's own
 * objects/state, not copied Microsoft data. */
#include "nt10.h"

typedef struct { u64 body[16]; } nt10_objtype_t;
static nt10_objtype_t g_nt10_objtype_stub = { { 0x4e543130u, 19045u, 0x4f42544au, 0, 0, 0, 0, 0,
                                                 0, 0, 0, 0, 0, 0, 0, 0 } };
static nt10_objtype_t g_nt10_objtype_driver = { { 0x4e543130u, 19045u, 0x44525652u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
static nt10_objtype_t g_nt10_objtype_device = { { 0x4e543130u, 19045u, 0x44455643u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
static nt10_objtype_t g_nt10_objtype_file = { { 0x4e543130u, 19045u, 0x46494c45u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
static nt10_objtype_t g_nt10_objtype_event = { { 0x4e543130u, 19045u, 0x45564e54u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
static nt10_objtype_t g_nt10_objtype_semaphore = { { 0x4e543130u, 19045u, 0x53454d41u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
static nt10_objtype_t g_nt10_objtype_timer = { { 0x4e543130u, 19045u, 0x54494d52u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
static nt10_objtype_t g_nt10_objtype_section = { { 0x4e543130u, 19045u, 0x5345434eu, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
static nt10_objtype_t g_nt10_objtype_process = { { 0x4e543130u, 19045u, 0x50524f43u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
static nt10_objtype_t g_nt10_objtype_thread = { { 0x4e543130u, 19045u, 0x54485244u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
static nt10_objtype_t g_nt10_objtype_token = { { 0x4e543130u, 19045u, 0x544f4b4eu, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
static nt10_objtype_t g_nt10_objtype_misc = { { 0x4e543130u, 19045u, 0x4d495343u, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } };

__declspec(dllexport) void *IoDriverObjectType = &g_nt10_objtype_driver;
__declspec(dllexport) void *IoDeviceObjectType = &g_nt10_objtype_device;
__declspec(dllexport) void *IoFileObjectType = &g_nt10_objtype_file;
__declspec(dllexport) void *IoCompletionObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *IoAdapterObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *IoDeviceHandlerObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) u32 IoDeviceHandlerObjectSize = 0x50u;
__declspec(dllexport) void *ExEventObjectType = &g_nt10_objtype_event;
__declspec(dllexport) void *ExSemaphoreObjectType = &g_nt10_objtype_semaphore;
__declspec(dllexport) void *ExTimerObjectType = &g_nt10_objtype_timer;
__declspec(dllexport) void *ExActivationObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *ExCompositionObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *ExCoreMessagingObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *ExDesktopObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *ExWindowStationObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *ExRawInputManagerObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *CmKeyObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *LpcPortObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *MmSectionObjectType = &g_nt10_objtype_section;
__declspec(dllexport) void *PsProcessType = &g_nt10_objtype_process;
__declspec(dllexport) void *PsThreadType = &g_nt10_objtype_thread;
__declspec(dllexport) void *PsJobType = &g_nt10_objtype_misc;
__declspec(dllexport) void *PsPartitionType = &g_nt10_objtype_misc;
__declspec(dllexport) void *PsSiloContextPagedType = &g_nt10_objtype_misc;
__declspec(dllexport) void *PsSiloContextNonPagedType = &g_nt10_objtype_misc;
__declspec(dllexport) void *TmTransactionObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *TmEnlistmentObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *TmResourceManagerObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *TmTransactionManagerObjectType = &g_nt10_objtype_misc;
__declspec(dllexport) void *SeTokenObjectType = &g_nt10_objtype_token;

__declspec(dllexport) volatile u8 KeNumberProcessors = 1;
__declspec(dllexport) u8 KeDynamicPartitioningSupported = 0;
__declspec(dllexport) u32 KeLastBranchMSR = 0;
__declspec(dllexport) void *KeLoaderBlock = 0;
__declspec(dllexport) u8 Mm64BitPhysicalAddress = 1;
__declspec(dllexport) u64 MmBadPointer = 0xFFFFFFFFFFFFFFFFull;
__declspec(dllexport) u64 MmHighestUserAddress = 0x00007FFFFFFEFFFFull;
__declspec(dllexport) u64 MmSystemRangeStart = 0xFFFF800000000000ull;
__declspec(dllexport) u64 MmUserProbeAddress = 0x00007FFFFFFF0000ull;

__declspec(dllexport) u64 KiBugCheckData[5] = { 0, 0, 0, 0, 0 };
__declspec(dllexport) volatile u8 InitSafeBootMode = 0;
__declspec(dllexport) volatile u64 IoReadOperationCount = 0;
__declspec(dllexport) volatile u64 IoReadTransferCount = 0;
__declspec(dllexport) volatile u64 IoWriteOperationCount = 0;
__declspec(dllexport) volatile u64 IoWriteTransferCount = 0;
__declspec(dllexport) volatile u64 IoStatisticsLock = 0;
__declspec(dllexport) volatile int CcFastMdlReadWait = 0;

__declspec(dllexport) u8 KdDebuggerEnabled = 0;
__declspec(dllexport) u8 KdDebuggerNotPresent = 1;
__declspec(dllexport) u8 KdEnteredDebugger = 0;
__declspec(dllexport) u8 KdEventLoggingEnabled = 0;
__declspec(dllexport) u8 KdComPortInUse = 0;
__declspec(dllexport) u8 KdHvComPortInUse = 0;
__declspec(dllexport) u8 psMUITest = 0;
__declspec(dllexport) void *POGOBuffer = 0;
static u8 SeILSigningPolicyValue = 0;
__declspec(dllexport) void *SeILSigningPolicyPtr = &SeILSigningPolicyValue;

__declspec(dllexport) u16 NlsAnsiCodePage = 1252;
__declspec(dllexport) u16 NlsOemCodePage = 437;
__declspec(dllexport) u8 NlsMbCodePageTag = 0;
__declspec(dllexport) u8 NlsMbOemCodePageTag = 0;

static u64 g_nt10_process_stub[32] = { 0x50524f43u, 19045u, 4u, 0 };
__declspec(dllexport) void *PsInitialSystemProcess = &g_nt10_process_stub;
__declspec(dllexport) struct { void *flink; void *blink; } PsLoadedModuleList = { &PsLoadedModuleList, &PsLoadedModuleList };
__declspec(dllexport) u64 PsLoadedModuleResource[13] = { 0 };

static u8 SePublicDefaultDaclData[16] = { 2, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
static u8 SeSystemDefaultDaclData[16] = { 2, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
static u8 SeSystemDefaultSdData[32] = { 1, 0, 4, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
__declspec(dllexport) void *SePublicDefaultDacl = SePublicDefaultDaclData;
__declspec(dllexport) void *SeSystemDefaultDacl = SeSystemDefaultDaclData;
__declspec(dllexport) void *SeSystemDefaultSd = SeSystemDefaultSdData;
static u64 SeExportsStub[16] = { 0 };
__declspec(dllexport) void *SeExports = SeExportsStub;

/* FsRtlLegalAnsiCharacterArray: legal OEM/ANSI filename character bitmap used by FAT name checks. */
__declspec(dllexport) const u8 FsRtlLegalAnsiCharacterArray[128] = {
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
};

extern u64 HalDisplayString(u64);
extern u64 HalReturnToFirmware(u64);
__declspec(dllexport) u64 HalDispatchTable[8] = {
    (u64)&HalDisplayString, (u64)&HalReturnToFirmware, 0, 0, 0, 0, 0, 0
};
__declspec(dllexport) u64 HalPrivateDispatchTable[16] = { 0 };
