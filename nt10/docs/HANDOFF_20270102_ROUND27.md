# NT10 第二十七轮交接（2027-01-02 深夜）

## 本轮动作
1. 合并另一位 agent（桌面/用户态线）最新提交 dd6cc1d4（round37：userland PE mapper、IAT bridge、NtRaiseException shim、PowerShell CoreCLR 探针）。冲突仅在 dist 二进制/日志/analysis json（取 theirs 后全量重建）以及 src 无冲突。
2. 合并后重建：`env/build_usermode_desktop.sh`（OK）、`env/build_nt10.sh`（OK，r27 build）。
3. 修正 round26 的 PowerShell 镜像路径：仅当加载了 msedge.dll 才覆盖为 `C:\compat\msedge.exe`；PowerShell 探针必须保留默认 `C:\Python312\python.exe`，才能匹配桌面线 round37 的 tree pak（`python312\pwsh.dll` 等）。

## 实测结果（合并版内核）
- PowerShell 7.4.6（官方 win-x64 zip，`build/tool/powershell/zip`，pak 在 `build/compat/powershell_*.pak`）：
  - `[r3] CLRINIT_HR 0 5043ec30 1` —— 真实 CoreCLR `coreclr_initialize` 返回 S_OK（与桌面线 round37 一致）。
  - 之后 CLR 抛 `e0434352`（CLR 托管异常），`RAISE_EXC e0434352 1 5` → `VEH_IN/VEH_RET e0434352 1 0` → `NTRAISE e0434352 0 1` → `NTRAISE_RIP 20032cf19 7001f1c0 7001eb60`，进程以 exit_status=0xE0434352 终止（98 ticks）。根因：内核没有用户态异常派发（没有 KiUserExceptionDispatcher / RtlDispatchException 真实调用链），NtRaiseException 只能记日志返回，托管异常无法被 CoreCLR 的 VEH/SEH 处理。下一步实现 NtRaiseException 的真实用户态派发（含栈展开/RtlVirtualUnwind 调用）。
- Edge：合并版内核正常启动（selftest failures=0），post-init 六个 DLL DllMain 通过，GetProcAddress(msedge.dll,"ChromeMain") 成功；进入 msedge.dll 后于 `msedge.dll+0x8db0541`（字节 cc 0f 0b cc，紧跟 `call __security_check_cookie`，fail-fast 路径）报 `NT10_USER_EXCEPTION vector=13 err=0x32`。栈上有 `[256:260:1227/000.950:FATAL:base\message_pump_win...` 的 FATAL 日志缓冲串，说明实际先在 message_pump_win 附近触发 FATAL/CHECK 失败（随后 cookie/failfast）。仍未到窗口/无截图。

## 交接给其他 agent 的事项
- 桌面线 round37 的 CoreCLR 探针能复现；缺的是内核共享层 NtRaiseException 用户派发。
- 本轮的 `src/syscall.c` 修改：恢复 PowerShell 默认镜像路径、保留 Edge 路径 override；`src/pe.c` 的 entry_rva==0 修复与 `nt10_mod_has_rva` 门控仍然有效。
