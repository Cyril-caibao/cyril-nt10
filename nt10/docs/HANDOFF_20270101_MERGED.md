# NT10 交接文档 — 合并 `origin/nt10-exc-seh-port`（2027-01-01）

> 仓库：`Cyril-caibao/cyril-nt10`，目标分支：`cyril-nt10`
> 合并提交：`50be8b28`（父提交 `b2e48ad2` + `ca5c4ae8`，已推送到 `origin/cyril-nt10`）
> 工作副本：`/home/user/Doubao/chats/38462684163848450/cyril-nt10`
> 内核路线：保留自研 NT10 PE10 x64 私有内核；只选择性移植 ReactOS 子系统；不使用 Wine/兼容层；不伪造 PASS/截图。

## 1. 本轮目标与结论

本轮把另一个 agent 已提交到 `origin/nt10-exc-seh-port` 的工作（Round3–Round5，最新提交 `ca5c4ae8`）合并进 `cyril-nt10` 分支（合并前 HEAD `b2e48ad2`，merge-base `24ef2885`），解决全部 20 个冲突文件，完成合并后重新构建与 QEMU/Python/sqlmap/Edge/Nmap 回归，并提交推送到 GitHub。

**结论**：合并成功并已重新验证；自研内核仍保持 NT10 PE10 私有内核，新增了对方 agent 的 ReactOS I/O 管理器 + RAMFS、运行时 DLL/扩展加载桥、sqlmap 源码树加载与 Edge 探针环境；**Edge 仍未启动，没有窗口/界面截图**（见 §5）。

## 2. 合并来源与新增资产

### 2.1 本分支原有资产（Round12–Round17，全部保留）
- ReactOS 定向移植：`reactos_rtl_tree.c`、`reactos_rtl_ext.c`、`reactos_lookas.c`、`reactos_registry.c`、`reactos_desktop.c`、`reactos_unwind.c`、`reactos_dynfntbl.c`、`reactos_except.c`、`reactos_env_sync.c`、`reactos_sid.c`、`reactos_slist.c` + `reactos_slist_asm.S`、`reactos_ppb.c`。
- Round16：ReactOS `drivers/network/tcpip/lwip` 的 lwIP 2.2.0 核心（`src/lwip/`，21 个 C 文件，`NO_SYS=1` loopback TCP 自测）。
- Round17：`src/reactos_edge_loader.c`（真实 Edge 159 `msedge_elf.dll` 映射/重定位/导入绑定/导出查找探针）、`src/win32k_core.c`（WindowStation/Desktop/Window 内核对象表）。
- Round12–15：动态 rootfs `.dll/.pyd` 加载器（`pe_load_dynamic_module`）、进程参数/环境变量修复、`sqlmap --version` 跑通所需的 CRYPT32/RNG/`_ctypes` 支持。

### 2.2 对方分支并入资产（`nt10-exc-seh-port`）
- Round3：SEH/unwind/VEH、注册表/Ob/lookaside/Avl/RTL 扩展、桌面适配门控（与本地分支 Round3 同名内容做差异合并）。
- Round4：`reactos_iomgr.c`（IRP 栈/完成例程/驱动/设备/符号链接/设备栈/KDEVICE_QUEUE/IoCreateFile）、`reactos_io_file.c`（文件句柄读写/查询/卷信息/IOCTL/共享访问）、`reactos_ramfs.c`（RAMFS 种子文件系统 + `NtQueryDirectoryFile(Ex)`）、`reactos_io_selftest.c`、`reactos_io.h`。
- Round5：`nt10_dll.c`（运行时 DLL/扩展加载桥与通用 IAT 函数补丁 `nt10_dll_patch_iat_function`）、`env/build_stub_dlls.py`、`env/make_edge_pak.py`、`env/make_tree_pak.py`、`env/run_qemu_cmdline.sh`、`env/run_qemu_edge.sh`、`env/run_qemu_nmap.sh`、`env/run_qemu_sqlmap.sh`，以及交付文档 `NT10_交付文档_20270101_Round4_IoManager.md`、`NT10_交付文档_20270101_Round5_Edge_SQLMap.md`、`logs/rea_round3..5/` 证据。

