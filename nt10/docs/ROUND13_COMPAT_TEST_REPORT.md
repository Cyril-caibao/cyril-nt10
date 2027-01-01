# Round 13 测试报告：sqlmap / nmap / Microsoft Edge

日期：2027-01-01（UTC+8）  
项目根：`/home/user/Doubao/chats/38462684163848450/nt10`  
最终内核：`dist/nt10krnl.exe` SHA-256 `5e874c9f412b54d28ecd2aa92c09dcd5eec7d31d9081162b779b5c7a6b5f681a`（889,488 B，33 节，3,164 导出）

## 1. 结论总览

| 软件 | 状态 | 结论 |
|---|---|---|
| sqlmap 1.10.12.501#dev | **可运行（命令行版本检查通过）** | 原版 `python.exe -m sqlmap --version --non-interactive` 输出 `1.10.12.501#dev` 并以 `exit status=0` 结束；OpenSSL `ssl.create_default_context()` 成功 |
| nmap 7.92 / 7.993 | **不可运行（架构不支持）** | 官方 Windows 版仅提供 x86（PE32 i386）；NT10 内核与 UEFI 兼容载荷只支持 x64 PE32+，无 WoW64/i386 加载器。内核 PE 解析器实测直接拒绝 `nmap.exe`；且缺 Npcap 驱动、Winsock 网络栈、MSVCP140/VCRUNTIME140 |
| Microsoft Edge 159.0.4402.78（企业版 x64 MSI） | **不可运行（未进入安装/启动）** | MSI 内嵌主载荷是 32 位 PE `MicrosoftEdgeUpdateSetup.exe`（PE32 i386，295,199,072 B 资源内含 294,985,407 B LZMA 数据）；NT10 无 MSI 安装引擎、无 x86 执行能力、无 Win32k/GDI/USER/explorer、无网络与浏览器所需环境 |

## 2. sqlmap

### 关键修复（本轮之前及本轮保留）
1. `_ssl.pyd` 依赖的 `CRYPT32.dll` 缺失时按函数名返回 1（`CertOpenStore`/`CertOpenSystemStoreW/A`/`CertAddStoreToCollection`/`CertCloseStore` 走动态桩槽 7 `0x7FF50000+0xE0`：`mov eax,1; ret`），其余证书枚举函数保持返回 0；`ssl.create_default_context()` 成功。
2. 新增最小 x64 `compat/system32/ws2_32.dll`（导出 `DllMain`、`WSAGetLastError`、`WSAStartup`、`WSACleanup`、`InetPtonW`、`InetNtopW`、`select @18`、`ws2_stub111 @111`），打包进 `rootfs.pak`；sqlmap `thirdparty.wininetpton` 的 `ctypes.windll.ws2_32` 解析不再抛异常。
3. `src/syscall.c` `sys_write_file()` 的 `NtWriteFile` Length 从栈槽按 u32 读取（Win32 `WriteFile` 高 32 位可能残留垃圾），修复退出时 `OSError: [Errno 22] Invalid argument` / exit 120。

### 最终验证证据
- 命令文件：`build/cmd_sqlmap_ver_ni.txt`：
  `"C:\Python312\python.exe" -m sqlmap --version --non-interactive`
- 运行：`timeout 320 ./env/run_qemu_compat_cmd.sh build/cmd_sqlmap_ver_ni.txt sqlmapver18 280`
- 日志：`logs/qemu_sqlmapver18_serial.log`、`logs/run_sqlmapver18.out`
- 结果：
  - 输出 `1.10.12.501#dev`
  - 输出 `[23:34:34] [WARNING] your sqlmap version is outdated`（sqlmap 自身对 dev 版本的提示，非内核错误）
  - `PYTHON_ATTEMPT_EXIT status=0`
  - 无 `Traceback`、无 `ERROR`、无 `Press Enter to continue` 阻塞（`--non-interactive` 规避了 Windows 双击保护代码对 EOF stdin 的 `_input()`）
- 清理：调试用 `probe.py` 已从 `compat/python/python312.zip` 删除（现 1,339 项，全部 ZIP_STORED），`build/cmd_probe.txt` 已移除。

## 3. nmap

### 资产与 PE 检查（host 侧 pefile）
- `compat/downloads/nmap/nmap-7.92/nmap.exe`：2,611,920 B，PE32 控制台程序，Machine=`0x14c`（Intel 80386），Magic=`0x10b`。
- 导入表：`libssh2.dll`、`zlibwapi.dll`、`WS2_32.dll`、`IPHLPAPI.DLL`、`ADVAPI32.dll`、`libcrypto-1_1.dll`、`libssl-1_1.dll`、`SHELL32.dll`、`MSVCP140.dll`、`KERNEL32.dll`、`VCRUNTIME140.dll` 及 12 个 `api-ms-win-crt-*` UCRT 转发 DLL；运行时还检查 `System32\Npcap`、`packet.dll`、`\Device\Npcap` 服务。
- 同目录 `libssl-1_1.dll`、`libcrypto-1_1.dll`、`libssh2.dll` 也全部是 Machine=`0x14c`。
- `compat/downloads/nmap-7.993-setup.exe`：PE32 GUI Intel 80386 NSIS 安装器（37 MB）。Nmap 官方下载页亦仅提供 x86 Windows 安装器（要求 Npcap）。

