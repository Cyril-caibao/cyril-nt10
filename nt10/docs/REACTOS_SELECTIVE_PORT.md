# ReactOS 定向移植说明（Selective ReactOS Port）

日期：2027-01-01（第十二轮增量见 §6；第十一轮为历史基线）  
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
| 回归自测 | — | 随 NT10 项目 | `src/reactos_port_selftest.c`、`env/build_nt10.sh`、`src/nt10krnl.c` | 启动时运行 18 项（第十二轮 +3）移植自测，失败数累加到内核 selftest |
| RTL 环境块（第十二轮） | `sdk/lib/rtl/env.c` | GPL-2.0-or-later | `src/reactos_env_sync.c` | NT10 pool 分配 UTF-16 环境块；`RtlCreate/DestroyEnvironment`、`RtlQueryEnvironmentVariable(_U)`、`RtlSetEnvironmentVariable`、`RtlSetEnvironmentVar`、`RtlExpandEnvironmentStrings(_U)`、`RtlSetCurrentEnvironment`、PEB 环境指针更新、PEB 锁 |
| 临界区/SRW（第十二轮） | `sdk/lib/rtl/critical.c`、`srw.c` | GPL-2.0-or-later | `src/reactos_env_sync.c` | x64 布局 `RTL_CRITICAL_SECTION`；原子 CAS 递归 Enter/Try/Leave/Delete、自旋锁计数；SRW 64 位原子字共享/独占/尝试/释放；竞争用 `pause` 自旋（单活动 ring3 线程） |
| RTL SID/ACL（第十二轮） | `sdk/lib/rtl/sid.c`、`acl.c` | GPL-2.0-or-later | `src/reactos_sid.c`、`src/compat_more_rtl2.c` | `RtlAllocateAndInitializeSid`、`RtlIdentifierAuthoritySid`、`RtlEqualPrefixSid`、`RtlAddAccessDeniedAce`、`RtlAddAuditAccessAce/Ex`（真实 SYSTEM_AUDIT_ACE，类型 2）；`RtlFreeSid` 改为 kfree |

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

## 6. 2027-01-01 下午增量（第十二轮当前状态）：环境块 / 临界区 / SRW / SID-ACL + sqlmap 回归

> 本节是**当前最新**状态；上面 §1–§4 的 15 项自测、3,131 导出、`build_reactos_port11_final.log` 等为第十一轮历史快照。

### 6.1 新增 ReactOS 定向移植
- `src/reactos_env_sync.c`：
  - 环境块：`RtlCreateEnvironment`、`RtlDestroyEnvironment`、`RtlQueryEnvironmentVariable`、`RtlQueryEnvironmentVariable_U`、`RtlSetEnvironmentVariable`、`RtlSetEnvironmentVar`（REA Round13 确认原版 `RtlSetEnvironmentVariable` 是委托给它的薄包装）、`RtlExpandEnvironmentStrings`、`RtlExpandEnvironmentStrings_U`、`RtlSetCurrentEnvironment`、`RtlSetEnvironmentStrings`（返回 `STATUS_NOT_IMPLEMENTED`）。
  - NT10 适配：环境块由 `kmalloc` 4096 字节起按需重分配、登记 capacity 表；支持大小写不敏感变量名、`%VAR%` 展开（未知变量原样保留）、增大/删除、PEB+0x20→ProcessParameters+0x80 环境指针同步；新增 `RtlAcquirePebLock`/`RtlReleasePebLock`（内核原子锁）。
  - 同步原语：`RtlInitializeCriticalSection(Ex/AndSpinCount)`、`RtlSetCriticalSectionSpinCount`、`RtlEnterCriticalSection`、`RtlTryEnterCriticalSection`、`RtlLeaveCriticalSection`、`RtlDeleteCriticalSection`；`RtlInitializeSRWLock`、`RtlAcquireSRWLockExclusive/Shared`、`RtlTryAcquireSRWLockExclusive/Shared`、`RtlReleaseSRWLockExclusive/Shared`。临界区保持 x64 `DebugInfo/LockCount/RecursionCount/OwningThread/LockSemaphore/SpinCount` 布局，递归/所有权判断与 REA 对照一致；单活动 ring3 线程下竞争等待用 `pause` 自旋（无 dispatcher 等待对象）。
- `src/reactos_sid.c` + `src/compat_more_rtl2.c`：
  - `RtlIdentifierAuthoritySid`、`RtlEqualPrefixSid`、`RtlAllocateAndInitializeSid`（>8 子权威返回 `STATUS_INVALID_SID`，`kmalloc` 分配 8+4*count 字节）。
  - `RtlAddAccessDeniedAce`；`RtlAddAuditAccessAce`/`RtlAddAuditAccessAceEx` 按 REA 反编译真实构造 `SYSTEM_AUDIT_ACE_TYPE=2`（成功位 0x40、失败位 0x80）并调用 `RtlAddAce`，替换原 `compat_more_rtl2.c` 中错误写入 Allowed ACE 的占位。
  - `compat_rtl.c` 的 `RtlFreeSid` 由 no-op 改为真正 `kfree` 并返回 NULL。