## 3. 关键冲突合并决策

| 冲突/重叠点 | 处理方式 |
|---|---|
| `NT10_BOOT_INFO`（`src/nt10.h` 与 `src/uefi_loader.c`） | 合并两套字段：`compat_tool_exe/compat_tool_exe_size`、`compat_cmdline/compat_cmdline_size`、`compat_rootfs/compat_rootfs_size`、`compat_tree/compat_tree_size`；UEFI loader 同时加载 `rootfs.pak`、`tree.pak`、`tool.exe`、`cmdline.txt` 并按名称赋值，内核 `nt10krnl.c` 同时接线 `nt10_tool_probe`、`ps_set_cmdline_override`、`ps_set_cmdline_blob`、`nt10_set_rootfs_blob`、`nt10_set_py_files(..., tree, treesz)`。 |
| 动态加载器 syscall 映射冲突 | 统一到本分支 `pe.c` 的 ring3 trampoline：`0x1F0 LoadLibraryW`、`0x1F1 GetProcAddress`、`0x1F2 FreeLibrary`、`0x1F5 GetModuleHandleW`、`0x1F6 GetModuleFileNameW`、`0x1F7 LoadLibraryA`、`0x1F8 GetModuleHandleExW`、`0x1F9 GetModuleHandleA`。`nt10_dll.c` 的 `nt10_dll_init_hooks()` 改为兼容空操作（避免覆盖已绑定 trampoline），保留其 `nt10_dll_patch_iat_function()` 用于 `BCryptGenRandom` IAT 补丁。 |
| `ps.c` 环境块/命令行 | 保留本分支 3 页 ProcessParameters 布局与 `str+0x1C00` 环境块（15+变量，补充 `APPDATA`/`LOCALAPPDATA`/`PYTHONIOENCODING`/`PYTHONUTF8`），保留 `cmdline.txt` blob 与新增 `ps_set_cmdline_override` 优先逻辑；ANSI 命令行放 `str+0xC00`，写 `EnvironmentSize` 到 `pp+0x3F0`，避免与 UTF-16 cmdline 重叠。 |
| `syscall.c` 重复定义/重复 case | 自动合并产生了重复的 `sys_duplicate_object`、`sys_query_directory_file`、`case 0x1F0..` 等；已清理：保留支持 I/O manager 句柄的 `sys_duplicate_object`；`sys_query_directory_file()` 变为按句柄域分派的 8 参数统一入口（I/O manager 走 `nt10_io_query_directory_ex`，旧 FS 走既有逻辑）；保留 `sys_create_file`/`sys_open_file` 的 I/O manager 优先 + 旧 FS/rootfs 回退；注册表 syscall 保持启用（对方分支曾临时禁用）。 |
| `post_init_mods` 与 Python/Edge 冲突 | 对方的 `post_init_mods` 调用了 `msedge_elf.dll` DllMain，导致 Python 回归在 `msedge_elf.dll` 内触发 Chromium ImmediateCrash；现改为仅当 `python312.dll` 不存在（Edge 探针模式）时才调用 `msedge_elf.dll` DllMain，Python 模式跳过，保持 Python 回归通过且保留 Edge 探针路径。 |
| `compat_ke.c` | 保留对方的 `nt10_io_timer_tick()` 调用。 |
| `mm.c` | 采用本分支的 NX PTE 清理注释与 `COMMIT FAIL` 诊断日志（逻辑与对方一致）。 |
| `reactos_port_selftest.c` | 同时保留本分支 6 项自测（env/SID/SLIST/PPB/lwIP/win32k）+ 对方 `nt10_io_selftest()`。 |
| `build_nt10.sh` | 源文件与链接对象取并集：新增 `reactos_iomgr/reactos_io_file/reactos_ramfs/reactos_io_selftest/nt10_dll`，同时保留 `reactos_env_sync/sid/slist/ppb/lwip/edge_loader/win32k_core`、`LWIP_OBJS`；保留 `build_stub_dlls.py`/`make_rootfs_pak.py` 与 128 MiB ESP 构建流程。 |
| `arch.c` | 保留本分支调试输出（避免异常调试代码块括号不匹配）。 |
| `HANDOFF.md`/`NOTICE_REACTOS_PORT.md`/`REACTOS_SELECTIVE_PORT.md` | 保留本分支版本作为历史记录；另新建本合并交接文档。 |

