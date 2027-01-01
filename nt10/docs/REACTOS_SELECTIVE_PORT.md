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

## 6. 第二轮（2027-01-01，exc_seh）：SEH 完整链路 / 动态函数表 / VEH / lookaside

本轮在保留 NT10 内核与第一轮三项移植的基础上，把 ReactOS 异常处理与动态代码表这半边补齐，并新增独立 QEMU 自测：

1. **AMD64 SEH 完整链路**（`src/reactos_unwind.c`、`src/reactos_unwind.S`、`src/reactos_except.c`、`src/arch.c`）
   - `RtlpUnwindInternal`（EHANDLER/UHANDLER 遍历、collided unwind、target frame 停止、栈指针/EstablisherFrame 校验）、`RtlUnwindEx`、`RtlUnwind`、`RtlRestoreContext`、`RtlRaiseException`、`RtlRaiseStatus`、`RtlDispatchException`。
   - 汇编：`RtlpExecuteHandlerForUnwind`、`RtlpRestoreContextInternal`（iretq 一次恢复 GPR/EFLAGS/CS/SS/RIP/RSP）、`RtlRaiseException` 桩、`RtlCaptureContext`。
   - 内核异常接入：`isr_dispatch` 对内核态异常（CS&3==0）调用 `nt10_kernel_exception_dispatch`，先 VEH，再真实 SEH 分发；返回 0 时打印原 bugcheck 报告。
   - 编译修复（上轮源码未编译过）：`arch.c` 误用 `frame`→`frame_ptr`；`reactos_unwind.h` `DISPATCHER_CONTEXT.ContextRecord` 改为 `CONTEXT *`、`RtlpExecuteHandlerForUnwind` 返回 `i32`、`RtlInstallFunctionTableCallback` 回调参数改为函数指针类型；`reactos_except.c` 的 `void *NTAPI __declspec(dllexport)` 写法改为合法声明顺序。
2. **VEH / VCH**（`src/reactos_except.c`）：`RtlAddVectoredExceptionHandler`/`RtlRemoveVectoredExceptionHandler`/`RtlAddVectoredContinueHandler`/`RtlRemoveVectoredContinueHandler`，`RtlDispatchException` 先遍历 VEH（最多 16 个，`EXCEPTION_CONTINUE_EXECUTION` 返回已处理），再走 SEH，最后调用 continue handler。
3. **动态函数表**（`src/reactos_dynfntbl.c`）：`RtlAddFunctionTable`（RF_UNSORTED，符号/地址范围）、`RtlInstallFunctionTableCallback`（RF_CALLBACK，TableIdentifier 低 2 位须为 3）、`RtlDeleteFunctionTable`、`RtlGetFunctionTableListHead`、`RtlpLookupDynamicFunctionEntry`；`RtlLookupFunctionEntry` 在 PE `.pdata` 未命中时回退查动态表。
4. **lookaside list**（`src/compat_ex.c` + `src/reactos_lookaside.h`）：按 ReactOS `ntoskrnl/ex/lookas.c` 语义重写 `ExInitialize/Delete/Flush...LookasideList(Ex)`，并导出 `ExAllocateFrom*/ExFreeTo*`（Windows 头文件中为内联）；真实 SList 空闲栈（LIFO）、`Depth=4`、`MaximumDepth=256`、`TotalAllocates/AllocateMisses/TotalFrees/FreeMisses` 统计，超过 Depth 的释放回退到 Free 回调。
5. **自测**（`src/reactos_port_selftest.c`，现共 8 项，全部在 QEMU 串口日志中可见）：RTL AVL、RTL splay、AMD64 unwind、Ke DPC/Timer、SEH VEH add/dispatch/remove、SEH context restore round-trip（`RtlRestoreContext` 跳到新栈上的目标函数再恢复回原栈）、dynamic function tables add/lookup/callback/delete、lookaside alloc/free/depth/delete。

### 验证结果（2027-01-01 本地副本）

