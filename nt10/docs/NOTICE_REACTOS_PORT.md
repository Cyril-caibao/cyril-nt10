# NOTICE — Selective ReactOS Port

本目录（`nt10/`）中的 NT10 自研内核包含从 ReactOS 定向移植的代码。上游仓库为 `reactos/reactos`（本项目的 fork：`Cyril-caibao/cyril-nt10`，基线提交 `80a10653`，ReactOS 0.4.17-dev 开发树）。

## 移植文件与许可证

| NT10 文件 | 对应来源 | 许可证 |
|---|---|---|
| `nt10/src/reactos_rtl_tree.c` | `sdk/lib/rtl/splaytree.c`、`sdk/lib/rtl/generictable.c` | GPL-2.0（见仓库根 `COPYING`） |
| `nt10/src/reactos_rtl_tree.c` | `sdk/lib/rtl/avlsupp.c`、`sdk/lib/rtl/avltable.c`、`sdk/lib/rtl/rtlavl.h` | BSD（见仓库根 `COPYING.ARM`） |
| `nt10/src/reactos_rtl_ext.c`、`nt10/src/reactos_port.h` | RB 树按 Windows `RTL_BALANCED_NODE`/`RTL_RB_TREE` 语义实现；红黑算法参考 Wine `sdk/include/wine/rbtree.h`，按 `ParentValue` 低位编码改写 | 随 NT10 项目（参考算法 LGPL-2.1，见仓库根 `COPYING.LIB`） |
| `nt10/src/reactos_unwind.c`、`nt10/src/reactos_unwind.h` | `sdk/lib/rtl/amd64/unwind.c` | MIT（Copyright 2010-2025 Timo Kreuzer） |
| `nt10/src/reactos_unwind.S` | NT10 自写 `RtlCaptureContext` 汇编 | 随 NT10 项目 |
| `nt10/src/reactos_dynfntbl.c` | `sdk/lib/rtl/amd64/dynfntbl.c` | MIT（Copyright 2022-2025 Timo Kreuzer） |
| `nt10/src/reactos_except.c` | `sdk/lib/rtl/amd64/except.c`、`vectoreh.c` 概念 | GPL-2.0-or-later / MIT（见文件头说明） |
| `nt10/src/compat_ke.c`（timer/DPC 队列区块） | `ntoskrnl/ke/dpc.c`、`ntoskrnl/ke/timerobj.c` 队列语义 | GPL-2.0（见仓库根 `COPYING`） |
| `nt10/src/reactos_ke.h` | NT10 自写（按 Windows x64 `KDPC`/`KTIMER` ABI 布局声明） | 随 NT10 项目 |
| `nt10/src/reactos_lookas.h`、`nt10/src/reactos_lookas.c` | `ntoskrnl/ex/lookas.c` | GPL-2.0（见仓库根 `COPYING`） |
| `nt10/src/compat_ob.c`（对象管理器重写部分） | `ntoskrnl/ob/obobject.c`、`obhandle.c` 语义参考 | GPL-2.0（语义参考，代码为 NT10 自写适配） |
| `nt10/src/compat_fsrtl.c`、`nt10/src/compat_more_fs2.c`（Mcb/tunnel/context/filelock 扩展） | `ntoskrnl/fsrtl/mcb.c`、`tunnel.c`、`filelock.c`、`perfctx.c` 语义参考 | GPL-2.0（语义参考，代码为 NT10 自写适配） |
| `nt10/src/reactos_registry.h`、`nt10/src/reactos_registry.c` | ReactOS `ntoskrnl/config` 语义参考 | 随 NT10 项目（自写内存 hive 实现） |
| `nt10/src/reactos_desktop.h`、`nt10/src/reactos_desktop.c` | Win32k/explorer 适配语义（仅适配层） | 随 NT10 项目 |
| `nt10/src/reactos_env_sync.c` | `sdk/lib/rtl/env.c`、`critical.c`、`srw.c` | GPL-2.0-or-later（见仓库根 `COPYING`） |
| `nt10/src/reactos_slist.c`、`nt10/src/reactos_slist_asm.S` | `sdk/lib/rtl/slist.c`、`sdk/lib/rtl/amd64/slist.S`（16 字节 x64 SLIST 语义与 `cmpxchg16b` 原子交换） | GPL-2.0-or-later（见仓库根 `COPYING`） |
| `nt10/src/reactos_sid.c`（及 `compat_more_rtl2.c` 的审计 ACE 实现） | `sdk/lib/rtl/sid.c`、`acl.c` | GPL-2.0-or-later（见仓库根 `COPYING`） |
| `nt10/src/reactos_ppb.c` | `sdk/lib/rtl/ppb.c`（进程参数 4 导出） | GPL-2.0-or-later（见仓库根 `COPYING`） |
| `nt10/src/reactos_ppb.c`（`RtlWow64GetProcessMachines`） | `sdk/lib/rtl/wow64.c` | MIT（文件头 MIT 声明） |
| `nt10/src/reactos_port_selftest.c` | NT10 自写回归自测 | 随 NT10 项目 |

