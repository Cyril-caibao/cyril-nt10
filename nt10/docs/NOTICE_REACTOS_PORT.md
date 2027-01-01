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