- 构建：`bash env/build_nt10.sh` rc=0（`logs/build_exc_seh_final.log`）。
- `dist/nt10krnl.exe` 810,640 B，SHA-256 `3e14a9d4ba0f3849299445ce524d2b438ccef58f6c2a300735007a7fd5b538c2`；`dist/nt10krnl.pdb` `0db28ef57bf40a23197d595f28b22cb21b45e6e74cb48c4db3271624f8a792b5`；`dist/BOOTX64.EFI` `8d67ad13d8e8d26165f05d8551b518d6bd09fb124a45ad4e660d74b5394b6b82`。
- PE 指标：33/33 节；导出 3,117（第一轮 3,099；新增动态函数表/VEH/lookaside 等导出）；导入 0；重定位 63 块 / 10,082 项；异常函数 966（第一轮 942）；GFIDS 3,311；LoadConfig 280 B、GuardFlags `0x10000500`；资源 3 类型、Debug 2 项。
- QEMU 自测（`logs/qemu_exc_seh_selftest.log`）：8 项 reactos-port 自测全部 PASS，`kernel selftest failures=0 total_ticks=62`，`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`。
- 原版 Python 回归（`logs/qemu_exc_seh_python.log`）：8 项 PASS、`failures=0`、`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`、`[python] original python.exe called NtTerminateProcess: handle=0x0 exit_status=0, ticks_while_CPL3=94`、`PYTHON_ATTEMPT_EXIT status=0`。

### 仍存边界（如实）

- `RtlUnwindEx`/`RtlRestoreContext` 已实现并通过 round-trip，但没有用户态（ring3）异常分发路径，也未在 x64 真实语言级 try/except 帧上做测试。
- `RtlEnumerateGenericTableLikeADirectory` 仍为 ReactOS 上游 `@unimplemented`（返回 NULL）；`RtlAvlInsertNodeEx`/`RtlAvlRemoveNode`/`RtlRb*` 仍为占位（ReactOS 本身没有这些函数的实现）。
- 动态函数表的 `OutOfProcessCallbackDll` 只保存字符串，不支持跨进程回调。
- lookaside 只覆盖 `Ex*` 导出集合；`FsRtl*` ECP lookaside 仍是轻量实现；无每处理器 lookaside 列表。
- 仍未移植 explorer/Win32k 实体、完整对象管理器/文件系统/注册表；桌面按“只适配不实装”的约定仍未建立适配层文件（本轮未做）。

## 7. 第三轮（2027-01-01，分支 `nt10-exc-seh-port` 独立副本）：注册表 / 对象管理器 / lookaside / RTL 扩展 / 桌面适配层 + REA + sqlmap·nmap 实测

> 本副本（`38462980360862466/nt10-mainline`）从主线最新本地快照（不含 `build/`）合入 ReactOS 定向移植的下一批部件，在自副本中独立构建、QEMU 与 Python 回归验证通过；未改另一 agent 的主线目录。

### 7.1 本轮接入的 ReactOS 领先部件（15 项自测）

| 移植项 | NT10 文件 | 说明 |
|---|---|---|
| 对象管理器 Ob | `src/compat_ob.c` | 由 stub 升级为真实对象管理器：`ObCreateObjectType(Ex)`、`ObCreateObject`、`ObInsertObject`、`ObReferenceObjectByHandle`、`ObReferenceObjectByPointer`、`ObOpenObjectByPointer`/`ByName`、`ObDuplicateObject`、`ObCloseHandle`、`ObQueryNameString`、`ObGetObjectType` 等；对象类型 + 引用计数 + 名字查询 + 句柄表。自测 `Ob object manager (type/ref/name/handle/duplicate) : PASS (stage=578)` |
| 注册表核心 | `src/reactos_registry.c/.h` + `src/syscall.c` 桥接 | 键树（大小写不敏感查找）、类型值、枚举、512 项句柄表（`REG_HANDLE_BASE=0x7A000000`）、内存 volatile hive + 启动数据种子；桥接 `NtOpenKey`/`NtOpenKeyEx`/`NtCreateKey`/`NtQueryValueKey`/`NtSetValueKey`/`NtQueryKey`/`NtEnumerateKey`/`NtEnumerateValueKey`/`NtDeleteKey`/`NtDeleteValueKey`/`NtFlushKey`。自测 `registry core + desktop adapter (keys/values/handles/not-installed) : PASS (stage=654)` |
| lookaside（重写） | `src/reactos_lookas.c/.h` | 按 ReactOS `ntoskrnl/ex/lookas.c` 语义实现 Windows x64 `GENERAL_LOOKASIDE`/`LOOKASIDE_LIST_EX` ABI：`ExInitializeLookasideListEx`/`ExAllocateFromLookasideListEx`/`ExFreeToLookasideListEx`/`ExDeleteLookasideListEx` 等；SList 空闲栈、Depth/MaximumDepth、AllocateMisses/FreeMisses 统计；删除上一轮临时 `reactos_lookaside.h`。自测 `Ex lookaside list (depth/misses/cache/flush) : PASS` |
| RTL RB tree / AVL 补全 | `src/reactos_rtl_ext.c`、`src/reactos_rtl_tree.c` | 真实红黑树 `RtlRbInsertNodeEx`/`RtlRbRemoveNode`（ParentValue 低位 Red 编码）；补齐 `RtlAvlInsertNodeEx`/`RtlAvlRemoveNode`/`RtlGetElementGenericTableAvl`/`RtlEnumerateGenericTableLikeADirectory` 等；自测 RB 20 节点插入/删除/黑高、AVL Ex、Directory 枚举 3 项 |
| FsRtl 扩展 | `src/compat_fsrtl.c`、`src/compat_more_fs2.c` | 动态 MCB/tunnel cache、per-file contexts、byte locks 等；自测 `FsRtl ext (dynamic MCB/tunnel, contexts, byte locks) : PASS (stage=740)` |
| Ke DPC/Timer 动态轮 | `src/compat_ke.c` | 在 32 timer/64 DPC 静态槽之外新增动态定时器轮；自测 `Ke DPC/timer dynamic wheel (80 timers, periodic, 96 DPCs) : PASS` |
| SEH/VEH 自测增强 | `src/reactos_unwind.c/.S`、`src/reactos_except.c`、`src/reactos_port_selftest.c` | 新增真实 SEH 分发往返自测 `RtlRaiseException→EHANDLER→RtlUnwindEx→RtlRestoreContext`（`ret=0x5678 eh=1 uh=1 tgt=1`）与 VEH 自测（`ret=0x2468 calls=1`） |
| Win32k/explorer 桌面适配层 | `src/reactos_desktop.c/.h` | 仅“适配不实装”：注册 Session/Desktop 对象类型、1 个 console session 适配、`NtUser/NtGdi`（0x1000..0x1fff）系统调用统一门控返回 `STATUS_NOT_IMPLEMENTED`，状态 `adapted-not-installed`；不含 win32k/GDI/USER/explorer 实现 |

