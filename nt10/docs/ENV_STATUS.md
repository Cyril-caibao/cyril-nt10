# 环境状态（2026-12-30 更新）

## 已安装工具

| 工具 | 版本 / 路径 |
|---|---|
| QEMU | 6.2.0（`qemu-system-x86_64`、`qemu-img`），OVMF 4M 固件位于 `/usr/share/OVMF/`，可写 VARS 副本在 `env/OVMF_VARS_4M.fd` |
| 7-Zip | 16.02（`/usr/bin/7z`） |
| wimlib | 1.13.5（`/usr/bin/wimlib-imagex`） |
| xorriso / mtools | 已安装 |
| Python | 3.12.11，pefile 2024.8.26 已装 |
| Node / REA | Node 22.24.0；REA 7.2.0（`~/.npm-global/bin/rea`）；Ghidra 12.2 + JDK 25.0.5.1 |
| GCC/ld/objcopy | 11.4.0，可编 32 位目标（`-m32` 已验证） |

QEMU/OVMF 冒烟测试：`qemu-system-x86_64 -machine q35 -m 256` + OVMF 启动 6 秒无报错（timeout 退出码 124，串口有固件输出）。apt 源已切到 `mirrors.cloud.tencent.com`（阿里云/官方源在本机被限速/503）。

## ISO 与提取结果

- 镜像：`Win10_22H2_English_x64v1.iso`，6,140,975,104 字节
  SHA256：`a6f470ca6d331eb353b815c043e327a347f594f37ff525f17764738fe812852e`（记录于 `docs/ISO_SHA256.txt`）
- 下载：单线程 ~5 MiB/s 太慢 → 改用 `env/parallel_download.py` 多线程 Range 分片续传（先 16 线程、后续默认 48，可 `--threads 64`），剩余 3.87 GiB 约 3 分 20 秒完成，平均 ~19.7 MiB/s。
- 解包：`7z` 取 `sources/install.wim`（4.9 GB）→ `wimlib-imagex` 提取 index 6（Windows 10 Pro）中的 61 个关键文件到 `extract/win10_19045/`，共 62 MB。
- **清理**：提取并校验后已删除 ISO（5.8 GB）与 install.wim/work 目录（4.9 GB），释放约 11 GB；`extract/MANIFEST.sha256` 留档（PDB 下载完后重新生成）。
- 实测文件版本：ntoskrnl.exe `10.0.19041.2965`（x64，TimeDateStamp 0xf71f414a），即 22H2 build 19045.2965；ntdll.dll 19041.2788，win32kfull.sys 19041.2913。

### 已提取文件（`extract/win10_19045/System32/`）

- 内核：`ntoskrnl.exe`、`hal.dll`、`ci.dll`、`win32k.sys`、`win32kbase.sys`、`win32kfull.sys`
- 用户态：`ntdll.dll`、`kernel32.dll`、`KernelBase.dll`、`user32.dll`、`gdi32.dll`、`gdi32full.dll`、`advapi32.dll`、`rpcrt4.dll`、`sechost.dll`、`bcrypt.dll`、`msvcrt.dll`、`ucrtbase.dll`、`win32u.dll`、`wow64.dll`、`wow64cpu.dll`、`wow64win.dll`
- 启动/控制台/会话：`smss.exe`、`csrss.exe`、`conhost.exe`、`cmd.exe`、`wininit.exe`、`services.exe`、`lsass.exe`、`winlogon.exe`、`svchost.exe`、`BOOTVID.DLL`、`kdcom.dll`、`kdnet.dll`、`kdusb.dll`
- 引导：`System32/Boot/winload.efi`
- 配置：`System32/config/SYSTEM`（注册表 hive）
- 驱动（`System32/drivers/`）：`ntfs.sys`、`acpi.sys`、`pci.sys`、`ndis.sys`、`tcpip.sys`、`afd.sys`、`fltMgr.sys`、`clfs.sys`、`volmgr.sys`、`volsnap.sys`、`disk.sys`、`partmgr.sys`、`mountmgr.sys`、`storport.sys`、`storahci.sys`、`stornvme.sys`、`Wdf01000.sys`、`WdfLdr.sys`、`usbhub.sys`、`USBXHCI.SYS`、`usbehci.sys`、`kbdclass.sys`、`i8042prt.sys`、`cng.sys`

## 符号（PDB，微软公共符号服务器）

工具：`env/fetch_pdb.py`（读 PE CodeView RSDS → `https://msdl.microsoft.com/download/symbols/<pdb>/<GUID><age>/<pdb>`）。
注意 GUID 需按 `bytes_le` 转标准 GUID 字符串，否则 404。

已下载到 `extract/symbols/`（11 个，共 28 MB，全部完成）：ntkrnlmp.pdb、hal.pdb、ntdll.pdb、kernelbase.pdb、win32kfull.pdb、win32kbase.pdb、win32k.pdb、ci.pdb、smss.pdb、cmd.pdb、ntfs.pdb。`extract/MANIFEST.sha256` 已重算（72 行：61 个 PE + 11 个 PDB）。

## 参考资产

- `analysis/refs/windows-syscalls/`（j00ru）→ 生成：
  - `analysis/nt_win10_22h2_x64.csv`：Win10 22H2 x64 ntoskrnl 473 条系统调用（0x0..0x1d8）
  - `analysis/nt_added_since_2003sp2.csv`：较 Server 2003 SP2 新增 181 条
  - `analysis/win32k_win10_22h2_x64.csv`：1316 条；`win32k_added_since_2003sp2.csv`：新增 740 条
  - `analysis/syscall_gap_summary.json`
