# ReactOS 定向移植说明（Selective ReactOS Port）

日期：2027-01-01（第十一轮最终版）  
主线内核：`nt10krnl.exe`（NT10 自研 x64 PE10 内核，路线不变）  
上游参考：`Cyril-caibao/cyril-nt10`（ReactOS fork，上游基线 `reactos/reactos` 提交 `80a10653`）

## 1. 路线与边界

本项目**不是全量迁移 ReactOS**，也**没有抛弃 NT10 内核**。NT10 的启动链（`BOOTX64.EFI`）、PE10 33 节布局、导出表/重定位、ring3 系统调用、线程调度、原版 `python.exe` 回归全部保留；ReactOS 只作为定向移植来源，只选取对当前内核有真实提升、边界清晰、可独立自测的子系统。

本轮（第十一轮）已完成并通过 QEMU 自测的移植项：

1. **AMD64 unwind + SEH 异常分发 + 动态函数表**：`RtlUnwind(Ex)`、`RtlRestoreContext`、`RtlRaiseException`、语言级异常处理器分发、vectored/continue handler、`RtlAddFunctionTable` / `RtlInstallFunctionTableCallback` / `RtlDeleteFunctionTable`。内核异常入口已接入 SEH 分发。
2. **RTL 平衡树扩展**：RB 树节点接口（`RtlRbInsertNodeEx` / `RtlRbRemoveNode` / `RtlRbReplaceNode` 等）、AVL 节点级接口（`RtlAvlInsertNodeEx` / `RtlAvlRemoveNode` / `RtlGetElementGenericTableAvl`）、`RtlEnumerateGenericTableLikeADirectory`。
3. **Ke DPC / Timer 动态队列**：512 桶定时器轮 + 8 槽位 DPC 队列，动态插入/撤销/重设/周期/排空，仍适配 NT10 单核 100 Hz PIT。
4. **Lookaside 缓存池**：`reactos_lookas.c` 实现 Windows x64 lookaside 布局、无锁缓存栈、深度上限、统计与 Ex/经典接口。
5. **对象管理器**：`compat_ob.c` 重写为真实对象头/类型、引用计数、全局命名路径、256 槽句柄表、类型/名称查询、句柄复制。
6. **文件系统辅助层（FsRtl）**：动态 MCB、动态 tunnel cache、双向链表 per-file context、字节范围文件锁。
7. **注册表核心 + syscall**：`reactos_registry.c` 内存 hive 树、大小写不敏感查找、键值枚举/创建/删除、512 槽句柄表、种子键；`syscall.c` 恢复 11 个注册表系统调用号。
8. **桌面适配层**：`reactos_desktop.c` 注册 Session/Desktop 对象类型、导出适配状态与 `MmSession*` 适配入口、门控 `NtUser/NtGdi` 范围；**只适配，不实装 Win32k/explorer**。
9. **兼容层延迟导入预绑定**：`pe.c` 启动时预绑定延迟导入表，未解析的 `api-ms-win-*`/`ext-ms-*` 符号指向用户态 `xor eax,eax; ret` 桩，避免 `TermsrvOpenRegEntry` 等缺失时跳到 NULL。

**明确未移植/未实装**（不在本轮范围，也不声称已实现）：
- Win32k、GDI/USER 服务端、窗口管理器、explorer 外壳（只有适配层，调用返回 `STATUS_NOT_IMPLEMENTED`）；
- NTFS/FAT 磁盘文件系统驱动、IRP 栈、缓存管理器、卷/挂载管理器（只有 FsRtl 辅助数据结构）；
- 持久化注册表 hive 文件读写（当前是内存 hive，不读取/不写入真实 Windows 注册表文件）；
- 多核时钟/跨处理器 affinity 调度、线程化 DPC 独立线程池；
- 每处理器独立 lookaside 缓存列表（当前单活动 CPU 的无锁共享缓存）；
- Windows 完整对象管理器的高级语义（安全描述符审计、OB 回调、完整对象目录/进程句柄隔离）。

## 2. 移植项与源码对应

