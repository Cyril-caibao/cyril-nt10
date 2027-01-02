# NT10 Round 35 交付文档：ReactOS `fslib/ntfslib` 整库接入

日期：2027-01-02
范围：Agent-KernelNetFS（内核 / 网络 / 文件系统 / 注册表 / I/O）
上游参考：`/home/user/reactos-src`（HEAD `bfa36c0`）

## 一、本轮结论

在 Round 33 已整树复制 `sdk/lib/fslib`、Round 34 完成 `vfatlib` 的基础上，本轮把 **`ntfslib` 整库**适配并编译进 NT10 内核，通过 M1 自测：

- `NtfsFormat` 在 16 MiB 稀疏模拟盘 `ntfs_sparse.img` 上完成 NTFS 快速格式化；
- 回读校验主/备引导扇区、`$MFT` 记录 0/1、`$MFTMirr` 与 `$MFT` 记录 0 一致性、`$LogFile` 全 0xFF、`$UpCase` 的 `'a' -> 'A'` 映射；
- 调用上游 `NtfsChkdsk` 确认返回 `TRUE`、`ExitStatus=0` 且产生输出；
- 串口输出 `[ntfslib-full] PASS ...`，整机 M1 `QEMU_M1_PASS`。

`ntfslib` 上游文件全部保留，未删减；目录共 7 个文件（约 11,117 行）：

- `ntfslib.c`、`bootsect.c`、`files.c`
- `ntfslib.h`、`data.h`、`refdata.h`
- `CMakeLists.txt`

本轮纳入构建的 `.c` 共 3 个：`ntfslib.c`、`bootsect.c`、`files.c`。

## 二、适配改动（仅 include / 类型 / 底层桥接，必要处注明）

1. `ntfslib/ntfslib.h`
   - 移除上游 ReactOS 头文件依赖，改引入公共兼容头 `../reactos_fslib_port.h`。
   - `<pshpack1.h>/<poppack.h>` 改为 `#pragma pack(push, 1)` / `#pragma pack(pop)`。
2. `ntfslib/ntfslib.c`、`bootsect.c`、`files.c`
   - `<debug.h>` 改为引入 `reactos_fslib_port.h`；`bootsect.c` 的 `<ntfslib.h>` 改为 `"ntfslib.h"`。
   - 仅改一处环境相关逻辑：`NtfsGetSystemTimeAsFileTime()` 原实现读取 `SharedUserData->SystemTime`；NT10 当前无 KUSER 共享页，且 `ntfslib.h` 中存在 `#define KeQuerySystemTime(t) NtfsGetSystemTimeAsFileTime(...)` 宏冲突，因此改为调用 `nt10_fslib_NtQuerySystemTime(&SystemTime)`。其余 ntfslib 业务逻辑未改（除下述上游缺陷修复）。
3. `reactos_fslib_port.h` 扩充（对前几轮 fslib 保持兼容）
   - 类型：`LARGE_INTEGER` 改为带匿名 `LowPart/HighPart/QD` 的联合（保留 `.u` 兼容）、`ULARGE_INTEGER`、`FILETIME/PFILETIME/LPFILETIME`、`DWORD32`、`PULONGLONG`、`ULLONG_MAX`。
   - 磁盘/IOCTL：`GET_LENGTH_INFORMATION`、`IOCTL_DISK_GET_LENGTH_INFO`、`STATUS_DISK_FULL`、`STATUS_END_OF_FILE`、`FILE_OPENED/FILE_CREATED/FILE_OVERWRITTEN/FILE_SUPERSEDED`、`ALIGN_UP_BY`。
   - 内核时间：新增 `KeQueryPerformanceCounter` 声明；`NtGetTickCount` 宏重定向到 `nt10_fslib_NtGetTickCount`。
