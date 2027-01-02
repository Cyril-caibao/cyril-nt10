# NT10 交付文档 2027-01-02 — Round 27 追加：CMLIB/regf 真实注册表 hive + VFAT FAT12/16/32 解析器

本轮在 Round 27 原生 AFD 路径（commit `381d791b`）之后，按“持续迁移 ReactOS 领先部分、但保留 NT10 私有 PE10 内核、禁止 Wine/兼容层”的约束，追加两项 ReactOS 风格的内核基础能力：真实 Windows `regf` 注册表 hive 解析，以及只读 FAT12/16/32（VFAT/LFN）文件系统解析器。两项都已接入内核自测，全部 PASS。

## 1. CMLIB 风格真 Windows regf 注册表 hive 解析器（`src/reactos_cmlib.c`）

### 实现内容
- **Base block `regf`**：校验 `regf` 签名、root cell offset、hive bins size（4096 对齐），确认文件长度足够且首个 `hbin` 存在。
- **Hive bins 索引表**：按每个 `hbin` 头里的 `Size` 顺序扫描建立 bin 表（真实 SYSTEM hive 中存在 `0x1000/0x2000/0x3000/0x4000` 多种 bin 大小，不能假设每 4096 字节都有新 `hbin` 头），用二分查找定位 cell，并校验 cell 不跨 bin、不越界。
- **Cell 分配语义**：修正为 Windows 真实格式——有符号 32 位 cell size **负值 = 已分配**、正值 = 空闲；拒绝空闲/0/越界 cell。
- **Key node `nk`**：压缩单字节名与 UTF-16LE 宽名；稳定子键计数 `SubKeyCounts[0]` / `SubKeyLists[0]`；值列表 `ValueList`；递归深度上限 64、key/value 数量上限保护。
- **子键索引**：`lh`、`lf`（8 字节项）、`li`（4 字节项）、`ri`（多级子索引展开，栈式处理）。
- **Value node `vk`**：内联数据（`DataLength` 最高位 `0x80000000`，长度 ≤4）、普通 data cell、以及大于 `0x3FD8`（16344）字节的 `db` 大值分块列表（逐块拼接到临时缓冲区）。
- **自动路由**：`src/reactos_hive.c` 的 `nt10_reg_hive_load()` 检测输入前 4 字节为 `regf` 时自动转入 `nt10_regf_load()`，原有 NTH1 内存 hive 逻辑保持不变。
- **内核自测**：`reactos_cmlib_selftest()` 在内存合成合法 regf 镜像，覆盖根键、`lh`/`li` 子键索引、压缩/宽字符名称、默认值、DWORD/String、内联值、普通数据 cell、20000 字节 `db` 大值（两段分块）、多层子键，以及破坏头部后拒绝加载。

### 验证结果
- 内核 M1 自测：`[reactos-port] CMLIB/regf real hive parser (...) : PASS`，`kernel selftest failures=0`。
- **真实 Windows 10 19045 SYSTEM hive 宿主机解析验证**（`logs/cmlib_host_system_hive_20270102.log`）：
  - 输入：`extract/win10_19045/System32/config/SYSTEM`，大小 9,697,328 字节，真实 `regf` hive。
  - 结果：`REGF_HOST_RESULT st=0x00000000 keys=24370 values=61675 valbytes=2667272 bigvals=1 bigbytes=19792`
  - 说明：`keys=24370` 为导入的非根键数量，加上被合并的 hive 根键共 24,371 个 key；独立 Python 参考解析器统计同为 `keys=24371 values=61675 big=1`，完全一致。
- 目前真实 SYSTEM hive 仅完成“解析器 API + 宿主机真实 hive 验证”；内核启动时默认仍使用已有 NTH1 内存 hive，尚未把 9.7MB SYSTEM hive 自动加载进 4MiB 内核堆（受内核堆容量限制，后续需扩大内核池/分页加载）。

## 2. ReactOS VFAT/FAT12/16/32 只读解析器（`src/reactos_vfat.c` / `src/reactos_vfat.h`）

### 实现内容
- **BPB 校验与卷分类**：校验 0x55AA 引导签名、bytes/sector（512/1024/2048/4096）、sectors/cluster（2 的幂且 ≤128）、reserved/FAT 数量/root entries/total sectors/sectors-per-FAT；自动识别并校验 FAT12、FAT16、FAT32（包括 FAT32 的 `sectors_per_fat_16=0`、`root_cluster`、32 位总扇区字段）。
- **FAT 表解析**：
  - FAT12 12 位紧凑打包（奇偶簇号半字节处理、EOC/bad/free 判断）；
  - FAT16 16 位表项；
  - FAT32 28 位表项（忽略高 4 位保留位）；
  - 簇号范围与 FAT 容量检查，损坏/环链防护（最大遍历簇数上限）。