| 移植项 | ReactOS 来源（fork 内路径） | 许可证 | NT10 文件 | 适配说明 |
|---|---|---|---|---|
| AMD64 unwind | `sdk/lib/rtl/amd64/unwind.c` | MIT（Timo Kreuzer） | `src/reactos_unwind.h`、`src/reactos_unwind.c`、`src/reactos_unwind.S` | `RtlLookupFunctionTable` 解析 NT10 内核映像与 `pe.c` 已加载模块；`RtlCaptureContext` 自写汇编；补齐 `RtlpUnwindInternal` / `RtlUnwindEx` / `RtlUnwind` / `RtlRestoreContext` |
| 动态函数表 | `sdk/lib/rtl/amd64/dynfntbl.c` | MIT | `src/reactos_dynfntbl.c` | kmalloc/kfree、私有自旋锁；`RtlAddFunctionTable` / `RtlInstallFunctionTableCallback` / `RtlDeleteFunctionTable` / `RtlLookupFunctionEntry` 动态表查找 |
| SEH 异常分发 + VEH | `sdk/lib/rtl/amd64/except.c`、`vectoreh.c`（概念） | GPL-2.0-or-later / MIT | `src/reactos_except.c` | 内核态分发；`RtlAdd/RemoveVectoredExceptionHandler`、`RtlAdd/RemoveVectoredContinueHandler`、`RtlDispatchException`、`RtlRaiseException`/`RtlRaiseStatus`、内核 ISR 异常记录与分发入口 | 
| RTL AVL/splay Generic Table | `sdk/lib/rtl/splaytree.c`、`avlsupp.c`、`avltable.c`、`rtlavl.h`、`generictable.c` | GPL-2.0 / BSD | `src/reactos_port.h`、`src/reactos_rtl_tree.c` | NT10 最小类型/宏；补齐 `RtlEnumerateGenericTableLikeADirectory`、`RtlAvlInsertNodeEx`、`RtlAvlRemoveNode`、`RtlGetElementGenericTableAvl` |
| RTL RB 节点接口 | 参考 Wine `rbtree.h` 红黑算法，按 Windows `ParentValue` 低位编码改写 | 随 NT10 项目（参考算法 LGPL-2.1，见仓库 `COPYING.LIB`） | `src/reactos_rtl_ext.c`、`src/reactos_port.h` | `RtlRbInsertNodeEx`、`RtlRbRemoveNode`、`RtlRbReplaceNode`、`RtlRb*` 查询/前驱后继 |
| Ke DPC / Timer 队列 | `ntoskrnl/ke/dpc.c`、`timerobj.c` 队列语义 | GPL-2.0 | `src/reactos_ke.h`、`src/compat_ke.c`（timer/dpc 区块）、`src/arch.c`（PIT 钩子） | 512 桶时间轮 + 8 槽 DPC 队列；绝对/相对到期、周期重装、撤销/重设/排空；PIT IRQ0 触发；DPC 回调期间 `IRQL=2` |
| Lookaside | `ntoskrnl/ex/lookas.c` | GPL-2.0 | `src/reactos_lookas.h`、`src/reactos_lookas.c` | x64 对齐布局；无锁缓存栈（IRQ 保存/恢复）；深度上限/统计/Flush/Delete；`Ex*LookasideList(Ex)` 与 Paged/NPaged 接口 |
| 对象管理器 | `ntoskrnl/ob/obobject.c` / `obhandle.c` 语义 | GPL-2.0（语义参考） | `src/compat_ob.c` | 真实 `OB_HEADER`/`OB_TYPE`、引用计数、全局名称路径、256 槽句柄表、类型/名称查询、复制/查找句柄 |
| FsRtl 扩展 | `ntoskrnl/fsrtl/mcb.c`、`tunnel.c`、`filelock.c`、`perfctx.c` 语义 | GPL-2.0（语义参考） | `src/compat_fsrtl.c`、`src/compat_more_fs2.c` | 动态 MCB run 表、动态 tunnel cache 节点、双向链表 per-file context、字节范围文件锁 |
| 注册表核心 | ReactOS `ntoskrnl/config`（语义参考） | GPL-2.0 / NT10 自写 | `src/reactos_registry.h`、`src/reactos_registry.c` | 内存 hive 树、大小写不敏感查找、键值创建/删除/枚举、512 槽句柄表、种子键；无磁盘 hive 读写 |
| 注册表 syscall 桥 | Windows 10 19045 ABI | 随 NT10 项目 | `src/syscall.c` | NtOpenKey(0x12)、NtOpenKeyEx(0x121)、NtQueryKey(0x16，含 class 7)、NtQueryValueKey(0x17)、NtCreateKey(0x1d)、NtEnumerateKey(0x32)、NtSetValueKey(0x60)、NtEnumerateValueKey(0x13)、NtDeleteKey(0xd4)、NtDeleteValueKey(0xd7)、NtFlushKey(0xea)；支持 `OBJECT_ATTRIBUTES.RootDirectory` 相对打开 |
| 桌面适配层 | Win32k/explorer 适配语义 | 随 NT10 项目 | `src/reactos_desktop.h`、`src/reactos_desktop.c`、`src/syscall.c` | `adapted-not-installed`；Session/Desktop 对象类型；`NtUser/NtGdi` 0x1000..0x1fff 返回 `STATUS_NOT_IMPLEMENTED`；`MmSessionGetWin32Callouts` / `MmGetSessionId(Ex)` / `MmIsSessionAddress` / `MmSessionCreate/Delete`（后两者未实现） |
| 延迟导入安全桩 | —（NT10 兼容层修复） | 随 NT10 项目 | `src/pe.c` | 启动时将各模块延迟导入表预绑定；无法解析的 `api-ms-win-*`/`ext-ms-*` 符号写入用户态 `xor eax,eax; ret` 桩 `0x7ff60000`；实测预绑定 7 个模块共 454 项（121 解析、333 桩） |
| 回归自测 | — | 随 NT10 项目 | `src/reactos_port_selftest.c`、`env/build_nt10.sh`、`src/nt10krnl.c` | 启动时运行 15 项移植自测，失败数累加到内核 selftest |

