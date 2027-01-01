# NT10 第十四轮报告 — ReactOS 16 字节 SLIST 移植、RTL 查询补齐与 Edge 安装/启动核查

日期：2027-01-01  
项目：`/home/user/Doubao/chats/38462684163848450/nt10`  
构建：`./env/build_nt10.sh`（`logs/build_round14_d.log`，rc=0）

## 1. 本轮 ReactOS 定向移植（保留 NT10 自研内核，不整搬 ReactOS）

新增/扩展 25 个导出（NT10 导出 3,164 → **3,189**；相对原版 ntdll 2,432 具名导出，缺失 1,423 → **1,398**，其中 `Rtl*` 缺失 515 → **490**）：

| 来源 | 新增导出 | 说明 |
|---|---|---|
| ReactOS `sdk/lib/rtl/slist.c` + `amd64/slist.S` | `RtlInitializeSListHead`、`RtlFirstEntrySList`、`RtlQueryDepthSList`、`RtlInterlockedPushEntrySList`、`RtlInterlockedPopEntrySList`、`RtlInterlockedFlushSList`、`RtlInterlockedPushListSList`、`RtlInterlockedPushListSListEx` | `src/reactos_slist.c` + `src/reactos_slist_asm.S`；采用 Windows 8+/x64 16 字节 `SLIST_HEADER`（qword0 = Depth:16 + Sequence:48；qword1 = HeaderType:1 + Init:1 + Reserved:2 + NextEntry:60），真实 `lock cmpxchg16b` 原子更新（`r14_cmpxchg16b`：RDX:RAX 比较，RCX:RBX 替换，RBX=low、RCX=high）。 |
| ReactOS `sdk/lib/rtl/` 相关查询语义 | `RtlGetCurrentPeb`、`RtlGetNtVersionNumbers`、`RtlQueryPerformanceCounter`、`RtlQueryPerformanceFrequency`、`RtlIsProcessorFeaturePresent`、`RtlGetCurrentProcessorNumber`、`RtlGetCurrentProcessorNumberEx` | `src/reactos_slist.c`；版本返回 10.0 / `0xF0004A65`（19045）；性能计数器委托 NT10 `KeQueryPerformanceCounter`；CPU 特性表对应 Windows `PF_*` 编号（x64 基线；3DNow/ARM VFP 返回 0）。 |
| Win8+ 地址等待（最小实现） | `RtlWaitOnAddress`、`RtlWakeAddressSingle`、`RtlWakeAddressAll`、`RtlWakeAddressSingleNoFence`、`RtlWakeAddressAllNoFence` | 先按 `AddressSize` 字节比较；不等返回 0；相等时单 ring3 线程模型下协作自旋等待。 |
| `src/reactos_env_sync.c` 扩展 | `RtlTryAcquirePebLock`、`RtlIsCriticalSectionLocked`、`RtlIsCriticalSectionLockedByThread`、`RtlGetCriticalSectionRecursionCount`、`RtlQueryCriticalSectionOwner` | 沿用本轮 x64 `RTL_CRITICAL_SECTION` 布局与 PEB 原子锁。 |

`src/reactos_port_selftest.c` 新增 `reactos_slist_selftest()` 调用；`env/build_nt10.sh` 编译/链接列表同步加入 `reactos_slist` 与 `reactos_slist_asm`；`docs/NOTICE_REACTOS_PORT.md` 已补充 slist 来源与许可证。

### 1.1 自测覆盖
- SLIST：初始化 → 连续 push 3 节点（返回旧 head）→ Depth/FirstEntry 校验 → pop 2 次 → flush 余下链 → 空表 pop；再 `RtlInterlockedPushListSList` 原子推入 2 节点链并逐个 pop。
- 查询：版本号、非空 PEB、性能计数器频率/递增、CPU 特性（14=1，7=0）、当前处理器号 0。
- 同步：临界区递归/所有权/递归计数/Owner、`RtlTryAcquirePebLock` 首次成功/二次失败/释放。

## 2. 构建、PE10 与 QEMU 回归

- 最新构建：`logs/build_round14_d.log`，`dist/SHA256SUMS.txt`：
  - `dist/nt10krnl.exe` 896,144 B `e5c3216aef89c41db6324caffa725fc6f5a84cc1630bb9ca5e01a457746258db`
  - `dist/nt10krnl.pdb` 434,176 B `a95b5800c3bdf7599af48308956934aab6ff5127f2ef54b311301ac250214a2e`
  - `dist/BOOTX64.EFI` 16,613 B `9e114832b047a19750f36a517c9568733bc45c0396ea21f4823a39b9ab571dcd`
  - `dist/nt10krnl-esp.img` 134,217,728 B `7e6f71ae1c5eec7ce877c47013631ec2c779b78f69a0c6aee5da6aa9fd922300`
- PE10 指标（`logs/build_round14_d.log`、`analysis/pe10_compare.json`）：33/33 节、导出 3,189、导入 0、重定位 64 块/10,106 项、异常函数 1,093、自签 Authenticode 签名有效（`sign_nt10.sh` 成功）。
- QEMU M1：`logs/qemu_m1_serial.log` / `logs/run_m1_r14d.out`
  - **19 项** `[reactos-port] ... : PASS`（原 18 + 本轮 SLIST/查询）
  - `[result] kernel selftest failures=0 total_ticks=96`
  - `NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`
- 默认原版 Python 回归：`logs/qemu_python_serial.log` / `logs/run_python_r14.out`
  - `kernel selftest failures=0 total_ticks=98`；`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`；`PYTHON_ATTEMPT_EXIT status=0`
