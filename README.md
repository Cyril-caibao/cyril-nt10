# cyril-nt10

`cyril-nt10` 是基于 ReactOS 仓库的 **NT10 自研内核 + ReactOS 定向移植** 工作分支。

- 当前主线分支：`cyril-nt10`
- 上游参考：`reactos/reactos`（本仓库保留完整 fork 关系，便于对照/挑选 ReactOS 实现）
- 当前内核完整交接与源码快照：`nt10/`（r7w PE10 基线 + 2027-01-01 第十一轮 ReactOS 定向移植，未丢弃原内核）
- ReactOS 定向移植说明：`nt10/docs/REACTOS_SELECTIVE_PORT.md`
- 移植许可证归属：`nt10/docs/NOTICE_REACTOS_PORT.md`

## 路线说明

NT10 主线仍是自研 x64 PE10 内核 `nt10krnl.exe`，**不是全量 ReactOS 替换**。
ReactOS 只作为**定向移植来源**：把对当前内核真实有帮助、边界清晰的子系统/算法搬进 `nt10/src/`，同时保留原有启动链、PE10 布局、ring3 系统调用、调度与原版 Python 回归。

截至 2027-01-01 第十一轮，已落地并通过 QEMU 自测的 ReactOS 定向移植/适配项：

1. **AMD64 unwind + SEH 异常分发 + 动态函数表**：`RtlUnwind(Ex)`、`RtlRestoreContext`、`RtlRaiseException`、vectored/continue handler、`RtlAddFunctionTable` / `RtlInstallFunctionTableCallback` / `RtlDeleteFunctionTable`；
2. **RTL 平衡树扩展**：RB 树节点接口（`RtlRb*`）、AVL 节点级接口（`RtlAvlInsertNodeEx` / `RtlAvlRemoveNode` / `RtlGetElementGenericTableAvl`）、`RtlEnumerateGenericTableLikeADirectory`，以及原有 AVL/splay Generic Table；
3. **Ke DPC / Timer 动态队列**：512 桶时间轮 + 8 槽位 DPC 队列，适配 NT10 单核 100 Hz PIT；
4. **Lookaside 缓存池**：Windows x64 布局、无锁缓存栈、深度/统计/Flush/Ex 接口；
5. **对象管理器**：真实 `OB_HEADER`/`OB_TYPE`、引用计数、全局名称路径、256 槽句柄表、类型/名称查询、句柄复制；
6. **文件系统辅助层（FsRtl）**：动态 MCB、动态 tunnel cache、双向链表 per-file context、字节范围文件锁；
7. **注册表内存 hive 核心 + syscall**：键值创建/删除/枚举、大小写不敏感查找、512 槽句柄表、种子键；11 个注册表系统调用桥已启用；
8. **桌面适配层（只适配、不实装）**：Session/Desktop 对象类型、`NtUser/NtGdi` 0x1000..0x1fff 返回 `STATUS_NOT_IMPLEMENTED`、`MmSession*` 适配入口；
9. **兼容层延迟导入预绑定**：`src/pe.c` 对未解析的 `api-ms-win-*` / `ext-ms-*` 延迟导入写入用户态 `xor eax,eax; ret` 安全桩，修复 `TermsrvOpenRegEntry` 空指针跳转。

**明确未移植/未实装**：Win32k、GDI/USER、窗口管理器、explorer（只有适配层）；NTFS/FAT 磁盘文件系统驱动、IRP/Cc；持久化注册表 hive 文件；多核时钟/跨 CPU affinity/线程化 DPC 线程池；per-CPU lookaside 缓存列表；完整 Windows 对象管理器高级语义（安全描述符审计/OB 回调等）。

## 目录

- `nt10/`：NT10 自研内核源码、脚本、文档、测试证据与成品
  - `src/`、`env/`、`docs/`、`logs/`、`analysis/`
  - `dist/`：`nt10krnl.exe`、`nt10krnl.pdb`、`BOOTX64.EFI`、`SHA256SUMS.txt`
    - `nt10krnl-esp.img`（64 MiB）含本机 `compat/` 预载的微软原版/兼容载荷，按仓库规则只在本地生成，不提交。
- `nt10/docs/HANDOFF.md`：NT10 完整交接文档（历史 + 最新 §9.12 第十一轮）
- `nt10/docs/PE10_ALIGNMENT.md`：与 Win10 19045 `ntoskrnl.exe` 的 PE10 对齐报告（最新 §11）
- `nt10/docs/REACTOS_SELECTIVE_PORT.md` / `nt10/docs/NOTICE_REACTOS_PORT.md`：移植边界、来源、许可证与验证结果
- 其余目录：ReactOS 上游源码树（未全量搬入 NT10，保留用于对照与溯源）

## 重建与回归

```bash
cd nt10
./env/build_nt10.sh
timeout 240 ./env/run_qemu_m1.sh
timeout 120 ./env/run_qemu_python.sh
```

最终验证（2027-01-01 第十一轮，构建 `logs/build_reactos_port11_final.log`）：

- 内核自测 `failures=0`：15 项 ReactOS 移植自测全部 PASS（AVL/RB/AVL-Ex/LikeADirectory/splay/unwind/DPC 基础/DPC 动态 80 timers+96 DPCs/lookaside/Ob/registry+desktop/FsRtl/dynamic function table/SEH dispatch/VEH）；
- ring3：`NT10_R3_SYSCALL_PASS` / `NT10_SELFTEST_PASS`；原版 Python 回归：`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`、`PYTHON_ATTEMPT_EXIT status=0`；
- PE10 指标：33/33 节、导出 3,131、重定位 63 块/10,084 项、异常函数 1,047、GFIDS 3,374 @ RVA `0x17b000`、`GuardFlags=0x10000500`、SizeOfImage `0x60b000`、CheckSum `0xdd27d`；
- 产物 SHA-256 见 `nt10/dist/SHA256SUMS.txt`（`nt10krnl.exe` `16dd5c96…14665db`）。

Linux 依赖见 `nt10/docs/ENV_STATUS.md` 与 `nt10/env/setup_env.sh`。
原版 Python/JRE 与 Win10 提取文件不纳入 git，按 `nt10/docs/HANDOFF.md` 从既有资产/官方来源恢复。

## 许可证

本仓库是 ReactOS fork，整体受 ReactOS 根目录 `COPYING` 约束。
从 ReactOS 定向移植的文件保留原文件头许可证：`sdk/lib/rtl/amd64/unwind.c`、`dynfntbl.c` 为 MIT；`sdk/lib/rtl/avltable.c`、`avlsupp.c`、`rtlavl.h` 为 BSD；splay/generic table、except/VEH、lookas、Ke DPC/Timer 等为 GPL-2.0（或 GPL-2.0-or-later）；RB 树参考 Wine rbtree 算法（LGPL-2.1，见 `COPYING.LIB`）。
完整归属见 `nt10/docs/NOTICE_REACTOS_PORT.md`。
