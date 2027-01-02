# NT10 Round 42 交付文档（2027-01-02）

主题：线程挂起/恢复（CREATE_SUSPENDED、NtSuspendThread、NtResumeThread）、ThreadAmILastThread 修正、NtQuerySystemInformation(SystemProcessorInformation) 补齐使 GetSystemInfo/ctypes CFUNCTYPE 回调可用

## 一、本轮结果（直白版）

1. **线程挂起/恢复补齐**：
   - `NtCreateThreadEx` 支持 `CREATE_SUSPENDED (flags & 1)`：新线程创建后进入 `THREAD_SUSPENDED` 状态、suspend_count=1，不会被调度器选中；调用 `NtResumeThread` 清零挂起计数后才开始执行。
   - 新增 `NtResumeThread (0x52)`、`NtSuspendThread (0x1bd)`：返回 PreviousSuspendCount，支持挂起/恢复其他线程，也支持线程在 ctypes 回调里对自己调用 `NtSuspendThread(GetCurrentThread(), ...)` 后在调度器里真实阻塞，直到另一线程 `NtResumeThread` 唤醒。
   - 探针 `r42_suspend_probe.py`：`NtCreateThreadEx(suspended)` 后等待退出事件 10ms 返回 `STATUS_TIMEOUT(0x102)`（证明挂起线程未运行）；`NtResumeThread` 返回 prev=1；恢复后等待事件成功（0）；`RESULT WAIT_WHILE_SUSPENDED PASS`、`RESULT RESUME_THREAD PASS`，`PYTHON_ATTEMPT_EXIT status=0`。
   - 探针 `r42_selfsusp_probe.py`：经 `NtCreateThreadEx` 创建的线程进入 Python `CFUNCTYPE` 回调后自挂起，主线程等待超时（0x102），`NtResumeThread` prev=1 后回调恢复并正常退出（`STATE_FINAL {'entered':1,'st':0,'prev':0,'resumed':1}`），`RESULT SELF_SUSPEND PASS`，exit 0。
2. **ThreadAmILastThread (NtQueryInformationThread class 0x0c) 修正**：
   - 上轮写入 1 字节 BOOLEAN 但仍按所有调度槽（含内核工作线程）计数，导致有 1 个工作线程时仍返回 TRUE，触发 ntdll 在非最后线程退出时误走 `NtTerminateProcess`。
   - 本轮改为只统计 `is_user_thread` 的真实进程线程（包括 tid 0 主线程）：`AM_LAST_MAIN_INITIAL -> (0,1,1)`（仅主线程 TRUE）、`AM_LAST_WITH_WORKER -> (0,0,1)`（有工作线程 FALSE）、`AM_LAST_AFTER_EXIT -> (0,1,1)`（工作线程退出后 TRUE）。
3. **GetSystemInfo / ctypes 回调修复**：
   - 现象：`ctypes.CFUNCTYPE(worker)` 抛 `MemoryError`；探测发现 `GetSystemInfo` 返回全 0（page=0、gran=0、min/max=0），libffi/libffi-8.dll 的 `ffi_closure_alloc` 依赖 GetSystemInfo 返回值，得到 0 后分配闭包失败。
   - RE/日志定位：`GetSystemInfo` 路径调用 `NtQuerySystemInformation(class=1 SystemProcessorInformation, len=0xc)`，内核未处理返回 `STATUS_NOT_IMPLEMENTED`，KernelBase 因此不填 SYSTEM_INFO。
   - 本轮实现 `NtQuerySystemInformation(1)`，返回 12 字节 `SYSTEM_PROCESSOR_INFORMATION`：ProcessorArchitecture=9 (AMD64)、ProcessorLevel=6、ProcessorRevision=0x9e0a、MaximumProcessors=1、ProcessorFeatureBits=0。实现后 `GetSystemInfo` 返回 `page=4096 gran=65536 min=0x10000 max=0x7ffffffeffff num=1`，与 `NtQuerySystemInformation(0)` 的 SystemBasicInformation 一致；`ctypes.CFUNCTYPE` 回调可正常创建并从新线程进入 Python 代码。
4. **回归**：Python 线程基础/高级/压力探针全部 PASS；支持面 21/21 PASS；sqlmap `--version` 经包装仍输出 `1.10.12.501#dev`、exit 0。
5. **Edge/Nmap**：GetSystemInfo 修复后重跑 Edge 探针仍 `exit_status=13`（wWinMain 入口返回 13 的分支未变，msedge.dll 未加载）；Nmap 仍为 PE32 i386/WoW64 缺失，无法运行。

