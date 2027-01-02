# NT10 Round 36 交付文档：ReactOS `fslib/btrfslib` 整库接入（`sdk/lib/fslib` 全部子库完成）

日期：2027-01-02
范围：Agent-KernelNetFS（内核 / 网络 / 文件系统 / 注册表 / I/O）
上游参考：`/home/user/reactos-src`（HEAD `bfa36c0`）

## 一、本轮结论

Round 35 已完成 `ntfslib` 并推送（提交 `aafc0b40`）。本轮完成 `sdk/lib/fslib` 最后一个子库 **`btrfslib`** 的整库适配、编译与 M1 自测：

- `BtrfsFormat` 在 80 MiB 稀疏模拟盘 `btrfs_sparse.img` 上完成 Btrfs 格式化；
- 回读校验主/备超级块（0x10000 与 0x4000000）的 magic、容量、扇区/节点大小、卷标、incompat 标志和 CRC32C 校验和；
- 解析超级块 `sys_chunk_array` 中的系统 chunk，将 chunk tree 逻辑地址映射到稀疏盘物理地址，校验 chunk tree 头（`tree_id=BTRFS_ROOT_CHUNK`、`fs_uuid`、`num_items`、CRC32C）；
- 在 chunk tree 叶子中查找 metadata chunk 项并映射 root tree，校验 root tree 头（`tree_id=BTRFS_ROOT_ROOT`、`num_items`、CRC32C）；
- 对 CRC32C、XXH64、SHA-256、BLAKE2b-256 四个校验原语做已知答案测试（KAT）；
- 串口输出 `[btrfslib-full] PASS ...`，整机 M1 `QEMU_M1_PASS`。

至此 **`sdk/lib/fslib` 全部六个子库（cdfslib、vfatxlib、ext2lib、vfatlib、ntfslib、btrfslib）均已完成整库复制、适配、编译和 M1 自测**。

## 二、迁移文件（上游文件未删减）

1. `src/reactos_fslib_full/btrfslib/`
   - 上游 `sdk/lib/fslib/btrfslib` 整目录保留：`btrfslib.c`（1587 行）、`CMakeLists.txt`。
2. `src/reactos_fslib_full/drivers_btrfs/`
   - 上游 `drivers/filesystems/btrfs` 中 btrfslib 依赖文件整文件复制保留：
     - 头文件：`btrfs.h`、`btrfsioctl.h`、`crc32c.h`、`xxhash.h`、`blake2-impl.h`
     - 源文件：`crc32c.c`、`crc32c.S`（保留，不参与当前内核链接）、`xxhash.c`、`blake2b-ref.c`、`sha256.c`
   - 本轮纳入构建的 `.c` 共 5 个：`btrfslib.c` + `crc32c.c` + `xxhash.c` + `blake2b-ref.c` + `sha256.c`。

## 三、适配改动（仅 include / 类型 / 底层桥接，业务逻辑未改）

1. `btrfslib/btrfslib.c`
   - 顶部统一为 `#define __REACTOS__ 1` + `../reactos_fslib_port.h` + `stdbool.h` + 依赖头（`../drivers_btrfs/{btrfs,btrfsioctl,crc32c,xxhash}.h`）；`<fmifs/fmifs.h>` 在 ReactOS 分支外，替换为公共兼容头占位，未改 FMIFS 回调类型。
   - 增加 `min/max` 宏（原库依赖 Windows 头文件宏，且 btrfslib 中为 64 位参数）。
   - `GetSystemTimeAsFileTime()`：原 ReactOS 实现读 `SharedUserData->SystemTime`，NT10 无 KUSER 共享页；改为调用 `nt10_fslib_NtQuerySystemTime()`（底层 `KeQuerySystemTime`）。这是唯一时间来源相关修改。
   - 其余格式化、chunk/tree 构建、校验和选择、抹除/探测等逻辑保持上游原样。
