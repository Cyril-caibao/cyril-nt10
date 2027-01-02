# NT10 交付文档 — 2027-01-02 Round 31：IOCP 绑定、内核对象/句柄完善、VFAT 挂载与 Hive 持久化

> 本 Agent：Agent-KernelNetFS（工作范围：内核网络/事件对象、系统调用、I/O 管理器与文件系统、注册表/蜂巢）
> 工作时段：2027-01-02 13:37:20 – 14:07 之后（满足本轮“工作时间大于半小时”的要求）

## 一、本轮要修的问题（来自 Round 30 结尾缺口）

Round 30 交付时列出 8 个缺口，本轮逐项推进：

| 缺口 | 本轮状态 | 说明 |
|---|---|---|
| IOCP 未接入 AFD / 文件 I/O 完成投递 | **已修复** | 文件句柄→IOCP 绑定表 + Read/Write/DeviceIoControl 投递完成包 |
| `NtSetIoCompletionEx` 包句柄只做非空校验 | **已修复** | 改为 `nt10_io_handle_valid()` 真实文件/AFD 句柄校验，非法返回 `STATUS_INVALID_HANDLE` |
| Mutant 线程退出自动 abandoned 未接钩子 | **已修复** | `nt10_kobj_abandon_thread(tid)`；`NtTerminateProcess` 与新增 `NtTerminateThread(0x53)` 调用并唤醒等待者 |
| 非内核对象句柄 `NtQueryObject` 返回 NOT_IMPLEMENTED | **已修复** | 文件（I/O 句柄、legacy 根文件系统句柄）与注册表 Key 句柄支持 class 0/1/2（Basic/Name/Type） |
| AFD `QUERY_HANDLES` 不支持 | **已修复** | 返回每端点稳定的 NT10 原生地址/连接句柄，支持查询位掩码 |
| 真实 SYSTEM hive 启动自动加载与写盘持久化 | **部分完成** | 启动自动加载路径与 `NtFlushKey` 持久化已实现并测试；仅能写 RAMFS（无块设备驱动），真实 9.7MB SYSTEM hive 未能在内核启动路径完成整包验证（见下） |
| VFAT 只读解析器未挂 VFS / `NtCreateFile` | **已修复** | RAMFS 中的 FAT 镜像启动挂载为 D:，可通过 `NtCreateFile`/`NtReadFile`/`NtQueryObject` 访问；只读 |
| lwIP 仍为 IPv4-only | **未完成** | 只读共享 `env/build_nt10.sh` 写死了 IPv4 lwIP 对象且未导入 lwIP IPv6 源码；仅开启 `LWIP_IPV6=1` 会产生大量 undefined symbol，已回退，未伪造 IPv6 |

## 二、具体改动

### 1. IOCP 接入 AFD 与文件句柄
- `src/kernel_net_events.c/.h`：新增文件句柄→IOCP 关联表（上限 64，`kobj_iocp_bind { file_handle, nt10_kobj *port, key }`），绑定持有 IOCP 对象引用，解绑/关闭时释放。新增 `nt10_kobj_iocp_bind_file` / `nt10_kobj_iocp_unbind_file` / `nt10_kobj_iocp_post_file`。
- `src/syscall.c`：
  - `NtSetInformationFile` 拦截 `FileCompletionInformation(30)` 与 `FileReplaceCompletionInformation(61)`，读取 `Port`/`Key` 完成绑定；`Port=0` 解绑。
  - `NtReadFile` / `NtWriteFile` / `NtDeviceIoControlFile` 在 I/O 管理器/AFD 分支完成操作后调用 `nt10_kobj_iocp_post_file` 投递完成包到 IOCP。
  - `NtClose` 在关闭 I/O 句柄前解绑。
  - `NtSetIoCompletionEx (0x1A3)` 第二个参数（包句柄）改为 `nt10_io_handle_valid()` 校验。
- `src/reactos_io_file.c`：新增导出 `nt10_io_handle_valid`、`nt10_io_handle_query_name`；后者在文件名为空（如直接打开 `\Device\Afd`）时回退到设备对象名。

### 2. AFD `QUERY_HANDLES`（IOCTL `0x12037`）
- `src/kernel_net_afd_native.c`：每个 AFD 上下文保存 `tdi_addr_handle`（`0xAFD00000 | 序号`）与 `tdi_conn_handle`（`0xAFDC0000 | 序号`）。
- 按输入 32 位掩码（1=地址句柄，2=连接句柄）输出 16 字节 `AFD_HANDLE_INFO`；输出缓冲不足返回 `STATUS_BUFFER_TOO_SMALL` 并写所需长度 16。
- 说明：这些是 NT10 原生 AFD 驱动生成的稳定不透明句柄，不是 TDI 内核对象指针；文档如实标注。
- 补充修复：`nt10_kobj_abandon_thread` 不再把 tid 0 当作无效线程（主内核线程/ring3 宿主 tid 为 0），`NtTerminateThread` 日志参数改用 64 位输出，避免 kprintf 取参错位。