### NT10 内核实测（QEMU）
- 为测试内核 PE 解析器对 `nmap.exe` 的真实反应，把 `nmap.exe` 临时复制到 ESP 镜像的 `\compat\jvm.dll` 可选探测槽（不改交付镜像）：

```bash
cp build/esp.img build/esp_nmap_probe.img
mcopy -o -i build/esp_nmap_probe.img compat/downloads/nmap/nmap-7.92/nmap.exe ::/compat/jvm.dll
timeout 90 qemu-system-x86_64 ... -drive file=build/esp_nmap_probe.img ...
```

- 日志：`logs/qemu_nmap_probe_serial.log`、`logs/run_nmap_probe.out`
- 结果：
  - `loader: compat jvm.dll bytes = 2611920`
  - `[compat] jvm.dll : size=2611920 machine=0x14c magic=0x10b sections=5 subsystem=3 entry=0xbfbf0 image=0x2a4000`
  - `[compat] jvm.dll : UNSUPPORTED PE format`
  - `NT10_SELFTEST_PASS`
- 说明：内核已能正确识别并拒绝 PE32 i386 载荷；未进入 `nmap.exe` 代码执行，因此不能声称 nmap 可运行。要运行 nmap 至少需要：x64 版 nmap 二进制或 WoW64/i386 支持、Winsock2/IPHLPAPI 实现、Npcap/`packet.dll` 抓包驱动、MSVC 运行库。

## 4. Microsoft Edge

- 资产：`compat/downloads/edge/MicrosoftEdgeEnterpriseX64.msi`，295,714,816 B，OLE/MSI 数据库，SummaryInformation：Title `Installation Database`、Subject `Microsoft Edge Installer`、Comments `159.0.4402.78 Copyright 2026 Microsoft Corporation`、Pages 150。
- 用 7z 16.02 列出 MSI 流（30 项），其中 `Binary.MicrosoftEdgeInstaller` 为 295,199,072 B；提取后 `file` 识别为 **PE32 executable (GUI) Intel 80386**，PE 版本信息：
  - `FileDescription: Microsoft Edge Update Setup`
  - `OriginalFilename: MicrosoftEdgeUpdateSetup.exe`
  - `FileVersion: 1.3.329.19` / `UpstreamVersion: 1.3.99.0`
  - 内含 `.rsrc/0/B/102` LZMA 资源：294,985,407 B（原始 299,124,574 B），数据头以 `MicrosoftEdg...` 开始，为 Edge 更新自定义容器，不是可直接运行的 `msedge.exe`。
- 结论：Edge 企业 MSI 在本轮**未能在 NT10 上安装或启动**，连主安装器都是 32 位 PE，NT10 当前无 x86/WoW64 执行能力；即使有，仍缺 Windows Installer MSI 服务、Win32k/GDI/USER/explorer、Shell、网络/更新服务等。未伪造 Edge 启动结果。
- 清理：提取产生的临时 `compat/downloads/edge/extracted/` 与 `/tmp/edge_payload/` 已删除；仅保留原始 MSI。

## 5. 交付前缺口自查

| 缺口 | 本轮状态 |
|---|---|
| env/sync/SID ReactOS 移植只准备未落代码 | **已落代码并 QEMU PASS**（`reactos_env_sync.c`、`reactos_sid.c`，新增 30 个导出） |
| REA 本轮无新分析 | **已完成 round13 四个 ntdll 导出反编译**（见 `analysis/rea/round13/README.md`） |
| sqlmap 仅旧版带 Press Enter 错误输出 | **已用 `--non-interactive` 干净输出并 exit 0** |
| sqlmap 调试 probe.py 留在 python312.zip | **已删除**（1,339 项全 ZIP_STORED） |
| nmap 无实测证据 | **已 QEMU 实测 PE 解析拒绝，记录精确 machine/magic**；运行阻塞为架构/网络/驱动 |
| Edge 无实测 | **已解包分析主载荷**；结论为不可运行，原因明确 |
| M1 / 默认 Python 回归未在最新构建重跑 | **已在最终构建重跑**：M1 `failures=0`、18 项 reactos-port PASS、ring3 PASS；Python `stdlib-ok ... 55`、`PYTHON_ATTEMPT_EXIT status=0` |
| 文档 / 校验和未更新 | **已更新** `docs/*`、`dist/SHA256SUMS.txt`、`analysis/rea/round13/README.md`、本报告 |
| GitHub 同步 | 未执行远程写操作（按用户规则需明确批准） |
