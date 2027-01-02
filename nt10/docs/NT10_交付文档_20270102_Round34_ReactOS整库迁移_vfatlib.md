# NT10 Round 34 交付文档：ReactOS `fslib/vfatlib`（含 dosfsck）整库接入

日期：2027-01-02
范围：Agent-KernelNetFS（内核 / 网络 / 文件系统 / 注册表 / I/O）
上游参考：`/home/user/reactos-src`（HEAD `bfa36c0`）

## 一、本轮结论

在 Round 33 已整树复制 `sdk/lib/fslib` 的基础上，本轮把其中的 **`vfatlib` 整库（含 `check/` dosfsck）** 适配并编译进 NT10 内核，通过 M1 自测：

- `VfatFormat` 在 1 MiB NT10 RAMFS 模拟盘上完成 FAT12 快速格式化；
- 回读校验 boot sector、FAT1、FAT2、根目录全部正确；
- `VfatChkdsk` 对刚格式化的卷执行只读检查/校验两遍，返回 `TRUE`、`ExitStatus=0`，输出 `0 files on disk`、`4096 bytes per cluster`、`251 clusters available`；
- 串口输出 `[vfatlib-full] PASS ...`，整机 M1 `QEMU_M1_PASS`。

`vfatlib` 上游文件全部保留，未删减；本轮纳入构建的 `.c` 共 12 个：

- 顶层：`vfatlib.c`、`common.c`、`fat12.c`、`fat16.c`、`fat32.c`
- `check/`：`boot.c`、`check.c`、`common.c`、`fat.c`、`file.c`、`io.c`、`lfn.c`

## 二、适配改动（仅 include / 类型 / 底层桥接，必要处注明）

1. `vfatlib/vfatlib.h`
   - 定义 `__REACTOS__`，启用上游已有的 ReactOS 分支（check 部分使用 NT API、VfatPrint 和 rosglue）。
   - 移除 `<stdio.h>/<stdlib.h>/<windef.h>/<winbase.h>/<ndk/*>/<fmifs/fmifs.h>`，改引入公共兼容头 `../reactos_fslib_port.h`。
   - `<pshpack1.h>/<poppack.h>` 改为 `#pragma pack(push, 1)` / `#pragma pack(pop)`。
2. `vfatlib/*.c`、`vfatlib/check/*.c`、`check/*.h`
   - `<debug.h>` / `<ntstrsafe.h>` / `<stdint.h>` 统一改为 `reactos_fslib_port.h`（check 下为 `../../reactos_fslib_port.h`）。
   - `check/*.c` 的 `"vfatlib.h"` 改为 `"../vfatlib.h"`；`check/dosfsck.h` 与 `check/fsck.fat.h` 中的 `"check/xxx.h"` 改为同目录 `"xxx.h"`。
   - `pshpack1.h`/`poppack.h` 改为 `#pragma pack(push, 1/pop)`。
3. `reactos_fslib_port.h` 扩充（对 cdfslib/vfatxlib/ext2lib 保持兼容）
   - 类型/宏：`uint8_t..int64_t`、`size_t/ssize_t/off_t/time_t/wchar_t`、`va_list` 及 `va_start/va_end`、`__RELFILE__`、`FIELD_OFFSET`、`OEM_STRING`、`TEXTOUTPUT`、`struct tm`、`INT_MAX`、`STATUS_ACCESS_DENIED`、`STATUS_DISK_CORRUPT_ERROR`。
   - 磁盘结构：`PARTITION_STYLE`、`PARTITION_INFORMATION_MBR/GPT/EX`、`PARTITION_FAT_12/16/FAT32/...` 常量、`IOCTL_DISK_GET_PARTITION_INFO_EX`、`FSCTL_IS_VOLUME_DIRTY`。
   - CRT/内核原语声明与重定向：`RtlFillMemory`、`RtlFreeOemString`、`RtlUnicodeStringToOemString`、`RtlStringCbPrintfA`、`RtlSecondsSince1970ToTime`、`time/localtime`、`sprintf/_snprintf/_vsnprintf`、`str*/mem*`、`toupper/tolower/islower/isdigit/isspace`、`min`、`exit`、`wcstombs`、`NtCurrentProcess`、`NtTerminateProcess -> nt10_fslib_NtTerminateProcess`。
