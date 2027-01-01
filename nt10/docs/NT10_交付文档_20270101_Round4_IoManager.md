# NT10 交付文档 — Round 4：ReactOS I/O 管理器定向移植 + RAMFS 驱动 + REA 驱动取证 + sqlmap/nmap 复测

日期：2027-01-01　分支：`nt10-exc-seh-port`（`Cyril-caibao/cyril-nt10`）
边界：只改本副本 `38462980360862466/nt10-mainline`；另一 agent 主线 `38462684163848450/nt10` 只读未动；保留自研 NT10 PE10 内核，不使用 Wine/兼容层，不整搬 ReactOS。

## 一、接上 ReactOS 之后新增了什么？基础 I/O、注册表补齐了吗？

### 已接入（第 1–4 轮累计）

| 领域 | 已接入 ReactOS 成果（NT10 私有实现/定向移植） | 状态 |
|---|---|---|
| RTL 树/表 | splay/AVL Generic Table、RTL AVL node Ex、LikeADirectory 枚举；`RtlRbInsertNodeEx`/`RtlRbRemoveNode` 真红黑树 | 自测 PASS |
| 异常/unwind | AMD64 unwind（`RtlLookupFunctionEntry`/`RtlVirtualUnwind`）、SEH 分发往返、VEH、动态函数表、`RtlRestoreContext` | 自测 PASS |
| Ke | DPC/Timer 队列、动态 timer wheel（80 timers/96 DPCs） | 自测 PASS |
| Ex | lookaside list（SList 栈/深度/统计/Flush） | 自测 PASS |
| Ob | 对象管理器：类型/引用计数/名字查询/句柄表/Duplicate/Close | 自测 PASS |
| 注册表 | 内存键树 + 值/枚举 + 512 句柄表 + volatile hive + NtOpenKey/NtCreateKey/NtQueryValueKey/NtSetValueKey/NtEnumerateKey/NtEnumerateValueKey/NtDeleteKey 等桥接 | **基本注册表 API 已补齐（内存态）**，尚未做 hive 文件加载/持久化 |
| FsRtl | 动态 MCB/tunnel cache/per-file context/byte lock | 自测 PASS |
| 桌面适配 | `reactos_desktop.c`：Session/Desktop 对象类型 + console session 适配 + `NtUser/NtGdi`(0x1000..0x1fff) 统一门控 | **仅 adapt-not-install，未实装 Win32k/GDI/USER/explorer** |
| **I/O（本轮）** | **IRP 栈/完成例程真实分发、驱动/设备/符号链接表、设备栈 attach/detach、共享访问、KDEVICE_QUEUE、设备定时器、IRP builders、IoCreateFile 全链、RAMFS 文件系统驱动、系统调用桥（含 NtQueryDirectoryFileEx/File）** | **基础 I/O 管理器 + 一个可读写/可枚举文件系统驱动已补齐**；仍无 NTFS/FAT/Cc、无 PnP/Power、无真实 Windows 内核驱动 PE 加载 |

### 本轮（Round 4）I/O 新增明细

