# NT10 Round 29 交付说明（2027-01-02）：内核 Mutant 对象 + 混合多对象等待

本轮在 Round 28 的事件/信号量/regf 导出基础上，补齐 Windows 内核的 Mutant（互斥体，对应 `NtCreateMutant` 一族）对象，并让 `NtWaitForMultipleObjects` 真正支持“事件 + 信号量 + Mutant”混合等待。全部在本项目自研内核内实现，没有使用 Wine/兼容层，也没有整体搬入 ReactOS 内核。

## 新增功能

1. **内核 Mutant 对象**（`src/kernel_net_events.c/.h`）
   - 新增对象种类 `KOBJ_KIND_MUTANT`，包含所有者线程 TID、递归计数、abandoned 标记；与事件/信号量共用对象表（512 对象/1024 句柄）和 `0x90000000` 句柄区。
   - 支持匿名/命名创建、按名打开、重名冲突 `STATUS_OBJECT_NAME_COLLISION`、按名引用计数归零后消失。
   - 等待语义：无线程持有时当前线程获取并置递归计数 1；同一线程再次等待递归计数递增；其他线程占用时按 tick 让出重试；释放只有所有者线程可以执行，返回释放前的递归计数，非所有者释放返回 `STATUS_MUTANT_NOT_OWNED (0xC0000046)`。
   - 等待到被放弃的 Mutant 返回 `STATUS_ABANDONED_WAIT_0 (0x00000080)`，并自动归当前线程所有（abandoned 字段已实现语义，自动置位入口见“剩余缺口”）。
   - 查询接口：class 0 返回 `MUTANT_BASIC_INFORMATION`（当前递归计数、是否当前线程拥有、是否 abandoned）；class 1 返回拥有者 CLIENT_ID。

2. **系统调用接入**（`src/syscall.c`）
   - `NtCreateMutant (0xb4)`、`NtOpenMutant (0x125)`、`NtReleaseMutant (0x20)`、`NtQueryMutant (0x156)`。
   - 均经过用户指针校验；命名对象从 `OBJECT_ATTRIBUTES` 读取 `UNICODE_STRING`。

3. **混合多对象等待**（`nt10_kobj_wait_multi`）
   - `NtWaitForMultipleObjects (0x5b)` 的数组可混用事件、信号量、Mutant，wait-any 与 wait-all 均支持。
   - wait-any 返回首个可获取对象的下标；wait-all 先确认全部就绪再逐个获取，不会出现“部分获取后半途卡住却已消耗信号量”的情况。
   - 超时返回 `0x102`；wait-any 获取到 abandoned Mutant 时返回 `下标 + 0x80`。
   - 单个对象等待 `NtWaitForSingleObject` 也按对象种类分派到事件/信号量/Mutant。

## 验证结果

- 构建：`bash env/build_nt10.sh` 成功，日志 `logs/build_round29_mut2.log`。
- 内核自测（QEMU M1）：`logs/run_round29_m1b.out` 为 `failures=0`、`NT10_SELFTEST_PASS`、`QEMU_M1_PASS`；串口日志 `logs/qemu_m1_serial.log` 中 `kernel handle dispatcher events + semaphores + mutants ... : PASS`。
- 用户态集成测试（Python ctypes 走真实 ntdll 导出，QEMU）：`logs/qemu_r29mut3_serial.log`，**62 项 PASS、0 项 FAIL**，末尾 `R28_KOBJ_DONE PASS`、`PYTHON_ATTEMPT_EXIT status=0`。
  - 新增 Mutant 项：创建、获取、递归获取、释放返回旧递归值 2→1、未拥有释放 `0xc0000046`、查询 BASIC、命名创建/打开/关闭后消失 `0xc0000034`。
  - 新增混合等待项：`WAIT_ANY_MIXED_SEM_INDEX1`、`WAIT_ANY_MIXED_MUTANT_INDEX2`、`WAIT_ALL_MIXED_TIMEOUT=0x102`、`WAIT_ANY_MIXED_EVENT_INDEX0`、`WAIT_ALL_MIXED_SUCCESS`、`WAIT_ALL_MIXED_CONSUMED_SEM`、`WAIT_ALL_MIXED_ACQUIRED_MUTANT` 全部 PASS。
  - Round 28 事件/信号量/AFD 事件唤醒/AFD 地址表回归项继续全部 PASS（`AFD_ADDRESS_LIST_QUERY`、`AFD_ADDRESS_LIST_IPV4` 等）。

## 本轮产物与 SHA256

- `dist/nt10krnl.exe` 1,216,144 字节：`ba50e0279105bcbbdc5ba654ad8aa20a9f29f53b3470863b07b10a1751613129`
- `dist/nt10krnl.pdb`：`1edddc0d82a5ea45a8e1aa4960c0760de67a066e3adb4028d45113e1d2d5b6ce`
- `dist/BOOTX64.EFI`：`1c18dfea38f8dc5dd17e309c3f9c380238edfa8e79a5f92a84f0bfe5d2e3e737`
- `dist/nt10krnl-esp.img`：`75a7a1b70ae5f7b7224e383138681173a36c4a78eaee1ae94b68cc1f2bd92e41`（本地测试镜像，未纳入 git 文件列表）
- 修改源码：`src/kernel_net_events.c`、`src/kernel_net_events.h`、`src/syscall.c`
- 测试脚本：`build/tool/sqlmap_root/r28_kobj_test.py`（构建测试目录，不入 git）

## 仍存在的缺口（如实记录）

- **Mutant 线程退出自动 abandoned 未接线**：`src/sched.c` 属于共享/只读文件，本 Agent 不修改，因此目前 `abandoned` 字段和 `0x80` 返回路径已实现，但没有在线程退出时自动把其持有的 Mutant 置为 abandoned 的钩子。后续需由调度器维护者加一个退出回调，或开放 `sched.c` 写权限后调用 `nt10_kobj_*` 钩子。
- 信号量等待仍是 tick 轮询让出（不是等待队列阻塞唤醒）；功能正确但延迟粒度是系统 tick。
- `NtWaitForMultipleObjects` 混合等待已通过用户态验证；APC 可警报等待、超时原子性细节未实现。
- AFD：`AFD_QUERY_HANDLES`、连接类 TDI blob 仍返回 `STATUS_NOT_SUPPORTED`；lwIP 编为 IPv4-only，IPv6 地址表为空。
- 真实 SYSTEM hive 目前只完成宿主机导出/回读验证，尚未接入内核启动自动加载或 `NtFlushKey` 持久化；VFAT 仍是只读内存解析器，未挂 VFS/`NtCreateFile`。
- Microsoft Edge 仍无法启动（缺 Win32k/GDI/USER/CSRSS/COM/WinRT 等桌面/用户态子系统，属 DesktopUser 范围）；Nmap 官方包是 PE32 i386，NT10 无 WoW64，固定返回 `RESULT=UNSUPPORTED_MACHINE`。
