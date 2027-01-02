# NT10 交付文档 — 2027-01-02 Round 28 追加：内核事件/信号量对象、AFD 地址表查询、CMLIB regf 导出

本轮继续遵守项目铁律：保留 NT10 自研私有 PE10 x64 内核，不引入 Wine 或任何兼容层，不整体照搬 ReactOS；只在 Agent-KernelNetFS 工作范围（网络/IO/FS/注册表/RTL 核心、`syscall.c`、`ntapi.c`、`pe.c` 与新增 `kernel_net_*.c` 等）内做定向移植和 REA 对齐，不改共享文件与 DesktopUser 文件。

## 一、本轮新增内容

### 1. 真实内核事件对象与句柄表（新增 `src/kernel_net_events.c/.h`）

- 之前 `NtCreateEvent`/`NtSetEvent` 只是伪句柄和直接成功桩，现在由内核对象表和句柄表承载：
  - 事件对象前 16 字节布局与 `compat_ke.c` 的 KEVENT 兼容（`type/signal/size/marker`，marker 为 `NT10_EVENT_MARKER 0x45564E54`），可直接走现有 `KeWaitForSingleObject` 调度阻塞/唤醒。
  - 对象表最终容量 `512`，句柄表 `1024`，句柄段基址 `0x90000000`、步长 4，与 IO（0x50000）、FS（0x40000）、REG（0x7A000000）、旧伪句柄（0x200+）互不冲突。
  - 支持通知事件/同步事件、命名事件创建与 `NtOpenEvent`、重名冲突 `STATUS_OBJECT_NAME_COLLISION`、设置/复位/清除/脉冲、读取状态、关闭引用计数归零后命名对象消失。
  - 等待：真实阻塞等待（调度器 block/wake），支持 NULL 无限等待、0 轮询、负值相对超时、正值绝对时间换算；超时返回 `0x102`；支持 1–64 个事件 `NtWaitForMultipleObjects`（wait-any 返回索引，wait-all 逐个消耗同步事件）。
- `src/syscall.c` 接入事件系统调用：`NtCreateEvent`(0x48)、`NtOpenEvent`(0x40)、`NtSetEvent`(0x0E)、`NtResetEvent`(0x179)、`NtClearEvent`(0x3E)、`NtPulseEvent`(0x13E)、`NtWaitForSingleObject`(0x04)、`NtWaitForMultipleObjects`(0x5b)，并在 `NtClose`(0x0F) 中关闭内核对象句柄。原有非内核对象的宽松同步句柄行为保留，避免回归 Python/控制台等依赖。

### 2. 真实内核信号量对象（ReactOS/Windows 语义）

- 在 `kernel_net_events.c` 增加 `KOBJ_KIND_SEMAPHORE`，与事件共用命名空间和引用计数：
  - 创建校验 `MaximumCount > 0` 且 `InitialCount <= MaximumCount`；
  - 等待成功原子递减 `CurrentCount`，为 0 时按超时策略阻塞让出时间片；
  - `ReleaseSemaphore` 按 `ReleaseCount` 增加计数并返回旧值，超过上限返回 `STATUS_SEMAPHORE_LIMIT_EXCEEDED (0xC0000047)` 且不改变计数；
  - 支持命名信号量创建/打开/关闭后命名对象释放、查询当前计数/最大计数。
- `syscall.c` 真实化系统调用：`NtCreateSemaphore`(0xC0)、`NtReleaseSemaphore`(0x0a)、`NtOpenSemaphore`(0x12c)、`NtQuerySemaphore`(0x15e)。修复了 `NtReleaseSemaphore` 参数顺序（Handle, ReleaseCount, PreviousCount*）问题。
- 对象/句柄表扩大到 512/1024，保证 Python 运行时连续创建的内核信号量不会耗尽对象池；SQLmap 回归中可见 `NtCreateSemaphore initial=0 max=100000` 走真实对象并正常完成。

### 3. AFD 事件真实唤醒 + 地址表查询（`src/kernel_net_afd_native.c`）

