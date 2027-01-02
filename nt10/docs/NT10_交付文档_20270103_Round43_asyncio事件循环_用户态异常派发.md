# NT10 Round 43 交付文档（2027-01-03）

主题：原版 Python 3.12 asyncio ProactorEventLoop（IOCP + overlapped socket）跑通；用户态异常派发（CPU 异常 / __fastfail → KiUserExceptionDispatcher → RtlDispatchException / VEH/SEH → NtContinue 全上下文恢复）实现并实测；合并交接文档 HANDOFF_20270102_ROUND27_TO_SEH_AGENT

## 一、本轮结果（直白版）

1. **原版 Python 3.12 asyncio 事件循环跑通**：
   - `r43_async_probe.py` 输出 `AS_LOOP_TYPE ProactorEventLoop`、`AS_SLEEP_OK 0.06`、`AS_GATHER [10, 20, 30]`、`AS_CALL_LATER timer`、`AS_RUN_RC 7`、`ASYNC_PROBE_DONE`，退出阶段干净无异常（`PYTHON_ATTEMPT_EXIT status=0`）。
   - 关键修复链条：
     a. `C:\Python312` 目录枚举补全：`src/reactos_ramfs.c` 新增 `nt10_ramfs_refresh_rootfs()`，在 `nt10krnl.c` 设置 rootfs blob 后立即把 rootfs.pak 里的新增 .pyd/.dll 同步到 RAMFS 的 `C:\python312` 目录，枚举从 19 项变为 33 项；`_overlapped`/`_asyncio` 等可导入。
     b. `ws2_32.dll` 桩补齐 `WSAIoctl`（SIO_GET_EXTENSION_FUNCTION_POINTER 返回扩展函数指针）、`WSASend/WSASendTo/WSARecv/WSARecvFrom/WSAConnect/WSAStringToAddressW` 导出及 ordinal 500–510；修正 `WSABUF` 布局读取错误（长度在偏移 0、缓冲区指针在偏移 8），修正 `getsockopt` 把长度值当指针传导致 WSAEFAULT 的问题。
     c. `NtQuerySystemInformation` class 0x1c（SystemTimeAdjustmentInformation）返回 12 字节，使 asyncio `time.get_clock_info('monotonic')` 正常。
     d. `NtSetInformationFile` class 30/61（FileCompletionInformation/FileCompletionNotificationModes）对 ws2 小句柄（1..64）走 IOCP 绑定 `nt10_kobj_iocp_bind_file`，使 `CreateIoCompletionPort(sock_fd, iocp, 0, 0)` 成功。
     e. `WSARecv/WSASend` 传 OVERLAPPED 指针进入内核（0x1e0 op 7/8 第 5 参），无数据时返回 WSA_IO_PENDING(997) 并在内核登记 pending；`reactos_ws2_poll_pending()` 驱动 lwIP/AFD，数据可读写时写回 `OVERLAPPED.Internal=0 / InternalHigh=传输字节数` 并通过 `nt10_kobj_iocp_post_file` 投递 IOCP 完成包；`NtRemoveIoCompletion` 取出后唤醒 Proactor。
     f. 实现 `NtCancelIoFileEx (0x92)` / `NtCancelIoFile (0x5d)` 对 ws2 pending overlapped 的取消，修掉事件循环关闭阶段 `_OverlappedFuture` 取消报 WinError 1 的问题。
2. **用户态异常派发（交接文档要求）实现并实测**：
   - 新增 `src/reactos_except.c` 的 ring3 派发：CPU 异常（#PF/#UD/#BP/#GP 等）在 `arch.c` 中不再打印后停机，而是按 Windows x64 ABI 在用户栈构造 `[rsp+0x000] CONTEXT (0x4d0 字节)`、`[rsp+0x4d0..0x4f0] 0x20 填充`、`[rsp+0x4f0] EXCEPTION_RECORD`，把 RIP 指向 `ntdll!KiUserExceptionDispatcher`、RSP 指向该帧、清空通用寄存器后 iret 回到 ring3，由真实 ntdll 的 `RtlDispatchException` 执行 VEH/SEH 派发。
   - CPU 异常 CONTEXT 会 fxsave 保存真实 XMM/FPU/MXCSR 状态（不是全零）。
   - 实现 `NtRaiseException (0x167，按本机 ntdll 19045 实测 syscall 号)`：校验用户态 ExceptionRecord/ContextRecord，FirstChance=1 时构造上述用户栈帧并返回 ring3 进入 KiUserExceptionDispatcher；FirstChance=0（二次机会未处理）打印 `NT10_USER_UNHANDLED...` 后用异常码退出，不返回。
   - 实现 `NtContinue (0x43)` / `NtContinueEx (0x44)`：`sys_continue_context` 复制 CONTEXT 到内核 `g_user_ret_ctx`，`arch.S` 新增 `nt10_user_ret_restore`：恢复全部通用寄存器（RAX/RCX/RDX/RBX/RBP/RSI/RDI/R8–R15）、FXSAVE 状态（XMM/MXCSR）、RFLAGS、RSP、RIP，通过 iretq 返回 ring3（替换原先只恢复 callee-saved 的 SYSRET 路径）。
   - 实现 Windows x64 `__fastfail`（INT 29h，向量 41）：进入 ring3 时不再被 PIC IRQ 路径吞掉，而是生成 `STATUS_STACK_BUFFER_OVERRUN (0xC0000409)`、ExceptionFlags=NONCONTINUABLE、ExceptionInformation[0]=ECX 失败码，交给 KiUserExceptionDispatcher（用于 Chromium/Edge FATAL 路径）。