- 新增文件：`src/reactos_io.h`、`reactos_iomgr.c`、`reactos_io_file.c`、`reactos_ramfs.c`、`reactos_io_selftest.c`；`compat_io.c`/`compat_more_io.c`/`compat_more_hal.c` 旧 stub 去重；`env/build_nt10.sh` 编入。
- **IRP 生命周期**：`IoAllocateIrp(Ex)`/`IoInitializeIrp(Ex)`/`IoReuseIrp`/`IoFreeIrp`；栈定位/拷贝/跳过；`IoSetCompletionRoutine`；`IoCallDriver`/`IofCallDriver` 真实调用 `MajorFunction[major]`；`IoCompleteRequest`/`IofCompleteRequest` 按 ReactOS 语义处理 PendingReturned、SL_INVOKE_ON_*、MORE_PROCESSING_REQUIRED、UserIosb/UserEvent、BUFFERED_IO 回拷、SystemBuffer 释放、associated/master、自动释放 IRP。
- **驱动/设备**：32 驱动表、96 设备表、32 符号链接表；`IoCreateDriver`/`IoCreateDevice`/`IoDeleteDevice`/`IoDeleteDriver`；`IoCreateSymbolicLink(Unprotected)`/`IoDeleteSymbolicLink`、`\??\c:`→`\device\ramfs` 多级路径解析；`IoAttachDevice(ByPointer/ToDeviceStackSafe)`/`IoDetachDevice`/`IoGetAttachedDevice(Reference)`/`IoGetLowerDeviceObject`/`IoGetDeviceAttachmentBaseRef`/`IoGetRelatedDeviceObject`/`IoGetBaseFileSystemDeviceObject`/`IoGetDiskDeviceObject`/`IoGetDeviceObjectPointer`/`IoEnumerateDeviceObjectList`/`IoRegisterFileSystem`。
- **请求构建与队列**：同步/异步 FSD 请求、DeviceIoControl（BUFFERED/NEITHER）、`IoMakeAssociatedIrp(Ex)`、`IoForwardIrpSynchronously`、`IoSynchronousCallDriver`、`IoStartPacket`/`IoStartNextPacket(ByKey)`（SortKey 升序）、`IoInitializeTimer/IoStartTimer/IoStopTimer` + 每 tick `nt10_io_timer_tick()`。
- **句柄/文件 API**：64 项 I/O 句柄表（基址 0x50000）；`IoCreateFile(Ex/SpecifyDeviceObjectHint)`、`IoCreateStreamFileObject*`、`IoCheckShareAccess(Ex)`/`IoUpdateShareAccess`/`IoRemoveShareAccess`/`IoSetShareAccess(Ex)` 共享冲突检测。
- **RAMFS 驱动**：根目录/`python312`/`temp` 种子 + ESP Python payload 节点；CREATE/CLOSE/CLEANUP/READ/WRITE/QUERY_INFORMATION/SET_INFORMATION/QUERY_VOLUME_INFORMATION/DIRECTORY_CONTROL/FLUSH/DEVICE_CONTROL；支持通配符目录枚举、单条/游标、delete-on-close、动态扩容（64MB 上限）、FileBasic/Position/EndOfFile/Disposition、查询类 4/5/6/7/8/9/14/16/17/18/34/59、卷类 1/3/4/5、`IOCTL_RAMFS_QUERY_STATS`/`TRIM`。
- **系统调用接线**：`NtCreateFile`、`NtOpenFile`、`NtReadFile`、`NtWriteFile`、`NtQueryInformationFile`、`NtSetInformationFile`、`NtQueryVolumeInformationFile`、`NtDeviceIoControlFile`、`NtQueryAttributesFile`、`NtQueryFullAttributesFile`、`NtClose` 优先走新 I/O 栈/RAMFS（未覆盖路径回退旧 FS）；**新增 `NtQueryDirectoryFileEx`(0x143) 与 `NtQueryDirectoryFile`(0x35)**，解决 Python 3.12 `importlib` 扫描 `C:\Python312` 的 WinError 1。

## 二、REA 分析证据（`logs/rea_round4/`）

- `inspect-pe-imports`：`fltMgr.sys`（174 kmset，Io* 81）、`ntfs.sys`（196，Io* 85）、`afd.sys`（137）、`disk.sys`（44）、`mountmgr.sys`（43）；汇总见 `io_imports_summary.txt`。
- `rea analyze disk.sys`：55.8s，13 段、275 procedures、304 strings，PDB `disk.pdb` GUID `9ac32675-c4b1-d06c-b16b-4d076c4dd8cf`。
- `rea analyze ntfs.sys`：2m15s，13 段、**4,818 procedures**、**2,766 strings**，PDB `ntfs.pdb` GUID `c5212928-0059-8931-a060-eeae62101d0b`。
- 结论：Windows 驱动依赖核心就是本轮实现的 `IoAllocateIrp/IoCallDriver/IoCompleteRequest` 分发、设备栈/符号链接、共享访问、队列、timer、IRP builders；据此补齐内核 I/O 实现并加入三组自测。

## 三、构建与回归结果

| 项目 | 结果 |
|---|---|
| 构建 `logs/build_round4_io.log` | rc=0 |
| 导出/异常函数/重定位/节/导入 | **3,160**（+29）/ **1,113**（+79）/ 10,084（63 块）/ 33 节 / 0 |
| `dist/nt10krnl.exe` | 906,384 B，SHA-256 `66d8d1f8842ee59852772cf7958193f14fc8d6a9a6a7eee8f82ff707a1e75f85` |
| `dist/nt10krnl.pdb` | `0a3ac0bfa6a400dd195a9edef36654193649b77068467f91a85667b3d063e676` |
| `dist/BOOTX64.EFI` | `c729b47470b965b86ff0677e9b40a0f8cc44f84768b6cc654d359750609baf99` |
| `dist/nt10krnl-esp.img` | `fc6e4f3c0c0e6baf4c3f1a0805f266d98dfd3277922ee06af9bfd9e47ff666fc` |
| QEMU M1 (`logs/qemu_round4_m1.log`) | reactos-port **18 行 PASS**（新增 I/O core / RAMFS / 队列+设备栈+IRP builders 三组），`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS` |
| 原版 Python (`logs/qemu_round4_python.log`) | 经新 I/O+RAMFS 运行成功：`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`，`PYTHON_ATTEMPT_EXIT status=0` |

