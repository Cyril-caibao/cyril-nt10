# NOTICE — Selective ReactOS Port

本目录（`nt10/`）中的 NT10 自研内核包含从 ReactOS 定向移植的代码。上游仓库为 `reactos/reactos`（本项目的 fork：`Cyril-caibao/cyril-nt10`，基线提交 `80a10653`，ReactOS 0.4.17-dev 开发树）。

## 移植文件与许可证

| NT10 文件 | 对应 ReactOS 源文件 | 许可证 |
|---|---|---|
| `nt10/src/reactos_rtl_tree.c` | `sdk/lib/rtl/splaytree.c`、`sdk/lib/rtl/generictable.c` | GPL-2.0（见仓库根 `COPYING`） |
| `nt10/src/reactos_rtl_tree.c` | `sdk/lib/rtl/avlsupp.c`、`sdk/lib/rtl/avltable.c`、`sdk/lib/rtl/rtlavl.h` | BSD（见仓库根 `COPYING.ARM`） |
| `nt10/src/reactos_unwind.c`、`nt10/src/reactos_unwind.h` | `sdk/lib/rtl/amd64/unwind.c` | MIT（Copyright 2010-2025 Timo Kreuzer） |
| `nt10/src/reactos_dynfntbl.c` | `sdk/lib/rtl/amd64/dynfntbl.c` | MIT（Copyright 2022-2025 Timo Kreuzer） |
| `nt10/src/reactos_except.c` | `sdk/lib/rtl/amd64/except.c`、`ntoskrnl/rtl/amd64/vectoreh.c`（概念） | GPL-2.0-or-later / MIT |
| `nt10/src/compat_ex.c`（lookaside 区块） | `ntoskrnl/ex/lookas.c` | GPL-2.0（见仓库根 `COPYING`） |
| `nt10/src/reactos_lookaside.h` | NT10 自写（GENERAL_LOOKASIDE 兼容布局声明） | 随 NT10 项目 |
| `nt10/src/compat_ke.c`（timer/DPC 队列区块） | `ntoskrnl/ke/dpc.c`、`ntoskrnl/ke/timerobj.c` 队列语义 | GPL-2.0（见仓库根 `COPYING`） |
| `nt10/src/reactos_ke.h` | NT10 自写（按 Windows x64 `KDPC`/`KTIMER` ABI 布局声明） | 随 NT10 项目 |
| `nt10/src/reactos_unwind.S` | NT10 自写 `RtlCaptureContext` 汇编 | 随 NT10 项目 |
| `nt10/src/reactos_port_selftest.c` | NT10 自写回归自测 | 随 NT10 项目 |
| `nt10/src/reactos_port.h` | NT10 自写最小类型/宏适配 | 随 NT10 项目 |

## 修改说明

- 移除 ReactOS 内部的 `rtl.h`/`debug.h` 依赖，改用 `reactos_port.h` 提供的 freestanding 类型与最小宏。
- AVL 节点头重命名为 `AVL_ENTRY_HEADER`/`PAVL_ENTRY_HEADER`，避免与 Generic Table 的 `TABLE_ENTRY_HEADER` 冲突。
- `RtlLookupFunctionTable` 改为适配 NT10 自身的 PE 模块表与内核映像基址；`RtlCaptureContext` 为 NT10 新写汇编。
- Ke DPC/Timer 队列为 NT10 单核 100 Hz PIT 模型适配，并非 ReactOS 多处理器时钟实现的完整复制。

## 许可证文本

- GPL-2.0：仓库根目录 `COPYING`
- BSD（ReactOS ARM/BSD 文件头声明）：仓库根目录 `COPYING.ARM`
- MIT：`sdk/lib/rtl/amd64/unwind.c` 文件头 MIT 声明

移植文件保留原始版权与许可证声明；完整 ReactOS 源码树仍保留在本 fork 的上游路径（`sdk/`、`ntoskrnl/` 等），未搬入 `nt10/` 的代码不在此 NOTICE 的移植清单内。

## 第二轮增补（2027-01-01）

- AMD64 SEH 完整链路（`RtlpUnwindInternal`/`RtlUnwindEx`/`RtlUnwind`/`RtlRestoreContext`/`RtlRaiseException`/`RtlDispatchException`）改编自 ReactOS `sdk/lib/rtl/amd64/unwind.c`、`except.c`（MIT/GPL-2.0-or-later），汇编 `RtlpExecuteHandlerForUnwind`、`RtlpRestoreContextInternal`、`RtlRaiseException` 为 NT10 自写（`reactos_unwind.S`）。
- 动态函数表 `reactos_dynfntbl.c` 改编自 ReactOS `sdk/lib/rtl/amd64/dynfntbl.c`（MIT，Timo Kreuzer），NT10 适配为 `kmalloc/kfree` 与私有自旋锁，不支持跨进程回调 DLL（`OutOfProcessCallbackDll` 仅保存字符串）。
- lookaside list 按 ReactOS `ntoskrnl/ex/lookas.c` 语义改写（SList 空闲栈、Depth=4/MaximumDepth=256、AllocateMisses/FreeMisses 统计）；`ExAllocateFrom*`/`ExFreeTo*` 在 Windows 头文件中是内联展开、NT10 以真实导出函数提供以便自测与内部调用。

