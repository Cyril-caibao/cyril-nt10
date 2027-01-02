# NT10 Round 40 交付文档（2027-01-02）

主题：原版 Python 3.12 时间/压缩/主机名/SSL 支持修复，Edge 动态 API 集解析，内核内存分配粒度修复

## 一、本轮结果（直白版）

原版 `C:\Python312\python.exe` 支持面探针 `r40_py_support_test.py` 从 Round39 之后继续推进，最终为 **20 PASS / 1 FAIL**：

- 通过：PY_INFO、PY_ARGV、PY_ENV、PY_CWD_CHDIR、PY_TIME、PY_DATETIME、PY_PATHLIB、PY_GLOB_SHRMTREE、PY_UNICODE_LFN、PY_ZIPFILE、PY_HASHLIB、PY_JSON_RE_DECIMAL、PY_CODECS、PY_COMPRESS（zlib/gzip/bz2）、PY_SQLITE、PY_SSL_SOCKET、PY_SOCKETPAIR_SELECT、PY_CTYPES_WINDLL、PY_TEMPFILE、PY_OS_MISC。
- 失败：PY_THREADING，原因是 `NtCreateThreadEx`（系统调用号 `0xc2`）尚未实现；本轮尚未做多 ring3 用户线程上下文（每线程 TEB/GS、系统调用栈、FPU 保存恢复、用户线程调度）。

## 二、本轮内核修改

1. **KUSER_SHARED_DATA 时间与系统时间修复**（`src/ps.c`、`src/arch.c`、`src/compat_ke.c`、`src/syscall.c`）
   - 通过 RE 确认 KernelBase `GetSystemTimeAsFileTime` 直接读 KUSER `0x7FFE0014` 的 FILETIME，`GetSystemTimePreciseAsFileTime`/`RtlGetSystemTimePrecise` 读 `0x340..0x369` QPC 校准字段，`GetTickCount64` 读 `0x7FFE0320`。
   - KUSER 初始化改为 2027-01-02 00:00:00 UTC 的绝对 FILETIME `0x01DD9A4C35B18000` + `g_ticks*100000`，补齐 InterruptTime、TickCountQuad、QPC seqlock/快照/倍率/shift。
   - 新增 `ps_kuser_tick_update()`，在每次 PIT IRQ0 更新以上字段；KUSER 页改为 RW+NX 并加 ready 门控；`KeQuerySystemTime`、`NtQuerySystemTime` 同步返回绝对 FILETIME。
   - 结果：`time.time()` 为 2027-01-02 正常 Unix 时间，`localtime/gmtime/datetime` 正常，zlib/gzip 不再出现 `struct.error: 'L' format requires...`。

2. **进程环境块搬到真实 ProcessHeap**（Round40 前置修复，`src/syscall.c`）
   - ring3 bootstrap stub 调用 ntdll `RtlAllocateHeap` 分配新环境块，`rep movsb` 复制原环境，再写回 `ProcessParameters+0x80`，消除旧 `0xC0000374 STATUS_HEAP_CORRUPTION`；`SetEnvironmentVariableW`、`os.chdir` 正常。

3. **RtlAllocateHeap 大块分配失败修复（bz2 8MB malloc）**（`src/syscall.c`）
   - RE 定位到原版 ntdll 大块路径调用 `NtAllocateVirtualMemory` 时出现 `AllocationType=0x1000 (MEM_COMMIT)` 且 `BaseAddress=0`；原实现对此直接返回 `STATUS_INVALID_PARAMETER`。
   - 改为 `MEM_COMMIT && BaseAddress==0` 走 combined reserve+commit 新区域路径；`bz2.BZ2Compressor(9)` 正常，PY_COMPRESS 的 zlib/gzip/bz2 全部通过。

4. **分配粒度 64 KiB 与内核固定映射兼容修复**（`src/mm.c`、`src/syscall.c`）
   - Windows 用户虚拟地址分配粒度为 64 KiB。`vmm_user_alloc_pages(hint==0)` 改为返回 64 KiB 对齐地址，`NtAllocateVirtualMemory` 的保留/组合路径 hint 向下对齐 64 KiB。
   - 首次直接对内部分配函数全部向下对齐导致 TEB `0x7ffde000` 固定映射页错位触发内核 #PF（rip `ps_init_user_environment+0xa6`）；随后改为：用户 NtAllocateVirtualMemory 路径负责 64 KiB 对齐，`vmm_user_alloc_pages` 对非零固定 hint 保持页级精确映射，`hint==0` 才使用 64 KiB 粒度。
   - 修复了 ntdll RtlAllocateHeap 大块路径对返回 base 做 64 KiB 对齐拆分/释放时误释放前导页、随后访问 `base+0x24` 触发 #PF 的问题。