自测由 8 项增加到 **15 项**，全部在 QEMU 串口日志中 PASS；PE 指标：导出 3,117 → **3,131**，异常函数 966 → **1,034**，重定位 10,082 → **10,084**，33 节、导入 0。

### 7.2 本副本新增（REA 分析 + sqlmap/nmap 实测所需内核能力）

- `src/uefi_loader.c`、`src/nt10.h`：`NT10_BOOT_INFO` 追加 `compat_tool_exe/size`、`compat_cmdline/size`；UEFI loader 加载可选 `\compat\tool.exe`（置 `compat_flags` bit1）与 `\compat\cmdline.txt`（自定义 Python 命令行）。
- `src/ps.c`：新增 `ps_set_cmdline_override()`（允许从 ESP 传入任意 `-c` 脚本）；修复 PEB ProcessParameters 布局重叠 bug——ANSI `GetCommandLineA` 副本原在 `str+0x300`，超过约 256 字符时会覆盖 `str+0x400` 的宽字符 `GetCommandLineW` 缓冲区，导致 CPython 静默退出；现移至 `pp+0x1000`。
- `src/nt10krnl.c`：`nt10_tool_probe()` 读取 `\compat\tool.exe` 的 PE 头并在串口报告 machine/optional_magic；非 x86_64 输出 `RESULT=UNSUPPORTED_MACHINE`，结束标记 `NT10_TOOL_PROBE_DONE`。
- 测试脚本：`env/run_qemu_sqlmap.sh`、`env/run_qemu_nmap.sh`。

### 7.3 REA 分析（当前环境的 Windows 二进制与工具 PE）

证据目录 `logs/rea_round3/`：

- `rea analyze extract/win10_19045/System32/advapi32.dll`（Ghidra 12.2）：10 段、**2,687 procedures**、**2,126 strings**；PDB `advapi32.pdb` GUID `635baef4-ab0d-cedc-40ed-62b11def583b`；输出 `advapi32.txt`。
- `rea analyze compat/python/_socket.pyd`：8 段、**311 procedures**、**607 strings**；导入表含 `WS2_32.dll`(39)、`IPHLPAPI.DLL`(5)、`RPCRT4.dll`(3)、`KERNEL32.dll`(20)、`python312.dll`(93) 等（对应 Windows Python 网络的 Winsock 依赖链）。
- `rea inspect-pe-imports compat/tools/nmap/nmap.exe`：`pe32` / machine 332 (i386) / 32-bit；**25 个 DLL、491 条导入 + 23 条延迟导入**（`wpcap.dll`、`packet.dll` 等），`imphash(md5)=8d0615b080101e262a40ae750cb108f9`；含 `WS2_32.dll`(40)、`MSVCP140.dll`(57)、`KERNEL32.dll`(61)、`ADVAPI32.dll`(10)、`libcrypto-3.dll`(86)、`libssl-3.dll`(27) 等。
- `rea inspect-pe-imports compat/python/_sqlite3.pyd`：amd64，6 DLL / 253 imports（`python312.dll` 137、`sqlite3.dll` 88…）。
- `rea inspect-pe-imports compat/python/_ssl.pyd`：amd64，10 DLL / 399 imports（`libcrypto-3.dll` 102、`libssl-3.dll` 100、`WS2_32.dll` 2…）。

