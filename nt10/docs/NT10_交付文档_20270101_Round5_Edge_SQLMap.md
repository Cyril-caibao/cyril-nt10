# NT10 交付文档 — Round 5：运行时 DLL/扩展加载器 + sqlmap 跑通 + Edge 内核环境探查 + Nmap 复测

日期：2027-01-01　分支：`nt10-exc-seh-port`（`Cyril-caibao/cyril-nt10`）
边界：只改本副本 `38462980360862466/nt10-mainline`；另一 agent 主线 `38462684163848450/nt10` 与其 `cyril-nt10` 分支只读未动；保留自研 NT10 x64 PE10 私有内核，不使用 Wine/任何兼容层，不整搬 ReactOS，ReactOS 仅定向移植 ABI 兼容实现。

## 一、接上 ReactOS 后累计新增与 I/O / 注册表状态

### 已接入（第 1–5 轮累计）

| 领域 | 已接入 ReactOS 成果 / NT10 私有实现 | 状态 |
|---|---|---|
| RTL 树/表 | splay/AVL Generic Table、RTL AVL node Ex、LikeADirectory 枚举、`RtlRbInsertNodeEx`/`RtlRbRemoveNode` 真红黑树 | 自测 PASS |
| 异常/unwind | AMD64 unwind（`RtlLookupFunctionEntry`/`RtlVirtualUnwind`）、SEH 分发往返、VEH、动态函数表、`RtlRestoreContext` | 自测 PASS |
| Ke | DPC/Timer 队列、动态 timer wheel | 自测 PASS |
| Ex | lookaside list（SList 栈/深度/统计/Flush） | 自测 PASS |
| Ob | 对象管理器：类型/引用计数/名字查询/句柄表/Duplicate/Close + `NtSetInformationObject`、`NtDuplicateObject` | 自测 PASS |
| 注册表 | `reactos_registry` 内存键树 + 值/枚举 + 512 句柄表 + volatile hive + NtOpenKey/NtCreateKey/NtQueryValueKey/NtSetValueKey/NtEnumerateKey/NtEnumerateValueKey/NtDeleteKey 等桥接 | **基本注册表 API 已补齐（内存态）**；仍无 hive 文件（SYSTEM/SOFTWARE/NTUSER.DAT）加载与写回 |
| FsRtl | 动态 MCB/tunnel cache/per-file context/byte lock | 自测 PASS |
| 桌面适配 | `reactos_desktop.c`：Session/Desktop 对象类型 + console session 适配 + `NtUser/NtGdi`(0x1000..0x1fff) 统一门控 | **仅 adapt-not-install，未实装 Win32k/GDI/USER/explorer** |
| I/O（Round 4） | IRP 栈/完成例程真实分发、驱动/设备/符号链接表、设备栈、共享访问、KDEVICE_QUEUE、IoCreateFile 全链、RAMFS 文件系统驱动、NtQueryDirectoryFile(Ex) | **基础 I/O 管理器 + 可读写可枚举 RAMFS 已补齐**；仍无 NTFS/FAT/Cc、PnP/Power、真实内核驱动 PE 加载 |
| **运行时加载（Round 5）** | 预映射模块包 `modules.pak`（33 条 → 清理 probe 后 32 条，总模块 34）+ IAT hook 的 `LoadLibrary*/GetProcAddress/FreeLibrary/GetModuleHandle*/GetModuleFileNameW/AddDllDirectory/RemoveDllDirectory/GetModuleHandleExW` + 自定义 syscall `0x1f0..0x1f9` + post-init DllMain + 通用 IAT 函数补丁 | **sqlmap 已跑通 `--version`**（`PYTHON_ATTEMPT_EXIT status=0`，输出 `1.10.12.501#dev`） |

## 二、本轮（Round 5）新增明细

### 1) 运行时 DLL / CPython 扩展加载与 Python 运行环境补齐