- 导出覆盖：`dist/nt10krnl.exe` 导出 **3,164**（上一轮 3,131，+33，其中本轮新增环境/同步/SID 等 30 个 RTL 导出加导出表自然变化）；相对原版 ntdll.dll 2,432 具名导出，缺失 1,423（其中 `Rtl*` 缺 515）。

### 6.2 REA Round13 反编译证据（Ghidra 12.2，ntdll.dll Win10 19045）
- `RtlSetEnvironmentVariable`（`ev_ea8efb2d…`）：薄包装 → `RtlSetEnvironmentVar`（字符长度）
- `RtlEnterCriticalSection`（`ev_06f8e837…`）：LockCount 原子操作 + 当前线程递归计数 + 慢路径
- `RtlAllocateAndInitializeSid`（`ev_76ad25bc…`）：`count>8 → 0xC0000078`、分配 `count*4+8`
- `RtlAddAuditAccessAceEx`（`ev_4c630205…`）：`flags |= 0x40/0x80`、ACE 类型 2
- 原始 JSON 与对照表：`analysis/rea/round13/README.md`（`.err` 全 0 B、`.rc` 全 `rc=0`）

### 6.3 构建与 QEMU 最终结果（2027-01-01 13:35 构建）
- 构建日志：`logs/build_round13_g.log`（rc=0；`parse` 改进：`probe_pe` 对 PE32 可选头 0xE0 也先解析机器/magic，再报 `UNSUPPORTED PE format`，用于真实拒绝 nmap.exe 测试）。
- `dist/SHA256SUMS.txt` 当前值：
  - `dist/nt10krnl.exe` 889,488 B `5e874c9f412b54d28ecd2aa92c09dcd5eec7d31d9081162b779b5c7a6b5f681a`
  - `dist/nt10krnl.pdb` 430,080 B `03815efe2cceca02c36112218c53d2826d1a2f551d504cb992c0f3610545b577`
  - `dist/BOOTX64.EFI` 16,613 B `8266c848cbaebf09e3746deff568c79610cc1126ed8e505d10247bb8452222ff`
  - `dist/nt10krnl-esp.img` 134,217,728 B `805ce2a4a715419d17a97ecce2b484ff5ce81b67c0c39d9fc6ae0637b5d65020`
- PE10 指标（`analysis/pe10_compare.json`）：33/33 节、导出 3,164、导入 0、重定位 64 块/10,106 项、异常函数 1,084、GFIDS 3,427（GuardFlags `0x10000500`）、SizeOfImage `0x613000`、CheckSum `0xe47d6`、资源 3 类型、Debug 2 项。
- QEMU M1：`logs/qemu_m1_serial.log`、`logs/run_m1_round13_final.out`
  - 18 项 `[reactos-port] ... : PASS`（原 15 + 环境块 + 临界区/SRW + SID/ACL）
  - `[result] kernel selftest failures=0 total_ticks=97`
  - `NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`
- 默认原版 Python 回归：`logs/qemu_python_serial.log`、`logs/run_python_round13_final.out`
  - 18 项 reactos-port PASS、`[result] kernel selftest failures=0 total_ticks=95`
  - `stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`
  - `PYTHON_ATTEMPT_EXIT status=0`
- sqlmap 实测：`logs/qemu_sqlmapver18_serial.log`、`logs/run_sqlmapver18.out`
  - 命令 `"C:\Python312\python.exe" -m sqlmap --version --non-interactive`
  - 输出 `1.10.12.501#dev`（随 sqlmap 自身 outdated warning）；`PYTHON_ATTEMPT_EXIT status=0`；无 Traceback/无 Press Enter 错误
  - `compat/python/python312.zip` 已删除调试 `probe.py`（1,339 项，全部 ZIP_STORED）
- nmap / Edge 阻塞证据详见 `docs/ROUND13_COMPAT_TEST_REPORT.md`：
  - nmap 7.92 `nmap.exe` 为 PE32 i386（machine=0x14c, magic=0x10b）；在 QEMU 临时 ESP 中经可选 `jvm.dll` 槽加载，内核打印 `UNSUPPORTED PE format` 且 `NT10_SELFTEST_PASS`；官方 Windows 版只有 x86，NT10 无 WoW64、无 Npcap/Winsock 网络栈。
  - Edge 企业 MSI（159.0.4402.78）内嵌主载荷 `Binary.MicrosoftEdgeInstaller` 是 PE32 i386 `MicrosoftEdgeUpdateSetup.exe` 1.3.329.19（295,199,072 B，含 294,985,407 B LZMA 资源）；NT10 无 MSI 安装器/x86 执行/Win32k/GDI/USER/explorer/网络，未安装未启动。

### 6.4 仍存边界（不夸大）
- 环境块实现为 NT10 pool 版，`RtlSetEnvironmentStrings` 未实现；PEB 锁为内核全局原子锁（非 `Peb->FastPebLock` 指针）。
- 临界区/SRW 竞争路径为自旋；没有像 Windows 那样等待 dispatcher 事件/信号量对象，也未实现 `RtlAcquireReleaseSRWLockExclusive`/`RtlConvertSRWLock*` 等剩余 SRW 导出。
- SID/ACL 只补齐本轮所列导出；ACL 仍未做完整安全描述符审计/继承传播；`RtlAllocateAndInitializeSidEx`、`RtlAddMandatoryAce`、`RtlAddCompoundAce` 等仍缺。
- nmap/Edge 未达到“正常运行”；其真实阻塞为 x86/WoW64、Win32k/GDI/USER、网络栈/Npcap、MSI 安装器与浏览器依赖，未伪造运行结果。
- GitHub 远程写操作本轮未执行（按用户批准规则）。

