# NT10 Round 37 交付文档：VFAT 目录枚举与内核 VFS / `NtQueryDirectoryFile` 集成

日期：2027-01-02
范围：Agent-KernelNetFS（内核 / 网络 / 文件系统 / 注册表 / I/O）
基线：`Cyril-caibao/cyril-nt10` 分支 `nt10-exc-seh-port`，Round 36 提交 `6a4941d6`
当前状态：已完成构建、M1 自测、原版 `python.exe` 用户态端到端验证并准备提交推送。

## 一、本轮结论

Round 31 挂载的 `D:` 只支持只读文件打开/读取，`D:\` 根目录和子目录没有目录句柄，`NtQueryDirectoryFile` 无法枚举 VFAT 卷。本轮补齐了这一真实内核路径：

- VFAT 解析器新增 `nt10_vfat_enum_dir()`：支持 FAT12/16 固定根目录、FAT32 根目录簇、子目录簇链，正确使用 LFN（校验和、序号掩码）并跳过删除项、卷标项、`.`/`..` 点目录项；
- 内核 `vfat_fs_lookup()` 改为三态处理（非 D: / 找到 / D: 路径缺失），打开 `D:\` 及 `D:\SUBDIR` 返回真实目录句柄，文件句柄继续保留原有只读读取路径；
- `NtQueryDirectoryFile` 增加 VFAT 分支：支持 `FileDirectoryInformation`、`FileFullDirectoryInformation`、`FileBothDirectoryInformation`、`FileNamesInformation`、`FileIdBothDirectoryInformation`、`FileIdFullDirectoryInformation` 的目录记录生成，支持通配符模式、`ReturnSingleEntry`、`RestartScan`、`NextEntryOffset` 链、缓冲区不足和 `STATUS_NO_MORE_FILES`；
- `FileNameInformation` 对 VFAT 句柄返回 `\??\D:\...` 而不是 Python 根路径；
- 新增两层内核自测（解析器目录枚举 + VFS 查询记录生成）和一层原版 `python.exe` / `ntdll.dll` 用户态端到端测试，全部 PASS。

## 二、代码改动

1. `src/reactos_vfat.h` / `src/reactos_vfat.c`
   - 新增 `nt10_vfat_dirent` 结构（ASCII 名称、名称长度、大小、首簇、属性、是否目录）和 `nt10_vfat_enum_dir(vol, path, index, out)`；
   - 新增 `NT10_VFAT_NO_MORE_FILES`（`0x80000006`）；
   - 目录枚举复用现有短名/LFN 逻辑：验证 LFN 校验和与 LFN 槽位掩码，输出 LFN 优先、否则 8.3 短名；跳过卷标与点目录项；
   - 链式目录通过 `vf_next_cluster()` 遍历子目录簇链，并限制遍历次数防止环；
   - 扩展 `reactos_vfat_selftest()`：在合成 FAT12 镜像上校验根目录条目顺序、LFN 长文件名、SUBDIR 目录项、子目录内条目及结束状态；在 FAT32 合成镜像上校验根目录条目。
2. `src/syscall.c`
   - `fs_entry_t` / `fs_lookup_t` 新增 `is_vfat`、`is_vfat_dir`、`vpath`（相对 VFAT 根目录的路径）；
   - `vfat_fs_lookup()` 返回三态并规范化 `D:\` 相对路径；打开目录时填充 `FILE_ATTRIBUTE_DIRECTORY`，文件仍按原 `nt10_vfat_read()` 读入堆缓冲；
   - `fs_handle_new()` 复制 VFAT 标志和 `vpath`；
   - 新增 `fs_vfat_query_dir()`（纯缓冲区记录生成器）和 `reactos_vfat_vfs_selftest()`；
   - `sys_query_directory_file_fs()` 在文件句柄检查后分发 VFAT 目录查询，校验用户缓冲区并回填 `IO_STATUS_BLOCK`；
   - `FileNameInformation` 对 VFAT 句柄拼装 `\??\D:\` + `vpath`。
3. `src/agent_selftest_kernel.c`
   - 注册并调用 `reactos_vfat_vfs_selftest()`。
4. 构建目录临时测试夹具（不提交到 Git 仓库，仅用于本地 QEMU 验证）
   - `build/tool/sqlmap_root/vfat.img`：在原 1.44MB FAT12 镜像上追加 `SUBDIR/IN.TXT`（原 `HELLO.TXT` 保持不变）；
   - `build/tool/sqlmap_root/r37_vfat_dir_test.py` + `build/tool/cmdline_r37_vfat.txt`；
   - 重新生成 `build/tool/tree.pak`。

## 三、验证结果

1. 内核构建
   - `bash env/build_nt10.sh > logs/build_round37_vfat_dir2.log 2>&1`，退出码 0。
   - PE 指标：节数 `33/33`；导出 `3333`；异常函数 `1984`（Round 36 为 `1976`）；重定位 `10266`，blocks `69`。
2. M1 QEMU 整机自测
   - `timeout 180 bash env/run_qemu_m1.sh > logs/run_round37_vfat_dir_m1.out 2>&1`，退出码 0；输出 `NT10_SELFTEST_PASS`、`QEMU_M1_PASS`。
   - 串口新增：
     - `[reactos-port] VFAT/FAT12/16/32 parser (..., directory enumeration incl. LFN/subdir/root, ...) : PASS`
     - `[reactos-port] VFAT VFS directory query (D:\ root/subdir handles, FileDirectory/FileNames records, wildcard pattern, SingleEntry/restart, NextEntryOffset chain) : PASS`
3. 原版 `python.exe` / `ntdll.dll` 用户态端到端
   - 命令：`bash env/run_qemu_cmdline.sh build/tool/cmdline_r37_vfat.txt 90 r37vfat`（日志 `logs/qemu_r37vfat_serial.log`）。
   - 串口关键结果（全部 PASS）：
     - `VFAT_D_ROOT_OPEN`：`NtCreateFile("\\??\\D:\\", FILE_LIST_DIRECTORY)` 返回 `STATUS_SUCCESS`；
     - `VFAT_D_ROOT_ENUM`：`NtQueryDirectoryFile` 枚举到 `HELLO.TXT`（archive，16 字节）和 `SUBDIR`（directory，0 字节），`Information=168`；
     - `VFAT_D_ROOT_END`：第二次查询返回 `0x80000006`（`STATUS_NO_MORE_FILES`）；
     - `VFAT_D_ROOT_PATTERN`：模式 `*.txt` 只返回 `HELLO.TXT`；
     - `VFAT_D_ROOT_NAMEINFO`：`FileNameInformation` 返回 `\\??\\D:\\`；
     - `VFAT_D_SUBDIR_OPEN` / `VFAT_D_SUBDIR_ENUM`：打开 `\\??\\D:\\SUBDIR` 并只枚举到 `IN.TXT`（13 字节）；
     - `VFAT_D_SUBDIR_SINGLE`：`ReturnSingleEntry=1` 返回 `IN.TXT`；
     - `VFAT_D_SUBDIR_END`：再次查询返回 `STATUS_NO_MORE_FILES`；
     - 结尾标记 `R37_VFAT_DIR_DONE PASS`，`python.exe` 退出状态 0。
   - 镜像挂载日志确认：`[vfat] mounted RAMFS image sqlmap\vfat.img bytes=1474560 as D: type=FAT12 bps=512 clusters=2847`。

## 四、调试记录

1. VFS 自测首次失败在 `Pattern` 分支：测试预期 `ReturnSingleEntry=1` + `*.txt` 后 `dir_index==2`，实际 `dir_index==1`。原因是 `ReturnSingleEntry` 命中第一个匹配项后立即返回，首次匹配就是 `HELLO.TXT`，索引正确值应为 1；修正测试预期后通过，查询实现本身未改。
2. 曾通过 `kprintf("%u", *(volatile u32 *)buf)` 打印 32 位寄存器值，日志出现高 32 位栈残留（`0x5a59585700000000`）；实际低 32 位为 0，测试判断使用 32 位 C 表达式不受影响，调试打印已移除。

## 五、已知边界（如实保留）

- VFAT 目前仍是**只读**：本轮只补目录枚举和目录句柄，不支持创建/写入/删除/重命名/截断，也不支持在 VFAT 上创建新目录或 LFN。
- 目录枚举中非 ASCII LFN 字符在内核当前 ASCII 名称路径中显示为 `?`；解析器内部仍解析完整 UTF-16 LFN 校验和与名称长度用于匹配。
- `FileIdBothDirectoryInformation` / `FileIdFullDirectoryInformation` 的 FileId 使用递增目录索引占位，不是持久 NTFS 风格文件 ID；`FileNamesInformation` 只输出名称与长度。
- 带模式首次查询无匹配时返回 `STATUS_NO_MORE_FILES`，未细分为 `STATUS_NO_SUCH_FILE`；与仓库现有 Python 目录查询分支保持一致。
- 历史缺口不变：lwIP IPv4-only；真实 SYSTEM hive 启动自动加载/块设备持久化未完成；AFD `QUERY_HANDLES` 非 TDI 原生句柄；Edge 启动受 DesktopUser 范围及 256MB syscall / 240MB mm 限制；Nmap PE32 i386 缺 WoW64；非内核对象句柄 `NtQueryObject` 返回 `NOT_IMPLEMENTED`；已迁移库仍需逐步替换原有真实内核路径。

## 六、构建产物 SHA256（`dist/SHA256SUMS.txt`）

- `dist/nt10krnl.exe`：`96f36f2fbcc45728e3d8d0f42be1cf65dc8902bc060acb64b80b1d8576834f14`
- `dist/nt10krnl.pdb`：`9469f99213cba89fec6dbf37fa9de0d6c2338389f869ed165c567bc4d97a4245`
- `dist/BOOTX64.EFI`：`9a85d0546f4789ec97f617823f522a36dade6ce8f682264fa6d8161699bdce0a`
- `dist/nt10krnl-esp.img`：`d35b151b8b0214816f3b88aa6eb526cf33054f9a16d5e5f77365e03cf3a5b1c8`