3. **实测探针（build/tool，未入 Git）**：
   - `r43_exc_probe.py`：VirtualAlloc 可执行页写入 `xor rax,rax; mov rax,[rax]; mov rax,rdx; ret`，注册 VEH，触发 #PF，VEH 把 ContextRecord.Rip 改到 `ret` 前并写入 `RDX=0x1122334455667788`；结果 `VEH_CALLED hit=1 ... code=0xc0000005`、`FAULT_FN_RET 1234605616436508552`（即 0x1122334455667788，证明 NtContinue 完整恢复了 RDX）、`EXC_PROBE_DONE`，exit 0。
   - `r43_raise_probe.py`：ctypes 调 kernel32!AddVectoredExceptionHandler + RaiseException(0xE0001234)，输出 `RAISE_VEH hit=1 code=0xe0001234 ...`、`RAISE_RETURNED hits=1`、`RAISE_PROBE_DONE`，exit 0（验证用户态 RtlRaiseException → RtlDispatchException → VEH → 恢复执行）。
4. **回归**：
   - `r40_py_support_test.py` 全项 PASS（`R40_PY_SUPPORT_DONE PASS`）。
   - 线程基础/高级/压力、`r42_suspend_probe.py`、`r42_selfsusp_probe.py`、`r42_va_probe.py` 全部 PASS。
   - sqlmap `--version` 经包装仍输出 `1.10.12.501#dev`。
5. **Edge / Nmap**：构建新内核后重跑 Edge 探针，仍为 `msedge_elf/msedge.dll(未加载) → msedge.exe wWinMain exit_status=13, ticks_while_CPL3=43`，未出现新的用户态异常触发；Nmap 仍为 PE32 i386 缺 WoW64，无法运行。

## 二、本轮内核修改文件

- `src/reactos_ramfs.c`、`src/reactos_io.h`、`src/nt10krnl.c`：新增 `nt10_ramfs_refresh_rootfs()` 动态同步 rootfs.pak 到 RAMFS `C:\python312` 目录。
- `src/reactos_ws2.c`：新增 overlapped pending 表与 `ws2_recv_ov/ws2_send_ov/reactos_ws2_poll_pending/reactos_ws2_cancel_ov`，op7/8 接收第 5 参 OVERLAPPED，close 取消 pending；清理之前 op21 WSAIoctl 调试与每 op `[ws2]` 日志。
- `src/syscall.c`：`NtQuerySystemInformation(0x1c)`；`NtSetInformationFile class 30/61` ws2 句柄 IOCP 绑定；`NtCancelIoFileEx(0x92)`/`NtCancelIoFile(0x5d)`；`NtRaiseException(0x167)`、`NtContinue(0x43)`、`NtContinueEx(0x44)`；`g_user_ret_pending/g_user_ret_ctx`。
- `src/reactos_except.c`、`src/reactos_unwind.h`、`src/arch.c`：ring3 异常/`__fastfail` 构造用户栈帧进入 `KiUserExceptionDispatcher`；`nt10_user_build_exception_frame`、`nt10_user_capture_fpu`。
- `src/arch.S`：syscall 返回路径新增 `nt10_user_ret_restore`，支持 NtContinue 完整 CONTEXT 恢复（GPR + FXSAVE + RFLAGS + iretq）。
- `env/build_stub_dlls.py`：WSAIoctl GUID 扩展函数指针、WSASend/WSARecv 等 10 个导出、WSABUF 偏移修正、getsockopt optlen 指针修正。
- `docs/HANDOFF_20270102_ROUND27_TO_SEH_AGENT.md`：从上游 `nt10-exc-seh-port` 交接提交 3e6085f9 同步到本分支。

## 三、验证记录（本轮日志）