## 7. 第十四轮（2027-01-01，当前最新）：16 字节 x64 SLIST + RTL 查询

- 新增 `src/reactos_slist.c`、`src/reactos_slist_asm.S`（ReactOS `sdk/lib/rtl/slist.c` + `amd64/slist.S` 语义）：
  - 8 个 SLIST 导出：`RtlInitializeSListHead`、`RtlFirstEntrySList`、`RtlQueryDepthSList`、`RtlInterlockedPushEntrySList`、`RtlInterlockedPopEntrySList`、`RtlInterlockedFlushSList`、`RtlInterlockedPushListSList`、`RtlInterlockedPushListSListEx`。x64 16 字节头 qword0=Depth:16+Sequence:48、qword1=HeaderType:1+Init:1+Reserved:2+NextEntry:60，`r14_cmpxchg16b` 用真实 `lock cmpxchg16b`；`RCX:RBX` 替换中 RBX 为 low、RCX 为 high。
  - 12 个查询/等待导出：`RtlGetCurrentPeb`、`RtlGetNtVersionNumbers`、`RtlQueryPerformanceCounter`、`RtlQueryPerformanceFrequency`、`RtlIsProcessorFeaturePresent`、`RtlGetCurrentProcessorNumber`、`RtlGetCurrentProcessorNumberEx`、`RtlWaitOnAddress`、`RtlWakeAddressSingle`、`RtlWakeAddressAll`、`RtlWakeAddressSingleNoFence`、`RtlWakeAddressAllNoFence`。
- `src/reactos_env_sync.c` 扩展 `RtlTryAcquirePebLock`、`RtlIsCriticalSectionLocked`、`RtlIsCriticalSectionLockedByThread`、`RtlGetCriticalSectionRecursionCount`、`RtlQueryCriticalSectionOwner`。
- 导出 3,189（较第十二轮 3,164 +25）；相对 ntdll 2,432 缺失 1,398（Rtl 490）。
- 自测：M1 19 项 PASS，`kernel selftest failures=0`，`NT10_R3_SYSCALL_PASS`，`NT10_SELFTEST_PASS`；Python 回归 exit 0；详见 `logs/qemu_m1_serial.log`、`logs/qemu_python_serial.log`、`docs/ROUND14_SLIST_EDGE_REPORT.md`。
- 已知简化：SLIST 只实现 Windows 8+ 16 字节头，未实现 8 字节 legacy 头编码（零初始化头首次 push 会转为 16 字节模式）；`RtlWaitOnAddress` 为单 ring3 线程下的协作自旋而非 dispatcher keyed event 等待；`RtlIsProcessorFeaturePresent` 为静态 x64 基线表而非读取 KUSER_SHARED_DATA；`RtlWakeAddress*NoFence` 无内存栅栏。


## 8. 第十五轮（2027-01-01，当前最新）：进程参数与 WoW64 查询

- 新增 `src/reactos_ppb.c`，从 ReactOS `sdk/lib/rtl/ppb.c` 移植：
  - `RtlCreateProcessParameters`：分配 `RTL_USER_PROCESS_PARAMETERS` 连续块，复制 CurrentDirectory（补尾反斜杠）、DllPath、ImagePathName、CommandLine、WindowTitle、DesktopInfo、ShellInfo、RuntimeData 及 UTF-16 环境块，返回前按 ReactOS 行为做 DeNormalize（缓冲区字段变相对偏移）。
  - `RtlDestroyProcessParameters`、`RtlNormalizeProcessParams`、`RtlDeNormalizeProcessParams`。
  - 适配说明：freestanding NT10 版本不读取用户态 PEB 继承默认参数（空参数统一用空字符串），分配改用 NT10 `kmalloc/kfree`。
- 从 ReactOS `sdk/lib/rtl/wow64.c` 移植 `RtlWow64GetProcessMachines`：NT10 当前没有 i386/WoW64 执行环境，因此当前进程及任意进程句柄统一返回 `IMAGE_FILE_MACHINE_AMD64`(0x8664) / NativeMachine=0x8664。
- 导出 3,194（较第十四轮 +5）；QEMU M1 20 项 reactos-port PASS、Python 回归 exit 0。
- 边界：本轮的 WoW64 只是查询 API，**不是** i386 执行支持；进程参数块采用 ReactOS 结构的字段布局（未含 Win10 后续扩展字段），未接入完整用户态进程创建链。


## 9. 第十六轮（2027-01-01，当前最新）：lwIP 2.2.0 核心（TCP/IP 栈）