### 2.1 实际可用的接口

- **SEH/异常**：`RtlLookupFunctionEntry`、`RtlVirtualUnwind`、`RtlWalkFrameChain`、`RtlCaptureContext`、`RtlUnwind`、`RtlUnwindEx`、`RtlRestoreContext`、`RtlRaiseException`、`RtlRaiseStatus`、`RtlDispatchException`、`RtlAdd/RemoveVectoredExceptionHandler`、`RtlAdd/RemoveVectoredContinueHandler`、`RtlAddFunctionTable`、`RtlInstallFunctionTableCallback`、`RtlDeleteFunctionTable`、`RtlGetFunctionTableListHead`。
- **AVL**：`RtlInitializeGenericTableAvl`、`RtlInsertElementGenericTableAvl(Full)`、`RtlLookupElementGenericTableAvl(Full)`、`RtlDeleteElementGenericTableAvl(Ex)`、`RtlEnumerateGenericTableAvl`、`RtlEnumerateGenericTableWithoutSplayingAvl`、`RtlEnumerateGenericTableLikeADirectory`、`RtlGetElementGenericTableAvl`、`RtlAvlInsertNodeEx`、`RtlAvlRemoveNode`、`RtlNumberGenericTableElementsAvl`、`RtlIsGenericTableEmptyAvl`。
- **splay**：`RtlInitializeGenericTable`、`RtlInsertElementGenericTable(Full)`、`RtlLookupElementGenericTable(Full)`、`RtlDeleteElementGenericTable`、`RtlEnumerateGenericTable`、`RtlEnumerateGenericTableWithoutSplaying`、`RtlNumberGenericTableElements`、`RtlIsGenericTableEmpty`、`RtlGetElementGenericTable`。
- **RB**：`RtlRbInsertNodeEx`、`RtlRbRemoveNode`、`RtlRbReplaceNode`、`RtlRbGetFirstNode`/`Last`/前驱后继等（按 `reactos_port.h` 的 `RTL_BALANCED_NODE` 定义）。
- **Ke DPC/Timer**：`KeInitializeDpc`/`KeInitializeThreadedDpc`/`KeInsertQueueDpc`/`KeRemoveQueueDpc`/`KeFlushQueuedDpcs`；`KeInitializeTimer(Ex)`/`KeSetTimer(Ex)`/`KeSetCoalescableTimer`/`KeCancelTimer`/`KeReadStateTimer`；动态队列容量不再固定 32/64。
- **Lookaside**：`ExInitializeLookasideListEx`、`ExDeleteLookasideListEx`、`ExFlushLookasideListEx`、`ExAllocateFromLookasideListEx`、`ExFreeToLookasideListEx`、`ExInitializeNPaged/PagedLookasideList`、对应 Allocate/Free/Delete、`Nt10LookasideDepth`/`Nt10LookasideMaxDepth`。
- **注册表**：`nt10_reg_lookup/create/delete_key/delete_value/set_value/value_info/query_value_raw/enum_key/enum_value/key_stats/key_full_path/handle_open/handle_close`；syscall 桥见上表。
- **桌面适配**：`reactos_desktop_init/state/get_adapter_info/attach/syscall/stats`；`MmSessionGetWin32Callouts(NULL)`、`MmGetSessionId(Ex)=0`、`MmIsSessionAddress=0`、`MmSessionCreate/Delete=NOT_IMPLEMENTED`。