### 7.4 sqlmap / nmap 在 NT10 虚拟机中的实测（QEMU + OVMF，串口日志）

**sqlmap（GitHub master `sqlmap-master.zip` 9,483,505 B，sha256 `2076eee9…7997a`）**：
- 将 `sqlmap.py`、`lib/`、`thirdparty/`、`extra/`、`plugins/`、`tamper/` 并入 `python312.zip`（构建为 5,816,368 B 测试 zip，sha256 `bc8ed8bc…6514`），ESP 的 `\compat\cmdline.txt` 指定 `python.exe -c "...zipimporter...exec(sqlmap.py)" --version`。
- 结果：**CPython 启动成功**，zipimport 成功读取并编译 `sqlmap.py`（32,388 B），执行到 `lib/utils/versioncheck.py`；但 NT10 没有运行时 DLL 加载器（`LdrLoadDll`/节映射），CPython 扩展模块全部 `ModuleNotFoundError`：`_bz2`、`pyexpat`、`_ssl`、`_sqlite3`、`_socket`、`select`、`_ctypes` 均加载失败（仅 `gzip`、`zlib` 可导入）；versioncheck 在格式化缺扩展错误信息时 `time.strftime('%X')` 抛 `OSError: [Errno 22] Invalid argument`，进程 `exit_status=1`。
- 判定：**sqlmap 当前不能跑起来**（卡在 CPython 扩展模块/运行时 DLL 加载与 ucrt 时间/locale 支持，网络部分尚未触及）。
- 日志：`logs/qemu_round3_sqlmap.log`（Traceback）、`logs/qemu_round3_sqlmap_probe.log`（逐模块 IMPORT_OK/FAIL、STRFTIME_FAIL）。

**nmap（官方 `nmap-7.98-setup.exe` 36,235,096 B，sha256 `5a52826b…087d2`；解出 `nmap.exe` 2,718,648 B，sha256 `f21570db…198a`）**：
- 放入 `\compat\tool.exe` 由 `nt10_tool_probe()` 在 NT10 VM 内解析：`PE machine=0x14c (I386) sections=5 optional_magic=0x10b` → `RESULT=UNSUPPORTED_MACHINE`（NT10 ring3 仅支持 x64，无 WoW64/32 位子系统）；且其 25 个 DLL / 491 条导入所需的 `WS2_32.dll`、`MSVCP140.dll`、`IPHLPAPI.DLL` 等组件 NT10 均未提供。
- 判定：**nmap 不能跑起来**（32 位 PE32 + 大量 Win32/Winsock 依赖）。
- 日志：`logs/qemu_round3_nmap.log`。

### 7.5 构建与回归（2027-01-01 最终构建）

- 构建：`bash env/build_nt10.sh` rc=0（`logs/build_round3_final.log`）。
- `dist/nt10krnl.exe` 846,992 B，SHA-256 `9fcf78e1d843d3a8a5e0256e4a132cca97afa6b74d0f8a5b060d2249aff5617b`；`nt10krnl.pdb` `6be8a778387ea4878c0de5bcf259f1511e6622bac63ccd50d0fd4169bfe9844b`；`BOOTX64.EFI` `753514fe14d294c1d176d8be97be47814684e96373694cd53c7a8528073575be`；`nt10krnl-esp.img` `d71146c7754e547736c0a2aa96951578eb05a468f326181a7185f78171a25baf`。
- QEMU M1（`logs/qemu_round3_m1.log`）：15 项 reactos-port 全 PASS、`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`。
- 原版 Python 回归（`logs/qemu_round3_python.log`）：15 项 PASS、`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`、`exit_status=0`、`PYTHON_ATTEMPT_EXIT status=0`。

### 7.6 仍存边界（如实）