## 二、本轮内核修改

1. **线程挂起状态与计数**（`src/sched.c`、`src/nt10.h`）
   - 新增 `THREAD_SUSPENDED 7`；`nt10_thread_t` 新增 `suspend_count`（及对齐填充）。
   - `sched_create_user_thread(..., int start_suspended)` 新参数：`start_suspended` 时初始状态直接设为 `THREAD_SUSPENDED`、`suspend_count=1`；日志追加 `(suspended)`。
   - 新增 `sched_suspend_thread_by_tid(tid, *prev)`：校验非 FREE/ZOMBIE/idle；返回旧计数；计数 0→1 时，若目标为当前线程则置 SUSPENDED 并调用 `sched_schedule_locked()` 阻塞在调度器内，若目标为 READY 则改 SUSPENDED（阻塞/睡眠中的线程保持等待，唤醒时再按挂起计数处理）。
   - 新增 `sched_resume_thread_by_tid(tid, *prev)`：计数>0 时减 1，减到 0 且状态 SUSPENDED 时置 READY 并分配 ready_seq。
   - 新增 `make_ready_locked(t)`：唤醒路径统一使用，suspend_count>0 时置 SUSPENDED 而非 READY；应用于 `wake_sleepers_locked`（sleep 到期、wait 超时）、`sched_wake_waiters_locked`、`thread_exit` 唤醒 joiner。
   - `sched_user_thread_count()` 循环从 0 开始并过滤 `!is_user_thread`（包含主线程 tid 0，排除 idle 与内核工作线程），供 ThreadAmILastThread 使用。
2. **系统调用接入**（`src/syscall.c`）
   - `sys_create_thread_ex` 调用 `sched_create_user_thread(..., (flags & 1ULL) ? 1 : 0)`。
   - 新增 `sys_resume_thread` / `sys_suspend_thread`（`resolve_thread_handle` 解析线程句柄/tid/当前伪句柄，写回 PreviousSuspendCount，返回 `STATUS_INVALID_HANDLE` / `STATUS_ACCESS_VIOLATION` 对应错误）；`KiSystemService` 增加 `case 0x52`（NtResumeThread）、`case 0x1bd`（NtSuspendThread，按本机 ntdll 实测 syscall stub `4c8bd1b8bd010000`）。
   - `sys_query_information_thread` class 0x0c 使用 `sched_user_thread_count()<=1` 写 1 字节 BOOLEAN。
   - `sys_query_system_information` 新增 `cls==1` 分支，返回 12 字节 `SYSTEM_PROCESSOR_INFORMATION`，长度不足返回 `STATUS_INFO_LENGTH_MISMATCH` 并写回所需长度 0x0c。
3. **新增探针（build/tool，未入 Git）**
   - `r42_suspend_probe.py`：ctypes 调 ntdll `NtCreateThreadEx/NtResumeThread/NtWaitForSingleObject/NtQueryInformationThread`，验证 CREATE_SUSPENDED、ResumeThread、ThreadAmILastThread 三态、ThreadBasicInformation。
   - `r42_selfsusp_probe.py`：ctypes `CFUNCTYPE` 回调线程自挂起 + 主线程恢复。
   - `r42_va_probe.py`：`VirtualAlloc` 组合/保留/提交各类型与 `GetSystemInfo`、`NtQuerySystemInformation(0/1)` 字段核对。

## 三、验证

