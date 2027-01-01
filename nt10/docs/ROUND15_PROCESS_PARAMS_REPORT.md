# NT10 Round 15 — ReactOS 进程参数 / WoW64 查询移植报告

日期：2027-01-01

## 本轮完成
- 新增 `src/reactos_ppb.c`，从 ReactOS `sdk/lib/rtl/ppb.c` 定向移植 4 个导出：
  - `RtlCreateProcessParameters`
  - `RtlDestroyProcessParameters`
  - `RtlNormalizeProcessParams`
  - `RtlDeNormalizeProcessParams`
- 从 ReactOS `sdk/lib/rtl/wow64.c` 移植 1 个导出：
  - `RtlWow64GetProcessMachines`（当前 NT10 无 WoW64，返回 native AMD64 0x8664）
- `env/build_nt10.sh` 源列表与链接列表加入 `reactos_ppb`；`src/reactos_port_selftest.c` 加入进程参数/环境/规范化往返自测。

## 验证
- 构建：`logs/build_round15_a.log`（rc=0，PE10 33 节，导出 3,194，异常函数 1,096）
- QEMU M1：`logs/qemu_m1_serial.log`、`logs/run_m1_r15.out`
  - `[reactos-port] RTL process parameters (create/copy/env/normalize/destroy) + WoW64 machine query : PASS`
  - 20 项 reactos-port PASS，`kernel selftest failures=0`，`NT10_R3_SYSCALL_PASS`，`NT10_SELFTEST_PASS`
- 原版 Python 回归：`logs/qemu_python_serial.log`、`logs/run_python_r15.out`
  - `stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`，`PYTHON_ATTEMPT_EXIT status=0`
- 最终哈希（`dist/SHA256SUMS.txt`）：
  - `dist/nt10krnl.exe` 899,728 B `24f6456f90b125da233fd8045df419a794a49cb079328d843967bd2b0575f26a`
  - `dist/nt10krnl.pdb` `795c099d3689cbe40d4279a3dd2377952b0abdd31b55f9f85ee847f69f43cf23`
  - `dist/BOOTX64.EFI` `683431b0fbceb5cfecb41b9d2e944acd753e9a1f5ace3f38b9ebf7b8cb804c88`
  - `dist/nt10krnl-esp.img` `2dc2825be742612929cf2e6155d2721a00e443214cceb32c220bea12ff72b0b2`

## 仍未完成（不夸大）
用户本轮要求的全部缺口（WoW64/i386 加载器、MSI 安装器、Win32k/GDI/USER/explorer、用户态系统 DLL 与 Edge 私有 DLL 加载、完整进程/线程/TLS/SEH、网络/TLS 栈）是多个大型子系统，本轮只新增了 ReactOS 的进程参数与 WoW64 查询 API，**没有**实现 i386 执行、MSI 安装、Win32k/GDI/USER/explorer、网络或 TLS；Edge 仍未安装、未启动，不能提供真实浏览器界面截图。
