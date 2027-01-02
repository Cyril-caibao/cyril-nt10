# NT10 交付文档 — 2027-01-02 Round 32：ReactOS sdk/lib 整库迁移（第一批至第五批）

> 本 Agent：Agent-KernelNetFS（工作范围：内核、网络、文件系统、注册表、I/O）
> 本轮目标：按子系统整库、无删减迁移 ReactOS 源码，补 port 适配层并接入 NT10 构建与 M1 内核对自测；保留上游源码文件，不做文件删除，仅做 include/构建/底层适配与必要的最小缺陷修复。

## 一、本轮迁移总览

| 批次 | ReactOS 子系统 | 迁移内容 | 适配方式 | 验证 |
|---|---|---|---|---|
| 1 | `sdk/lib/cmlib` | 整库 17 个文件（13 个 `.c` + 3 个头文件 + CMakeLists）复制到 `src/reactos_cmlib_full/` | 新增 `reactos_cmlib_port.h`、`reactos_cmlib_adapter.c`；内存文件回调；pshpack 改 `#pragma pack`；include 改 port header | `[cmlib-full] PASS` |
| 2 | `sdk/lib/dnslib` | 整库全部 `.c`（18 个）+ `inc/*.h` + CMakeLists 复制到 `src/reactos_dnslib_full/` | 新增 `reactos_dnslib_port.h`、`reactos_dnslib_adapter.c`；提供 sockets/DNS 类型面、TLS 错误、内存分配、窄宽转换、DNS 内核查询桩 | `[dnslib-full] PASS` |
| 3 | `sdk/lib/inflib` | 整库 18 个文件复制到 `src/reactos_inflib_full/`；ROS 侧 6 个 `.c` 参与编译，host 侧 4 个 `.c` 完整保留在树中 | 新增 `reactos_inflib_port.h`、`debug.h`、`reactos_inflib_adapter.c`；经 `nt10_io_*` 内核 I/O 桥实现 NtOpenFile/NtReadFile/NtWriteFile/NtQueryInformationFile/NtClose | `[inflib-full] PASS` |
| 4 | `sdk/lib/tzlib` | 整库 3 个文件（`tzlib.c`、`tzlib.h`、CMakeLists）复制到 `src/reactos_tzlib_full/` | 新增 `reactos_tzlib_port.h`、`reactos_tzlib_adapter.c`；将 `RegOpenKeyExW` / `RegQueryValueExW` / `RegEnumKeyExW` / `RegSetValueExW` / `RegCloseKey` / `HeapAlloc` / `HeapFree` 桥接到 NT10 注册表核心与内核堆 | `[tzlib-full] PASS` |
| 5 | `sdk/lib/ioevent` | 整库 2 个文件（`ioevent.c`、CMakeLists）+ ReactOS `sdk/include/psdk/ioevent.h` 复制到 `src/reactos_ioevent_full/` | 新增 `reactos_ioevent_port.h`、`reactos_ioevent_adapter.c`；保留 24 个 PnP 事件 GUID 定义 | `[ioevent-full] PASS` |

## 二、关键兼容修复（如实记录）

### 1. inflib 上游 2 处最小源码修复
- `src/reactos_inflib_full/infput.c` 的 `Output()`：原实现把 `strlenW(Text) * sizeof(WCHAR)` 当作字符数循环复制 WCHAR，导致双倍写入/堆越界并在 `kfree` 崩溃；修正为按字符数计算，并在 `NewSize` 与 `FreeSize` 中统一按 `sizeof(WCHAR)` 扣减。
- `src/reactos_inflib_full/infrosput.c` 的 `InfWriteFile()`：头部注释缓冲区 `HeaderBufferSize = HeaderComment->Length + 7 * sizeof(WCHAR)` 含终止 NUL，但 `NtWriteFile` 按整个缓冲区写出，造成头部注释与正文之间插入 `0x0000`；INF 解析器遇到 NUL 提前结束，重新打开文件读不到节。修复为写出 `HeaderBufferSize - sizeof(WCHAR)`，不再把终止 NUL 写入磁盘。
- 除上述两处外，inflib 的 `infcore.c` / `infget.c` / `infput.c` / `infrosgen.c` / `infrosget.c` / `infrosput.c` 保持 ReactOS 上游内容；仅替换 include 路径与由 port header 提供底层类型/宏。

### 2. tzlib 内核注册表桥
- `RegOpenKeyExW` 把 `HKEY_LOCAL_MACHINE` 映射到 NT10 内核注册表的 `\Registry\Machine`，`HKEY_CURRENT_USER` 映射到 `\Registry\User`，使用 `nt10_reg_lookup` 做大小写不敏感子键查找。
- `RegQueryValueExW` 使用 `nt10_reg_query_value_raw`，正确映射 `STATUS_BUFFER_OVERFLOW -> ERROR_MORE_DATA`、`STATUS_NO_MORE_ENTRIES -> ERROR_NO_MORE_ITEMS`、`STATUS_OBJECT_NAME_NOT_FOUND -> ERROR_FILE_NOT_FOUND`。
- `RegEnumKeyExW` 使用 `nt10_reg_enum_key`；`RegSetValueExW` 使用 `nt10_reg_set_value`。
- **注意**：tzlib 上游 `SetAutoDaylight()` 中 `dwDisabled = TRUE` 为无条件赋值（保留上游源码未改）；自测按现有上游行为校验 `SetAutoDaylight(FALSE)` 后 `GetAutoDaylight()` 返回 FALSE。

