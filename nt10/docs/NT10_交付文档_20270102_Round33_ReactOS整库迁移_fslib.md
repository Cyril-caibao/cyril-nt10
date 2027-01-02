# NT10 Round 33 交付文档：ReactOS `sdk/lib/fslib` 整库迁移（cdfslib / vfatxlib / ext2lib）

日期：2027-01-02
范围：Agent-KernelNetFS（内核 / 网络 / 文件系统 / 注册表 / I/O）
上游参考：`/home/user/reactos-src`（HEAD `bfa36c0`）

## 一、本轮结论

本轮把 ReactOS 文件系统库整棵目录 `sdk/lib/fslib` **无删减**复制进 NT10 主线：

- 复制位置：`nt10-mainline/src/reactos_fslib_full/`
- 上游文件数：66 个（含 `btrfslib`、`cdfslib`、`ext2lib`、`ntfslib`、`vfatlib`（含 `check/` dosfsck）、`vfatxlib` 及根 `CMakeLists.txt`）
- 目录内只新增 1 个 NT10 公共兼容头 `reactos_fslib_port.h`，上游源文件全部保留；本轮对其中的 cdfslib、vfatxlib、ext2lib 做了 include 适配并编译进 NT10 内核。

本轮真正跑通并自测的子库：

| 子库 | 上游文件 | 适配方式 | M1 自测结果 |
|---|---|---|---|
| `cdfslib` | `cdfslib.c` | 改为公共 port 头；保留 CDFS 不可格式化、只读检查语义 | `CdfsFormat` 返回 FALSE，`CdfsChkdsk` 返回 TRUE 且 ExitStatus=0，`[cdfslib-full] PASS` |
| `vfatxlib` | `fatx.c`、`vfatxlib.c`、`vfatxlib.h` | 改为公共 port 头，`pshpack/poppack` 改 `#pragma pack(push,1/pop)` | `VfatxFormat` 在 NT10 RAMFS 上格式化 1 MiB 模拟盘，回读 boot sector 为 `FATX`、SectorsPerCluster=32、FATCount=1、FAT 起始 `F8 FF FF FF`、root dir 全 `0xFF`，`[vfatxlib-full] PASS` |
| `ext2lib` | 全部 9 个 `.c`（Badblock / Bitmap / Disk / Group / Inode / Memory / Mke2fs / Super / Uuid） | 改为公共 port 头；`Memory.c` 在 `RtlAllocateHeap(HEAP_ZERO_MEMORY)` 后补显式 `RtlZeroMemory`（NT10 的 `RtlAllocateHeap` 忽略该标志） | `Ext2Format` 在 NT10 RAMFS 上格式化 1 MiB 模拟盘，回读偏移 1024 的超级块：magic=`0xEF53`、log block size=0、blocks_count=1024、卷标=`NT10EXT2`，`[ext2lib-full] PASS` |

`ntfslib`、`btrfslib`、`vfatlib`（含 `check/` dosfsck）已整树复制、原样保留，尚未适配编译；后续轮次继续按子库接入。

## 二、新增适配代码

- `src/reactos_fslib_full/reactos_fslib_port.h`
  - 为 fslib 提供最小 NDK / FMIFS / DDK / Win32 类型面：`UCHAR/BYTE/BOOLEAN/USHORT/WORD/WCHAR/ULONG/UINT/DWORD/LONG/INT/BOOL/NTSTATUS/ULONG_PTR/SIZE_T`、`PCCH`、带 `QuadPart` 的 `LARGE_INTEGER`、`TIME_FIELDS`、`UNICODE_STRING`/`ANSI_STRING`/`STRING`、`OBJECT_ATTRIBUTES`、`IO_STATUS_BLOCK`（直接 `Status` 字段）、`GUID/UUID`、`MEDIA_TYPE` 完整枚举、`DISK_GEOMETRY`、`PARTITION_INFORMATION`、`CALLBACKCOMMAND`、`FMIFS_MEDIA_FLAG`、`PFMIFSCALLBACK`、`HEAP_ZERO_MEMORY` 等。
  - 把 `InitializeObjectAttributes`、`NtOpenFile`、`NtCreateFile`、`NtReadFile`、`NtWriteFile`、`NtDeviceIoControlFile`、`NtFsControlFile`、`NtClose`、`NtQuerySystemTime` 重定向到 `nt10_fslib_*` 桥。