- 来源：ReactOS `drivers/network/tcpip/lwip`（lwIP 2.2.0，BSD-3-Clause），复制到 NT10 `src/lwip/`（`include`、`core`、`core/ipv4`、`netif/ethernet.c`、`port`），共 21 个 C 源文件编入内核。
- 端口：`src/lwip/port/lwipopts.h` + `src/lwip/port/arch/cc.h` + `src/reactos_lwip.c`；`NO_SYS=1`、`SYS_LIGHTWEIGHT_PROT=0`、无 socket/netconn 层、无 IPv6/DHCP/DNS/IGMP，启用 lwIP 内置 127.0.0.1 loopback netif。
- 自测：`reactos_lwip_selftest()` 调 `lwip_init()`，在端口 24680 建 raw TCP 监听，`tcp_connect()` 连接 127.0.0.1，客户端写 `hello`、服务端 echo `world`；`netif_poll_all()` + `sys_check_timeouts()` 驱动，QEMU 中 1 次 poll 即完成双向数据，输出 `lwIP 2.2.0 loopback TCP ... PASS`。
- 已构建：`logs/build_round16_e.log`（rc=0，导出 3,194，异常函数 1,249）；`dist/nt10krnl.exe` 955,024 B SHA-256 `01d0591f…a5f4`。
- 边界：这是 TCP/IP 协议核心，不含网卡驱动（virtio-net）、AFD 设备、Winsock 用户态 socket API（`_socket.pyd`/ws2_32 真实现）、TLS/证书栈；因此还不能联网或服务 Edge。


## 10. 第十七轮（2027-01-01，当前最新）：Edge 私有 DLL 加载 + Win32k 核心对象层

- **Edge 私有 DLL 加载验证**（`src/reactos_edge_loader.c`）：
  - `env/make_rootfs_pak.py` 在存在 `compat/downloads/edge/work/edge_payload/Chrome-bin/159.0.4402.78/msedge_elf.dll` 时把它加入 `NT10RF01` rootfs（可选，缺失则打印 SKIP）。
  - QEMU 实测：`[dynload] msedge_elf.dll : mapped @0x240000000 image=0x3cd000 relocs=6330`；`SUMMARY: dlls=3 present=3 missing=0 | funcs=239 resolved=239 missing=0`；`DELAY_IMPORTS: total=109 resolved=67 stub=42`；`[edge-dll] ... PASS`。验证了真实 Edge 私有 DLL 的 PE 映射、重定位、IAT 绑定和按名导出查找。
  - 未执行 DllMain/入口点、未启动 `msedge.exe`，也没有 Win32k/GDI/USER 窗口环境。
- **Win32k 内核核心对象层**（`src/win32k_core.c`，语义参考 ReactOS `win32ss/user/ntuser/winsta.c`、`desktop.c`、`window.c`）：
  - 句柄编码：WindowStation `0x10100+idx*4`、Desktop `0x20100+idx*4`、HWND `0x30100+idx*4`；最多 8/16/64 项。
  - 支持创建 WindowStation、Desktop、顶层/子窗口（style、class、title、rect）、父窗口关系、改标题、查询、按桌面枚举、销毁。
  - 自测：创建 `WinSta0` / `Default` / `Chrome_WidgetWin_1` + `Chrome_RenderWidgetHostHWND` 子窗并通过全部校验。
  - 边界：不是 Win32k 完整实装；无 GDI 对象/DC/表面、无 USER 输入/消息队列、无 explorer、无 NtUser/NtGdi syscall 暴露。


## 11. 第十八轮（2027-01-01，当前最新）：RTL 扩展、Timer Queue、GDI 核心、Hive 镜像

本轮继续在自研 NT10 PE10 内核上并入 ReactOS 可独立验证的领先实现，不替换内核：

- **RTL 扩展**（`src/reactos_rtl_extra.c` + `reactos_rtl_extra_selftest.c`）：按 ReactOS `sdk/lib/rtl/{path,name,unicode,image,random,memstream,handle,fls}.c` 适配移植约 70 余个导出：
  - DOS/NT 路径转换与判断（`RtlDetermineDosPathNameType_U`、`RtlIsDosDeviceName_U`、`RtlGet/SetCurrentDirectory_U`、`RtlGetFullPathName_U(Ex)`、`RtlDosPathNameToNtPathName_U(_WithStatus)`、相对路径版本等）；
  - Unicode/通配（`RtlFindCharInUnicodeString`、`RtlDoesNameContainWildCards`、`RtlIsNameInExpression` 等）；
  - `RtlUniform`、指针编解码、LastError/LastNtStatus、`RtlIsTextUnicode`、`RtlDoesFileExists_U`；
  - PE RVA 辅助（`RtlImageRvaToSection`、`RtlImageRvaToVa`、`RtlAddressInSectionTable`；`RtlComputeImportTableHash` 为占位）；
  - handle table、FLS（128 槽全局单线程）、memory stream（COM IStream 风格，Read/Seek/Stat 实装，Write/Commit/Clone 等返回 `E_NOTIMPL`）、condition variable（单核协作语义）。
