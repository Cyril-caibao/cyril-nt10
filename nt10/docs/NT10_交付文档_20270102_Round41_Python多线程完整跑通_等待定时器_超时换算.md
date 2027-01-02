# NT10 Round 41 交付文档（2027-01-02）

主题：原版 Python 3.12 多线程端到端跑通（创建/调度/阻塞等待/退出清理），等待定时器对象与系统调用补齐，100ns→PIT tick 超时换算修正，线程退出假堆损坏修复，Edge 入口 exit 13 的 RE 定位

## 一、本轮结果（直白版）

1. **Python 多线程已经从“只能创建线程”推进到“完整跑通”**：
   - `r41_thread_probe.py`：`THREAD_BASIC`、`THREAD_MANY`、`THREAD_EVENT` 全部 PASS，最后 `PYTHON_ATTEMPT_EXIT status=0`。
   - 上一轮支持面探针 `r40_py_support_test.py`：**21/21 项 PASS**（Round40 为 20 PASS / 1 FAIL，唯一失败项 `PY_THREADING` 本轮已通过，结果为 `([('t', 7, True)], 1)`）。
   - 新增高级线程探针 `r41_thread_adv.py`：`ADV_QUEUE`（queue.Queue 生产者/消费者）、`ADV_LOCAL`（threading.local 线程隔离）、`ADV_SEM`（Semaphore 并发上限=2）、`ADV_COND`（Condition.wait/notify_all）、`ADV_POOL`（concurrent.futures.ThreadPoolExecutor 映射 `[0,1,4,9,16,25]`）全部 PASS，`THREAD_ADV_DONE`，exit 0。
   - 新增线程压力探针 `r41_thread_stress.py`：20 个顺序创建/join 的线程（验证调度槽复用）和 8 个并发线程全部 PASS，`THREAD_STRESS_DONE`，exit 0。
2. **等待定时器对象**：新增内核 `KOBJ_KIND_TIMER` 及 `NtCreateTimer`/`NtSetTimer`/`NtSetTimerEx`/`NtCancelTimer`/`NtQueryTimer`，`time.sleep()` 里的 `CreateWaitableTimerExW` 不再报 `STATUS_NOT_IMPLEMENTED`。
3. **超时换算修正**：100ns 单位到 100Hz PIT tick 的换算统一按 `KeQueryTimeIncrement()`（100000）计算，`join(timeout=5)`、`time.sleep(0.05)` 等不再被放大 10 倍。
4. **线程退出误报 `STATUS_HEAP_CORRUPTION` 修复**：RE 定位到 ntdll 退出路径的 ProcessCookie 堆校验分支，补齐 loader 初始化标志/初始线程 ID/ProcessCookie 缓存后，工作线程正常退出，不再触发假堆损坏和 `WerReportExceptionWorker` 崩溃链。
5. **Edge**：本轮此前带入的 shell32 `CommandLineToArgvW`、downlevel-shell32 API 集解析、`bcryptprimitives!ProcessPrng` 桩让 Edge 走到 `msedge_elf.dll` DllMain 与 `msedge.exe` 入口；本次用 RE 定位 `msedge.exe` 最终 `exit_status=13` 来自 CRT `__scrt_common_main_seh` 调用 `wWinMain` 后返回 13（不是崩溃，也不是之前猜测的 basename 检查），Edge 仍不能启动。
6. **Nmap**：仍未推进；`nmap.exe` 是 PE32 i386（machine 0x14c），NT10 尚无 WoW64/32 位 ntdll/kernel32，实测仍为 `RESULT=UNSUPPORTED_MACHINE`。

## 二、本轮内核修改

1. **用户线程创建/调度/退出**（`src/sched.c`、`src/arch.S`、`src/syscall.c`、`src/nt10.h`）
   - `NtCreateThreadEx (0xc2)`：分配用户栈（默认 64 页/256KB，按调用方栈上 stack_size 调整 16~256 页）、TEB、退出事件 handle，`ps_init_new_thread_teb` 初始化新线程 TEB/TLS，`sched_create_user_thread` 建线程控制块并加入 READY 队列。
   - 多 ring3 线程切换：每线程内核栈、用户上下文（rip/rsp/rflags/teb）、FXSAVE/FXRSTOR 保存恢复、每线程 `IA32_GS_BASE`（TEB）切换；`arch.S` 进入用户线程前先装载 `ds/es/fs/gs=0x1B` 再写 GS_BASE。
   - `NtTerminateThread (0x53)`：当前线程走 `sched_exit_current_thread`，其他线程标记 ZOMBIE、发退出事件并唤醒 joiner；用户线程调度槽在切走后变 FREE 供复用（顺序 20 线程验证通过）。
   - `NtQueryInformationThread (0x25)`：ThreadBasicInformation(0) 返回 TEB/ProcessId/ThreadId/Affinity/Priority；本轮修正 class 0x0c 为 **ThreadAmILastThread**（返回 1 字节 BOOLEAN，按 `sched_user_thread_count()` 判断是否仅剩 1 个线程）；保留 0x02/0x03/0x04/0x07/0x11/0x2a 分支。
   - `NtAlertThreadByThreadId (0x70)`、`NtWaitForAlertByThreadId (0x1d1)`：对接 Python 的 WaitOnAddress/alert 等待路径。