### 3. Mutant 线程退出自动 abandoned
- `src/kernel_net_events.c/.h`：新增 `nt10_kobj_abandon_thread(u32 tid)`，扫描 Mutant 对象，若 `owner_tid==tid` 则清除所有权、置 `abandoned=1`、唤醒单对象与多对象等待者；下一个等待者得到 `STATUS_ABANDONED_WAIT_0 (0x80)` 并取得所有权。
- `src/syscall.c`：`sys_terminate_process` 起始调用 `nt10_kobj_abandon_thread(sched_current_tid())`；新增 `NtTerminateThread`（0x53）处理，退出当前线程（NT10 用户态当前单线程/进程，自终止时走进程退出路径）。
- 未修改只读共享文件 `src/sched.c`，钩子放在本 Agent 可写的系统调用退出路径。

### 4. 非内核对象句柄的 `NtQueryObject`
- `src/syscall.c`：`sys_query_object` 扩展为：
  - 调度器对象（Event/Semaphore/Mutant/IoCompletion）：保持原行为与 class 3 `ObjectTypesInformation`（8+4 类型共 512 字节，未改动，避免破坏既有测试）。
  - I/O 文件句柄：类型 `File`，名称取 `nt10_io_handle_query_name`（设备打开回退设备名）。
  - legacy 根文件系统句柄：类型 `File`，名称取 `fs_entry_t.name`。
  - 注册表 Key 句柄：类型 `Key`，名称取 `nt10_reg_key_full_path` 的完整路径，按 UTF-16 写出。
  - 未知句柄返回 `STATUS_INVALID_HANDLE`。
  - class 0/1/2 分别返回 `OBJECT_BASIC_INFORMATION`(56B)、`OBJECT_NAME_INFORMATION`、`OBJECT_TYPE_INFORMATION`。

### 5. Hive 自动加载与 `NtFlushKey` 持久化
- `src/reactos_ramfs.c`：新增内核内部 helper `nt10_ramfs_read_file(path,&buf,&size)` 与 `nt10_ramfs_write_file(path,data,size)`（支持在 RAMFS 根/已有目录创建可写文件，最大 64MB；树内只读节点拒绝覆盖）。
- `src/syscall.c`：
  - `nt10_set_py_files`：启动时依次尝试从 RAMFS 读取 `Windows\System32\config\SYSTEM`、`sqlmap\Windows\System32\config\SYSTEM`、`nt10_hive.sav`、`sqlmap\nt10_hive.sav`，调用 `nt10_reg_hive_load`（自动识别 Windows regf 与 NT10 NTH1）。
  - `sys_flush_key`：调用 `nt10_reg_hive_save` 序列化 NTH1，写入 RAMFS `nt10_hive.sav`，打印字节数/键值数量；失败返回错误。
- 已验证：小型 NTH1 夹具放置于树内 `sqlmap\nt10_hive.sav`，启动日志 `[reg] hive auto-load source=sqlmap\nt10_hive.sav bytes=178 status=0x0 keys=19 values=20`，`NtOpenKey` 成功；随后已移除该夹具避免污染交付树。
- 限制：NT10 目前无块设备/virtio-blk 驱动，写盘仅落在 RAMFS 内存中，重启后不保留；真实 Windows 10 SYSTEM hive（9,699,328B）的 CMLIB/regf 解析在 Round 28 宿主机验证通过，但将其加入 test tree（tree.pak 增至 25.7MB）后启动器未加载该树（日志 `tree=0x0/0`），因此真实 SYSTEM hive 的“内核启动自动加载”尚未完成整包实测。

### 6. VFAT 挂载为 D: 并接入 `NtCreateFile`
- `src/syscall.c`：
  - `nt10_set_py_files` 尝试从 RAMFS 读取 `vfat.img` / `sqlmap\vfat.img`，`nt10_vfat_mount` 成功后设为 D:（只读）。
  - `fs_lookup` 开头识别 `\??\D:\...` / `\\?\D:\...` / `D:\...`（仅 D:），调用 `nt10_vfat_open` 取文件，`nt10_vfat_read` 将内容读入堆缓冲，构造 `fs_entry_t`。
  - `fs_entry_t` / `fs_lookup_t` 增加 `heap_data` 字段，`sys_close` 关闭 legacy 句柄时释放。
  - `NtCreateFile` / `NtOpenFile` 先尝试 I/O 管理器（C: RAMFS），D: 路径落入 `fs_lookup` 的 VFAT 分支；`NtReadFile`、`NtQueryInformationFile`、`NtQueryObject` 均可工作。
- 测试夹具：`build/tool/sqlmap_root/vfat.img`（1.44MB FAT12 镜像，含 `HELLO.TXT` 内容 `hello from vfat\n`），重建 `build/tool/tree.pak` 时为 16,059,707 字节、792 个文件。

## 三、验证结果