- **RTL Timer Queue**（`src/reactos_timerqueue.c`）：`RtlCreateTimerQueue`、`RtlCreateTimer`、`RtlUpdateTimer`、`RtlDeleteTimer`、`RtlDeleteTimerQueue(Ex)`，复用现有 Ke KTIMER/KDPC 时间轮，支持 one-shot/periodic/update/delete。
- **Win32k GDI 核心**（`src/win32k_gdi.c`）：在 `win32k_core.c` 对象表旁增加 REGION（64 rect，OR/AND/XOR/DIFF/COPY/offset/point/box/equal）、DIB（16/24/32bpp，set/get pixel、fill、BitBlt）、DC（select bitmap、fill、BitBlt）对象层。
- **注册表 Hive 持久化**（`src/reactos_hive.c`）：`nt10_reg_hive_save/load` 以紧凑 NTH1 镜像保存/恢复完整键值树（含子键、16 字节头、magic `NTH1`、损坏头拒绝）；不是 Windows regf 二进制格式。
- **构建/自测**：`env/build_nt10.sh` 编入上述 5 个新对象，`reactos_port_selftest.c` 调用 4 个新自测。
- **验证**：导出 **3,305**（+106 相对 3,189/较 3,226 基线 +79；以 `analysis/pe10_compare.json` 为准 3,305）、33 节、65 重定位块/10,210 项、异常函数 1,407、GFIDS 3,893；QEMU M1 `kernel selftest failures=0`、`NT10_SELFTEST_PASS`，新增四项 PASS，原有全部 reactos-port PASS；原版 Python `stdlib-ok ... 55`/exit 0；sqlmap `1.10.12.501#dev`/exit 0。
- **边界（未实装）**：完整 Windows regf/CMLIB 兼容、USER/消息循环/explorer/显示驱动/字体文本、用户态 gdi32、WoW64/i386 执行、MSI/COM/SCM/WMI、AFD/Winsock/TLS、virtio-net、FAT/VFAT 磁盘驱动。Edge 仍未启动（探针仍停在 `msedge_elf.dll+0x290b34` 用户态异常），Nmap PE32 仍 `UNSUPPORTED_MACHINE`，无界面截图。
- 最终产物：`dist/nt10krnl.exe` 1,077,904 B SHA-256 `a07dc4daa9327f73b817f004d39d7bf8142c00602fec23fbf7988ab83cce34ec`。


## 12. 第十九轮（2027-01-01，当前最新）：LZNT1、真实工作队列、阻塞式 KEVENT 等待

本轮继续在自研 NT10 PE10 内核上并入/落地 ReactOS 内核与 RTL 能力：

- **LZNT1 压缩/解压**（`src/reactos_lznt1.c`，来源 ReactOS `sdk/lib/rtl/compress.c`，GPL-2.0）：
  - 完整移植 `lznt1_decompress_chunk`、`lznt1_decompress`、`RtlpCompressBufferLZNT1`、`RtlpWorkSpaceSizeLZNT1`；实现 `RtlCompressBuffer`、`RtlDecompressBuffer`、`RtlDecompressBufferEx/Ex2`、`RtlDecompressFragment/Ex`、`RtlGetCompressionWorkSpaceSize`，移除 `compat_more_rtl2.c` 中旧的“原样复制”占位。
  - 压缩端按 ReactOS 上游实现输出合法未压缩 LZNT1 块（头 `0x3000|(len-1)`），解压端支持真实压缩后向引用；`RtlCompressChunks/DecompressChunks/DescribeChunk/ReserveChunk` 与 ReactOS 一样保持 `STATUS_NOT_IMPLEMENTED`。
  - 自测：5000 B 压缩/解压往返、分片偏移 123 B、workspace 0x8010/0x1000、非法格式与目标缓冲区过小均 PASS。
- **真实异步工作队列**（`src/reactos_workqueue.c`，语义参考 ReactOS `ntoskrnl/ex/work.c`、`iomgr/iowork.c`）：
  - 用 NT10 真实内核线程为 Delayed/Critical/HyperCritical 三个队列各启动一个 worker（优先级 4/6/8，低于主线程 16；空队列按 tick 睡眠，避免自旋饿死主线程）。
  - `compat_more_sys.c` 的 `ExQueueWorkItem`/`ExTryQueueWorkItem` 与 `compat_io.c` 的 `IoQueueWorkItem/Ex/ToNode` 不再同步直调，改为投递节点由 worker 异步执行；自测验证 Ex/Io 回调均在独立 worker 线程执行且参数正确。
- **阻塞式 dispatcher 等待**（`src/sched.c` + `src/compat_ke.c` + `src/reactos_wait_selftest.c`）：
  - 调度器新增 `THREAD_WAITING` 等待状态、`wait_obj/wait_deadline/wait_result`，`sched_block_current_locked` 真正切换线程，`sched_wake_waiters_locked` 唤醒等待者；PIT tick 检查相对超时。
  - `KEVENT` 区分 NotificationEvent（唤醒全部、保持 signal）与 SynchronizationEvent（唤醒一个、等待成功后自动复位）；`KeWaitForSingleObject` 支持相对超时（100ns 转 PIT tick）、零超时轮询、已置位立即返回；`KeSetEvent/Reset/Clear/Pulse`、`KeReleaseMutex/Mutant/Semaphore` 接入等待唤醒。
  - 自测：后台线程延时置位通知事件、同步事件自动复位、零超时、相对超时、已置位等待、`KeWaitForMultipleObjects` 返回索引全部 PASS。