4. `reactos_fslib_adapter.c`
   - 新增 `IOCTL_DISK_GET_PARTITION_INFO_EX`，返回 MBR 分区信息；当前模拟盘固定 1 MiB，分区类型由原来的 `0x0B` 改为 `PARTITION_FAT_12`（1 MiB 卷按 FAT12 处理，避免 `VfatFormat` 误选 FAT32 路径）。
   - 新增 `FSCTL_IS_VOLUME_DIRTY` 返回干净状态（格式化后 `fs_isdirty` 为 FALSE）。
   - 修复 `NtOpenFile` 写权限判断 Bug：此前用 `DesiredAccess & (FILE_GENERIC_WRITE | GENERIC_WRITE)` 判定写打开，而 `FILE_GENERIC_READ` 与 `FILE_GENERIC_WRITE` 共享 `0x00120000` 公共位，导致只读打开被误判为写打开并走 `FILE_OVERWRITE_IF` 截断卷文件；现改为判断 `FILE_WRITE_DATA | FILE_APPEND_DATA | GENERIC_WRITE`。该修复同时使 `VfatChkdsk` 只读打开不再截断卷。
   - 新增内核环境兼容函数：`nt10_fslib_NtTerminateProcess`（不杀内核，仅打印并返回成功）、`RtlStringCbPrintfA`（转 `_vsnprintf`）、`time`（`KeQuerySystemTime` + `RtlTimeToSecondsSince1970`）、`localtime`（`RtlTimeToTimeFields` 填 `struct tm`）。
   - 新增 `reactos_vfatlib_full_selftest()`：预建 `c:\temp\fat12.img`，调用 `VfatFormat`，校验 boot sector 的 OEM `MSWIN4.1`、跳转 `EB 3C 90`、BytesPerSector=512、SectorsPerCluster=8、ReservedSectors=1、FATCount=2、RootEntries=512、Media=0xF8、FATSectors=1、SysType `FAT12`、卷标 `NT10FAT12`、签名 `0x55AA`；校验 FAT1/FAT2 起始 `F8 FF FF`；校验根目录首扇区全 0；再调用 `VfatChkdsk` 验证干净。
5. 显式清零适配（NT10 的 `RtlAllocateHeap` 忽略 `HEAP_ZERO_MEMORY`）
   - `vfatlib/common.c` 的 `FatWipeSectors` 在分配擦除缓冲后补 `RtlZeroMemory(Buffer, Length)`，否则全格式化擦除盘时会把未清零内存写盘。
   - `vfatlib/check/common.c` 的 `vfcalloc` 在分配后补 `RtlZeroMemory(ptr, size * count)`。

## 三、构建与验证

- 构建：`cd nt10-mainline && bash env/build_nt10.sh > logs/build_round34_final.log 2>&1`，退出码 0。
- M1：`timeout 180 bash env/run_qemu_m1.sh > logs/run_round34_final_m1.out 2>&1`，退出码 0，输出 `NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`、`QEMU_M1_PASS`。
- 串口 `logs/qemu_m1_serial.log`：
  - 第 160 行 `[cdfslib-full] PASS`
  - 第 161 行 `[vfatxlib-full] PASS`
  - 第 188 行 `[ext2lib-full] PASS`
  - 第 189 行 `[vfatlib-full] PASS full ReactOS sdk/lib/fslib/vfatlib: VfatFormat wrote FAT12 boot/FAT/root dir and VfatChkdsk verified it clean`