## 修改说明

- 移除 ReactOS 内部的 `rtl.h`/`debug.h` 依赖，改用 `reactos_port.h` 提供的 freestanding 类型与最小宏。
- AVL 节点头重命名为 `AVL_ENTRY_HEADER`/`PAVL_ENTRY_HEADER`，避免与 Generic Table 的 `TABLE_ENTRY_HEADER` 冲突。
- `RtlLookupFunctionTable` 改为适配 NT10 自身的 PE 模块表与内核映像基址；`RtlCaptureContext` 为 NT10 新写汇编；`RtlUnwind(Ex)`/`RtlRestoreContext`/`RtlRaiseException` 已由占位替换为可用实现。
- 动态函数表、SEH/VEH、lookaside、对象管理器、FsRtl 扩展、注册表核心、桌面适配均为 NT10 私有内核接口适配版本，不依赖 ReactOS 内核全局状态。
- Ke DPC/Timer 是 NT10 单核 100 Hz PIT 模型上的 512 桶定时器轮 + 8 槽 DPC 队列适配，不是 ReactOS 多处理器时钟实现的完整复制。
- 桌面适配层只注册对象类型/适配入口和 `STATUS_NOT_IMPLEMENTED` 门控，不含 Win32k/GDI/USER/explorer 实现。
- 注册表为内存 hive 树，不含磁盘 hive 持久化。

## 许可证文本

- GPL-2.0：仓库根目录 `COPYING`
- BSD（ReactOS ARM/BSD 文件头声明）：仓库根目录 `COPYING.ARM`
- LGPL-2.1（参考算法）：仓库根目录 `COPYING.LIB`
- MIT：`sdk/lib/rtl/amd64/unwind.c`、`sdk/lib/rtl/amd64/dynfntbl.c` 文件头 MIT 声明

移植文件保留原始版权与许可证声明；完整 ReactOS 源码树仍保留在本 fork 的上游路径（`sdk/`、`ntoskrnl/` 等），未搬入 `nt10/` 的代码不在此 NOTICE 的移植清单内。

| `nt10/src/lwip/**`、`nt10/src/reactos_lwip.c` | ReactOS `drivers/network/tcpip/lwip`（lwIP 2.2.0，BSD-3-Clause；`COPYING`） | BSD-3-Clause（见 `nt10/src/lwip/COPYING` 与源文件头） |

| `nt10/src/win32k_core.c` | ReactOS `win32ss/user/ntuser/{winsta,desktop,window}.c` 语义参考（NT10 自写对象层） | 随 NT10 项目（语义参考，未复制 ReactOS 代码） |
| `nt10/src/reactos_edge_loader.c` | NT10 自写 Edge 私有 DLL 加载探针 | 随 NT10 项目 |
