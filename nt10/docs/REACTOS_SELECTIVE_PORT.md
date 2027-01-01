# ReactOS 定向移植说明（Selective ReactOS Port）

日期：2027-01-01  
主线内核：`nt10krnl.exe`（NT10 自研 x64 PE10 内核，路线不变）  
上游参考：`Cyril-caibao/cyril-nt10`（ReactOS fork，上游基线 `reactos/reactos` 提交 `80a10653`）

## 1. 路线与边界

本项目**不是全量迁移 ReactOS**，也**没有抛弃 NT10 内核**。NT10 的启动链（`BOOTX64.EFI`）、PE10 33 节布局、导出表/重定位、ring3 系统调用、线程调度、原版 `python.exe` 回归全部保留；ReactOS 只作为定向移植来源，只选取对当前内核有真实提升、边界清晰、可独立自测的子系统：

1. **RTL splay / AVL Generic Table 树实现**：替换 NT10 原有的线性数组/空壳表实现，补上真实平衡树、有序枚举与删除语义。
2. **AMD64 unwind 核心**：在已有 `.pdata`/`.xdata` 生成基础上补上真实 `RtlLookupFunctionEntry` / `RtlVirtualUnwind` / `RtlWalkFrameChain`，不再只有空壳。
3. **Ke DPC / Timer 队列语义**：按 NT10 单核 PIT 模型实现真实 x64 `KDPC`/`KTIMER` 布局、定时器到期、DPC 队列与重入拒绝。

**明确未移植**（不在本轮范围，也不声称已实现）：`explorer`、Win32k、完整对象管理器、文件系统、注册表、完整 SEH 异常分发、动态函数表、lookaside list（此前根 README 误列为已移植项，已删除该表述，NT10 仍沿用 `compat_ex.c` 里的轻量 lookaside 兼容实现）。

## 2. 移植项与源码对应

| 移植项 | ReactOS 来源（fork 内路径） | 许可证 | NT10 文件 | 适配说明 |
|---|---|---|---|---|
| RTL AVL / splay Generic Table | `sdk/lib/rtl/splaytree.c`、`avlsupp.c`、`avltable.c`、`rtlavl.h`、`generictable.c` | GPL-2.0（splay/generic）、BSD（avlsupp/avltable/rtlavl.h，见 `COPYING.ARM`） | `src/reactos_port.h`、`src/reactos_rtl_tree.c` | 提供 NT10 所需最小类型/宏；AVL 节点头重命名为 `AVL_ENTRY_HEADER` 避免与 `TABLE_ENTRY_HEADER` 冲突；删除 `compat_more_rtl2.c` 中被替换的旧线性表实现，仅保留未移植 API 的轻量包装/占位 |
| AMD64 unwind | `sdk/lib/rtl/amd64/unwind.c` | MIT（Copyright 2010-2025 Timo Kreuzer） | `src/reactos_unwind.h`、`src/reactos_unwind.c`、`src/reactos_unwind.S` | `RtlLookupFunctionTable` 改为解析 NT10 内核映像与 `pe.c` 已加载模块的 PE 异常目录；`RtlCaptureContext` 为 NT10 自写 x64 汇编；`RtlWalkFrameChain` 为无 SEH 的简化实现 |
| Ke DPC / Timer 队列 | `ntoskrnl/ke/dpc.c`、`timerobj.c` 队列语义 | GPL-2.0（ReactOS 内核代码） | `src/reactos_ke.h`、`src/compat_ke.c`（timer/dpc 区块）、`src/arch.c`（PIT IRQ0 钩子） | 适配 NT10 单核 100 Hz PIT：32 个 timer 槽、64 个 DPC 槽；绝对/相对 `DueTime`、周期重装、PIT tick 到期处理、FIFO DPC drain、DPC 回调期间 `IRQL=2` |
| 回归自测 | — | — | `src/reactos_port_selftest.c`、`env/build_nt10.sh`、`src/nt10krnl.c` | 内核 selftest 启动时调用 `reactos_port_selftest()` 并累加失败数 |

### 2.1 RTL 树实际可用的接口

- AVL：`RtlInitializeGenericTableAvl`、`RtlInsertElementGenericTableAvl`（及 Full 版本）、`RtlLookupElementGenericTableAvl`（及 Full 版本）、`RtlDeleteElementGenericTableAvl`、`RtlDeleteElementGenericTableAvlEx`、`RtlEnumerateGenericTableAvl`、`RtlEnumerateGenericTableWithoutSplayingAvl`、`RtlNumberGenericTableElementsAvl`、`RtlIsGenericTableEmptyAvl`、`RtlGetElementGenericTableAvl` 等。
- splay：`RtlInitializeGenericTable`、`RtlInsertElementGenericTable`（及 Full 版本）、`RtlLookupElementGenericTable`（及 Full 版本）、`RtlDeleteElementGenericTable`、`RtlEnumerateGenericTable`、`RtlEnumerateGenericTableWithoutSplaying`、`RtlNumberGenericTableElements`、`RtlIsGenericTableEmpty`、`RtlGetElementGenericTable` 等。
- 保持与 ReactOS 上游一致的未实现项：`RtlGetElementGenericTableAvl` 返回 `NULL`；`RtlEnumerateGenericTableLikeADirectory` 未实现；`RtlAvlInsertNodeEx`/`RtlAvlRemoveNode`/`RtlRb*` 在 `compat_more_rtl2.c` 中仍为占位。

### 2.2 AMD64 unwind 实际能力与边界