### 2.2 关键边界与限制（如实）

- 异常分发与自测在内核态完成；用户态完整 SEH 环境（TEB 异常链、进程级 dispatcher、栈展开保护页等）未完全对齐。
- `RtlAvlInsertNodeEx`/`RtlAvlRemoveNode`/RB 树覆盖插入/删除/查询平衡与自测；不保证每个 Windows 边界输入逐条等价。
- Ke DPC/Timer 是单活动 CPU、100 Hz PIT 模型；8 个 DPC 队列槽位为当前实现上限/CPU 槽位语义，不是多核真实时钟；`KeSetTimerEx` 到期精度为 tick 粒度。
- Lookaside 使用单活动 CPU 的无锁共享缓存；没有 per-CPU 缓存列表，也没有 ReactOS 原版多处理器统计/延迟释放的全部细节。
- 对象管理器为兼容对象模型：256 槽句柄表；完整 Windows 安全描述符/审计/回调未实现。
- FsRtl 仅辅助数据结构（内存 MCB/tunnel/context/filelock）；没有磁盘文件系统驱动/IRP/缓存管理器。
- 注册表为内存 hive：不读盘/不写盘；`NtCreateKey` 桥按 6 参数处理；访问控制最小化；Seed 键仅覆盖启动常用键（如 `CurrentVersion`、`Session Manager\Environment`）。
- 桌面仅适配：`NtUser/NtGdi` 0x1000..0x1fff 明确返回 `STATUS_NOT_IMPLEMENTED`；没有 Win32k/GDI/USER/explorer。

## 3. 构建集成

`env/build_nt10.sh` 编译/链接的移植相关文件：

- `reactos_rtl_tree.c` → `build/m1/reactos_rtl_tree.obj`
- `reactos_rtl_ext.c` → `build/m1/reactos_rtl_ext.obj`
- `reactos_unwind.c` → `build/m1/reactos_unwind.obj`
- `reactos_unwind.S` → `build/m1/reactos_unwind_asm.obj`
- `reactos_dynfntbl.c` → `build/m1/reactos_dynfntbl.obj`
- `reactos_except.c` → `build/m1/reactos_except.obj`
- `reactos_lookas.c` → `build/m1/reactos_lookas.obj`
- `reactos_registry.c` → `build/m1/reactos_registry.obj`
- `reactos_desktop.c` → `build/m1/reactos_desktop.obj`
- `reactos_port_selftest.c` → `build/m1/reactos_port_selftest.obj`

`src/nt10krnl.c` 在 `test_pe10_exports_and_cfg()` 之前调用 `reactos_port_selftest()`；`src/arch.c` 在 PIT IRQ0 `pic_eoi(0)` 后、`sched_tick()` 前调用 `reactos_ke_tick()`；`src/arch.c` 内核异常路径接入 `nt10_kernel_exception_dispatch()`。

## 4. 构建与回归结果（2027-01-01 第十一轮最终构建）

构建日志：`logs/build_reactos_port11_final.log`（rc=0）

- PE 指标：**33/33 节**、导出 **3,131**（原版 3,091；其中原版 3,068 具名仍 100% 覆盖）、导入 0（原版 179）、重定位 **63 块 / 10,084 项**、异常函数 **1,047**（上一版 942）、GFIDS **3,374** 项（5 字节 stride）@ RVA `0x17b000`、`GuardFlags=0x10000500`、SizeOfImage `0x60b000`、CheckSum `0xdd27d`。
- 最终产物哈希（`dist/SHA256SUMS.txt`）：
  - `nt10krnl.exe` `16dd5c9633450d8a95a21c7a063b44958acf55cb25fa158dbd4ebdd1814665db`（852,624 B）
  - `nt10krnl.pdb` `53b9d4db3b114b84df82c504209ea0aee9122fd1820cd0aaf8f68d4193b9567f`（417,792 B）
  - `BOOTX64.EFI` `554f8d12933720096ae6fae3e3fae85b0325189b5df5db7d20bed354896a4f96`（15,589 B）
  - `nt10krnl-esp.img` `58bef1724c7cf8a10ea8e9b64c9dae1310b03bc3cad3e3c7edef53a47fc764fa`（64 MiB）