- 线程挂起/恢复：`logs/qemu_r42susp4_serial.log` / `logs/run_round42_r42susp4.out`：`RESULT WAIT_WHILE_SUSPENDED PASS`、`RESULT RESUME_THREAD PASS`、AM_LAST 三态 `(0,1,1)/(0,0,1)/(0,1,1)`、`PYTHON_ATTEMPT_EXIT status=0`。
- 自挂起/ctypes 回调：`logs/qemu_r42selfs3_serial.log` / `logs/run_round42_r42selfs3.out`：`RESULT SELF_SUSPEND PASS`、`CREATE status=0x0`、`STATE_FINAL {'entered': 1, 'st': 0, 'prev': 0, 'resumed': 1}`、exit 0。
- GetSystemInfo：`logs/qemu_r42va3_serial.log`：`GSI page=4096 gran=65536 min=0x10000 max=0x7ffffffeffff num=1`，与 NtQuerySystemInformation(0) 完全一致，exit 0。
- 线程基础探针：`logs/qemu_r41thread16b_serial.log`：`THREAD_BASIC -> ([('id', 21, 512)], False, 512)`、`THREAD_MANY -> ([(0,4950),(1,4950),(2,4950)],[False,False,False])`、`THREAD_EVENT -> ([True],False)`、`THREAD_PROBE_DONE`，exit 0。
- Python 支持面：`logs/qemu_r41pysupp4_serial.log`：21 个 `PY_*` PASS，`R40_PY_SUPPORT_DONE PASS`，`PYTHON_ATTEMPT_EXIT status=0`。
- 高级线程：`logs/qemu_r41adv3_serial.log`：ADV_QUEUE `([0,1,2],False,False)`、ADV_LOCAL `('main',['worker'],False)`、ADV_SEM `(2,[False,False,False,False])`、ADV_COND `False`、ADV_POOL `[0,1,4,9,16,25]`，`THREAD_ADV_DONE`，exit 0。
- 压力线程：`logs/qemu_r41stress2_serial.log`：`PASS STRESS_SEQ -> 20`、`PASS STRESS_CONC -> (8,0)`、`THREAD_STRESS_DONE`，exit 0。
- sqlmap 版本：`logs/qemu_r42sqlmap1_serial.log`：输出 `1.10.12.501#dev`、exit 0。
- Edge：`logs/run_round42_edge1.out` / `logs/qemu_edge_serial.log`：`GetSystemInfo` 修复后仍 `NtTerminateProcess exit_status=13, ticks_while_CPL3=46`，无新变化。
- Nmap：无改动，仍 `UNSUPPORTED_MACHINE`（PE32 i386）。

## 四、构建产物与哈希

- `dist/nt10krnl.exe` SHA256 `c41039be11ee3e1c82d8f58edf0749ecc624c1deccc8f7e310eab08bc5847e54`
- `dist/nt10krnl.pdb` SHA256 `0d82bcaecf7fb28f743aa26b92fad9cb45d6da3e3c3e7d2be73314b64ab6c00b`
- `dist/BOOTX64.EFI` SHA256 `161431774116494e396b9754217656270499dfc589fe30ee910a254588908367`
- `dist/nt10krnl-esp.img` SHA256 `5eab180e63045928821fff999a08753ef5e425c42fa259c00280976797201152`（按 .gitignore 不入库）

## 五、尚未完成的缺口（交付前复查）

1. **TLS vector 释放**：线程退出时 ntdll `RtlpFreeThreadTlsVector` 路径仍由 `ntdll+0x17660` NOP 绕过，线程 TLS 页不回收（大量创建/退出线程会泄漏 TLS 页）。
2. **定时器边角**：`NtSetTimer2` / `NtCancelTimer2` 未实现；定时器 APC 完成回调未接入；`NtQueryTimer` 仅返回基本状态。
3. **线程内核对象语义**：NtCreateThreadEx 返回的句柄仍是退出事件 kobj 句柄（与退出等待复用同一 handle），不是独立线程对象；g_tentries 固定 64 项；未压测线程句柄重复打开/关闭/等待的组合语义。
4. **挂起计数覆盖范围**：已覆盖 READY/RUNNING、自挂起及 sleep/wait/joiner 唤醒路径；未对阻塞在 I/O（文件/AFD 异步）中的线程单独验证；CREATE_SUSPENDED 线程的栈/TEB/TLS 资源在未恢复即终止时未做回收压测。
5. **Python/sqlmap**：`ctypes.CFUNCTYPE` 回调已可用；直接 `python.exe C:\sqlmap\sqlmap.py --version` 仍受嵌入版 `python312._pth` 隔离模式影响（sys.path 仅含 zip 与 exe 目录），需用 `-c` 包装加 `sys.path`；`ps.c` 当前目录仍硬编码 `C:\Python312`。
6. **Edge**：`msedge.exe!wWinMain` 返回 13 的具体业务分支未继续追；`msedge.dll`（约 365MB）未加载，仍受 64MB `pe_load_image`、256MB 用户池、32MB `modules.pak`、128MB ESP、768MB QEMU 内存限制；Win32k/GDI/USER/CSRSS/COM/WinRT/USER32 大量导出缺失。
7. **Nmap**：仍为 PE32 i386，缺 WoW64/32 位 ntdll/kernel32/WS2_32 等，不能运行。
8. **ReactOS 领先部分**：本轮未新增整库迁移；沿用已有 ReactOS registry/VFAT/I/O/对象模块；线程挂起/系统信息改动为自研内核实现并用真实 ntdll 系统调用号验证。