- sqlmap 回归：命令 `"C:\Python312\python.exe" -m sqlmap --version --non-interactive`，日志 `logs/qemu_sqlmap_r14_serial.log` / `logs/run_sqlmap_r14.out`：输出 `1.10.12.501#dev` + outdated warning，`PYTHON_ATTEMPT_EXIT status=0`。

## 3. Edge 159.0.4402.78 安装/启动实测（未启动，诚实记录）

### 3.1 资产与解包（真实完成）
- 通过 Microsoft Update Catalog 下载 x64 WebView2/Edge 同版独立安装器：`MicrosoftEdgeStandaloneInstallerX64_159.exe`，299,221,384 B，SHA-256 `4d564ac24278c17364102d5a4e9470a72d1a2674df356793ec43204ca73ee62f`（PE32 i386 GUI `MicrosoftEdgeUpdateSetup.exe` 1.3.329.19）。
- 7-Zip 26.07 直接解出 `.rsrc/0/D/102` tar（106 项），其中 `MicrosoftEdge_X64_159.0.4402.78.exe.{0D50BFEC-CD6A-4F9A-964C-C7416E3ACB10}` 287,353,680 B，SHA-256 **`92c25d6bdad39adffa6c8d92028a78451fb3c8914d6c249a67a7320b4f5cbbac`**，与 `OfflineManifest.gup` 声明一致；该文件是合法 PE32+ x64 `mini_installer.exe`（11 节，镜像 0x1121A000）。此前从 MSI 的 LZMA `payload.bin` 手工切片得到的同名文件（SHA `22d284fe…`）因 tar 切片偏移错误而损坏，已纠正。
- 用 7-Zip 从真实安装器 `.rsrc/B7/MSEDGE.PACKED.7Z` 提取 `MSEDGE.7z`（284,220,136 B，物理大小与 7z 头正常），解包得到 **1,011,910,805 B、494 文件、27 目录**的完整 Edge 159 payload 到 `compat/downloads/edge/work/edge_payload/Chrome-bin/159.0.4402.78/`。
- 真实 `msedge.exe`：5,400,944 B，Machine `0x8664`，PE32+，11 节，入口 RVA `0xE97C0`，镜像 `0x54E000`，导入 `KERNEL32.dll`（259）、`msedge_elf.dll`（7）、`ntdll.dll`（3），共 269 项。

### 3.2 Linux 主机 Wine 6.0.3 尝试（仅作调查，不是 NT10 运行）
- 在 `xvfb-run` + Wine 64 位前缀（注册表 CurrentVersion=10.0 / 19055→19045）中运行真实 x64 Edge 安装器：到达 `wine: Unhandled exception 0x80000003 ... at address 0x14039C4FE`，exit 3；未生成 `EDGEMITMP` 解包目录。
- 运行解包出的 `msedge.exe --version` / headless：`err:module:LdrInitializeThunk "msedge_elf.dll" failed to initialize, aborting` / `status 80000003`，exit 3。结论：Wine 6.0.3 无法初始化 Edge 159；不是 NT10 侧证据，仅说明旧 Wine 不兼容。

### 3.3 NT10 QEMU 真正加载真实 `msedge.exe` 诊断（已完成 PE 解析，未执行）
- 将真实 `msedge.exe` 放入临时 ESP 的 `\compat\jvm.dll` 可选槽（仅诊断，不改 NT10 可执行映射路径），去掉 `python_mode.flag`，启动 QEMU（`logs/qemu_edgeprobe_serial.log`、`logs/run_edgeprobe.out`）：
  - `[compat] jvm.dll : size=5400944 machine=0x8664 magic=0x20b sections=11 subsystem=2 entry=0xe97c0 image=0x54e000`
  - `[compat]   import[0]: msedge_elf.dll (7 entries)` / `import[1]: KERNEL32.dll (259 entries)` / `import[2]: ntdll.dll (3 entries)`
  - `[compat] jvm.dll : IMPORT_SUMMARY dlls=3 functions=269; STAGE=PE_PARSE_OK, RUN=NOT_ATTEMPTED(no ntdll/Win32 yet)`
  - `[result] kernel selftest failures=0 total_ticks=109`、`NT10_SELFTEST_PASS`
- **NT10 未安装、未启动 Edge**。真实阻塞：① 安装器是 PE32 i386，NT10 无 WoW64/i386 加载器、无 MSI 安装引擎；② Edge 依赖完整 Win32k/GDI/USER/explorer、桌面窗口/合成器与多进程浏览器启动链；③ NT10 当前只支持内核自带的有限 ntdll/KernelBase/Win32 兼容导出，没有用户态系统 DLL 目录、Edge 目录内 80+ 个私有 DLL 的加载/绑定/入口执行、进程/线程/TLS/SEH 完整用户态环境；④ 无可用网络栈/TLS/代理/更新服务（`msedge_elf.dll`、`chrome_elf.dll`、sandbox、crashpad 等均未运行）。

## 4. 未完成/后续
- 未实现 Win32k/GDI/USER/explorer、NTFS/FAT、持久化 hive、完整 DLL 加载器/WoW64、网络栈；Edge 仍未安装/启动。
- REA Round14 尝试反编译 4 个导出时 Ghidra worker 超时（rc=124），无有效 JSON；记录见 `analysis/rea/round14/README.md`，有效 REA 证据仍为 Round13。
- `windows-nt-internals` skill 在本机 Skill 商店与本机 skill 根中均未找到（`find_plugin` 精确名/关键词均无候选），未安装、未阅读；如提供来源可直接补装。