- **验证**：导出 **3,305**、33 节、65 重定位块/10,210 项、异常函数 1,417、GFIDS 3,908；QEMU M1 `kernel selftest failures=0`、`NT10_SELFTEST_PASS`；原版 Python `stdlib-ok ... 55`/exit 0；sqlmap `1.10.12.501#dev`/exit 0；Edge 探针仍 `msedge_elf.dll+0x290b34` 用户态异常（无截图）；Nmap 仍 `UNSUPPORTED_MACHINE`。
- 最终产物：`dist/nt10krnl.exe` 1,083,536 B SHA-256 `d80f52a3108b7ae9c23ced116eb41a26426aae22510e6f815784ddf1bef03fb2`。
- 边界：仍未实装 Win32k USER/消息循环/explorer/显示驱动、字体文本、用户态 gdi32、WoW64/i386、MSI/COM/SCM/WMI、AFD/Winsock/TLS、virtio-net、FAT/VFAT 磁盘驱动；未能提供 Edge 界面截图。

## 13. 第二十轮（2027-01-01，当前最新）：PE 资源加载器、RTL Range List、Large Integer

本轮在保留自研 NT10 PE10 内核的前提下继续并入 ReactOS 可独立验证的 RTL 子系统：

- **PE 资源目录与消息表**（`src/reactos_res.c`，来源 ReactOS `sdk/lib/rtl/res.c`、`sdk/lib/rtl/message.c`）：
  - 完整实现 `LdrFindResource_U`、`LdrFindResourceEx_U`、`LdrFindResourceDirectory_U`、`LdrAccessResource`、`LdrEnumResources` 与 `RtlFindMessage`，替换 `compat_misc.c`/`compat_more_rtl.c` 的占位 stub。
  - 支持类型/名称/语言三级目录、ID 与字符串名称二分查找、命名/ID 混合表、语言回退、数据项访问与资源枚举过滤；`RtlFindMessage` 解析 RT_MESSAGETABLE 的块与条目并返回 `MESSAGE_RESOURCE_ENTRY`。
  - 自测：读取内核自身 PE 资源（VERSION/MANIFEST/MESSAGETABLE），消息表尺寸 444 B；ID 1/4 文本、0xFFFF 语言回退、ID 99 返回 `STATUS_MESSAGE_NOT_FOUND`、资源枚举与按类型过滤全部 PASS。
- **RTL Range List**（`src/reactos_rangelist.c`，来源 ReactOS `sdk/lib/rtl/rangelist.c`）：
  - 以 ReactOS 真实链表实现替换 `compat_more_rtl2.c` 的 32 节点简化数组；恢复正确结构布局与 7 参数 `RtlAddRange` 等 ABI。
  - 支持冲突检测、共享范围、属性/空 Owner/回调放宽规则、`RtlFindRange` 顶部向下查找、正向/反向迭代器与 Stamp 校验、范围反转/复制/合并/按 Owner 删除。
  - 自测：添加/冲突/共享/可用性/查找/双向迭代/复制/删除/反转/合并全部 PASS。
- **Large Integer**（`src/reactos_largeint.c`，来源 ReactOS `sdk/lib/rtl/largeint.c`）：
  - 完整移植 15 个 LargeInteger 算术导出（转换、放宽乘法/除法、Extended 乘除与 MagicDivide、加减取反、64 位移位与算术移位）。
  - 自测：多种算术/余数/移位/魔数除法结果校验 PASS。
- **验证**：导出 **3,320**（+15）、33 节、65 重定位块/10,210 项、异常函数 1,433、GFIDS 3,928；QEMU M1 `kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`；Python exit 0；sqlmap exit 0；Edge 仍在 `msedge_elf.dll+0x290b34` 触发 vector=13，无截图；Nmap 仍 `UNSUPPORTED_MACHINE`。
- 最终产物：`dist/nt10krnl.exe` 1,093,264 B SHA-256 `1f421cc5f84370c8694b8df0e0c4df594e3589ef350543e597afe4ef6d0584bc`。
- 边界：仍未实装 Win32k USER/消息循环/explorer/显示驱动、字体文本、用户态 gdi32、WoW64/i386、MSI/COM/SCM/WMI、AFD/Winsock/TLS、virtio-net、FAT/VFAT 磁盘驱动；未能提供 Edge 界面截图。

## 14. 第二十一轮（2027-01-01，当前最新）：完整错误码映射、IPv4/IPv6 网络转换、ntstrsafe/byteswap

本轮在保留自研 NT10 PE10 内核的前提下继续并入 ReactOS 可独立验证的 RTL 子系统：

- **NTSTATUS -> Win32 错误码全表**（`src/reactos_error.c`，来源 ReactOS `sdk/lib/rtl/error.c`）：
  - 19 张查找表、1,236 个表项，替换 `compat_rtl.c` 的 8 项 switch 简化映射；同时统一提供 last-error/last-NTSTATUS 与错误模式 API（`RtlSetThreadErrorMode`/`RtlGetThreadErrorMode`）。
  - 自测：常用状态码、未知码 317、最后错误/状态保存、非法错误模式拒绝全部 PASS。