4. `reactos_fslib_adapter.c`
   - 新增 `nt10_fslib_NtGetTickCount()`：返回 `KeQueryPerformanceCounter(NULL) / 10000`。
   - 因 NT10 内核堆仅 4 MiB，而 NTFS 格式化最小元数据约 10 MiB 且会大量写零/写 0xFF，新增**稀疏虚拟块设备**（仅测试辅助，不修改文件系统库）：
     - 磁盘 0：`ntfs_sparse.img`，16 MiB，分区类型 `PARTITION_IFS`；
     - 磁盘 1：`btrfs_sparse.img`，64 MiB，分区类型 `0x83`（预留给后续 btrfslib）；
     - 块大小 1024 字节，仅在写入非零内容时分配块，全零块回收，支持多块写入的读改写；
     - 在 `NtOpenFile/NtCreateFile` 命中稀疏路径时返回稀疏句柄；`NtDeviceIoControlFile` 支持 `IOCTL_DISK_GET_DRIVE_GEOMETRY`、`IOCTL_DISK_GET_LENGTH_INFO`、`IOCTL_DISK_GET_PARTITION_INFO`、`IOCTL_DISK_GET_PARTITION_INFO_EX`；`NtReadFile/NtWriteFile/NtFsControlFile` 路由到稀疏盘；`NtClose` 释放句柄。原有 1 MiB RAMFS 磁盘与 FAT12 自测逻辑保留不变。
   - 新增 `reactos_ntfslib_full_selftest()`：重置稀疏盘 → 调用 `NtfsFormat(..., FixedMedia, "NT10NTFS", ClusterSize=0)` → 校验 boot OEM=`NTFS`、BytesPerSector=512、SectorsPerCluster=1、总扇区=32767、MftLocation=16、MftMirrLocation=8208、签名 `0x55AA`；备份 boot 与主 boot 512 字节一致；`$MFT` 记录 0 和记录 1（偏移 `16*512+1024`）以 `FILE` 开头；`$MFTMirr` 记录 0 与 `$MFT` 记录 0 一致；`$LogFile` 首字节为 `0xFF`；`$UpCase` 偏移 `0x61*2` 条目为 `0x41`；最后调用 `NtfsChkdsk` 确认返回 `TRUE`、`ExitStatus=0` 且有输出回调。
5. `src/agent_selftest_kernel.c`、`env/agent_sources_kernel.txt`
   - 挂载 `reactos_ntfslib_full_selftest()`；新增 Batch 6d：`reactos_fslib_full/ntfslib/{ntfslib,bootsect,files}`。

## 三、上游 `ntfslib` 缺陷修复（必要的最小缺陷修复）

**问题**：`NtfsFormat` 在 16 MiB 盘默认 512 字节簇下完成全部元数据写入后，在清理阶段 `RtlFreeHeap(Mft)` 触发内核 #GP。崩溃点在 `kfree+0x50`，被合并的堆块 `next` 指针为 `0x8004000100000074`（非规范地址），即堆块头已被数据越界破坏。

**根因**：`ntfslib.c` 的 `ComputeLayout()` 中

```c
LAYOUT.SdsClusters = (ULONG)CEIL_DIV((ULONGLONG)NTFS_SDS_MIRROR + C, (ULONGLONG)C);
```

按公式只给 256 KiB 的 `$Secure:$SDS` 镜像后预留 **1 个簇**（512 字节簇时仅 512 字节）空间。但上游默认 8 个安全描述符在 `$SDS` 中按 16 字节对齐后的实际内容长度为 **924 字节**（各描述符长度 100/100/100/100/96/72/76/72，每项另加 0x14 头）。`WriteMetafiles()` 分配 `SdsClusters * 512 = 262656` 字节缓冲，在偏移 `0x40000 + SdSdsOff[i]` 写入镜像，最大写到偏移 `0x40000 + 924 = 263068`，越界 **412 字节**，破坏紧随其后的内核堆块头。

**修复**：在复制进 NT10 的 `src/reactos_fslib_full/ntfslib/ntfslib.c` 中保留原逻辑，仅把镜像后的保留余量改为固定 1024 字节：

```c
// NT10 fix: the default descriptor set occupies ~924 bytes, so reserving
// only one cluster after the 256 KiB mirror overflows the write buffer
// when the cluster size is 512 bytes. Reserve a full KiB of slack.
LAYOUT.SdsClusters = (ULONG)CEIL_DIV((ULONGLONG)NTFS_SDS_MIRROR + 1024ULL, (ULONGLONG)C);
```