2. **等待定时器（KOBJ_KIND_TIMER）**（`src/kernel_net_events.c`、`src/kernel_net_events.h`、`src/syscall.c`）
   - `nt10_kobj` 增加 `timer_due_tick/timer_period_ms/timer_armed`；新增 `nt10_kobj_create_timer/set_timer/cancel_timer/query_timer/timer_tick`。
   - 定时器对象底层用 `KeInitializeEvent(o, timer_type, 0)` 兼容 KEVENT 头部，等待路径把 TIMER 当 EVENT 等待；`NtSetTimer` 支持相对(负 due)/绝对(正 FILETIME)到期时间、周期(ms)、立即触发(0)和 PreviousState 写回；`NtSetTimerEx` 支持 TimerSetCoalescableWin32TimerWithSet(0) 等 class 的到期时间+周期解析。
   - `sched_tick()` 顶部调用 `nt10_kobj_timer_tick(g_ticks)`，到期时触发事件并唤醒 scheduler waiters / 多个对象的等待者，周期定时器自动重装。
3. **超时换算统一**（`src/kernel_net_events.c`、`src/compat_ke.c`）
   - 新增 `kobj_rel_to_ticks()`：按 `KeQueryTimeIncrement()`（`10000000/g_timer_hz`）把 100ns 相对时间换算成 PIT ticks。
   - `kobj_wait_sem/kobj_wait_mutant/nt10_kobj_wait_multi/nt10_kobj_remove_io_completion` 的 `/10000` 改为 `kobj_rel_to_ticks`。
   - `compat_ke.c` 的 `KeWaitForSingleObject`/`KeWaitForMultipleObjects` 内部等待换算由写死 `/10000` 改为 `inc=KeQueryTimeIncrement(); ticks=(v+inc-1)/inc`，修复 100Hz 下 0.5s 变 5s 的 10 倍超时。
4. **线程退出假堆损坏修复**（`src/ps.c`）
   - 通过 syscall 调试追踪 tid5 退出：`RtlExitUserThread`→`LdrShutdownThread`→ntdll+0x10aee8 的 ProcessCookie 校验失败→`jmp 0xff37c` 抛 `0xC0000374`→`WerReportExceptionWorker`→`NtTerminateProcess(0xC0000374)`。
   - 根因：`ntdll+0x108180` 检查 `byte [ntdll+0x16c508]`，为 0 时拿 `NtQueryInformationProcess(ProcessCookie=0x24)` 经 `0x108108` 变换后的值与 `[ntdll+0x16d204]` 比较；此前 `0x16c508` 被固定写 0、`0x16d204` 未初始化（镜像默认值不是变换值），正常线程退出被误判堆损坏。
   - 修复：`wr8(ntdll+0x16c508, 1)`、`wr64(ntdll+0x16c510, 0x104)`、`wr32(ntdll+0x16d204, 0x2A54701B)`；`NtQueryInformationProcess(0x24)` 继续返回 cookie `0x5A17C0DE`。
5. **此前保留并随本轮提交的线程/TEB 修复**（`src/ps.c`、`src/arch.S`、`src/nt10.h`）
   - ntdll 0x16c4c0/c4/d0/e0/f0 等 TLS/loader 表初始化、TEB+0x290 ActivationContextStack LIST_ENTRY 自链；`ntdll+0x17660` 5 字节 NOP 绕过 `RtlpFreeThreadTlsVector` 直接调用（线程退出时避免访问未初始化 TLS vector 释放路径）。
   - 主线程 user_tid=0x104，新线程 user_tid 从 0x200 递增；主 TEB 0x7ffde000，PEB 0x7ffc0000，KUSER 0x7ffe0000。
6. **Edge 早期支持改动（本轮提交一并带上）**（`env/build_stub_dlls.py`、`src/pe.c`）
   - `shell32.dll` 增加真正的 `CommandLineToArgvW` 实现（基于 kernel32 `GetCommandLineW` + `LocalAlloc`，支持引号和反斜杠转义）；`bcryptprimitives.dll` 保留 `ProcessPrng` 真实 PRNG 桩。
   - `pe.c`：`api-ms-win-downlevel-shell32-*` 映射到 `shell32.dll`，动态 `LoadLibraryW` 对 API-set 别名递归查找/动态加载宿主模块（如 downlevel-shell32 → shell32，shell32 已映射于 0x201a00000）。
7. **调试日志清理**（`src/syscall.c`、`src/sched.c`）
   - 去掉临时 `[call]` 逐 syscall 调试块、`[wait]` 和 `[sched] block` 调试打印；保留原有 `[sys-trace]` 与 kobj 状态日志。

## 三、验证