QEMU 自测 / 回归证据：

- `logs/qemu_reactos_port11_m1_final.log`（ring3 运行）：
  - 15 项 `[reactos-port] ... : PASS`（AVL/RB/AVL-Ex/LikeADirectory/splay/unwind/DPC 基础与动态/lookaside/Ob/registry+desktop/FsRtl/dynamic function table/SEH dispatch/VEH）
  - `[result] kernel selftest failures=0 total_ticks=106`
  - `NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`、`QEMU_M1_PASS`
- `logs/qemu_reactos_port11_python_final.log`（原版 `python.exe` 回归，注册表系统调用启用）：
  - 同样 15 项 PASS、`kernel selftest failures=0 total_ticks=108`
  - 注册表 syscall 实际命中：`NtOpenKey` 21 次、`NtQueryValueKey` 2 次等
  - `stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`
  - `PYTHON_ATTEMPT_EXIT status=0`
  - 延迟导入预绑定：`delay-fallback stub @0x7ff60000`；KERNEL32/KernelBase/ADVAPI32/bcrypt/USER32/rpcrt4/sechost 共 454 项（解析 121、桩 333）

## 5. 交付前缺口自查（对照用户上一轮列出的缺口）

| 用户上一轮指出的缺口 | 本轮状态 | 验证方式 |
|---|---|---|
| `RtlUnwind(Ex)` / `RtlRestoreContext` 占位，无 SEH 分发与动态函数表 | **已补齐** | selftest 14/15（SEH dispatch ret=0x5678、VEH ret=0x2468、动态函数表 add/lookup/callback/delete） |
| `RtlEnumerateGenericTableLikeADirectory` 未实现 | **已实现** | selftest 4（restart/delete/next） |
| `RtlAvlInsertNodeEx` / `RtlAvlRemoveNode` / `RtlRb*` 占位 | **已实现** | selftest 2/3（RB 20 插入删除/父指针颜色黑高最小；AVL node Ex） |
| Ke DPC/Timer 为单核固定槽 PIT 适配 | **升级为动态队列**（仍单核 PIT） | selftest 8（80 timers/periodic/96 DPCs） |
| 未移植 lookaside 算法 | **已移植** | selftest 9（depth/misses/cache/flush） |
| 未移植对象管理器 | **已实现兼容对象管理器**（不是完整 OB） | selftest 10（type/ref/name/handle/duplicate） |
| 未移植文件系统 | **已实现 FsRtl MCB/tunnel/per-file context/filelock**（不是磁盘文件系统驱动） | selftest 12 |
| 未移植注册表 | **已实现内存 hive 核心 + 11 个 syscall 桥**（不落盘） | selftest 11；Python 回归实际命中并 exit 0 |
| 桌面环境适配（不实装） | **已适配**（Session/Desktop、MmSession*、NtUser/NtGdi 门控） | selftest 11 中 desktop adapter PASS |
| 恢复注册表 syscall 后 Python 回归崩溃 | **已修复**（延迟导入预绑定安全桩） | Python 回归 `PYTHON_ATTEMPT_EXIT status=0` |

仍存在的真实差距（没有在本轮伪造/冒充）：

1. 异常函数 1,047 vs 原版 35,361；导入 0 vs 179；资源 3 类型 vs 4；Debug 2 项 vs 3；GFIDS 3,374 vs 7,176、GuardFlags 缺 export suppression/longjump/retpoline 位；自签证书不受微软信任。
2. 用户态完整 SEH 环境、完整 Windows 对象管理器、磁盘文件系统驱动、持久化注册表 hive、多核时钟/线程化 DPC、每 CPU lookaside 缓存未实现。
3. Win32k/GDI/USER/explorer 未实装（只有适配层）。
4. 其他 PE10 历史差距见 `docs/PE10_ALIGNMENT.md` §10/§11 与 `docs/HANDOFF.md` §9.12。