- `AFD_EVENT_SELECT` 现在引用真实内核事件对象（`nt10_kobj_event_ref`），AFD 状态变化时遍历所有端点并按 `event_select_mask & ~disabled` 调用 `nt10_kobj_signal` 真实唤醒 `NtWaitForSingleObject`；`ENUM_NETWORK_EVENTS` 继续返回当前 poll-ready 位并记录被消费的事件掩码。
- 新增 `IOCTL_AFD_ADDRESS_LIST_QUERY (0x120b3, phnt ntafd.h #44)`：
  - 输入为地址族 `USHORT`（`AF_INET=2`、`AF_INET6=23`、`AF_UNSPEC=0`）；
  - 输出按 Windows `TRANSPORT_ADDRESS { LONG TAAddressCount; TA_ADDRESS Address[]; }` 布局，单条 IPv4 记录 22 字节：4 字节计数 + `AddressLength=14, AddressType=2`，地址载荷为 packed `TDI_ADDRESS_IP`（`sin_port=0`，`in_addr` 网络序）；
  - 地址列表来自当前 lwIP 的 `netif_list`（回环 127.0.0.1 及任何已启用且 IPv4 非零的接口），不是写死结果；
  - `LWIP_IPV6=0` 时 `AF_INET6` 返回计数 0 的 4 字节头；缓冲不足返回 `STATUS_BUFFER_TOO_SMALL` 并给出所需字节数；未知地址族返回 `STATUS_NOT_SUPPORTED`。
- 仍未实现并继续诚实返回 `STATUS_NOT_SUPPORTED`：`AFD_QUERY_HANDLES`（NT10 原生 AFD 没有可导出的 TDI address/connection 句柄，不能伪造句柄）。

### 4. CMLIB 风格真实 `regf` hive 导出器（追加在 `src/reactos_cmlib.c`）

- 新增 `nt10_regf_export_system(buf, cap, out_size)`，将内核内存注册表中的 `Registry\Machine\System` 子树导出为标准 `regf` hive：
  - 校验 `regf` base block：`regf` 签名、序列号、major 1/minor 5、file type/format、root cell 偏移、hbins 大小、checksum 异或校验；
  - hbin 分配器（0x1000/0x2000/0x4000 按需，最后空闲 cell 补齐），cell 偏移按真实 `regf` 约定指向 cell 头（相对 hbins 起点）；
  - NK/VK：压缩 ASCII 名与 UTF-16LE 名、内联小值、普通数据 cell、`db` 大值分块（每块 0x3FD8）；
  - 子键索引：`lh`（最多 500 项，哈希为大写字符 `h=h*37+c`）与超限 `ri` 分块；
  - 导出时使用 `nt10_reg_enum_key`/`nt10_reg_lookup`/`nt10_reg_enum_value` 遍历真实内存树。
- 内核自测：创建测试键写入 Dword `0xDEADBEEF`、文本、20000 字节大值，导出后用 `nt10_reg_hive_load` 重新加载验证恢复；删除 Dword 后确认消失。
- 宿主机真实 SYSTEM hive 验证：读取 `extract/win10_19045/System32/config/SYSTEM`（9,699,328 字节），解析 `keys=24383 values=61681`，导出 `outsz=8,712,192` 字节 `regf`，重新加载并验证 `Dword val=0x52382027` 与 20000 字节大值全部一致。

## 二、本轮验证结果

- 构建：`bash env/build_nt10.sh` 成功（日志 `logs/build_round28_final.log`），PE 对齐指标：节数 33/33、导出 3333（原版 3091）、异常函数 1563、重定位 10230（63/65 blocks）。
- 最终 `dist/SHA256SUMS.txt`：
  - `nt10krnl.exe` `5ede2b43f1fb9e25d7fd6a06638a5a7a190a11678070ac70cecb3ed56cc05846`
  - `nt10krnl.pdb` `54eff352f7a28ff36d069dfef3ebb7097482179eae57e61c57c38d1a7aad1140`
  - `BOOTX64.EFI` `9299ec6b2f8bb2a2c8ad77926fc085f9d85ec60ab8555956a0374f9c89ac211b`