- **IPv4/IPv6 地址字符串转换**（`src/reactos_network.c`，来源 ReactOS `sdk/lib/rtl/network.c`，含 Wine 9.6 IPv6 解析器）：
  - 17 个函数完整替换 `compat_more_rtl.c` 的简化 IPv4/IPv6 解析/格式化；修复 ReactOS 上游 `RtlIpv4AddressToStringExW` 长度计算笔误（`End - AddressString` -> `End - Buffer`）。
  - 自测：IPv4/IPv6 字符串与地址互转、IPv4-mapped IPv6、带端口 Ex 输出、非法地址拒绝全部 PASS。
- **ntstrsafe / byteswap / ULONG 溢出辅助**（`src/reactos_strsafe.c`）：
  - 实现 `RtlStringCchPrintfExA/W`、`RtlStringCchCopyA/W`；移植 `RtlUshortByteSwap`、`RtlUlongByteSwap`、`RtlUlonglongByteSwap`；实现 `RtlULongAdd/Mult`。
  - 自测：格式化/截断、字节交换、溢出检查全部 PASS。
- **验证**：导出 **3,332**（+12）、33 节、65 重定位块/10,230 项、异常函数 1,445、GFIDS 3,946；QEMU M1 `kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`；Python exit 0；sqlmap exit 0；Edge 仍在 `msedge_elf.dll+0x290b34` 触发 vector=13，无截图；Nmap 仍 `UNSUPPORTED_MACHINE`。
- 最终产物：`dist/nt10krnl.exe` 1,104,016 B SHA-256 `c296674940c207a7e159b44228c6eb61aa776dc933bffac97a22ebe178f8f17a`。
- 边界：仍未实装 Win32k USER/消息循环/explorer/显示驱动、字体文本、用户态 gdi32、WoW64/i386、MSI/COM/SCM/WMI、AFD/Winsock/TLS、virtio-net、FAT/VFAT 磁盘驱动；未能提供 Edge 界面截图。



## 15. 第二十二轮（2027-01-01，当前最新）：Win32k USER 消息核心、GDI 绘制原语、并行 Agent 钩子

本轮继续在自研 NT10 PE10 内核上补充桌面内核基础，并为后续两个并行 Agent 建立互斥工作钩子：

- **Win32k USER 消息/类/定时器核心**（`src/win32k_user.c`，语义参考 ReactOS `win32ss/user/ntuser/{message.c,queue.c,class.c,timer.c}`）：
  - 窗口类注册表 + WndProc 派发；`w32k_def_window_proc` 支持 `WM_SETTEXT`/`WM_GETTEXT`/`WM_GETTEXTLENGTH`/`WM_ERASEBKGND`；
  - 128 项全局消息队列：`PostMessage`/`PeekMessage`/`GetMessage`/`DispatchMessage`/`SendMessage`/`PostQuitMessage` + HWND/消息区间过滤；
  - 32 个窗口定时器：`SetTimer`/`KillTimer`/`pump_timers` 到期投递 `WM_TIMER`；
  - 自测：类注册、创建/文本消息、Peek/Get/Dispatch、跨窗口过滤、同步 SendMessage、定时器周期/修改/销毁、WM_QUIT 全部 PASS。
- **GDI 几何绘制原语**（`src/win32k_gdi_draw.c`，语义参考 ReactOS `win32ss/gdi/ntgdi/{line.c,region.c}`、`win32ss/gdi/eng/{engline.c,engpaint.c}`）：
  - Bresenham 直线、矩形框/填充、整数平方根扫描线填充椭圆、4x 判别式中点椭圆轮廓、偶奇规则多边形扫描填充（像素中心采样/精确有理交点排序）、折线、单像素写读；
  - 自测：全部几何图元像素断言 PASS（修正初版中点椭圆区域 2 判别式与多边形取整问题）。
- **并行 Agent 钩子**：`agent_sources_kernel.txt` / `agent_sources_desktop.txt` + `agent_selftest_kernel.c` / `agent_selftest_desktop.c`，由 `build_nt10.sh`/`reactos_port_selftest.c` 自动接入，两个 Agent 不改共享文件即可编译并注册自测；文件所有权见 `docs/AGENT_OWNERSHIP.md`。
- **验证**：导出 3,332（无新导出）、33 节、66 重定位块/10,230 项、GFIDS 3,973；QEMU M1 `kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`；Python `stdlib-ok ... 55`/exit 0；sqlmap `1.10.12.501#dev`/exit 0；Edge 仍 `msedge_elf.dll+0x290b34` vector=13、无截图；Nmap 仍 `UNSUPPORTED_MACHINE`。
- 最终产物：`dist/nt10krnl.exe` 1,116,816 B SHA-256 `2073cdec43f39982291175a8e01dceaf53d64d5da14460d8e0dd22a6f2808816`。
- 边界：消息队列仅内核全局队列，无每线程输入队列/键鼠驱动/explorer/显示驱动/合成；用户态 user32/gdi32/win32u 与 NtUser/NtGdi syscall 桥未实装；字体文本未实现；WoW64/i386、MSI/COM/SCM/WMI、AFD/Winsock/TLS、virtio-net、完整 CMLIB/regf、FAT/VFAT 仍缺；无 Edge 界面截图。

## 16. 第二十三轮（2027-01-02，当前最新）：内核 AFD 端点层、软件显示表面与桌面合成

本轮继续在自研 NT10 PE10 内核上做可独立验证的定向移植：

