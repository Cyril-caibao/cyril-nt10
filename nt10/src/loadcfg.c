/* loadcfg.c — 真实 IMAGE_LOAD_CONFIG_DIRECTORY64 描述符。
 *
 * lld-link /guard:cf 在链接时识别 _load_config_used，填入：
 *   GuardCFFunctionTable / GuardCFFunctionCount（.gfids$y 汇总表）
 *   DataDirectory[10] 及 GuardCF Check/Dispatch 指针重定位
 * pe10_post.py 随后把 GFIDS 表搬到独立 GFIDS 节、改为 5 字节 stride 并设置
 * GuardFlags = CF_INSTRUMENTED | CF_FUNCTION_TABLE_PRESENT | stride5。
 */
#include "nt10.h"

extern u64 __security_cookie;
extern u64 __guard_check_icall_fptr;
extern u64 __guard_dispatch_icall_fptr;
extern u32 __guard_fids_table;
extern u32 __guard_fids_count;
extern u32 __guard_flags;

#pragma pack(push, 1)
typedef struct _NT10_LOAD_CONFIG {
    u32 Size;
    u32 TimeDateStamp;
    u16 MajorVersion;
    u16 MinorVersion;
    u32 GlobalFlagsClear;
    u32 GlobalFlagsSet;
    u32 CriticalSectionDefaultTimeout;
    u64 DeCommitFreeBlockThreshold;
    u64 DeCommitTotalFreeThreshold;
    u64 LockPrefixTable;
    u64 MaximumAllocationSize;
    u64 VirtualMemoryThreshold;
    u64 ProcessAffinityMask;
    u32 ProcessHeapFlags;
    u16 CSDVersion;
    u16 DependentLoadFlags;
    u64 EditList;
    u64 SecurityCookie;
    u64 SEHandlerTable;
    u64 SEHandlerCount;
    u64 GuardCFCheckFunctionPointer;
    u64 GuardCFDispatchFunctionPointer;
    u64 GuardCFFunctionTable;
    u64 GuardCFFunctionCount;
    u32 GuardFlags;
    u8  Rest[280 - 148];
} NT10_LOAD_CONFIG;
#pragma pack(pop)

__declspec(allocate(".rdata$loadconfig"))
const NT10_LOAD_CONFIG _load_config_used = {
    .Size = 280,
    .SecurityCookie = (u64)&__security_cookie,
    .GuardCFCheckFunctionPointer = (u64)&__guard_check_icall_fptr,
    .GuardCFDispatchFunctionPointer = (u64)&__guard_dispatch_icall_fptr,
    .GuardCFFunctionTable = (u64)&__guard_fids_table,
    .GuardCFFunctionCount = (u64)&__guard_fids_count,
    .GuardFlags = 0x00000500, /* CF_INSTRUMENTED | CF_FUNCTION_TABLE_PRESENT */
};