## 4. 合并后构建与回归结果

### 4.1 构建（`logs/build_merged_r5.log`）
- 命令：`cd /home/user/Doubao/chats/38462684163848450/nt10/cyril-nt10/nt10 && ./env/build_nt10.sh`
- 结果：`rc=0`；PE10 33 节；导出 **3,226**（导名 3,226）；异常函数 **1,341**；重定位 **10,182 项 / 63–64 块**；GFIDS 3,777 项；LoadConfig 存在；CodeView/PDB + REPRO + 自签 Authenticode 完成。
- 产物（`dist/`）：

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `nt10krnl.exe` | 1,026,192 B | `1fcf2972887f3042079c0a6f8141d6a4a265afc02e5abca0829a6c690cdd3d68` |
| `nt10krnl.pdb` | 487,424 B | `b038f487cef9a5f70d7148ab58e6f4c0f4a12b182ab8a9b0cf74307504e75560` |
| `BOOTX64.EFI` | 17,125 B | `054e06e6b98942e8e087a8b217f8f8303996ead5c417c09f3a3d771a503668c0` |
| `nt10krnl-esp.img` | 134,217,728 B | `745a133c350e846b645a0e31ba4e897c2f44ee02d498cc688daf57b954ff609e` |

> `nt10krnl-esp.img`（128 MiB）因超过 GitHub 单文件 100 MB 限制，已从 Git 跟踪中排除并加入 `.gitignore`（`nt10/dist/*.img`），仅作为本地/交付包产物保留；其余 `dist/` 文件随提交入库。

### 4.2 QEMU 回归（全部在合并后的 ESP/内核上实测）

| 测试 | 日志 | 结果 |
|---|---|---|
| M1 内核自测 + ring3 | `logs/qemu_m1_serial.log`、`logs/run_merged_m1.out` | **PASS**：`kernel selftest failures=0 total_ticks=118`；24 项 `[reactos-port] ... PASS`（含新增 `[reactos-port] I/O core`、`RAMFS + IoCreateFile/...`、`I/O queues + device stacks` 3 项及 env/SID/SLIST/PPB/lwIP/win32k）；`[win32k-core] ... PASS`；`[edge-dll] real msedge_elf.dll ... PASS`；`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`。 |
| 原版 Python 3.12.7 回归 | `logs/qemu_python_serial.log`、`logs/run_merged_python3.out` | **PASS**：`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`；`PYTHON_ATTEMPT_EXIT status=0`；`kernel selftest failures=0`。 |
| sqlmap（源码树 `tree.pak` 784 文件 / 14,524,305 B） | `logs/qemu_sqlmap_serial.log`、`logs/run_merged_sqlmap.out` | **PASS**：输出 `1.10.12.501#dev`；`PYTHON_ATTEMPT_EXIT status=0`；`SQLMAP_RUN_FINISHED`（QEMU exit=1）。 |
| Edge 探针（`msedge.exe` 置为 `python.exe`，Edge 专用 `edge_modules.pak`） | `logs/qemu_edge_serial.log`、`logs/run_merged_edge.out` | **未启动/失败（预期）**：进入 `msedge_elf.dll` DllMain，最终 `NT10_USER_EXCEPTION vector=13 rip=0x201390b34`（`msedge_elf.dll+0x290b34`，Chromium `ImmediateCrash` 路径）；无浏览器窗口/截图。 |
| Nmap（官方 `nmap.exe`，2,718,648 B PE32 i386） | `logs/qemu_nmap_serial.log`、`logs/run_merged_nmap.out` | **失败（已知限制）**：`[tool] PE machine=0x14c (I386)` → `RESULT=UNSUPPORTED_MACHINE`，`NMAP_PROBE_DONE`。 |

## 5. 仍未实现的缺口（诚实边界，不要当成已完成）