5. **主机名/计算机名注册表 seed 修复**（`src/reactos_registry.c`）
   - RE 确认 KernelBase `GetComputerNameExW` 先查环境变量表 `_CLUSTER_NETWORK_*`，再查 `\Registry\Machine\System\CurrentControlSet\Services\CCG`，最后对 DNS hostname 回退查 `Services\Tcpip\Parameters\Hostname`。
   - 修正 `CurrentControlSet` 层级查找（此前误在 `Session Manager\Environment` 键下找 `CurrentControlSet`），并自动创建 `CurrentControlSet\Services` 键；seed `Tcpip\Parameters` 的 `Hostname/NV Hostname/Domain/NV Domain` 与 `Control\ComputerName\ComputerName`、`ActiveComputerName`。
   - 结果：`GetComputerNameExW(ComputerNameDnsHostname)` 返回 `NT10`，`socket.gethostname()` 返回 `NT10`，PY_SSL_SOCKET 通过。

6. **动态 LoadLibraryW 的 API 集解析**（`src/pe.c`）
   - 原实现遇到 `api-ms-win-*`/`ext-ms-*` 直接返回失败。现按本内核已有 ApiSet 表/`pe_find_module` 规则解析到宿主模块句柄（如 `api-ms-win-core-*` -> `KernelBase.dll`），返回真实已加载宿主 base，而不是强制失败。
   - Edge 探针中 `api-ms-win-core-synch-l1-2-0`、`api-ms-win-core-fibers-*`、`api-ms-win-core-string/localization/datetime`、`api-ms-win-appmodel-runtime-l1-1-2` 等 `LoadLibraryW` 均解析到 KernelBase（0x200300000）。

7. **清理调试日志**（`src/syscall.c`）
   - 去掉 `[NtOpenFile]` 的 out/oa/iosb 调试字段、`[NtQueryVolumeInformationFile] ... new=%d`、`sys_terminate_process` 的 `[scan ...]` 循环以及环境块搬迁 stub 的字节数日志。

## 三、验证

- 完整 Python 支持面：`logs/qemu_r40pysupp7_serial.log`，`logs/run_round40_pysupport9.out`，20 PASS / 1 FAIL（仅 PY_THREADING）。
- bz2 专项：`logs/qemu_r40bz2d_serial.log`，`malloc(8000000)` 成功（0x50d04000），`BZ2Compressor` 成功。
- 主机名/时间专项：`logs/qemu_r40envt4_serial.log`，GetComputerNameExW type1 输出 `NT10`，socket.gethostname 输出 `NT10`。
- Edge 探针：`logs/qemu_edge_serial.log`，API 集 LoadLibraryW 已解析到 KernelBase；`msedge.exe` 入口仍以 exit_status=13 退出（`python.exe` bootstrap 记录），Edge 尚不能启动。

## 四、构建产物与哈希

- `dist/nt10krnl.exe` SHA256 `7b91bde81e04e07290e3b6946b5b41ec5702fb730891e8f7d0964f1f50ab70b5`
- `dist/nt10krnl.pdb` SHA256 `f1988d09d552a537c5b3b33a655e49c4100aec731ff421d190cbf032e0c891cb`
- `dist/BOOTX64.EFI` SHA256 `b2af2155e0e5b63e30133bade72585bda622d55ee46b37243907011f20ed328f`
- `dist/nt10krnl-esp.img` SHA256 `bba1bbfc27013113856106a6ccf54fa9ba5e1579644a0822adc51a8a2ba205d5`

## 五、尚未完成的缺口

1. **Python 线程**：`NtCreateThreadEx (0xc2)` 未实现；需要实现多 ring3 用户线程（每线程 TEB/用户栈、GS 基址切换、系统调用用户上下文与内核栈保存/恢复、FXSAVE/FXRSTOR、线程退出/句柄）以及 WaitOnAddress 相关系统调用（ntdll `NtWaitForAlertByThreadId 0x1d1`、AlertThreadByThreadId 等）。
2. **Microsoft Edge**：`msedge.exe` 入口仍 exit 13；Win32k/GDI/USER/CSRSS/COM/WinRT/USER32 大量导出与内核路径缺失；`CommandLineToArgvW` 等 shell32/API-set 宿主模块导出缺失（KernelBase 无该导出，rootfs 仅有 shell32 占位 stub 返回 0）。
3. **Nmap**：PE32 i386（machine 0x14c）仍 `UNSUPPORTED_MACHINE`，需要 WoW64/32 位子系统。
4. ReactOS 领先部分本轮未新增整库迁移；已有 ReactOS registry/VFAT/I/O/对象模块继续复用并修正。