### 自测覆盖点（新增 3 组）

1. **I/O core**：`IoGetDeviceObjectPointer`、设备枚举、`\??\c:` 符号链接、创建/删除符号链接、测试驱动 + 驱动扩展 + 设备定时器回调、`IoAllocateDriverObjectExtension`。
2. **RAMFS + 文件 API**：`IoCreateFile` 打开/查询（Basic/Standard/Name/Volume/Stats IOCTL）、写 `"hello io"` / EOF 扩展 / 定位读回、delete-on-close、目录创建与 QueryDirectory 类 1/2、共享冲突（SHARING_VIOLATION）与关闭后重开、按路径查询 FullAttributes/BasicAttributes 与缺失文件失败。
3. **队列/设备栈/IRP builders**：`IoStartPacket` 排序（key 0/5/3 顺序）、filter 驱动 attach→lower 转发→completion 顺序 `0x20→0x10→0x30→0x40` + `MORE_PROCESSING_REQUIRED`、DeviceIoControl echo（BUFFERED）、失败路径、同步 FSD 对 RAMFS 写 `ABCDEFGH` 后读 4 字节 `ABCD`、`IoReuseIrp`、`IoMakeAssociatedIrp`。

## 四、sqlmap / nmap 实测（本轮重跑）

| 工具 | 结果 | 证据/原因 |
|---|---|---|
| **sqlmap** | **不能跑起来** | QEMU 中 CPython 启动、zipimport 成功加载 `sqlmap.py` 并经新 I/O 栈读取 `python312.zip` 进入 `lib/utils/versioncheck.py`；但 `bz2/pyexpat/ssl/sqlite3/zlib` 为 `.pyd` C 扩展，NT10 无运行时 DLL 加载器（LdrLoadDll/节映射），全部 `ModuleNotFoundError`；随后 versioncheck 的 `time.strftime('%X')` 报 `OSError: [Errno 22] Invalid argument`，`PYTHON_ATTEMPT_EXIT status=1`。日志：`logs/qemu_round4_sqlmap.out`、`logs/qemu_sqlmap_serial.log` |
| **nmap** | **不能跑起来** | Windows 官方 `nmap.exe` 为 PE32 i386（machine 0x14c），NT10 ring3 仅 x64、无 WoW64，VM 内实测 `RESULT=UNSUPPORTED_MACHINE`；且依赖 25 个 DLL（含 WS2_32/MSVCP140 等）。日志：`logs/qemu_round4_nmap.out`、`logs/qemu_nmap_serial.log` |

## 五、仍缺的 ReactOS/Windows 重要部分（按优先级）

1. **运行时 DLL 加载器**（`LdrLoadDll`/`LdrGetProcedureAddress`/`NtCreateSection` 段映射、PE 导入解析/重定位/TLS/DLL 入口）——直接阻塞 CPython `.pyd`（sqlmap）、普通 Win32 DLL。
2. **真实 Windows 内核驱动 PE 加载与导入解析** + NTFS/FAT 文件系统驱动、`Cc` 缓存、卷挂载管理器（mountmgr）/PnP/Power IRP、IoCsq/cancel-safe 队列（当前 `IoCallDriver` 只分发 NT10 轻量驱动，RAMFS 为验证载体）。
3. **注册表 hive 持久化**（`SYSTEM`/`SOFTWARE`/`NTUSER.DAT` 解析加载写回）与完整 `Cm*` 安全描述符/审计。
4. **Win32k/GDI/USER/win32u/explorer** 与图形显示驱动（目前仅 adapt-not-install 门控）。
5. **Winsock/AFD/TCP-IP 协议栈**（nmap/sqlmap 网络、CPython socket）。
6. **WoW64/32 位用户态子系统**（nmap 为 i386 PE）。
7. **SCM/COM/WMI、ucrt `time.strftime` EINVAL** 等运行支撑。

## 六、GitHub

- 仓库：`https://github.com/Cyril-caibao/cyril-nt10`，分支：`nt10-exc-seh-port`（`cyril-nt10` 分支未动）。
- 本轮提交内容：`nt10/src/` 新 I/O 实现与 syscall 接线、旧 stub 去重、`nt10/env/build_nt10.sh`、`nt10/dist/` 成品、`nt10/docs/`（REACTOS_SELECTIVE_PORT §8、NOTICE 第四轮、HANDOFF §9.14）、`nt10/logs/`（REA round4、构建/回归/sqlmap/nmap 日志）、`nt10/analysis/pe10_compare.json`。