- `src/nt10_dll.c` / `src/nt10.h`：新增 `nt10_dll_patch_iat_function(dllname, fname, newva)`，遍历所有非目标模块的导入表，将 `bcrypt.dll!BCryptGenRandom` 的 IAT 槽统一指向 `syscall.c` 生成的 XorShift64 ring3 RNG stub（`0x70030e00`），解决 OpenSSL `SSL_CTX_new` → `error:1C8000BD Provider routines::error retrieving entropy`（`malloc failure`）；日志 `patched BCryptGenRandom IAT -> RNG stub @0x70030e00 (slots=2)`。
- `src/syscall.c`：`post_init_mods` 覆盖 `sqlite3.dll`、`libcrypto-3.dll`、`libssl-3.dll`、`_socket.pyd`、`select.pyd`、`_ssl.pyd`、`_hashlib.pyd`、`_sqlite3.pyd`、`_bz2.pyd`、`pyexpat.pyd`、`unicodedata.pyd`、`libffi-8.dll`、`_ctypes.pyd`（以及 Edge 探测用的可选 `msedge_elf.dll`），逐个调用 DllMain 完成 `__scrt_onexit_table`/CRT 初始化。
- `src/pe.c`：`pe_load_package` 模块上限由硬编码 32 改为 `PE_MAX_MODULES`（48）；`pe_alias_dll` 在无扩展名时自动补 `.dll`（`LoadLibrary("kernel32")` → `kernel32.dll`）。
- `src/ps.c`：在 `ProcessParameters + 0x1200` 构造 762 字节 UTF-16 环境块（PATH/SystemRoot/windir/TEMP/TMP/COMSPEC/PATHEXT/OS/NUMBER_OF_PROCESSORS/HOMEDRIVE/HOMEPATH/USERPROFILE/APPDATA/LOCALAPPDATA/PYTHONIOENCODING/PYTHONUTF8）并写 `EnvironmentSize`（`pp+0x3F0`），解决 `ctypes.util.find_library` 的 `KeyError: 'PATH'`。
- `src/reactos_ramfs.c`：`rf_node_alloc` 保留原始文件名大小写（仍大小写不敏感匹配）；RAMFS 种子新增 `_ctypes.pyd`、`libffi-8.dll`。修复 `os.listdir` 返回 `pydes.py` 小写导致 Python 3.12 FileFinder 找不到 `pyDes.py` 的 `ModuleNotFoundError`。
- `env/build_stub_dlls.py`：CRYPT32 的 `CertOpenStore`/`CertAddStoreToCollection`/`CertCloseStore` 返回成功（空证书库）；新增 `ole32.dll`（`ProgIDFromCLSID`）、`oleaut32.dll` 桩；WS2_32 新增 `InetPtonW @300`/`InetNtopW @301`（IPv4 W 字符解析/格式化）。
- `env/make_compat_pak.py`：加入 `libffi-8.dll`、`_ctypes.pyd`、`ole32.dll`、`oleaut32.dll`（清理后 pack 32 条）。
- `env/run_qemu_cmdline.sh`：普通 cmdline 测试自动拷贝 `build/tool/tree.pak` 到 `::/compat/tree.pak`。
- `env/run_qemu_sqlmap.sh`：改由完整 sqlmap 源码树 `build/tool/sqlmap_root`（784 文件，排除 tests/pyc）生成 `tree.pak`（14,524,305 B，939 节点 < 2048 上限 < 24 MiB loader 上限）。
- **实测**：`logs/qemu_sqlmap_serial.log` 显示 `PYTHON_ATTEMPT_EXIT status=0`，stdout `1.10.12.501#dev`、`Press Enter to continue...`，QEMU `isa-debug-exit` 正常退出码 1。
- 清理：已移除临时 `nt10probe.dll`、probe 调试 dump、禁用 OpenSSL 死代码。

### 2) 本轮 REA 取证（`logs/rea_round5/`）

| 目标 | REA 命令/结果 |
|---|---|
| `msedge.exe`（Edge 159.0.4402.78，5,400,944 B，PE32+ x64 GUI） | `inspect-pe-imports`：19 DLL / 269 导入；16 DLL / 158 延迟导入；imphash `68e4d30565d823574f8f067c0e3b4490` |
| `msedge.dll`（382,652,232 B，PE32+ x64） | `inspect-pe-imports`：75 DLL / 613 导入 + 991 延迟导入；imphash `c8c9b0f49e85d0d877d7382cf49438ae`；含 DWrite、dcomp、d2d1、d3d11/12、MF、UIAutomation、WinRT、ESENT 等 |
| `msedge_elf.dll`（3,800,904 B） | 239 导入 / 109 延迟导入；16 DLL；imphash 见 `msedge_elf_imports.json` |
| `nmap.exe`（2,718,648 B，PE32 i386） | 25 DLL / 491 导入 + 23 延迟导入；imphash `8d0615b080101e262a40ae750cb108f9` |
| `ntdll.dll!RtlFlsSetValue`（0x18004cef8） | `rea decompile` 确认崩溃点 `cmp [rax], rcx`，`rax = FlsListHead.Flink = 0` |
| `msedge_elf.dll` 0x180290b34 / 0x18009c290 | `rea decompile` 确认 Chromium `ImmediateCrash()` 路径（`swi(3)`/`int3`），以及 `LoadLibraryW("bcryptprimitives.dll")` → `GetProcAddress("ProcessPrng")` 的 RNG 路径 |