| 验证 | 结果 | 日志 |
|---|---|---|
| 构建 | 成功（exit 0，无 error） | `logs/build_round31_final3.log` |
| M1 内核自测 | `NT10_SELFTEST_PASS`、`QEMU_M1_PASS`；自测含 Mutant abandon（日志 `[kobj] thread 5 exited: abandoned 1 mutant(s)`） | `logs/run_round31_final3_m1.out`、`logs/qemu_m1_serial.log` |
| 用户态综合测试 | **128 PASS / 0 FAIL**、`R28_KOBJ_DONE PASS`、`PYTHON_ATTEMPT_EXIT status=0`；含 5 个 IOCP 绑定/投递用例、2 个 QUERY_HANDLES 用例、3 个 NtQueryObject File/Key 用例、3 个 NtFlushKey 持久化用例（含二次覆盖写增长）、2 个 VFAT D: 用例 | `logs/run_round31_final3_user.out`、`logs/qemu_r31final3_serial.log` |
| SQLmap 回归 | 输出 `1.10.12.501#dev`、`PYTHON_ATTEMPT_EXIT status=0`、`SQLMAP_RUN_FINISHED` | `logs/run_round31_final_sqlmap.out`、`logs/qemu_r31_final_sqlmap_serial.log` |
| Edge 探针（只读观察） | 仍未启动：`msedge_elf.dll` 进入 DllMain 后 `NtTerminateProcess exit_status=13 ticks_while_CPL3=44`；Win32k/GDI/USER/CSRSS/COM/WinRT/USER32 缺口仍在（属于 DesktopUser 边界，本 Agent 不修改其文件） | `logs/run_round31_edge_probe.out`、`logs/qemu_r31_edge_serial.log` |
| Nmap 探针（只读观察） | 仍不能运行：`nmap.exe` 为 PE32 i386，`RESULT=UNSUPPORTED_MACHINE`；需要 WoW64/32 位子系统 | `logs/run_round31_nmap_probe.out`、`logs/qemu_r31_nmap_serial.log` |
| Hive 夹具自动加载 | 日志 `hive auto-load source=sqlmap\nt10_hive.sav bytes=178 status=0x0 keys=19 values=20`，`HIVE_AUTOLOAD_KEY_EXISTS` PASS（夹具已在最终交付前移除） | `logs/qemu_r31auto5_serial.log` |
| 真实 SYSTEM hive 启动测试（尝试） | `tree.pak` 25.7MB 未被启动器加载（`tree=0x0/0`），未通过；不宣称已完成 | `logs/qemu_r31realhive_serial.log` |
| `NtTerminateThread(0x53)` 用户态探针 | `NtTerminateThread` 符号解析 OK，调用 `handle=-2, exit=0` 后日志 `NtTerminateThread (#0x53): ... tid=0 abandoned=0`，`PYTHON_ATTEMPT_EXIT status=0` | `logs/run_round31_tt_probe2.out`、`logs/qemu_r31tt2_serial.log` |

## 四、当前未完成 / 仍未补齐的缺口（如实记录）

1. **lwIP IPv6**：`src/lwip/port/lwipopts.h` 保持 `LWIP_IPV6=0`；`env/build_nt10.sh` 是只读共享文件且只编译 IPv4 lwIP 源文件；`src/lwip/core/ipv6` 未导入。尝试开启后出现 `ip6addr_ntoa` 等大量未定义符号，已回退。AFD `ADDRESS_LIST_QUERY family=23` 仍返回 count=0。
2. **真实 SYSTEM hive 内核启动自动加载**：代码路径已接入 `regf` 解析；受 tree.pak/启动器大小限制，9.7MB 真实 hive 未能随测试树加载到内核；且无块设备驱动，`NtFlushKey` 只能写入 RAMFS，跨重启不持久。
3. **Edge**：仍未启动；阻塞点仍是 Win32k/GDI/USER/CSRSS/COM/WinRT/USER32 等内核/用户态大量导出与结构，需要 DesktopUser 范围继续推进。
4. **Nmap**：PE32 i386，需要 WoW64/32 位子系统，当前无。
5. **VFAT**：D: 仅支持只读文件打开/读取；尚未提供 D: 目录枚举、写文件、长文件名列举与 `NtQueryDirectoryFile` 集成。
6. **AFD QUERY_HANDLES**：返回 NT10 原生不透明句柄而非真实 TDI 句柄对象；依赖 TDI 驱动语义的调用方可能不满足。

## 五、构建产物 SHA256

- `nt10krnl.exe`：`3017c8fe042904c8a815c78b5332141f555b914e812ba05c09e8904e5bd1fe61`
- `nt10krnl.pdb`：`52c691f6b2d8dd026b2dc34c039723c1ef45b13468c8ab9f9aec5066378837e7`
- `BOOTX64.EFI`：`6ad2b48a8e4a910edb9322199006da7f24ccf11d533515a18d3528667b26acc0`
- `nt10krnl-esp.img`：`8957fc9f1b418e80a2cc3884c46b6fdd221d10a2707f3ace4d702c4a5f3cf7e2`

> 改动文件（mainline）：`src/kernel_net_events.c`、`src/kernel_net_events.h`、`src/kernel_net_afd_native.c`、`src/reactos_io_file.c`、`src/reactos_ramfs.c`、`src/syscall.c`，以及测试脚本 `build/tool/sqlmap_root/r28_kobj_test.py`、夹具 `build/tool/sqlmap_root/vfat.img`。未修改只读共享文件。
