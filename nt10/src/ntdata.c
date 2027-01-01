/* ntdata.c — 原版 ntoskrnl.exe 在 19045 导出的部分数据符号（自研值，非微软二进制内容）。
 * NtBuildNumber / NtBuildLab / NtBuildGUID / NtGlobalFlag 是内核导出数据，供驱动/内核组件读取。 */
#include "nt10.h"

/* 当前 NT10 内核对标 Windows 10 22H2 build 19045 的 ABI 版本号。 */
__declspec(dllexport) u32 NtBuildNumber = 19045U;
/* GlobalFlag 默认 0（没有启用任何内核调试/校验全局标志）。 */
__declspec(dllexport) u32 NtGlobalFlag = 0U;
/* 自研构建标识，不冒充微软 build lab 字符串。 */
__declspec(dllexport) char NtBuildLab[] = "19045.2965.amd64fre.nt10.260101-0000";
/* 构建 GUID 模板（Windows 用该模板生成 NtBuildGUID 字符串）。 */
__declspec(dllexport) char NtBuildGUID[] = "ffffffff-ffff-ffff-ffff-ffffffffffff";