### 3. ioevent 说明
- 该库本身只有 GUID 定义，迁移后 24 个 `GUID_IO_*` 常量在 NT10 内核中可见；仅作为后续 PnP/卷事件通知的公共头定义基础，未接入真实事件通知路径。

## 三、验证结果

| 验证 | 结果 | 日志 |
|---|---|---|
| 构建 | exit 0；exports=3333，exception_functions=1794，relocs=10248 (63/66 blocks) | `logs/build_round32_batch5b.log` |
| M1 内核自测 | `QEMU_M1_PASS`、`NT10_SELFTEST_PASS`、`NT10_R3_SYSCALL_PASS` | `logs/run_round32_batch5_m1.out`、`logs/qemu_m1_serial.log` |
| cmlib 整库自测 | `[cmlib-full] PASS full ReactOS sdk/lib/cmlib: init/root/addsubkey/find/value/check` | `logs/qemu_m1_serial.log:155` |
| dnslib 整库自测 | `[dnslib-full] PASS full ReactOS sdk/lib/dnslib: ip4/ip6 parse, Dns_StringToAddress, FamilyInfo, BuildFromDnsRecord A/AAAA/ATMA, DnsAddrArray, SaBlob, SaBlob_Query error` | `logs/qemu_m1_serial.log:156` |
| inflib 整库自测 | `[inflib-full] PASS full ReactOS sdk/lib/inflib: buffered parse/find/get, add section/line/field, InfWriteFile, InfOpenFile round-trip` | `logs/qemu_m1_serial.log:157` |
| tzlib 整库自测 | `[tzlib-full] PASS full ReactOS sdk/lib/tzlib: index mapping, QueryTimeZoneData, enumerate, AutoDaylight` | `logs/qemu_m1_serial.log:158` |
| ioevent 整库自测 | `[ioevent-full] PASS full ReactOS sdk/lib/ioevent: 24 PnP GUID definitions verified` | `logs/qemu_m1_serial.log:159` |

本轮只验证构建与 M1 内核自测；未重跑 Round31 的用户态综合脚本、SQLmap、Edge/Nmap 探针。

## 四、当前缺口（如实记录，下一批继续）

1. **fslib 尚未迁移**：`sdk/lib/fslib` 包含 btrfslib / cdfslib / ext2lib / ntfslib / vfatlib / vfatxlib，共约 3 万行、66 个文件；依赖 stdio/NDK/fmifs/NtWriteFile/NtFsControlFile，复杂度最高，留待下一批单独适配。
2. **库集成路径**：cmlib / dnslib / inflib / tzlib / ioevent 目前完成“整库源码 + 适配层 + 独立内核自测”，尚未全部接入各自真实的内核调用路径（例如真实 SYSTEM hive 整包加载仍走原有 cmlib 包装、网络 DNS 解析仍走原 `reactos_network.c`、INF 驱动安装尚未接 PnP 安装流程）。
3. **inflib host 侧 4 个 `.c`**：完整保留源码在树中但未参与内核编译。
4. **沿用未解决缺口**：lwIP 仍 IPv4-only；真实 SYSTEM hive 启动整包加载/块设备持久化未完成；VFAT 仍为只读挂载且缺目录枚举/写；AFD QUERY_HANDLES 为非 TDI 原生句柄；Edge 仍不能启动（DesktopUser 范围）；Nmap PE32 i386 缺 WoW64。
5. **tzlib 未接入内核时间 API**：当前仅提供 Win32 风格时区辅助库及测试，未替换内核/用户态系统时间查询路径。

## 五、构建产物 SHA256

- `nt10krnl.exe`：`dc1f4b99dcf038aa6f33faa31c0bf90db0f3a20f21ec94e361c526b4736a4d3b`
- `nt10krnl.pdb`：`985d4b0607e7b33037c2911c2a9d8a275c29e2d5c59b6272e29090fcb1b19b03`
- `BOOTX64.EFI`：`de1132367df39a5473e66a9a1c37c2412378c915adc94aa045e01f001a739852`
- `nt10krnl-esp.img`：`106cc1cf22fa3a3b812e31b267282d85696ee4bb3ce3c7761706f8188bc33bcd`

> 新增/修改（mainline）：`src/reactos_cmlib_full/`、`src/reactos_cmlib_adapter.c`、`src/reactos_dnslib_full/`、`src/reactos_dnslib_adapter.c`、`src/reactos_inflib_full/`、`src/reactos_inflib_adapter.c`、`src/reactos_tzlib_full/`、`src/reactos_tzlib_adapter.c`、`src/reactos_ioevent_full/`、`src/reactos_ioevent_adapter.c`、`env/agent_sources_kernel.txt`、`src/agent_selftest_kernel.c`、`dist/*`、本文件。