- **AFD 端点层**（`src/reactos_afd.c`，语义参考 ReactOS `drivers/network/afd/`）：在已编入的 lwIP 2.2.0 上实现 16 端点表、状态机与等待标志、TCP stream（bind/listen/accept/connect/send/recv/EOF/would-block）与 UDP datagram（bind/sendto/recv/peer）；`nt10_afd_pump` 驱动 `netif_poll_all()`+`sys_check_timeouts()`。自测 TCP 127.0.0.1:24711 ping/pong/EOF 与 UDP 127.0.0.1:24712 全部 PASS。
- **软件显示表面/合成**（`src/win32k_display.c`，语义参考 ReactOS `win32ss/drv/eng` 与 `ntuser/desktop.c`）：32/24/16bpp DIB primary surface，绘制桌面背景/任务栏/开始按钮，枚举可见顶层与子窗口（子窗口按父矩形裁剪）并输出边框；新增 `w32k_window_rect`/`w32k_set_window_rect`。自测像素断言全部 PASS。
- **验证**：导出 3,332、33 节、66 重定位块/10,230 项、GFIDS 4,009；QEMU M1 `failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`，`[reactos-afd] PASS`、`[win32k-display] PASS`；Python `stdlib-ok ... 55`/exit 0；sqlmap `1.10.12.501#dev`/exit 0；Edge 仍 `msedge_elf.dll+0x290b34` vector=13、无截图；Nmap 仍 `UNSUPPORTED_MACHINE`。
- 最终产物：`dist/nt10krnl.exe` 1,128,080 B SHA-256 `520816783a363c6af4dec2deb75a2b945c502e8cac55ad05c92a282e073829c4`。
- 边界：AFD 仅内核 API，无用户态 Winsock/TLS/virtio-net；显示层仅软件 DIB 合成，无 GOP/framebuffer 输出/显示驱动/输入/explorer/每线程消息队列/字体文本/用户态 user32/gdi32/win32u syscall 桥；WoW64/i386、MSI/COM/SCM/WMI、完整 CMLIB/regf、FAT/VFAT 仍缺；无 Edge 界面截图。


## 17. 第二十四轮（2027-01-02，当前最新）：47-bit 用户地址空间 + 大地址保留（修复 Edge PartitionAlloc vector=13）

本轮针对 Edge 探针 `msedge_elf.dll+0x290b34` 的 `NT10_USER_EXCEPTION vector=13` 做根因修复：

- **根因**：`msedge_elf.dll` 中 PartitionAlloc 初始化通过 `VirtualAlloc(hint, ~32 GiB, MEM_RESERVE, PAGE_NOACCESS)` 保留地址空间笼子；内核 `sys_allocate_virtual_memory()` 在纯保留分支前仍有 `aligned_size > 0x10000000`（256 MiB）硬上限，返回 `STATUS_NO_MEMORY`，Chromium 进入 OOM fastfail 的 `int3`（vector=13）路径。
- **47-bit 用户页表**（`src/mm.c`）：用户态地址范围从 `PML4[0]`（512 GiB）扩展到低半 47-bit（128 TiB，`PML4[0..255]`），按需分配 PDPT；`vmm_user_pte`/`vmm_map_user_page` 支持 47-bit；拒绝拆分 supervisor 1 GiB/2 MiB 大页。
- **大范围遍历优化**（`src/mm.c`）：`range_has_mapped_user()`、`vmm_user_unmap_range()` 按页表层级跳过缺失项；32 GiB 检查/释放不再逐 4 KiB 迭代 800 万页；已存在 supervisor 大页视为占用。
- **大地址保留策略**（`src/mm.c`）：hint 路径允许到 47-bit；无 hint 小请求继续使用 `0x50000000..0x5F000000`，>240 MiB 请求在 `4 GiB..512 GiB` 搜索。
- **系统调用接口**（`src/syscall.c`）：`sys_allocate_virtual_memory()` 将 `alloc_type`/`protect` 截断为 32 位；纯 `MEM_RESERVE` 上限放宽到 47-bit 并记录 REJECT/FAIL；`MEM_COMMIT` 与 `MEM_RESERVE|MEM_COMMIT` 仍保留 256 MiB 物理提交上限。
- **自测**（`src/nt10krnl.c`）：新增 `test_user_large_reserve()`，验证 32 GiB 保留、2 页提交、释放解除映射与 16 GiB 重新保留，全部 PASS。
- **验证**：导出 3,332、33 节、66 重定位块/10,230 项、GFIDS 4,010；QEMU M1 `failures=0`、`NT10_SELFTEST_PASS`；Python exit 0；sqlmap `1.10.12.501#dev`/exit 0；Edge 探针保留 32 GiB/16 GiB 成功、`msedge_elf.dll` DllMain 完成、`NT10_USER_EXCEPTION` 为 0（`vector=13` 不再出现），但 `msedge.exe` 入口主动 `NtTerminateProcess(exit_status=13)`，Edge 尚未真正启动、无界面截图；Nmap 仍 `UNSUPPORTED_MACHINE`。
- 最终产物：`dist/nt10krnl.exe` 1,128,592 B SHA-256 `d8596b31e90e72c516bd66482fdf180c7792a7c3ade92f7592d5edbae835b84c`。