- 仍未实装 Win32k/GDI/USER/win32u/explorer/显示驱动：`reactos_desktop.c` 只是“adapt-not-install”适配与系统调用门控。
- 文件系统仍为内存/payload 特例 FS（`syscall.c` 的 `fs_lookup`），无 NTFS/FAT/cdfs、无 `Cc` 缓存、无真实驱动栈（`IoCallDriver` 仍不向驱动分发）。
- 注册表为内存键树 + 系统调用桥，**尚无 hive 文件加载/持久化**（`SYSTEM`/`SOFTWARE`/`NTUSER.DAT` 解析未做）、无完整 `Cm*` 内核 API 与安全描述符/审计。
- 无运行时 DLL 加载器（`LdrLoadDll`/`LdrGetProcedureAddress`/`NtCreateSection` 段映射）→ CPython `.pyd`、普通 Win32 DLL 无法按需加载；ucrt `time.strftime` 的 EINVAL 未修复（已定位到 ucrtbase 时间/locale 路径，IAT 绑定 `GetTimeZoneInformation` 的单点尝试未解决，未保留该补丁）。
- 无 WoW64/32-bit 用户态、无 Winsock/AFD/TCP/IP、无服务/COM/WMI/窗口/GDI。

## 8. 第四轮（2027-01-01，分支 `nt10-exc-seh-port` 独立副本）：ReactOS I/O 管理器定向移植 + RAMFS 文件系统驱动 + REA 磁盘/文件系统驱动取证

> 本副本继续只写 `38462980360862466/nt10-mainline`，先在 NT10 私有内核上替换掉“只导出 stub”的旧 I/O，再以 ReactOS 的 I/O 管理器语义（IRP 栈、完成例程、设备/驱动对象、设备栈、符号链接、共享访问、MDL/队列/定时器）实现真实的分发路径，并新增一个 RAMFS 文件系统驱动作为 I/O 验证载体。未引入 Wine/兼容层，未整搬 ReactOS，未改另一 agent 主线目录。

### 8.1 新增文件与职责