- QEMU M1 内核自测（`logs/run_round28_m1_final.out` / `logs/qemu_m1_serial.log`）：`failures=0`、`NT10_SELFTEST_PASS`、`QEMU_M1_PASS`；其中 CMLIB regf 解析/导出、AFD 原生 IOCTL（含地址表查询）、内核事件+信号量句柄自测均 PASS。
- 用户态事件/信号量/AFD 集成测试（`logs/qemu_r28kobj_final_serial.log`）：**40 项 PASS**，`R28_KOBJ_DONE PASS`；覆盖事件创建/命名/多对象等待、信号量计数/上限/命名/查询，以及 AFD EVENT_SELECT 真实唤醒、ENUM_NETWORK_EVENTS 与 ADDRESS_LIST_QUERY（`info=22 cnt=1 ip=7f000001`）。
- 宿主机 CMLIB 导出测试（`logs/cmlib_export_host_system_round28b.log`）：exit 0，导出与重载校验全部通过。
- 工具实测：
  - **SQLmap**：`C:\Python312\python.exe C:\sqlmap\sqlmap.py --version` 输出 `1.10.12.501#dev`，`PYTHON_ATTEMPT_EXIT status=0`（`logs/run_round28_sqlmap_final.out`、`logs/qemu_sqlmap_serial.log`）。
  - **Nmap**：仍是 PE32 i386，`RESULT=UNSUPPORTED_MACHINE`（NT10 目前没有 WoW64/32 位子系统），`NMAP_PROBE_DONE`（`logs/run_round28_nmap_final.out`）。
  - **Microsoft Edge**：仍不能启动。`msedge_elf.dll` DllMain 后 bootstrap 调用 `NtTerminateProcess exit_status=13`（`logs/run_round28_edge_final.out`）；阻塞点仍在 Win32k/GDI/USER/CSRSS/COM/WinRT/USER32 等 DesktopUser 范围与部分延迟导入缺失（`wer.dll`、`WINHTTP.dll` 等），不在本 Agent 可写范围，未伪报成功。

## 三、缺口自查（本轮结束时仍存在，不隐瞒）

- AFD：`QUERY_HANDLES` 仍 `STATUS_NOT_SUPPORTED`（无 TDI 句柄可导出）；connect/disconnect/QoS/SIZE_* 等 TDI 数据 IOCTL 未实现；IPv6 地址表为空（lwIP 未启用 IPv6）。
- 信号量：`NtWaitForMultipleObjects` 目前只接受事件对象句柄，混合等待信号量未实现；Mutant 对象尚未实现；信号量等待用 tick 轮询而非独立等待队列。
- VFAT：只读解析器已有，尚未挂载到块设备/VFS 路径或接入 `NtCreateFile`。
- 注册表：真实 SYSTEM hive 导出器已有 API 与宿主机验证，但未挂接到 `NtFlushKey`/`NtSaveKey` 持久化入口，也未在 QEMU 默启动时自动加载真实 hive。
- Edge：仍无法启动，需 DesktopUser 范围继续补齐 Win32k/GDI/USER/CSRSS/COM/WinRT/USER32 及缺失延迟导入。
- Nmap：官方包为 PE32 i386，需要 WoW64/32 位子系统；当前未实现。

## 四、本轮改动文件

- 新增：`src/kernel_net_events.c`、`src/kernel_net_events.h`
- 修改：`src/syscall.c`、`src/kernel_net_afd_native.c`、`src/reactos_cmlib.c`、`src/reactos_registry.h`、`src/agent_selftest_kernel.c`、`env/agent_sources_kernel.txt`、`dist/*`（构建产物与哈希）
- 测试脚本（本地构建目录，不在 git）：`build/tool/sqlmap_root/r28_kobj_test.py`、`build/tool/cmdline_r28_kobj.txt`
