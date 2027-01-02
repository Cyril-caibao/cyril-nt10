# NT10 第二十六轮交接（2027-01-02 夜）

## 本轮实测（合并桌面线 round23-36 之后）
1. 修 UEFI loader 4 MiB 上限：`src/uefi_loader.c` fbuf_pages 1024→4096（16 MiB），否则合并后内核 4.13 MB 直接掉 UEFI Shell。
2. 修内核缺页（python_attempt）：合并后 user32 是小体积 `nt10_user32.dll`，旧代码按 Win10 真 user32 RVA 0xb1020/0xb1268/0xb1038 硬写 → 缺页 BUGCHECK。新增 `nt10_mod_has_rva()`（读 PE SizeOfImage）三处 seed 全部门控，日志打 `skip gSharedHeap seed (compact user32)`。
3. 修 `pe_entry_point()` 当 entry_rva==0 时返回 base 的 bug（导致跳进 gdi32/user32 的 MZ 头 → vector=6）。现返回 0 跳过无入口 DLL 的 DllMain。
4. 修 PowerShell 镜像路径覆盖：`python_attempt` 现在只在 `msedge.dll` 已装时覆盖为 `C:\compat\msedge.exe`；PowerShell 探针覆盖为 `C:\compat\python.exe`（rootfs 里真实文件名）。此前 pwsh apphost 报 `Failed to resolve full path of the current executable`。

## 当前实测状态
- 合并版内核：QEMU 启动、kernel selftest failures=0。加载并 post-init 了 rpcrt4/sechost/ADVAPI32/gdi32full/msedge_elf/msedge.dll 的 DllMain。
- Edge：进入 msedge.dll 入口后，在 msedge.dll+0x8db0541 处挂（该处字节 cc 0f 0b cc，紧跟在 `call __security_check_cookie` 之后，即栈 cookie 校验失败/fail-fast 路径），内核报 NT10_USER_EXCEPTION vector=13 err=0x32。尚未到窗口、无截图。下一步查 __security_cookie 初始化或本函数栈帧被谁破坏（怀疑合并后的 post-init/PEB/加载器路径）。
- PowerShell 7.4.6（官方 win-x64 zip 已放 build/tool/powershell/zip）：pwsh.exe apphost 能正确得到自身路径并继续到 hostfxr/hostpolicy/coreclr，随后 NtTerminateProcess exit_status=0x80008083（前值 0x80008085），耗时 9 ticks；未输出 PowerShell 提示符。已生成的 pak：build/compat/powershell_modules.pak / powershell_tree.pak / powershell_rootfs.pak。注意 `api-ms-win-appmodel-runtime-l1-1-2` 等 API-set LoadLibrary 仍返回 FAILED（pe_load_dynamic_module 直接拒绝 api-ms-win-*/ext-ms-*）。

## 另一 agent（桌面线）遗留错误/未越界项（已确认在其交接文档）
- HANDOFF_DESKTOP_USER_20270102.md 0.3：apphost 的 GetModuleFileNameW 失败（本轮已由我修：override 路径）；api-ms-win-* 动态 LoadLibrary 失败（共享 pe.c，属我可改范围，未做 API-set 映射表）；PowerShell 尚未真正启动。
- 桌面线只验证了自研 nt10_user32/gdi32/win32u 的 ring3 探针与桌面截图，未验证与 Win10 真 user32.dll 路径的共存；合并后我把 reactos_desktop.c 整份取了桌面线版本，旧的 0x1E01..0x1E13 shim 代码不在合并后文件里（如后续 Edge 需要再议）。

## 下一步
1. 定位 msedge.dll 栈 cookie 校验失败（__security_init_cookie / LoadConfig / 手工 DllMain 调用是否破坏）。
2. 给 pe_load_dynamic_module 增加 api-ms-win-* → 宿主 DLL 映射（至少 appmodel-runtime-l1-1-2 → kernel.appcore/KernelBase，synch/fibers 等），推进 PowerShell hostfxr。