汇总文件：`logs/rea_round5/edge_nmap_rea_summary.txt`。

### 3) Microsoft Edge 启动尝试与内核环境修改（实测）

1. 下载 Microsoft Edge Enterprise x64 159.0.4402.78 MSI：`compat/tools/edge/MicrosoftEdgeEnterpriseX64.msi`（295,714,816 B，SHA-256 `6790c7b0…bd26`，与微软跟踪清单一致）。MSI 内是自解包 32 位 `MicrosoftEdgeUpdateSetup.exe`；在 Wine 下执行提取到 `MicrosoftEdge_X64_159.0.4402.78.exe.{GUID}`，再用 `7z` 解出 `MSEDGE.7z` → `msedge.exe`/`msedge.dll`/`msedge_elf.dll`（位于 `compat/tools/edge/extracted/`）。
2. **UEFI loader 改动**：`\compat\python.exe` 最大 1 MiB → **16 MiB**，使 msedge.exe（5.4 MiB）可作为探测镜像映射到 0x180000000。
3. **Edge 专用模块包**：`env/make_edge_pak.py`（26 模块，15,976,296 B），加入 `msedge_elf.dll` 与 `dbghelp/winmm/shell32/shlwapi/userenv/WinRT API set/synch` 桩，以及 `bcryptprimitives.dll` 桩（`ProcessPrng`/`SystemPrng` 真实 XorShift 填字节并返回 1）。
4. **内核环境修复 1（真实 bug）**：Edge 进入 `msedge_elf.dll` DllMain 后首次 `RtlFlsSetValue` 在 `ntdll+0x4cef8` 读 `FlsListHead` 空指针崩（cr2=0）。`syscall.c` 在进入 ring3 前把 `ntdll+0x16d338/+0x16d340` 初始化为自链表头，修复后 DllMain 全流程通过。
5. **内核环境修复 2**：`msedge_elf.dll` 初始化期调用 `LoadLibraryW("bcryptprimitives.dll")!ProcessPrng` 生成随机数；NT10 无该 DLL，补桩后继续。
6. **当前停在**：msedge.exe 已成功进入 PE 入口与 `msedge_elf.dll` DllMain，随后在 `msedge_elf.dll+0x290b34` 触发 Chromium `ImmediateCrash`（vector 13，代码 0x3b）。证据与调用栈见 `logs/qemu_edge_serial.log`。根因是缺少真实 Win32k/GDI/USER 窗口管理器、COM/WinRT、USER32 大部分导出（当前 pack USER32 984 导入中 711 未解析）、CSRSS/ALPC、DWrite/DXGI 等；**Edge 仍不能启动**，本轮完成了从 0 到 DllMain 的内核加载环境补齐与精确阻塞点定位。
7. 运行时日志特征：`LoadLibrary "api-ms-win-core-fibers-l1-1-2" -> 0x200300000`；`GetProcAddress ... FlsGetValue2 -> NOT FOUND`（Win10 19045 无此 Win11 导出，Edge 已有回退）；`LoadLibrary "bcryptprimitives.dll" -> 0x202100000`。

### 4) Nmap 实测