2. 依赖文件 include 适配（不涉及算法逻辑）
   - `blake2-impl.h`、`blake2b-ref.c`、`sha256.c`：标准 C 头改为引入 `reactos_fslib_port.h` 提供的类型/内存函数声明。
   - `crc32c.c`：`sal.h` 宏由 port 头的 `_In_`/`_In_reads_bytes_` 空宏提供；定义 `_X86_`/`_AMD64_` 不使用，从而编译上游自带的纯 C `calc_crc32c_sw()` 与 `crctable`（不链接 `crc32c.S` 汇编版本，`.S` 文件完整保留）。
   - `xxhash.c`：内存函数固定走 `RtlAllocateHeap/RtlFreeHeap` 堆路径；标准库头改为 port；`_byteswap_ulong/_byteswap_uint64` 由 port 头映射到 `__builtin_bswap32/64`。
3. `reactos_fslib_port.h` 扩充（保持前几轮 fslib 兼容）
   - 列表/类型：`HMODULE`、`LIST_ENTRY` 及 `InitializeListHead/IsListEmpty/InsertTailList/InsertHeadList/RemoveEntryList`、`CONTAINING_RECORD`、`UINT64`、`POINTER_32`、`_In_reads_bytes_` 等 SAL 空宏、`_byteswap_*` 内建映射。
   - I/O 与结构：`FILE_DEVICE_UNKNOWN/CONTROLLER/MASS_STORAGE`、`METHOD_IN_DIRECT/OUT_DIRECT/NEITHER`、`FILE_WRITE_ACCESS`、`MOUNTDEV_NAME`、`ATA_PASS_THROUGH_EX`、`IDENTIFY_DEVICE_DATA`、`IOCTL_ATA_PASS_THROUGH`、`ATA_FLAGS_DATA_IN`、`IDE_COMMAND_IDENTIFY`、`DEVICE_MANAGE_DATA_SET_ATTRIBUTES`、`DeviceDsmAction_Trim`、`DEVICE_DSM_FLAG_*`、`IOCTL_STORAGE_MANAGE_DATA_SET_ATTRIBUTES`。
   - 状态码与原语声明：`STATUS_BUFFER_OVERFLOW`、`STATUS_INVALID_VOLUME_LABEL`、`STATUS_INTERNAL_ERROR`、`STATUS_PRIVILEGE_NOT_HELD`、`RtlRandom`、`RtlCompareMemory`、`wcslen`。
4. `reactos_fslib_adapter.c`
   - 稀疏测试盘 `btrfs_sparse.img` 大小由 64 MiB 调整为 **80 MiB**：Btrfs 第二个超级块固定位于 0x4000000（正好 64 MiB），64 MiB 整盘无法容纳 4 KiB 超级块；80 MiB 同时容纳两个超级块及 system/metadata chunk 区。稀疏块设备仅测试辅助，不改变文件系统库。
   - 新增 `reactos_btrfslib_full_selftest()`：
     - 重置稀疏盘，调用 `BtrfsFormat(..., QuickFormat=TRUE, BackwardCompatible=FALSE, FixedMedia, "NT10BTRFS", 0)`，要求返回 TRUE 且收到 PROGRESS 回调；
     - 读主超级块（0x10000）校验 `BTRFS_MAGIC`、`total_bytes=80 MiB`、`sector_size=4096`（因模拟盘几何返回 512，库默认按 4K 扇区处理）、`node_size=0x4000`、`num_devices=1`、`csum_type=CRC32C`、卷标 `NT10BTRFS`、`incompat_flags` 含 `MIXED_BACKREF|BIG_METADATA`、`root_tree_addr/chunk_tree_addr` 非零、CRC32C 校验和正确；
     - 读备份超级块（0x4000000）校验 magic、`sb_phys_addr=0x4000000`、total_bytes、卷标与校验和；
     - 解析 `sys_chunk_array`：`KEY{obj_id=0x100,obj_type=TYPE_CHUNK_ITEM}`，按 chunk 逻辑偏移与 stripe 物理偏移映射 `chunk_tree_addr`，校验 chunk tree 的 `tree_id=BTRFS_ROOT_CHUNK`、`fs_uuid` 与主超级块一致、`num_items>0`、CRC32C；
     - 遍历 chunk tree 叶子查找 `BLOCK_FLAG_METADATA` 的 `TYPE_CHUNK_ITEM`，映射 `root_tree_addr`，校验 root tree 的 `tree_id=BTRFS_ROOT_ROOT`、`num_items>0`、CRC32C；
     - KAT：CRC32C("123456789") 最终值 `0xE3069283`、XXH64("",0,0)=`0xEF46DB3751D8E999`、SHA-256("abc")=`ba7816bf...f20015ad`、BLAKE2b-256("abc")=`bddd813c...68d52319`。