- 本轮 PE 指标：节数 33/33；导出 3333；异常函数 1934（上轮 1865）；重定位 10266，blocks 63/68（上轮 10256）。
- 构建产物 SHA256：
  - `dist/nt10krnl.exe`：`66e2c88ac21d290c754e52358fd18e54b06fdf297abf9e607b9f107f694345f2`
  - `dist/nt10krnl.pdb`：`af60fe2cb370cd6c13a9f62fb871adf5f278b416940cccb97a9de2cf6d911f31`
  - `dist/BOOTX64.EFI`：`c04e683251ca2c0827188f4595877372428147c4139774418e59d424ded27502`
  - `dist/nt10krnl-esp.img`：`71156af084b0b11813016ee773a5fe08ac61d26a05141d09e05ff55b1704571f`

## 四、调试记录

1. 首次测试 `VfatFormat` 返回 TRUE，但 boot sector 校验失败。回读发现 boot sector 实际是 FAT32 结构（保留扇区 32、RootEntries=0、FAT32 字段等）。原因是模拟盘 `PARTITION_INFORMATION_EX` / `PARTITION_INFORMATION` 一直返回 `PartitionType=0x0B`（FAT32），`VfatFormat` 据此选择 `Fat32Format`，而 1 MiB 磁盘不适合 FAT32。把 1 MiB 模拟盘分区类型改为 `PARTITION_FAT_12` 后进入 `Fat12Format`，boot/FAT/root 全部符合 FAT12 预期。
2. 随后 `VfatChkdsk` 报 `Logical sector size is zero.`。插桩发现 `fs_open` 只读打开后卷文件被截断为 0。根因是 `nt10_fslib_NtOpenFile` 的写权限判断把 `FILE_GENERIC_READ` 误判为写（`FILE_GENERIC_WRITE` 与 `FILE_GENERIC_READ` 有公共位），走了 `FILE_OVERWRITE_IF`。改为检查 `FILE_WRITE_DATA | FILE_APPEND_DATA | GENERIC_WRITE` 后，只读 `fs_open` 走 `FILE_OPEN`，`VfatChkdsk` 两遍检查通过。
3. 调试用 `[vfatdbg]`、`[bootdbg]` 打印与 DPRINT1 临时直通均已从源码移除，最终日志无调试残留。

## 五、已知边界与下一步

- `sdk/lib/fslib` 中尚未编译接入的子库：`ntfslib`（约 11k 行）、`btrfslib`（1587 行）；源码整树仍在 `src/reactos_fslib_full/` 原样保留，后续轮次继续适配。
- 本轮格式化/检查跑在 1 MiB 模拟盘（FAT12）；受 NT10 4 MiB 内核堆限制，尚未在更大 FAT16/FAT32 模拟盘上跑 `VfatFormat`，也未做带实际文件/目录的 dosfsck 修复测试（只测了空卷格式化 + 只读校验）。
- 上游 dosfsck 的 LFN 非 ASCII 转换依赖 `wcstombs(NULL, ...)` 查询长度；NT10 `compat_crt.c` 现有 `wcstombs` 在 `dest==NULL` 时返回 0，ASCII 长文件名路径未在本轮自测覆盖，后续可补 LFN 场景测试或适配 `wcstombs` 语义。
- `VfatChkdsk` 的错误退出路径 `NtTerminateProcess` 目前是“打印并返回成功”的非致命桩（`exit()` 后续仍会 `while(1)`），正常路径不会触发；用于防止内核被错误检查路径直接终止。
- 历史缺口不变并如实保留：lwIP IPv4-only；真实 SYSTEM hive 启动整包加载/块设备持久化未完成；AFD QUERY_HANDLES 非 TDI 原生句柄；Edge 启动仍受 DesktopUser 范围及 256MB syscall / 240MB mm 限制；Nmap 缺 WoW64；非内核对象 `NtQueryObject` 未实现；已迁库仍需逐步替换原有真实内核路径。