- `env/run_qemu_nmap.sh` → `[tool] PE machine=0x14c (I386) … RESULT=UNSUPPORTED_MACHINE (not x86_64; NT10 ring3 supports x64 only, no WoW64/32-bit subsystem; DLL imports cannot be satisfied either)`，`NMAP_PROBE_DONE`。
- nmap.org 官方 Windows 包全部为 i386；`nmap-win64.zip` 为 6,665 B 404 HTML（无效）；本轮未新增 WoW64（工程量大于本轮范围），因此 Nmap 仍不能运行。
- 依赖缺口见 REA：25 DLL / 491 导入，delay-load `wpcap.dll`(22)/`packet.dll`(1)，以及 `WS2_32/IPHLPAPI/ADVAPI32/libssh2/zlibwapi/MSVCP140` 等。

## 三、仍缺的 ReactOS/Windows 关键部分（按优先级自查）

1. **Win32k/GDI/USER/win32u/explorer + CSRSS/ALPC**：阻塞 Edge/任何 GUI，也是 USER32 711 导入缺失根源；当前只有 adapt-not-install 门控。
2. **真实 DLL 加载/Ldr 完整语义 + 大型 DLL 包**：本轮 hook 预映射满足 sqlmap，但 Edge 的 msedge.dll 382 MiB 无法装入 32 MiB 模块包/512–768 MiB VM；需真正按需 `NtCreateSection` 映射（LdrLoadDll）与 TLS/静态导入完整实现。
3. **NTFS/FAT/Cc/卷挂载/PnP/Power**：RAMFS 之外的真实文件系统与缓存；内核 PE 驱动加载。
4. **注册表 hive 持久化**（SYSTEM/SOFTWARE/NTUSER.DAT）与完整 Cm 安全/审计；当前仅内存键树。
5. **Winsock/AFD/TCP-IP 协议栈**：sqlmap 网络功能、nmap、Edge 网络均需要；当前 WS2_32 仅桩。
6. **WoW64 / 32 位用户态**：Nmap 官方 PE32 直接阻塞；x64 重编译/替代方案未验证。
7. **COM/WinRT、DWrite/DirectX、DWM、UIAutomation、MF/Media**：Edge 渲染与浏览器主流程依赖。
8. **用户态运行支撑细节**：完整 CSR/环境、locale、`time.strftime` 等 ucrt 边界、多进程/作业对象、`ntdll!FlsGetValue2` 兼容（Win11 导出）等。

## 四、构建与测试结果

| 项目 | 结果 |
|---|---|
| 构建 `logs/build_round5_edge3.log` | rc=0 |
| 导出 / 异常函数 / 重定位 / 节 / 导入 | 3,163 / 1,130 / 10,126（63 块）/ 33 节 / 0 |
| `dist/nt10krnl.exe` | 920,208 B，SHA-256 `6d1e96b7f564847e6c42860b2a0e8b7f12b999a1af2eeae6865807469de41357` |
| `dist/nt10krnl-esp.img`（默认 Python 包） | 67,108,864 B，SHA-256 `a0162bb8b401c036d16c8c7517b00885bd89b47278b72b8b6bdf60aac73e3ca3` |
| QEMU 回归（python） | `PYTHON_ATTEMPT_EXIT status=0`，`[result] kernel selftest failures=0`，reactos-port 自测全 PASS |
| **sqlmap** | **成功**：`1.10.12.501#dev`，退出 `PYTHON_ATTEMPT_EXIT status=0`，`SQLMAP_RUN_FINISHED`（`logs/qemu_sqlmap_serial.log`） |
| **nmap** | 失败：`RESULT=UNSUPPORTED_MACHINE`（PE32 i386 无 WoW64）；`NMAP_PROBE_DONE`（`logs/qemu_nmap_serial.log`） |
| **Microsoft Edge** | 失败（已从 PE 入口进入 `msedge_elf.dll` DllMain，停在 Chromium ImmediateCrash）；`logs/qemu_edge_serial.log`，脚本 `env/run_qemu_edge.sh` |

## 五、GitHub

- 仓库：`https://github.com/Cyril-caibao/cyril-nt10`，分支：`nt10-exc-seh-port`（`cyril-nt10` 分支未动）。
- 提交：`nt10/src`（nt10_dll.c/h、syscall.c、pe.c、ps.c、arch.c、reactos_ramfs.c、uefi_loader.c 等）、`nt10/env`（build_stub_dlls.py、make_compat_pak.py、make_edge_pak.py、run_qemu_edge.sh、run_qemu_*）、`nt10/dist` 合成品、`nt10/docs` 本文档、`nt10/logs/rea_round5` 与 QEMU 日志。