- `src/reactos_fslib_adapter.c`
  - 通过 NT10 I/O 管理器（`nt10_io_sys_create`、`nt10_io_file_from_handle`、`nt10_io_read`、`nt10_io_write`、`nt10_io_close_handle`）实现上述文件操作桥。
  - 模拟块设备：固定报告 1 MiB 模拟盘（2048 扇区、512 字节/扇区、63 扇区/磁道、1 磁头、32 柱面），`IOCTL_DISK_GET_PARTITION_INFO` 返回 `PartitionLength=1 MiB`、`PartitionType=0x0B`、`PartitionNumber=1`、`RecognizedPartition=TRUE`。
  - `NtFsControlFile` 对 LOCK/UNLOCK/DISMOUNT 返回成功；`UuidCreate` 走内核导出 `ExUuidCreate`。
  - 三个自测：`reactos_cdfslib_full_selftest`、`reactos_vfatxlib_full_selftest`、`reactos_ext2lib_full_selftest`，挂在 `src/agent_selftest_kernel.c` 的 M1 自测链中。
- `env/agent_sources_kernel.txt` 增加 Batch 6 / 6b 条目：`reactos_fslib_adapter` + cdfslib/vfatxlib/fatx + ext2lib 9 个 `.c`。

## 三、构建与验证

- 构建命令：`cd nt10-mainline && bash env/build_nt10.sh > logs/build_round33_final.log 2>&1`，退出码 0。
- M1 自测：`timeout 180 bash env/run_qemu_m1.sh > logs/run_round33_final_m1.out 2>&1`，输出含 `NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`、`QEMU_M1_PASS`。
- 串口日志 `logs/qemu_m1_serial.log` 第 160/161/188 行分别为 cdfslib / vfatxlib / ext2lib 的 `[*-full] PASS`。
- 本轮 PE 指标：节数 33/33；导出 3333（原版 3091）；异常函数 1865（上轮 1794）；重定位 10256，blocks 63/67（上轮 10248）。
- 构建产物 SHA256：
  - `dist/nt10krnl.exe`：`6f29633c8d29ae1e7bca2314cc26d2ffabccaf13f496fe191f9bf1f9b5d65598`
  - `dist/nt10krnl.pdb`：`a4fc4962c91f803ca0f05ba7b9c520adaec61ddd98238e6a2f50a2b1137be396`
  - `dist/BOOTX64.EFI`：`7ce388667aa24b77fa346eef90942f9b0ef811f7c78c6e2c8bca19b3b4fc74c9`
  - `dist/nt10krnl-esp.img`：`f68431949991d6e5109ab20e1a715c548701a5a234f75d5c1b8e352f922df19c`

## 四、调试记录与已知边界

- 最初用 4 MiB / 16 MiB 模拟盘测 `Ext2Format`，在 `zero_blocks` 处失败。定位到 NT10 内核堆只有 4 MiB（`mm.c` 的 `HEAP_PAGES 1024`），RAMFS 写入扩展文件时 `kmalloc` 新尺寸失败；改用 1 MiB 模拟盘后 ext2 格式化与回读校验全部通过。这是测试盘容量受内核堆限制，不是绕过格式化逻辑。
- `Memory.c` 上游用 `RtlAllocateHeap(..., HEAP_ZERO_MEMORY, ...)` 依赖堆清零；NT10 的 `RtlAllocateHeap` 不实现该标志，因此在该处显式 `RtlZeroMemory`，其余上游逻辑未改。
- 本轮未改动的 fslib 子库：`vfatlib`（含 dosfsck 的 boot/check/common/fat/file/io/lfn 约 7.6k 行）、`ntfslib`（约 11k 行）、`btrfslib`（1587 行）仍为源码整树保留，尚未接入构建。
- 历史缺口仍在并如实保留：lwIP 仅 IPv4；真实 SYSTEM hive 启动整包加载与块设备持久化未完成；VFAT 真实内核路径的目录枚举/写仍未完成（本轮完成的是 ReactOS vfatxlib FATX 格式化、vfatlib 尚未编译）；AFD QUERY_HANDLES 仍非 TDI 原生句柄；Edge 启动仍在 DesktopUser 范围且受 256MB 系统调用 / 240MB mm 限制；Nmap PE32 i386 缺 WoW64；非内核对象 `NtQueryObject` 仍未实现；cmlib/dnslib/inflib/tzlib/ioevent/fslib 目前是整库 + adapter + 自测，尚未全部替换原有真实内核路径。

## 五、下一步

1. 继续适配 `fslib/vfatlib`（先解决 dosfsck 的 libc/NDK 依赖与 ntstrsafe shim，再接入 FAT12/16/32 格式化与 chkdsk 自测）。
2. 再推进 `ntfslib`、`btrfslib` 整库编译与最小只读/格式化路径自测。
3. 把已迁入的库逐步接到真实内核 I/O/文件系统路径，而不是只停留在 selftest。