- 线程探针：`logs/qemu_r41thread17_serial.log` / `logs/run_round41_thread17.out`：`PASS THREAD_BASIC / THREAD_MANY / THREAD_EVENT`，`THREAD_PROBE_DONE`，`PYTHON_ATTEMPT_EXIT status=0`。
- Python 支持面：`logs/qemu_r41_pysupport3_serial.log` / `logs/run_round41_pysupport3.out`：21 个 PY_* 全部 PASS（含 `PY_THREADING -> ([('t', 7, True)], 1)`），`R40_PY_SUPPORT_DONE PASS`，exit 0。
- 高级线程：`logs/qemu_r41adv2_serial.log` / `logs/run_round41_adv2.out`：ADV_QUEUE `([0,1,2],False,False)`、ADV_LOCAL `('main',['worker'],False)`、ADV_SEM `(2,[False,False,False,False])`、ADV_COND `False`、ADV_POOL `[0,1,4,9,16,25]` 全部 PASS，`THREAD_ADV_DONE`，exit 0。
- 线程压力：`logs/qemu_r41stress1_serial.log` / `logs/run_round41_stress1.out`：`PASS STRESS_SEQ -> 20`、`PASS STRESS_CONC -> (8, 0)`，`THREAD_STRESS_DONE`，exit 0。
- sqlmap 版本：`logs/qemu_r41_sqlmapver2_serial.log`：`python.exe -c "...sys.path.insert(0, r'C:\sqlmap'); exec(...sqlmap.py...)"` 输出 `1.10.12.501#dev`，exit 0（直接 `python.exe C:\sqlmap\sqlmap.py --version` 仍因 `python312._pth` 隔离模式 sys.path 不含脚本目录而报 missing modules，本轮未改 ps.c 的 cwd/sys.path 行为）。
- Edge：`logs/qemu_edge_serial.log`（前次探针）`[python] post-init msedge_elf.dll: DllMain @0x20122cf20`，最终 `NtTerminateProcess exit_status=13`；本轮静态反汇编 `msedge.exe`：`0x1400e9640` 为 `__scrt_common_main_seh`，`0x140076efa` 为 `wWinMain`，`0x1400e9744 call 0x140076efa` 返回 eax=13 后走 CRT exit(13)，结论为 `wWinMain` 直接返回 13。
- Nmap：`build/tool/nmap.exe` 仍为 PE32 i386（machine 0x14c），历史 QEMU 结果 `RESULT=UNSUPPORTED_MACHINE`，本轮无改动。

## 四、构建产物与哈希

- `dist/nt10krnl.exe` SHA256 `0d0f8ddd129ed5a652c20f3e9e6851c44b089af387147f5e26686b497d76c3d9`
- `dist/nt10krnl.pdb` SHA256 `dada1839ec0cd832b81adc8584678c49034e26af0fcb0091cc7d095741e63197`
- `dist/BOOTX64.EFI` SHA256 `37b36d0df5179db6e8ec5f9e2cd0679d8469253857dce1a4afad7b33778c5377`
- `dist/nt10krnl-esp.img` SHA256 `9d3375e28f6a1c5fdc1f446cf0b8587080c76799a03670ae87d610b64552d6ec`（镜像文件按仓库 .gitignore 不入库）

## 五、尚未完成的缺口（交付前复查）

1. **TLS vector 释放绕过**：`RtlExitUserThread` 中的 `ntdll+0x704b8` TLS vector 释放仍用 `ntdll+0x17660` 5 字节 NOP 绕过，每线程 TLS 页暂不回收（长期大量创建/退出线程会泄漏 TLS 页）。
2. **线程创建/退出边界**：`NtCreateThreadEx` 的 `CREATE_SUSPENDED (flags&1)` 尚未实现（未做挂起态与 `NtResumeThread`）；线程控制块槽位 2..15 之外无更细的句柄/退出事件生命周期回收；线程句柄表固定 64 项。
3. **等待定时器边界**：`NtSetTimer2/NtCancelTimer2` 未实现；APC 队列尚未接入定时器完成回调（当前 `apc` 参数忽略）；`NtQueryTimer` 仅返回基本状态。
4. **Python/sqlmap**：直接 `python.exe C:\sqlmap\sqlmap.py` 受嵌入版 `_pth` 隔离影响找不到 `lib` 模块（用 `-c` 包装显式加 `sys.path` 可运行）；`ps.c` 当前目录仍硬编码 `C:\Python312`，未验证 `os.chdir` 后子进程 cwd 继承。
5. **Edge**：`wWinMain` 返回 13 的深层业务原因尚未继续追（需继续 RE `msedge.exe+0x76efa` 入口至 return 13 的分支），且 `msedge.dll`（约 365MB）未被加载；`pe_load_image` 64MB 上限、`vmm_user_alloc_pages` 用户池 256MB 上限、`modules.pak` 32MB loader 上限、128MB ESP 与 768MB QEMU 内存仍是硬限制；Win32k/GDI/USER/CSRSS/COM/WinRT/USER32 大量导出缺失。
6. **Nmap**：仍为 PE32 i386，缺 WoW64/32 位 ntdll/kernel32/WS2_32 等，不能运行；需单独推进 32 位子系统。
7. **ReactOS 领先部分**：本轮未新增整库迁移；已有 ReactOS registry/VFAT/I/O/对象模块继续复用，本轮改动集中在自研内核线程/定时器/超时/ntdll 兼容层。