- **目录解析**：
  - FAT12/16 固定根目录区（root_entries 计算 root_dir_secs）；
  - FAT32 根目录簇链；
  - 子目录簇链；
  - 8.3 短文件名（去尾空格、`0x05` 转 `0xE5`、卷标项跳过、删除项跳过）；
  - VFAT LFN 长文件名（顺序号、`0x40` 结束标记、13 字符 UTF-16 拼接、短名 checksum 校验、缺失片段回退短名）；
  - 大小写不敏感的 `/` 或 `\` 路径逐级查找。
- **文件读取**：支持跨簇链读取、任意 offset 跳簇、读取长度截断到文件大小，校验簇链中途损坏。
- **内核自测**：内存合成 FAT12 镜像，覆盖卷标跳过、短名文件、LFN 文件（`Long File Name.txt`）、子目录（`SUBDIR/IN.TXT`）、跨簇 600 字节文件读取与偏移读取、坏 BPB/坏签名拒绝；另增加内存合成 FAT32 小卷（root cluster、32 位 FAT 表项、高 16 位簇号字段、`FILE.TXT` 读取）验证 FAT32 分支。

### 验证结果
- 内核 M1 自测：`[reactos-port] VFAT/FAT12/16/32 parser (...) : PASS`，`kernel selftest failures=0`。
- **宿主机真实 mkfs.vfat + mtools 镜像验证**（`logs/vfat_host_test_20270102.log`）：
  - 用 `mkfs.vfat -F 12/16/32` 分别生成 FAT12 2MiB、FAT16 24MiB、FAT32 48MiB 真实镜像，用 `mmd`/`mcopy` 拷入 5000 字节 `HELLO.TXT`、114 字节长文件名 `Long File Name.txt`、600 字节 `SUBDIR/IN.TXT`。
  - 三种格式全部：`MOUNT type=12/16/32 st=0x0`，三个文件 `OPEN` / `READ` 均成功且逐字节比较 `eq=1`。
- 当前 VFAT 为内存镜像解析器，尚未接入块设备层/挂载管理器；后续配合 virtio-blk/ATA 与 VFS 挂载路径即可作为真实磁盘驱动文件系统层。

## 2b. 原生 AFD 路径追加：EVENT_SELECT / ENUM_NETWORK_EVENTS 状态跟踪

在 Round 27 原生 `\Device\Afd` 驱动（`src/kernel_net_afd_native.c`）基础上继续补齐两个此前返回 `STATUS_NOT_SUPPORTED` 的 IOCTL：
- **`AFD_IO_EVENT_SELECT` (0x12087)**：按 `AFD_EVENT_SELECT_INFO` 读取 `EventObject`(u64) 和 `Events`(u32)，在 socket 上下文保存事件掩码并清除已消费掩码；传入 0/0 时按 ReactOS 语义清除选择。
- **`AFD_IO_ENUM_NETWORK_EVENTS` (0x1208b)**：按 `AFD_ENUM_NETWORK_EVENTS_INFO`（x64 共 0x34 字节：`HANDLE Event@0`、`ULONG PollEvents@8`、`NTSTATUS EventStatus[10]@0xC`）返回当前轮询就绪位（扣除已被消费的事件），并置位 `event_disabled_mask` 模拟 ReactOS 的一次性触发屏蔽；写回 `PollEvents` 与清零的 EventStatus 数组。
- 驱动初始化/上下文结构 `afd_native_ctx` 增加 `event_handle/event_select_mask/event_disabled_mask` 字段；内核自测在 SEND 后、RECEIVE 前验证 `EVENT_SELECT` 与 `ENUM_NETWORK_EVENTS` 能报告 `AFD_EVENT_RECEIVE` 就绪位。
- 边界说明：`EventObject` 目前只做句柄记录；NT10 当前 `NtCreateEvent` 仍返回占位假句柄、`NtWaitForSingleObject` 仍是直接成功桩，所以尚不能真正 `KeSetEvent` 唤醒应用等待线程；`QUERY_HANDLES`/`ENUM_ADDRESS_LIST` 仍返回 `STATUS_NOT_SUPPORTED`。

## 3. 接线与修改文件
- 新增：`src/reactos_cmlib.c`、`src/reactos_vfat.c`、`src/reactos_vfat.h`。
- 修改：`src/reactos_hive.c`（regf 自动识别路由）、`src/reactos_registry.h`（`nt10_regf_load` 等原型）、`src/agent_selftest_kernel.c`（调用 `reactos_vfat_selftest`）、`env/agent_sources_kernel.txt`（加入 `reactos_cmlib`、`reactos_vfat`）、`src/kernel_net_afd_native.c`（EVENT_SELECT/ENUM_NETWORK_EVENTS）。
- 产物：`dist/nt10krnl.exe`、`dist/nt10krnl.pdb`、`dist/BOOTX64.EFI`、`dist/SHA256SUMS.txt`（`nt10krnl-esp.img` 本地产物不入 git）。

## 4. 回归验证
- 内核 M1（最终构建）：`bash env/run_qemu_m1.sh` → `kernel selftest failures=0 total_ticks=161`，`NT10_SELFTEST_PASS`，`QEMU_M1_PASS`；CMLIB、VFAT、AFD native（含 event-select/enum-events）均 PASS。
- SQLmap 用户态回归：`bash env/run_qemu_sqlmap.sh` → 输出 `1.10.12.501#dev`，`PYTHON_ATTEMPT_EXIT status=0`（脚本自身打印 `QEMU exit=1` 属于脚本既有行为，Python 运行成功）。
- Edge 探针（`bash env/run_qemu_edge.sh`）：仍进入 `msedge_elf.dll` DllMain 后 `NtTerminateProcess exit_status=13`，无 `NT10_USER_EXCEPTION`；完整 Edge 仍未启动。
- Nmap 探针（`bash env/run_qemu_nmap.sh`）：`nmap.exe` 仍为 PE32 I386，`RESULT=UNSUPPORTED_MACHINE`；无 WoW64/32 位子系统，仍不能运行。

