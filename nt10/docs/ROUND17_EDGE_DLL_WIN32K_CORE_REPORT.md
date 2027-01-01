# NT10 Round 17 — Edge 私有 DLL 加载 + Win32k 核心对象层报告

日期：2027-01-01

## 本轮完成
1. **真实 Edge 私有 DLL 加载探针**：`src/reactos_edge_loader.c`；`env/make_rootfs_pak.py` 可选把真实 Edge 159 `msedge_elf.dll` 加入 rootfs；启动后在 rootfs 就绪后调用 `pe_load_dynamic_module("msedge_elf.dll")`，检查模块表、MZ 头、导出查找。
2. **Win32k 内核核心对象层**：`src/win32k_core.c`；WindowStation/Desktop/Window 句柄表与生命周期/父子/枚举，自测使用 Chrome 风格窗口类名。

## 验证
- 构建：`logs/build_round17_b.log`（rc=0，导出 3,194，异常函数 1,255，重定位 10,164）
- QEMU M1：`logs/qemu_m1_serial.log`、`logs/run_m1_r17.out`
  - 21 项 `[reactos-port] ... PASS`（含 lwIP loopback TCP、SLIST、环境块、SEH 等）
  - `[win32k-core] session/winsta/desktop/window object table (Chrome_WidgetWin_1 top+child) : PASS`
  - `[dynload] msedge_elf.dll : mapped @0x240000000 image=0x3cd000 relocs=6330`
  - `[imports] msedge_elf.dll SUMMARY: dlls=3 present=3 missing=0 | funcs=239 resolved=239 missing=0`
  - `[imports] msedge_elf.dll DELAY_IMPORTS: total=109 resolved=67 stub=42`
  - `[edge-dll] real msedge_elf.dll (3800904 B) mapped @0x240000000, PE exports bound : PASS`
  - `[result] kernel selftest failures=0 total_ticks=108`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`
- Python 回归：`logs/qemu_python_serial.log`、`logs/run_python_r17.out`
  - `[edge-dll] ... PASS`，`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`，`PYTHON_ATTEMPT_EXIT status=0`
- 最终哈希（`dist/SHA256SUMS.txt`）：
  - `dist/nt10krnl.exe` 959,632 B `44f7972c5076cb826e5a7813e06d32e8e7e0b057ae6054531b2b1277fe878315`
  - `dist/nt10krnl.pdb` `7602a180672102cfb199e641a6e96521278cb945ad16fdeeb5f3823abb8fd4d8`
  - `dist/BOOTX64.EFI` `ec87628d378f937427c0adcb3ce75c4b5cee23e81f772a8f075e264170d22649`
  - `dist/nt10krnl-esp.img` `75244e4243c816bd711eb94985e33522275b8c4d0b40ecde256350f9f354ca24`

## 仍未完成（不夸大）
- `msedge_elf.dll` 只完成映射/重定位/IAT 绑定/导出查找，未执行任何 Edge DLL 入口，未启动 `msedge.exe`。
- Win32k 只有内核对象表；没有 GDI/USER、DC/表面、窗口消息、输入、显示驱动、explorer，也无 NtUser/NtGdi 用户态桥。
- WoW64/i386 执行、MSI/COM/SCM/WMI、外部网卡/AFD/Winsock/TLS 未实现；没有 Edge 界面截图。