## 第三轮增补（2027-01-01，分支 `nt10-exc-seh-port`）

- 对象管理器 `nt10/src/compat_ob.c`：按 ReactOS `ntoskrnl/ob/`（对象类型/对象头/句柄表语义）重写为 NT10 私有对象管理器实现（GPL-2.0，见仓库根 `COPYING`）。
- 注册表核心 `nt10/src/reactos_registry.c/.h`：键树/值/枚举/句柄表/volatile hive，参考 ReactOS `ntoskrnl/config/`（cmkey/cmvalue/cmhive 语义，GPL-2.0）。
- lookaside `nt10/src/reactos_lookas.c/.h`：按 ReactOS `ntoskrnl/ex/lookas.c` 语义适配 Windows x64 `GENERAL_LOOKASIDE`/`LOOKASIDE_LIST_EX` ABI（GPL-2.0）；原 `nt10/src/reactos_lookaside.h` 已删除（2nd-round 临时声明由 `reactos_lookas.h` 取代）。
- RTL 扩展 `nt10/src/reactos_rtl_ext.c`：`RtlRbInsertNodeEx`/`RtlRbRemoveNode` 按 Windows `RTL_BALANCED_NODE`/`RTL_RB_TREE` 语义与 ReactOS `sdk/lib/rtl/` 红黑树算法实现（GPL-2.0/BSD 条款见原文件头）。
- `nt10/src/compat_ke.c` 动态定时器轮、`nt10/src/compat_fsrtl.c`/`compat_more_fs2.c` FsRtl 扩展：按 ReactOS `ntoskrnl/ke/timerobj.c`、`ntoskrnl/fsrtl/` 语义适配（GPL-2.0）。
- 桌面适配层 `nt10/src/reactos_desktop.c/.h`：NT10 自写的 Win32k/explorer “adapt-not-install” 适配与 `NtUser/NtGdi` 门控，不含 ReactOS win32k 实现代码。
- 工具测试新增（NT10 自写）：`uefi_loader.c`/`nt10.h` 可选 `tool.exe`/`cmdline.txt` 装载、`ps.c` `ps_set_cmdline_override()` 与 ProcessParameters 缓冲区重叠修复、`nt10krnl.c` `nt10_tool_probe()`、`env/run_qemu_sqlmap.sh`、`env/run_qemu_nmap.sh`。

## 第四轮增补（2027-01-01，分支 `nt10-exc-seh-port`）

- I/O 管理器 `nt10/src/reactos_io.h`、`reactos_iomgr.c`、`reactos_io_file.c`：按 ReactOS `ntoskrnl/io/iomgr/`（`irp.c`、`device.c`、`driver.c`、`iomgr.c`、`iocomp.c`、`iofunc.c`、`file.c`，GPL-2.0，见仓库根 `COPYING`）的 IRP 栈/完成例程/设备与驱动对象/符号链接/共享访问语义，以及 Windows x64 `ntddk.h` ABI 布局，在 NT10 私有内核上重写为 freestanding 实现；未直接搬入 ReactOS 源文件，未引入 Wine/兼容层。
- RAMFS 文件系统驱动 `nt10/src/reactos_ramfs.c` 与 I/O 自测 `nt10/src/reactos_io_selftest.c`：NT10 自写（随 NT10 项目），用于验证 IRP_MJ_CREATE/READ/WRITE/QUERY_INFORMATION/SET_INFORMATION/QUERY_VOLUME_INFORMATION/DIRECTORY_CONTROL/DEVICE_CONTROL/CLOSE 真实分发链；启用 `kshim/rtl/ob/ps` 等 NT10 自身内核服务。
- `nt10/src/syscall.c` 的 NtCreateFile/NtOpenFile/NtReadFile/NtWriteFile/NtQueryInformationFile/NtSetInformationFile/NtQueryVolumeInformationFile/NtDeviceIoControlFile/NtQueryAttributesFile/NtQueryFullAttributesFile/NtClose 桥接与新增 `NtQueryDirectoryFile(Ex)`（0x35/0x143）为 NT10 自写适配层。
- `nt10/src/reactos_io_selftest.c`/`compat_ke.c`/`reactos_port_selftest.c` 的集成与测试代码为 NT10 自写。