## 5. 产物哈希（最终构建）
- `dist/nt10krnl.exe`：1,182,864 字节，SHA256 `ca53119c04623e7a5bdba98b769cd7b7aa7def38e13bfbdb9668db747a474c99`
- `dist/nt10krnl.pdb`：528,384 字节，SHA256 `d3f9fcf87d8761206d07d0156db51d6cbc59830b7b84140c5cff43e8eadb22ea`
- `dist/BOOTX64.EFI`：17,125 字节，SHA256 `0e8eb3c5d7c25c2b45c01877aa4fbabfda559972585b57b086e012fb8e95ca2c`
- `dist/nt10krnl-esp.img`：134,217,728 字节，SHA256 `a8f0bc6ba1f72e66ca0a7009162ef55b8fbda0e57768c7d3b0c16090b1355582`
- PE 指标：节 33、导出 3333（原版 3091）、异常函数 1537、重定位 10490（65 块，原版 10078）。

## 6. 对照缺口清单自查
已补齐/推进：
- [x] CMLIB/regf 真实 Windows SYSTEM hive 读取（host 真实 hive 24371 keys / 61675 values 与参考解析一致，内核合成镜像自测 PASS）
- [x] VFAT/FAT12/16/32 只读解析器（真实 mkfs.vfat 三格式镜像 host 验证 + 内核 FAT12 自测 PASS）
- [x] Round 27 原生 AFD 驱动路径回归保持通过（SQLmap 仍成功）

仍缺少、本轮未伪造完成：
- [ ] 完整 Microsoft Edge 启动：缺完整 `msedge.dll` 及 Win32k/GDI/USER/CSRSS/COM/WinRT/USER32 大量实装（其中 Win32k/GDI/USER/CSRSS 属 DesktopUser 范围，本 agent 未越界修改）。
- [ ] Nmap 运行：官方 `nmap.exe` 为 PE32 i386，需 WoW64/32 位子系统与 32 位依赖 DLL，尚未实现。
- [ ] 真实 SYSTEM hive 默认开机加载到内核注册表树（需扩容内核堆或分页加载）。
- [ ] VFAT 接入真实块设备（virtio-blk/ATA）与 VFS/挂载管理器。
- [ ] AFD `EVENT_SELECT`/`ENUM_NETWORK_EVENTS` 已做状态跟踪（未接真实可等待事件 signal）；`QUERY_HANDLES`/`ENUM_ADDRESS_LIST`/QoS/`SIZE_*` 等高级 IOCTL 仍缺。
- [ ] virtio-net、MSI/SCM/WMI、完整 CMLIB hive 写回（regf 保存）等。

## 7. 备注
- 没有使用 Wine 或任何兼容层；没有整搬 ReactOS 源码，只按 NT10 ABI 移植并重写为独立模块。
- 所有 PASS 均来自实际构建后的 QEMU 内核自测或宿主机真实镜像解析日志，未伪造导出数/签名/运行结果。
- `logs/`、`build/` 不入 git；本交付文档与源码、`dist` 四个跟踪产物一并提交到 `Cyril-caibao/cyril-nt10` 的 `nt10-exc-seh-port` 分支。