| 文件 | 规模/职责 |
|---|---|
| `src/reactos_io.h` | 扩充 ~700 行：x64 I/O 结构 ABI（`IRP`/`IO_STACK_LOCATION`/`DRIVER_OBJECT`/`DEVICE_OBJECT`/`FILE_OBJECT`/`NT10_DEVOBJ_EXTENSION`）、`IRP_MJ_*`/`SL_*`/`IRP_*`/`FILE_*`/`FILE_ATTRIBUTE_*` 常量、状态码与 `NT10_IO_API` 导出标记（新增 29 个导出原型） |
| `src/reactos_iomgr.c` | ~1,000 行：IRP 分配/初始化/复用/释放；`IoGetCurrentIrpStackLocation`/`IoGetNextIrpStackLocation`/`IoSkipCurrentIrpStackLocation`/`IoCopyCurrentIrpStackLocationToNext`/`IoSetCompletionRoutine`；`IoCallDriver`/`IofCallDriver` 真实调用 `DriverObject->MajorFunction[major]`（CurrentLocation--、下移栈、填 DeviceObject）；`IoCompleteRequest`/`IofCompleteRequest` 完成例程循环（PendingReturned/SL_ERROR_RETURNED/SL_INVOKE_*、`STATUS_MORE_PROCESSING_REQUIRED` 早退、UserIosb/UserEvent 回填、BUFFERED_IO 回拷、SystemBuffer 释放、associated master 计数、IoFreeIrp）；驱动/设备/符号链接表（32 驱动、96 设备、32 符号链接）；`IoCreateDriver`/`IoCreateDevice`/`IoDeleteDevice`/`IoDeleteDriver`；`IoCreateSymbolicLink`/`IoDeleteSymbolicLink` 与路径到设备解析（`c:\`→`\??\c:\`→`\device\ramfs` 最多 4 层符号链接展开）；`IoAttachDevice`/`ToDeviceStack(Safe)`/`IoDetachDevice`/`IoGetAttachedDevice(Reference)`/`IoGetDeviceAttachmentBaseRef`/`IoGetLowerDeviceObject`/`IoGetRelatedDeviceObject`/`IoGetBaseFileSystemDeviceObject`/`IoGetDiskDeviceObject`/`IoGetDeviceObjectPointer`/`IoEnumerateDeviceObjectList`/`IoRegisterFileSystem`；`IoBuildSynchronousFsdRequest`/`IoBuildAsynchronousFsdRequest`/`IoBuildDeviceIoControlRequest`/`IoMakeAssociatedIrp`/`IoForwardIrpSynchronously`/`IoSynchronousCallDriver`；`IoStartPacket`/`IoStartNextPacket(ByKey)`（KDEVICE_QUEUE 按 SortKey 排序）；`IoInitializeTimer`/`IoStartTimer`/`IoStopTimer` 与 `nt10_io_timer_tick()`（由 `compat_ke.c` 的 `reactos_ke_tick()` 每 tick 驱动） |
| `src/reactos_io_file.c` | ~780 行：64 项 I/O 句柄表（基址 `0x50000`）、`IoCreateFile`/`IoCreateFileEx`/`IoCreateFileSpecifyDeviceObjectHint`、`IoCreateStreamFileObject(Ex/Ex2/Lite)`；同步/异步 FSD 发送辅助 `iof_send_sync`（KEVENT completion 返回 `MORE_PROCESSING_REQUIRED`，采 `Irp->IoStatus`，BUFFERED_IO 回拷，自动 `IoFreeIrp`）；共享访问 `IoCheckShareAccess(Ex)`/`IoUpdateShareAccess`/`IoRemoveShareAccess`/`IoSetShareAccess(Ex)`；内核辅助 `nt10_io_open_kernel_path`/`nt10_io_close_handle`；系统调用桥 `nt10_io_sys_create`/`nt10_io_sys_open`/`nt10_io_read`/`nt10_io_write`/`nt10_io_query_info`/`nt10_io_set_info`/`nt10_io_query_volume`/`nt10_io_device_ioctl`/`nt10_io_query_directory(_ex)`/`nt10_io_query_full_attributes`/`nt10_io_query_attributes` |
| `src/reactos_ramfs.c` | ~980 行：RAMFS 文件系统驱动（96 节点，根/`python312`/`temp` 种子，`python312.zip`/`_pth`/`python.exe`/`python312.dll` 等 payload 节点由 UEFI 传入的 ESP payload 动态更新）；`IoCreateDriver(\driver\ramfs)`、`IoCreateDevice(\device\ramfs)`、`IoCreateSymbolicLink(\??\c:)`、`IoRegisterFileSystem`；CREATE/CLOSE/CLEANUP/READ/WRITE/QUERY_INFORMATION/SET_INFORMATION/QUERY_VOLUME_INFORMATION/DIRECTORY_CONTROL/FLUSH/DEVICE_CONTROL 分发；文件/目录增删、截断、动态扩容（上限 64MB）、共享访问拒绝、delete-on-close、查询信息类 4/5/6/7/8/9/14/16/17/18/34/59、卷信息类 1/3/4/5、目录信息类 1/2/3/12（通配符、单条/全部、游标）、`IOCTL_RAMFS_QUERY_STATS`（48B）/`IOCTL_RAMFS_TRIM` |
| `src/reactos_io_selftest.c` | ~650 行：三组自测（I/O core；RAMFS + IoCreateFile/读写/查询/卷/IOCTL/共享；I/O 队列 + 设备栈 + IRP builders），共 3 项 PASS 汇总 |
| `src/compat_io.c`、`src/compat_more_io.c`、`src/compat_more_hal.c` | 去重：移除旧 `IoAllocateIrp`/`IoCallDriver`/`IoCompleteRequest`/`IoCreateDevice`/`IoCreateFile` 等 stub；保留 MDL、work item、remove lock、error log、`IoCheckLinkShareAccess`、`IoGetDeviceProperty` 等未重叠导出 |

### 8.2 系统调用接线（`src/syscall.c`）

- `NtCreateFile`（0x55）：优先走 `nt10_io_sys_create`（从用户栈读 ShareAccess/CreateDisposition/CreateOptions，路径经 `\??\c:` 符号链接解析到 `\device\ramfs`），成功返回 I/O 句柄（`0x50000` 起）；路径不存在时回退旧的 `fs_lookup` 后缀匹配 FS。
- `NtOpenFile`（0x33）：KsecDD 特例后走 `nt10_io_sys_open`，成功返回 I/O 句柄。
- `NtReadFile`（0x06）/`NtWriteFile`（0x08）：I/O 句柄走 `nt10_io_read`/`nt10_io_write`（经 `IoGetRelatedDeviceObject` 构造 IRP_MJ_READ/WRITE，ByteOffset 或 CurrentByteOffset，更新文件游标）。
- `NtQueryInformationFile`（0x11）/`NtSetInformationFile`（0x27）/`NtQueryVolumeInformationFile`（0x49）：走 `nt10_io_query_info`/`nt10_io_set_info`/`nt10_io_query_volume`，回写 `IO_STATUS_BLOCK`（含 `BUFFER_TOO_SMALL` 的 Info）。
- `NtDeviceIoControlFile`（0x07）：I/O 句柄走 `nt10_io_device_ioctl`（METHOD_BUFFERED 的 SystemBuffer/UserBuffer 与 `IRP_BUFFERED_IO|INPUT_OPERATION|DEALLOCATE_BUFFER`；METHOD_NEITHER 走 Type3InputBuffer）。
- **新增 `NtQueryDirectoryFileEx`（0x143）与 `NtQueryDirectoryFile`（0x35）**：解析用户栈上的 Length/FileInformationClass/QueryFlags(或 ReturnSingleEntry)/FileName/RestartScan，调用 `nt10_io_query_directory_ex`（支持 Restart、单条、通配符模式）；修正 Python 3.12 `importlib` 在 `C:\Python312` 扫描时出现 `OSError WinError 1` 的问题。
- `NtQueryFullAttributesFile`（0x147）/`NtQueryAttributesFile`（0x3d）：优先走 `nt10_io_query_full_attributes`/`nt10_io_query_attributes`；`NtClose`（0x0f）走 `nt10_io_close_handle`（发 IRP_MJ_CLEANUP+IRP_MJ_CLOSE 并释放 FILE_OBJECT）。
- `nt10_set_py_files` 同时调用 `nt10_io_init()` 与 `nt10_ramfs_set_payload(zip,zipsz,pth,pthsz)`，把 ESP 内的 Python zip/pth 映射进 RAMFS 节点。

### 8.3 REA 取证（`logs/rea_round4/`）

- `rea inspect-pe-imports` 逐个分析当前环境 Windows 10 19045 System32 的 5 个 I/O/文件系统/网络驱动（`logs/rea_round4/*_imports.json`，汇总 `io_imports_summary.txt`）：
  - `fltMgr.sys`：内核导入集 174 个符号，其中 `Io*` 81 个（句柄/IRP/MDL/设备栈/共享访问/完成例程全链）；`ntfs.sys`：196 个符号，`Io*` 85 个；`disk.sys`：44 个（`IoAllocateIrp`、`IoBuildDeviceIoControlRequest`、`IoCallDriver`、`IoCompleteRequest`、`IoAttachDeviceToDeviceStack`、`IoCreateSymbolicLink`、`IoAllocateWorkItem` 等）；`mountmgr.sys`：43 个；`afd.sys`：137 个（含 `IoCreateFile(Ex)`、`IoInitializeIrp`、`IoReuseIrp`、`IoSetIoCompletion(Ex)` 等）。
  - `rea analyze` 对 `disk.sys`（55.8s，13 段、275 procedures、304 strings，PDB `disk.pdb`）与 `ntfs.sys`（2m15s，13 段、**4,818 procedures**、**2,766 strings**，PDB `ntfs.pdb` GUID `c5212928-0059-8931-a060-eeae62101d0b`）完成全量 Ghidra 概览（`disk_analyze.txt`、`ntfs_analyze.txt` 及 `.time`）。
  - 取证结论：Windows I/O 生态的真实驱动依赖面集中在 `IoAllocateIrp/IoCallDriver/IoCompleteRequest` 栈分发、`IoCreateDevice`/`IoAttachDeviceToDeviceStack`、`IoCreateSymbolicLink`、`IoBuildDeviceIoControlRequest`/`IoBuildSynchronousFsdRequest`、`IoCheckShareAccess/SetShareAccess`、`IoStartPacket/IoStartNextPacket`、`IoInitializeTimer`、MDL/work item/队列等；本轮据此在这些 API 与 IRP 生命周期语义上重点实现并自测。

### 8.4 构建与回归（2027-01-01 最终构建）

- 构建：`bash env/build_nt10.sh` rc=0（`logs/build_round4_io.log`）；`env/build_nt10.sh` 已编入 4 个新源文件，PE 导出 **3,160**（+29 vs 上轮 3,131；原版 3,091）、异常函数 **1,113**（+79）、重定位 10,084/63 块、33 节、导入 0。
- `dist/nt10krnl.exe` 906,384 B，SHA-256 `66d8d1f8842ee59852772cf7958193f14fc8d6a9a6a7eee8f82ff707a1e75f85`；`nt10krnl.pdb` `0a3ac0bfa6a400dd195a9edef36654193649b77068467f91a85667b3d063e676`；`BOOTX64.EFI` `c729b47470b965b86ff0677e9b40a0f8cc44f84768b6cc654d359750609baf99`；`nt10krnl-esp.img` `fc6e4f3c0c0e6baf4c3f1a0805f266d98dfd3277922ee06af9bfd9e47ff666fc`。
- QEMU M1（`logs/qemu_round4_m1.log` / `logs/qemu_m1_serial.log`）：reactos-port 18 行 PASS（15 项旧 + `I/O core (IRP/device/symlink/timer)`、`RAMFS + IoCreateFile/read/write/query/volume/ioctl/share`、`I/O queues + device stacks + IRP builders` 三组）、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`。
- 原版 Python 回归（`logs/qemu_round4_python.log` / `logs/qemu_python_serial.log`）：启动/导入成功，`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`，`PYTHON_ATTEMPT_EXIT status=0`；日志显示 `NtCreateFile`/`NtQueryAttributesFile`/`NtQueryInformationFile`/`NtReadFile`/`NtQueryDirectoryFileEx`/`NtClose` 全部经 `[fs/io]` 新 I/O 栈+RAMFS 完成，而不是旧 `fs_lookup` 特例。

### 8.5 sqlmap / nmap 实测（本轮重跑）

- sqlmap（`logs/qemu_round4_sqlmap.out` / `logs/qemu_sqlmap_serial.log`）：CPython 启动/zipimport 读取 `sqlmap.py` 成功，经新 I/O 栈打开 `C:\Python312\python312.zip` 并进入 `lib/utils/versioncheck.py`；核心扩展 `bz2/pyexpat/ssl/sqlite3/zlib` 的 `.pyd` 仍因缺少运行时 DLL 加载器而 `ModuleNotFoundError`，versioncheck 在 `time.strftime('%X')` 仍报 `OSError: [Errno 22] Invalid argument`，随后 `PYTHON_ATTEMPT_EXIT status=1`。判定：**仍不能跑起来**（阻塞点从旧 FS 特例转为明确的 `.pyd`/DLL 加载器与 ucrt 时间支持缺口）。
- nmap（`logs/qemu_round4_nmap.out` / `logs/qemu_nmap_serial.log`）：`nt10_tool_probe` 仍报 `PE machine=0x14c (I386)` / `RESULT=UNSUPPORTED_MACHINE`（NT10 ring3 无 WoW64/32 位子系统），且缺 25 个 DLL（含 WS2_32/MSVCP140）。判定：**不能跑起来**。

### 8.6 本轮后仍存边界（如实）

- I/O 栈已有真实 IRP 分发/完成、设备栈、符号链接、共享访问、队列、定时器与 RAMFS 文件系统驱动，但**不是完整 Windows I/O 管理器**：无 PnP/Power IRP、无 IoCsq、无 cancel-safe 队列、无 IoReplaceFileObjectName/ECP 全量、无 VPB/卷挂载管理器，无 NTFS/FAT/Cc 缓存；`IoCallDriver` 只向已注册的 NT10 轻量驱动（RAMFS 与自测驱动）分发，尚未接入真实 Windows 内核驱动 PE（无 PE 内核驱动加载器/导入解析/重定位）。
- 仍无 Win32k/GDI/USER/explorer 实装（`reactos_desktop.c` 仅 adapt-not-install 门控）、无 hive 文件加载持久化、无运行时 DLL 加载器（`LdrLoadDll`/节映射）、无 WoW64/Winsock/AFD/TCP-IP、无 SCM/COM/WMI；`time.strftime` EINVAL 未修复；sqlmap/nmap 不能运行的原因均属这些未实装子系统。

### 8.7 Round 5（运行时 DLL 加载 + Edge 内核环境探查）

- 本轮不新增 ReactOS 内核移植文件，而是补齐用户态运行支撑：预映射模块包 + IAT hook 的 DLL 加载器路径、通用 IAT 函数补丁、环境块、RAMFS 大小写修复；sqlmap 已能跑通 `--version`。
- Edge 实测推动两处内核/loader 环境修复：`\compat\python.exe` 装载窗口 1→16 MiB；进入 ring3 前初始化 ntdll FLS 自链表头（`ntdll+0x16d338/+0x16d340`），并补 `bcryptprimitives.dll!ProcessPrng` 桩。Edge 已进到 msedge_elf.dll DllMain 后触发 Chromium ImmediateCrash，仍不能启动。
- REA 取证：`logs/rea_round5/`（msedge.exe/msedge.dll/msedge_elf.dll/nmap 导入面、ntdll RtlFlsSetValue 反编译）；详见 `docs/NT10_交付文档_20270101_Round5_Edge_SQLMap.md`。
