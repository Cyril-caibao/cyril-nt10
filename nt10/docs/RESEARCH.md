# 参考资料与已收集资产

## 本地资产

| 路径 | 内容 |
|---|---|
| `iso/Win10_22H2_English_x64v1.iso` | 官方 Windows 10 22H2 v1 英文 x64 ISO，6,140,975,104 字节（19045.2965）。**提取完成后删除** |
| `env/get_win10_iso.py` | 微软官方下载接口（Fido 流程 Python 移植），可重新取直链 |
| `env/Fido.ps1` | pbatard/Fido v1.72 原脚本（参考） |
| `env/fetch_pdb.py` | 读 PE CodeView(RSDS)，自动从微软符号服务器下载 PDB |
| `extract/` | 解包后的内核/用户态样本与 PDB（只保留需要的文件） |
| `analysis/refs/windows-syscalls/` | j00ru x64 系统调用表（j00ru/windows-syscalls） |
| `analysis/nt_win10_22h2_x64.csv` | 从 j00ru 表提取：Win10 22H2 x64 ntoskrnl 473 条系统调用（按编号排序） |
| `analysis/nt_added_since_2003sp2.csv` | 相比 Server 2003 SP2 新增的 181 条 ntoskrnl 系统调用 |
| `analysis/win32k_win10_22h2_x64.csv` | Win10 22H2 x64 win32k 1316 条系统调用 |
| `analysis/win32k_added_since_2003sp2.csv` | 相比 Server 2003 SP2 新增的 740 条 win32k 系统调用（GUI 后续） |
| `analysis/syscall_gap_summary.json` | 数量汇总 |
| `analysis/refs/phnt/` | winsiderss/phnt：非官方 NT native API 头文件（结构、原型参考） |
| `analysis/rea/ntoskrnl.overview.json` | REA 对 ntoskrnl.exe 的 overview：35 段 / 29,773 函数 / 11,705 字符串 |
| `analysis/rea/pe10/*.json` | REA PE 级基线：imports（17 DLL/179 函数）、loadcfg（GuardCF 7,176）、hardening、resources、overlay；以及自研 PE10 镜像的 REA 复核结果（`ours_*.json`） |
| `analysis/pe10_compare.json` | 原版 ntoskrnl 与自研 nt10krnl 的 PE 头/节/目录对比 |
| `docs/PE10_ALIGNMENT.md` | 负重轮：PE10 对齐与 QEMU 实跑报告 |
| `dist/nt10krnl.exe` / `dist/BOOTX64.EFI` / `dist/nt10krnl-esp.img` | 自研 PE10 内核（7,680B）、UEFI 加载器、32MB FAT16 ESP |
| `src/nt10krnl.c` / `src/uefi_loader.c` | 单文件内核源码 / UEFI 加载器源码 |
| `env/pe10ify.py` / `env/build_pe10.sh` / `env/run_qemu_pe10.sh` | PE10 头重写工具 / 构建脚本 / QEMU 测试脚本 |

## 在线来源

### 逆向分析工具
- REA（Reverse Engineer Anything）：https://github.com/morluto/rea ｜ https://rea.tools/ ｜ 本机 7.2.0（Ghidra 12.2 + JDK 25）
- Ghidra：`/home/user/tools/ghidra_12.2_PUBLIC`
- Microsoft 公共符号服务器：https://msdl.microsoft.com/download/symbols/
- Winbindex（按 hash 查 Windows 二进制与符号信息）：https://winbindex.m417z.com/
- Fido（官方 ISO 链接获取脚本）：https://github.com/pbatard/Fido

### 系统调用与结构
- j00ru Windows syscall 表：https://github.com/j00ru/windows-syscalls ｜ https://j00ru.vexillium.org/syscalls/nt/64/
- Vergilius Project（Win10 22H2 结构体偏移）：https://www.vergiliusproject.com/kernels/x64/windows-10/22h2
- phnt（Native API 头文件）：https://github.com/winsiderss/phnt
- ReactOS NT 内核实现参考：https://github.com/reactos/reactos/tree/master/ntoskrnl
  - syscall 入口：`ntoskrnl/ke/i386/trap.s`、`ntoskrnl/ke/i386/traphdlr.c`
  - 导出/SSDT：`ntoskrnl/ntoskrnl.spec`、`ntoskrnl/ke/procobj.c`、`ntoskrnl/ntdll.S`
  - 子系统目录：`ntoskrnl/ke|mm|ps|ob|io|se|config|lpc|ex|rtl`、`hal/halx86`、`win32ss`
- Windows Internals, 7th Edition（Yosifovich, Russinovich, Solomon, Ionescu）——内核对象、调度、内存管理、I/O 章节
- Geoff Chappell（未公开结构/历史）：https://www.geoffchappell.com/
- Microsoft Learn WDK / DDI 文档：https://learn.microsoft.com/windows-hardware/drivers/
- UEFI 规范：https://uefi.org/specs/UEFI/2.10/
- OVMF（QEMU UEFI 固件）：已通过 `ovmf` 包安装，位于 `/usr/share/OVMF`

## 关键数字（已从 j00ru 表验证）

| 项目 | Win10 22H2 x64 | Server 2003 SP2 | 差值 |
|---|---|---|---|
| ntoskrnl 系统调用 | 473（0x0..0x1d8） | 296 | +181 / -4 |
| win32k 系统调用 | 1316（..0x1523） | 667 | +740 / -91 |

## 分析进度

- M0（2026-12-29）已完成：ISO 校验/解包/提取 61 个文件、11 个 PDB、系统调用表、PDB 符号，删除 ISO 与 install.wim。
- 负重轮 / M1.0（2026-12-30）已完成：用 REA 获取 ntoskrnl PE10 基线；`src/nt10krnl.c` 生成 `dist/nt10krnl.exe`（PE32+/Native/10.0/0x140000000，e_lfanew 0x110，SizeOfHeaders 0x800，9 节，4 导出，1 个 DIR64 重定位）；`src/uefi_loader.c` 在 QEMU/OVMF 中映射+重定位+执行并通过（`QEMU_PE10_PASS`）。
- 下一步（M1 继续）：自有 GDT/IDT/TSS 与异常、PMM + 4 级页表 + 堆、KPCR/KPRCB；随后 M2 做 `KiSystemCall64` 与 Win10 19045 syscall 表。