- 已实现：`RtlLookupFunctionEntry`（`.pdata` 二分查找 + 内核/已加载模块筛选）、`RtlVirtualUnwind`（ReactOS 核心 unwind op 处理：`PUSH_NONVOL`、`ALLOC_LARGE/SMALL`、`SET_FPREG`、`SAVE_NONVOL(_FAR)`、`SAVE_XMM128(_FAR)`、`PUSH_MACHFRAME`、链式 unwind info、epilog 识别）、`RtlWalkFrameChain`、`RtlCaptureContext`。
- 未实现/边界：无动态函数表（`RtlpLookupDynamicFunctionEntry` 返回 `NULL`）；无 SEH 异常分发/展开回调；`RtlUnwind`、`RtlUnwindEx`、`RtlRestoreContext` 在 `compat_more_rtl2.c` 仍是占位实现；`RtlWalkFrameChain` 跳过/忽略未注册函数时仅做栈回退，无完整 Windows 异常帧验证。

### 2.3 Ke DPC / Timer 实际能力与边界

- 已实现：真实 x64 大小布局（`sizeof(KDPC)==0x40`、`sizeof(KTIMER)==0x40`，编译期断言）；`KeInitializeDpc`/`KeInitializeThreadedDpc`/`KeInsertQueueDpc`/`KeRemoveQueueDpc`/`KeFlushQueuedDpcs`；`KeInitializeTimer(Ex)`/`KeSetTimer(Ex)`/`KeSetCoalescableTimer`/`KeCancelTimer`/`KeReadStateTimer`。
- 队列边界：固定 32 timer/64 DPC 槽；`KeSetTimerEx` 的到期为 tick 粒度（100 Hz，向上取整）；DPC 执行期间禁止重复入队同一 DPC；`KeIsExecutingDpc` 以 `IRQL==2 && 已入队 DPC` 近似；不包含真实时钟中断优先级、跨处理器 affinity 调度、线程化 DPC 独立线程池语义。

## 3. 构建集成

`env/build_nt10.sh` 新增编译/链接：

- `reactos_rtl_tree.c` → `build/m1/reactos_rtl_tree.obj`
- `reactos_unwind.c` → `build/m1/reactos_unwind.obj`
- `reactos_unwind.S` → `build/m1/reactos_unwind_asm.obj`
- `reactos_port_selftest.c` → `build/m1/reactos_port_selftest.obj`

`src/nt10krnl.c` 在 `test_pe10_exports_and_cfg()` 之前调用 `reactos_port_selftest()`；`src/arch.c` 在 PIT IRQ0 `pic_eoi(0)` 后、`sched_tick()` 前调用 `reactos_ke_tick()`。

## 4. 构建与回归结果（2027-01-01 最终构建）

构建日志：`logs/build_reactos_port11.log`

- 构建 `rc=0`，PE 指标保持：**33/33 节**、导出 3,099（原版 3,091）、导入 0（原版 179）、重定位 **63 块 / 10,078 项**、资源 3（原版 4）、Debug 2（原版 3）、异常函数 **942**（本轮新增函数使 r7w 的 917 增至 942）。
- GFIDS 3,279 项（5 字节 stride）@ RVA `0x169000`，`GuardFlags=0x10000500`；SizeOfImage `0x5f9000`，CheckSum `0xc4387`（构建时重算）。
- 最终产物哈希见 `dist/SHA256SUMS.txt`（`nt10krnl.exe` `d444eb9f…8f1a`、`nt10krnl.pdb` `23d27121…5a1a`、`BOOTX64.EFI` `8a0c5a25…e1df`、`nt10krnl-esp.img` `bcb76066…a53c`）。

QEMU 自测 / 回归证据：

- `logs/qemu_reactos_port_m1_final.log`（即本次 ring3 运行串口日志）：
  - `[reactos-port] RTL AVL generic table (insert/lookup/sorted-enum/delete) : PASS`
  - `[reactos-port] RTL splay generic table (insert/lookup/sorted-enum/delete) : PASS`
  - `[reactos-port] AMD64 unwind (lookup+virt-unwind frames=5 walk=3) : PASS`
  - `[reactos-port] Ke DPC/timer queue (flush/remove/50ms tick delivery) : PASS`
  - `[result] kernel selftest failures=0 total_ticks=60`
  - `NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`
- `logs/qemu_reactos_port_python_final.log`（原版 `python.exe` 回归）：
  - 同上 ReactOS 移植四项 `PASS` 与 `kernel selftest failures=0`
  - `stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`
  - `[python] original python.exe called NtTerminateProcess: handle=0x0 exit_status=0`
  - `PYTHON_ATTEMPT_EXIT status=0`

## 5. 交付前缺口自查

- 本轮要求的三项定向移植均已进入构建并通过内核 selftest、ring3 与 Python 回归；文档/许可证 NOTICE 已补齐并随仓库提交。
- 仍有真实缺口（非本轮伪造）：
  1. 异常函数 942 vs 原版 35,361，仅真实编译生成，不灌水；
  2. AMD64 unwind 仅内核态表查找/虚拟展开，`RtlUnwind(Ex)`/`RtlRestoreContext` 未实现，无 SEH 分发；
  3. RTL 树未补 `RtlEnumerateGenericTableLikeADirectory`、`RtlAvlInsertNodeEx`/`RtlAvlRemoveNode`/`RtlRb*`；
  4. Ke DPC/Timer 为单核固定槽 PIT 适配，非多核真实时钟队列；
  5. 未移植 explorer/Win32k/完整对象管理器/文件系统/注册表，也未移植 lookaside list 算法（NT10 原有轻量兼容实现保留）；
  6. 其余 PE10 历史差距（0 导入、资源 3/4、Debug 2/3、GFIDS 3,279/7,176、自签证书、部分导出为轻量兼容/返回未实现）保持不变，见 `docs/PE10_ALIGNMENT.md` §10。