5. `src/agent_selftest_kernel.c`、`env/agent_sources_kernel.txt`
   - 挂载 `reactos_btrfslib_full_selftest()`；
   - 源码清单新增：`reactos_fslib_full/btrfslib/btrfslib`、`reactos_fslib_full/drivers_btrfs/{crc32c,xxhash,blake2b-ref,sha256}`。

## 四、构建与验证

- 构建：`cd nt10-mainline && bash env/build_nt10.sh > logs/build_round36_btrfs.log 2>&1`，退出码 0。
- M1：`timeout 180 bash env/run_qemu_m1.sh > logs/run_round36_btrfs_m1.out 2>&1`，退出码 0，输出 `NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`、`QEMU_M1_PASS`。
- 串口 `logs/qemu_m1_serial.log` 第 190–191 行：
  - `[ntfslib-full] PASS ...`
  - `[btrfslib-full] PASS full ReactOS sdk/lib/fslib/btrfslib: BtrfsFormat wrote CRC32C-verified superblocks + chunk/root trees on sparse disk`
- 本轮 PE 指标：节数 33/33；导出 3333；异常函数 1976（上轮 1951）；重定位 10266，blocks 69（上轮 10266，blocks 68）。
- 构建产物 SHA256（`dist/SHA256SUMS.txt`）：
  - `dist/nt10krnl.exe`：`03d5384ebdf79a695547130110177dea5a6502e52026f13498b457b091578007`
  - `dist/nt10krnl.pdb`：`48feb8276112201b3f8603003f2f0db2970dab8608d41f13bffb54a03e274cf0`
  - `dist/BOOTX64.EFI`：`44db8f27ecfdeeb25d57d4ae3f31f18080965fb86e3c5bf0bc30be89dc14212b`
  - `dist/nt10krnl-esp.img`：`af716401691f9b916e13d073fd75a91bf829884bab054d21b51c5079da969f27`

## 五、调试记录

1. 初次链接失败：`xxhash.c` 在 `_MSC_VER` 分支引用 `_byteswap_ulong/_byteswap_uint64`，NT10 内核无 msvcrt 对应符号。在 `reactos_fslib_port.h` 用 `__builtin_bswap32/64` 映射后，`xxhash` 编译链接通过。
2. 64 MiB 稀疏盘与 Btrfs 第二超级块位置（0x4000000）重叠，第二个超级块无法写入；调整为 80 MiB 后主/备超级块均正常写入并回读。
3. `btrfslib.c` 原先在 `__REACTOS__` 分支引用 `<fmifs/fmifs.h>`，已由公共 port 头提供 FMIFS 类型；最终构建无错误，M1 一次通过。

## 六、已知边界与下一步

- 上游 `btrfslib` 的 `BtrfsChkdsk()` 本身是 STUB（输出 `stub, not implemented`、`ExitStatus=STATUS_SUCCESS`、返回 TRUE）；本轮同样只验证该返回路径，不代表真实 Btrfs 一致性检查。
- 本轮 `BtrfsFormat` 只测试默认 `CSUM_TYPE_CRC32C` 的完整格式化与树校验；XXH64/SHA-256/BLAKE2b-256 通过 KAT 验证原语正确，但未逐一跑非 CRC 校验类型的完整格式化。`BtrfsFormat` 的真实挂载/文件读写需要 WinBtrfs 内核驱动，不属于 `sdk/lib/fslib` 格式化库范围，未在本轮接入。
- `crc32c.S` 已原样复制保留，但当前内核构建不汇编 MASM 风格 `.S`，因此运行时使用上游 `crc32c.c` 的纯 C `calc_crc32c_sw()`（软件查表）路径；`calc_crc32c_hw` 未编译，功能正确性不受影响。
- 历史缺口不变并如实保留：lwIP IPv4-only；真实 SYSTEM hive 启动整包加载/块设备持久化未完成；AFD QUERY_HANDLES 非 TDI 原生句柄；Edge 启动属 DesktopUser 范围且受 256MB syscall / 240MB mm 限制；Nmap PE32 i386 缺 WoW64；非内核对象 `NtQueryObject` 未实现；已迁库仍需逐步替换原有真实内核路径。