修复后 512 字节簇布局 `SdsClusters` 从 513 变为 514，16 MiB 盘簇数足够，格式化完成且堆检查无异常。该修复已写入中文文档备注，便于后续回传上游。

## 四、构建与验证

- 构建：`cd nt10-mainline && bash env/build_nt10.sh > logs/build_round35_final.log 2>&1`，退出码 0。
- M1：`timeout 180 bash env/run_qemu_m1.sh > logs/run_round35_final_m1.out 2>&1`，退出码 0，输出 `NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`、`QEMU_M1_PASS`。
- 串口 `logs/qemu_m1_serial.log` 第 190 行：
  - `[ntfslib-full] PASS full ReactOS sdk/lib/fslib/ntfslib: NtfsFormat wrote NTFS boot/MFT/MFTMirr/UpCase metadata on sparse disk and NtfsChkdsk returned clean`
- 本轮 PE 指标：节数 33/33；导出 3333；异常函数 1951（上轮 1934）；重定位 10266，blocks 68（上轮 10266，blocks 63/68）。
- 构建产物 SHA256（`dist/SHA256SUMS.txt`）：
  - `dist/nt10krnl.exe`：`b993e1133a27cf49355f9b9e0deb9b2cf5ecfbe456e421359c44bfd785759b0a`
  - `dist/nt10krnl.pdb`：`f43044c680b69d7291a466abd69d654293afb1f271c9714ae18779e0a2c6b7c0`
  - `dist/BOOTX64.EFI`：`40517b0684bd663b38f60956ba0d2f0b1dadce606f90e27e59227e40e1e92b09`
  - `dist/nt10krnl-esp.img`：`5e00cacd26ddc98abfcfb5429b6ac1790b51f9cbc174e5bd9e1a0d27b5a3c207`

## 五、调试记录

1. 首次 `NtfsFormat` 在 `kfree+0x50` 崩溃；通过 PE map 与 `llvm-objdump` 定位 `kfree` 合并循环读取 `b->next` 时访问非规范地址，判断为堆块头越界破坏。逐项核对 `WriteMetafiles` 各缓冲区大小，发现 512 字节簇下 `$SDS` 镜像缓冲越界 412 字节，修复 `SdsClusters` 后格式化正常完成。
2. 自测初版把 `$MFT` 记录 1 偏移写成 `17 * 512`（实际落在记录 0 中间，读到全零），修正为 `16 * 512 + 1024`（即第 2 条 1024 字节 MFT 记录）后通过。
3. 调试期间的 `[ntfsdbg]` 打印与 `DPRINT1` 直通 `kprintf` 已全部移除，`reactos_fslib_port.h` 已恢复为 `DPRINT1(...) ((void)0)`；最终构建与日志无调试残留。

## 六、已知边界与下一步

- `sdk/lib/fslib` 中尚未编译接入的最后一个子库：`btrfslib`（1587 行；依赖 `drivers/filesystems/btrfs` 中的 `btrfs.h`、`btrfsioctl.h`、`crc32c.h`、`xxhash.h`、`blake2b-ref.c`、`crc32c.c`、`sha256.c`、`xxhash.c`）。稀疏盘 `btrfs_sparse.img`（64 MiB）已预留，后续轮次继续适配并完成自测。
- 上游 `ntfslib` 的 `NtfsChkdsk()` 本身是 STUB：仅输出 `stub, not implemented`、置 `*ExitStatus=STATUS_SUCCESS` 并返回 `TRUE`；本轮已验证该返回路径，不代表真实 NTFS 一致性检查。
- 本轮 `ntfslib` 自测覆盖格式化产物的引导区、`$MFT`/`$MFTMirr`/`$LogFile`/`$UpCase` 关键元数据，尚未覆盖真实 NTFS 文件/目录读写、属性解析和修复场景（上游库当前功能也以格式化为主）。
- 历史缺口不变并如实保留：lwIP IPv4-only；真实 SYSTEM hive 启动整包加载/块设备持久化未完成；AFD QUERY_HANDLES 非 TDI 原生句柄；Edge 启动属 DesktopUser 范围且受 256MB syscall / 240MB mm 限制；Nmap PE32 i386 缺 WoW64；非内核对象 `NtQueryObject` 未实现；已迁库仍需逐步替换原有真实内核路径。
