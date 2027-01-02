# NT10 第二十八轮交接（2027-01-02 夜 +）

## PowerShell 继续尝试
- 在共享内核 `src/syscall.c` case 0x167 实现了真实 `NtRaiseException` 流程：
  - first!=0 时：把 CONTEXT(0x4d0) 与 EXCEPTION_RECORD(0x98) 复制到用户栈新帧（RSP=CONTEXT，RSP+0x4f0=EXCEPTION_RECORD），把 sysret 目标 rip/rsp 改为 ntdll!KiUserExceptionDispatcher(RVA 0xa0ee0)，走 ntdll 的 RtlDispatchException/VEH/SEH → RtlRestoreContext；
  - first==0（第二机会/未处理）时：按 Windows 语义以 ExceptionCode 调用 sys_terminate_process。
- `src/usermode_desktop/user32_edge.c` 的 Nt10NtRaiseException shim 不再直接杀进程，改为先调 syscall 0x167 让内核派发。
- 重建后实测（`logs/run_round28_ps_r1.out`、`logs/qemu_ps_serial.log`）：
  - `[r3] CLRINIT_HR 0 5043ec30 1` 仍为 S_OK；
  - `[r3] RAISE_EXC e0434352 1 5` → `VEH_IN e0434352 1 201663c00` → `VEH_RET e0434352 1 0`（VEH 返回 CONTINUE_SEARCH）→ 内核日志 `[raise] NtRaiseException code=0xe0434352 addr=0x20032cf19 first=0 ctx=0x7001eb60` → 进程以 0xE0434352 结束（94 ticks）。
  - 反汇编确认：ntdll!RtlRaiseException 自己先调 RtlDispatchException（0x51260），返回 FALSE 后才走 0x5122e 路径以 first=0 调 NtRaiseException；所以现在需要解决的是 **RtlDispatchException 为何没找到 CoreCLR 的 SEH/VEH 处理器**（VEH 只返回 CONTINUE_SEARCH，SEH 未命中），而不是内核未接线。

## Edge
- 本轮未重新跑 Edge（pak 已按新 user32_edge.c 重生成）。上一轮结论仍为：进入 msedge.dll 后在 +0x8db0541 fail-fast，栈上有 FATAL:base\message_pump_win。