- `analysis/refs/phnt/`：winsiderss/phnt 头文件
- `analysis/refs/vergilius_win10_22h2.html` + `analysis/refs/vergilius/`：Win10 22H2 关键结构体页面（_EPROCESS、_KPROCESS、_KTHREAD、_ETHREAD、_PEB、_TEB、_KPRCB、_KPCR、_OBJECT_HEADER、_OBJECT_TYPE、_DISPATCHER_HEADER、_KUSER_SHARED_DATA 等）
- `docs/PLAN.md`、`docs/RESEARCH.md`

## REA 首轮分析（完成）

- 命令：`rea analyze extract/win10_19045/System32/ntoskrnl.exe --format json > analysis/rea/ntoskrnl.overview.json`
- **坑**：默认 Ghidra 启动超时 330 秒（`REA_GHIDRA_STARTUP_TIMEOUT_MS=330000`），ntoskrnl 在 DecompileCallback 阶段就超时，输出错误 JSON（留档 `analysis/rea/ntoskrnl.timeout1.json`）。重跑时设 `REA_GHIDRA_STARTUP_TIMEOUT_MS=1800000`，约 11 分钟完成。
- 结果：`analysis/rea/ntoskrnl.overview.json`（10.2 KB，无 stderr）——image_base `0x140000000`，35 个段，**29,773 个函数过程**，11,705 个字符串，evidence_id `ev_96079b917f3a04010163b5eec6d8df61d45732099625a11a2abc96e67124880e`。Ghidra 的 PdbUniversalAnalyzer 日志提示未自动套用 PDB（用脚本预设置可接 PDB，后续分析项）。

## 进行中 / 待办

- PDB 队列：已全部完成（11/11）
- 下一轮（M1）：x86_64 内核骨架 + QEMU 启动（先 OVMF 最小内核）

---

## 2026-12-30 负重轮更新（PE10 内核镜像）

> 注意：VM 的 apt 安装层在本轮开始时被重置（QEMU/OVMF/mtools 等可执行文件丢失，`/home/user` 下文件保留）。已重新把 apt 源切到 `https://mirrors.cloud.tencent.com/ubuntu/`（备份 `/etc/apt/sources.list.orig.bak`），并重装：
> `qemu-system-x86 6.2.0`、`ovmf`（`OVMF_CODE_4M.fd` 路径 `/usr/share/OVMF/OVMF_CODE_4M.fd`，已重新复制 `env/OVMF_VARS_4M.fd`）、`dosfstools`、`mtools`、`gcc-mingw-w64-x86-64`（GCC 10-win32 20220113）、`binutils-mingw-w64-x86-64`（ld 2.38）。

### 新工具/产物

- 交叉编译：`x86_64-w64-mingw32-gcc/ld` 可生成 PE32+ x64（含 `--subsystem native:10.0`、`--enable-reloc-section`）
- REA PE 级分析输出（`analysis/rea/pe10/`）：`imports.json`（17 DLL/179 导入）、`loadcfg.json`（GuardCF 7,176 项）、`hardening.json`、`resources.json`、`overlay.json`；原版 `ntoskrnl.overview.json`（29,773 函数）仍在 `analysis/rea/`
- 自研 PE10 内核：`dist/nt10krnl.exe`（7,680B，sha256 `3130461bc7b96b2dc7c1bb48122b851cc00e3303693c42d295a6ce00c339eeff`）；`analysis/rea/pe10/ours_rea_overview.json`（REA：6 procedures/28 strings）
- UEFI 加载器：`dist/BOOTX64.EFI`；ESP：`dist/nt10krnl-esp.img`（32MB FAT16）
- 构建/测试脚本：`env/build_pe10.sh`、`env/run_qemu_pe10.sh`、`env/pe10ify.py`、`env/pe10_compare.py`
- 对齐结果：`analysis/pe10_compare.json`、`docs/PE10_ALIGNMENT.md`；QEMU 串口日志 `logs/qemu_pe10_serial.log`（`run_qemu_pe10.sh` 判定 `QEMU_PE10_PASS`）

---

## 2027-01-01 第十三轮环境/工具更新

- 已重新安装 `p7zip-full` 16.02（`/usr/bin/7z`，本轮用于列出/提取 Edge MSI 流）；`unar` 仍存在但 `unar -l` 不支持该 MSI 列表方式。
- Python `olefile` 可用；`pefile 2024.8.26` 可用（用于 nmap/Edge PE 头检查与导出对比）。
- REA Round13：对 `extract/win10_19045/System32/ntdll.dll` 反编译 `RtlSetEnvironmentVariable`、`RtlEnterCriticalSection`、`RtlAllocateAndInitializeSid`、`RtlAddAuditAccessAceEx`，输出在 `analysis/rea/round13/`（JSON 每个 5.6–6.8 KB，rc=0，见 `analysis/rea/round13/README.md`）。
- 新增下载/资产核查记录见 `docs/ROUND13_COMPAT_TEST_REPORT.md`：nmap 7.92/7.993 为 PE32 i386；Edge MSI 主载荷 `MicrosoftEdgeUpdateSetup.exe` 也是 PE32 i386（临时提取目录已清理）。
- 内核构建日志 `logs/build_round13_g.log`；测试日志 `logs/qemu_m1_serial.log`、`logs/qemu_python_serial.log`、`logs/qemu_sqlmapver18_serial.log`、`logs/qemu_nmap_probe_serial.log`。