1. **Win32k/GDI/USER/explorer**：仍只有 `src/win32k_core.c` 的 WindowStation/Desktop/Window 内核对象表 + `reactos_desktop.c` 的 `adapt-not-install` 门控；**没有** GDI/USER 用户态、消息循环、DC/表面、窗口站/桌面连接、显示驱动、DWM、explorer、CSRSS/ALPC。Win32k 用户/GDI 服务 `0x1000..0x1fff` 仅门控未实装。
2. **Edge 浏览器**：`msedge_elf.dll` 可静态加载/绑定/查导出；Edge 探针进入其 DllMain 后在 Chromium `ImmediateCrash` 崩溃；**未安装、未启动 `msedge.exe`、无浏览器界面截图**。`msedge.dll`（382 MB）、DWrite/DirectX/DComp/WinRT/UIAutomation 等均未加载。
3. **WoW64/i386 执行**：只有 `RtlWow64GetProcessMachines` 查询接口；无 32 位 TEB/PE32 加载器/执行环境，因此 Nmap 官方 PE32 不能运行。
4. **MSI/COM/SCM/WMI**：未实装 MSI 数据库引擎、COM/SCM/WMI、注册表 hive 文件加载/写回（当前仅内存键树）。
5. **网络/TLS**：内核内仅有 ReactOS lwIP 2.2.0 `NO_SYS` loopback TCP 核心；**无** virtio-net/真实网卡驱动、AFD/Winsock 完整 API、TLS、DNS/外部网络。
6. **运行时 DLL 加载**：已支持模块包预映射 + rootfs 按需 `.dll/.pyd` 加载（sqlmap 通过）；但大型 `msedge.dll` 仍需完整 `NtCreateSection`/LdrLoadDll 语义与更大地址空间/模块包，尚未完成。
7. **文件系统**：RAMFS + boot tree + rootfs 档；无 NTFS/FAT 真实卷挂载、Cc 缓存、PnP/Power、内核驱动 PE 加载。
8. **截图/可信运行结果**：没有任何 Edge 界面截图；本文件所有 PASS 均有对应日志，请不要把 PE 解析/映射/自测 PASS 表述为 Edge 已启动。

## 6. 下一步建议（按优先级）

1. 若继续冲 Edge：先补 Win32k/USER32 GDI 或真实窗口站/消息循环 + CSRSS/ALPC，再处理 `msedge.dll` 的分卷按需映射与 WinRT/COM/DWrite/DirectX 依赖；缩小范围可用 Edge 私有 DLL 探针继续定位 `ImmediateCrash` 前的缺失导入/系统调用。
2. 补 WoW64/i386 加载执行环境（Nmap 与大量 32 位工具需要）。
3. 把 lwIP 核心接到真实网卡（virtio-net）+ AFD/Winsock 桥，再接 TLS（Schannel/OpenSSL 路径）。
4. 增加 MSI/COM/SCM/WMI 与注册表 hive 持久化。
5. 给已合并的 I/O manager/RAMFS 补更多 NTFS/FAT 语义与驱动加载。

## 7. 复现命令

```bash
cd /home/user/Doubao/chats/38462684163848450/cyril-nt10/nt10
./env/setup_env.sh            # 若工具链/Tool 镜像缺失
./env/build_nt10.sh
./env/run_qemu_m1.sh
./env/run_qemu_python.sh
./env/run_qemu_sqlmap.sh      # 需 build/tool 下 sqlmap_root、python312_sqlmap.zip、cmdline_sqlmap_tree.txt
./env/run_qemu_edge.sh        # 需 compat/tools/edge/extracted/msedge*.dll 与 stubs
./env/run_qemu_nmap.sh
```

> 备注：本工作副本为节省空间用符号链接接入主工作区的 `compat/` 与 `extract/`（均未提交）；`build/tool/` 的 sqlmap/Nmap 输入沿用对方 agent 的测试资产（未入 Git 的本地 build 目录）。合并后的源码、文档、日志与 `dist/` 产物已提交到 `Cyril-caibao/cyril-nt10` 的 `cyril-nt10` 分支。