- asyncio：`logs/qemu_r43final_async_serial.log`（最终构建）与 `logs/qemu_r43reg_async_serial.log`：`AS_LOOP_TYPE ProactorEventLoop`、`AS_SLEEP_OK 0.06`、`AS_GATHER [10, 20, 30]`、`AS_CALL_LATER timer`、`AS_RUN_RC 7`、`ASYNC_PROBE_DONE`。
- 异常派发：#PF + VEH + RDX 恢复：`logs/qemu_r43reg_exc2_serial.log`（`[exc] ring3 CPU vec=14 ... -> user dispatch`，`[exc] NtContinue -> rip=0x50420006 ... rdx=0x1122334455667788`，`FAULT_FN_RET 1234605616436508552`）；RaiseException + VEH：`logs/qemu_r43final_raise_serial.log`（`RAISE_VEH hit=1 code=0xe0001234`，`RAISE_RETURNED hits=1`）。
- Python 支持面：`logs/qemu_r43reg_py_serial.log`（全部 PY_* PASS，`R40_PY_SUPPORT_DONE PASS`）。
- 线程：`logs/qemu_r43reg_thr_serial.log`、`logs/qemu_r43reg_adv_serial.log`、`logs/qemu_r43reg_susp_serial.log`、`logs/qemu_r43reg_selfsusp_serial.log`、`logs/qemu_r43reg_va_serial.log` 全部 PASS。
- sqlmap：`logs/qemu_r43reg_sqlmap_serial.log` 输出 `1.10.12.501#dev`。
- Edge：`logs/run_round43_edge1.out` / `logs/qemu_edge_serial.log`：`[python] original python.exe called NtTerminateProcess ... exit_status=13, ticks_while_CPL3=43`。
- 构建：`logs/build_round43_final2.log` 成功。

## 四、构建产物与哈希（dist/SHA256SUMS.txt）

- `dist/nt10krnl.exe` SHA256 `b340224028fdbfd68b184a167fbdf96e44b7ae3d1a5b4ff47392251c50072a95`
- `dist/nt10krnl.pdb` SHA256 `3d86aa5db46c9aab24c47fd56dc6add1861dc4891379a5e3df957e0351c4f859`
- `dist/BOOTX64.EFI` SHA256 `f0a19249baff4ccfc9659a684d010e4890c9bd56dd4fed5e8270dca6ba67ff01`
- `dist/nt10krnl-esp.img` SHA256 `05094d8a27e402a7f290f68e824cd79e6984d9f33748d15f9bb4eaa3ef64c912`（按 .gitignore 不入库）

## 五、尚未完成的缺口（交付前复查）

1. **asyncio 网络服务端/客户端**：当前验证覆盖 sleep/gather/call_later 与 Proactor self-pipe（WSARecv/WSASend + IOCP 绑定/取消）；`AcceptEx/ConnectEx/DisconnectEx/TransmitFile` 在 ws2_32 桩中仍返回 WSAEINVAL，`asyncio.start_server/open_connection` 的 overlapped Accept/Connect 尚未实现和实测；`WSARecvFrom/WSASendTo` 未接入 overlapped 第 8 参。
2. **用户态异常派发覆盖**：CPU 异常、VEH、NtContinue 全上下文恢复、RaiseException 已实测；`NtRaiseException` syscall 0x167 直接触发路径已实现但本分支无 PowerShell/CoreCLR 可执行文件，尚未用托管异常（0xE0434352）回归；SEH `__try/__except` 栈展开（RtlUnwindEx）由真实 ntdll 在用户态执行，尚未构造 C 探针验证；`__fastfail` INT29 已接入 KiUserExceptionDispatcher，Edge 本轮未走到 failfast 路径。
3. **Python 模块**：`_msi`/`_wmi` 导入仍报 DLL load failed（error 0）；`python312._pth` 隔离模式下直接运行 sqlmap.py 仍需 `-c` 包装；TLS vector 释放仍由 ntdll+0x17660 NOP 绕过。
4. **定时器边角**：`NtSetTimer2/NtCancelTimer2`、定时器 APC 回调未实现。
5. **Edge**：仍 `wWinMain` 返回 13，msedge.dll（约 365MB）未加载；64MB pe_load_image、256MB 用户池、32MB modules.pak、128MB ESP、768MB QEMU 内存及 Win32k/GDI/USER/CSRSS/COM/WinRT/USER32 大量导出缺失仍在。
6. **Nmap**：PE32 i386（machine 0x14c），缺 WoW64/32 位子系统，仍无法运行。
7. **其他**：lwIP 仍 IPv4-only；VFAT 仍只读内存解析器未挂 VFS；真实 SYSTEM hive 启动自动加载与写盘持久化未接；非内核对象句柄 NtQueryObject 仍 NOT_IMPLEMENTED；IOCP 与文件 I/O 完成事件尚未投递（当前仅 ws2 socket overlapped 接入 IOCP）；AFD QUERY_HANDLES 未支持。
