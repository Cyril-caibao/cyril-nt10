# NT10 Round 38 交付文档：VFAT 读写、UTF-16 LFN 透传与真实 FileId

日期：2027-01-02
范围：Agent-KernelNetFS（内核 / 网络 / 文件系统 / 注册表 / I/O）
基线：`Cyril-caibao/cyril-nt10` 分支 `nt10-exc-seh-port`，Round 37 提交 `b4592fad`
当前状态：已完成构建、M1 自测、原版 `python.exe` / `ntdll.dll` 端到端验证，已准备提交推送。

## 一、本轮结论

Round 37 留下的两项 VFAT 缺口本轮已经落地修复：

1. **VFAT 不再是只读**：补齐创建（含目录与 VFAT LFN 槽位生成）、写入/覆盖/稀疏扩展、EOF 截断/扩展、删除（delete-on-close）、重命名（含替换已存在目标、同目录仅大小写改名）；所有 FAT 副本同步更新，簇分配/释放使用真实 FAT12/16/32 表项。
2. **非 ASCII LFN 使用 UTF-16 透传**：不再把中文等非 ASCII 字符压成 `?`。`D:` 路径在 `NtCreateFile`/`NtOpenFile`/`NtQueryAttributesFile`/`NtQueryFullAttributesFile` 中从 `OBJECT_ATTRIBUTES.ObjectName` 直接读取 UTF-16；目录枚举记录、通配符匹配、`FileNameInformation` 都输出原始 UTF-16 LFN。
3. **FileId 使用真实目录项派生**：`FileIdInformation` 以及 `FileIdBothDirectoryInformation`/`FileIdFullDirectoryInformation` 的 FileId 改为 `目录项 SFN 槽位绝对字节偏移 / 32 + 1`，不再用递增的目录索引占位；同一个文件重复打开或目录查询时 FileId 保持一致，重命名后随新目录项变化。

以上能力已在内核合成镜像自测和原版 `python.exe`（含 `ntdll.dll` 直接调用与 Python 原生 `open()`）上全部验证通过。

## 二、代码改动

1. `src/reactos_vfat.h` / `src/reactos_vfat.c`
   - 卷结构改为可变镜像 `u8 *img`，新增读写 API 声明：`nt10_vfat_open_w`、`nt10_vfat_enum_dir_w`、`nt10_vfat_create`、`nt10_vfat_delete`、`nt10_vfat_dir_is_empty`、`nt10_vfat_rename`、`nt10_vfat_write`、`nt10_vfat_truncate`；
   - `nt10_vfat_entry` / `nt10_vfat_dirent` 新增 UTF-16 名称（`name[256]` / `wname[256]`）、名称长度、FAT 属性、SFN 槽位绝对偏移 `slot_off` 与整个 LFN+SFN 槽位偏移数组 `slot_offs[]`；
   - 路径查找改为宽字符逐段比较（仅 ASCII 大小写折叠，非 ASCII 原样保留），目录枚举同时输出 UTF-16 精确名称与兼容的 ASCII 视图；
   - 新增 FAT12/16/32 表项读写（`vf_fat_get_raw` / `vf_fat_set_raw`，写时同步所有 FAT 副本）、空闲簇分配、簇链释放、按簇号定位、按偏移写数据、范围补零；
   - 目录项创建：校验非法字符与长度；自动判断是否可直接使用 8.3 短名；需要 LFN 时生成带 `~N` 数值尾部的唯一 8.3 短名，按 VFAT 规则计算短名校验和并逆序写入 LFN 槽（首槽带 `0x40`），LFN 槽与 SFN 槽连续分配；目录满时自动扩展目录簇链（FAT12/16 固定根目录不可扩展，满则返回磁盘满）；
   - 创建目录时初始化 `.` 与 `..` 目录项；重命名目录跨父目录移动时更新 `..` 指向；
   - 写入支持在已有 EOF 内覆盖、跨簇扩展、EOF 之外稀疏写入自动补零、FAT 4GB 文件大小边界检查；
   - 截断支持缩小释放多余簇链、截断为 0 释放首簇并将首簇置 0、以及截断工具用于扩展补零；
   - 删除先检查目录是否为空，再标记全部 LFN+SFN 槽为 `0xE5` 并释放文件/目录簇链；
   - 重命名支持宽字符新名称、同目录改名、仅大小写改名、`ReplaceIfExists` 覆盖目标文件、目标为目录时的非空检查，以及同目录无空闲槽时先释放旧槽再重试；
   - 新增 `vfat_st_rw()` 内核自测：在合成 FAT12 镜像上验证中文 LFN 文件创建、UTF-16 名称匹配、跨两簇写入 700 字节、覆盖写、稀疏写、截断缩小/置 0、目录创建与非空删除拒绝、子文件读写、宽字符 LFN 重命名、删除后不可打开、仅大小写改名等；
   - 更新 `vf_lower` 等辅助函数与 LFN 槽位记录。
2. `src/syscall.c`
   - 新增 `fs_oa_lower_w()`：从对象属性直接提取 UTF-16 名称（保留大小写），替换只用于旧 RAMFS ASCII 路径的 `fs_oa_lower()`；
   - `fs_entry_t` / `fs_lookup_t` 新增 `wvpath[260]`、`wvpath_len`、`vfat_slot_off`、`delete_pending`；
   - 新增宽字符 `D:` 路径规范化（兼容 `\??\D:\...`、`\\?\D:\...`、`D:\...`、正反斜杠）、`vfat_path_is_d_w()`、`vfat_fs_lookup_w()`；实现 `fs_lookup_w()` 宽路径查找并按字节填充旧 ASCII 视图；
   - `sys_create_file()`：识别 D: 宽路径后走新增的 `sys_create_file_vfat()`，支持 `FILE_SUPERSEDE` (0)、`FILE_OPEN` (1)、`FILE_CREATE` (2)、`FILE_OPEN_IF` (3)、`FILE_OVERWRITE` (4)、`FILE_OVERWRITE_IF` (5)，并检查 `FILE_DIRECTORY_FILE`/`FILE_NON_DIRECTORY_FILE` 选项；返回真实 legacy 文件/目录句柄；
   - `NtOpenFile`、`NtQueryAttributesFile`、`NtQueryFullAttributesFile` 改用宽路径 `fs_lookup_w()`；
   - `sys_read_file()` 对 VFAT 文件改为按需从卷实时读取（不再依赖打开时的缓存），支持字节偏移与 EOF 截断；
   - `sys_write_file()` 接入 `nt10_vfat_write()`，实时更新句柄 `pos`/`size` 与真实 FileId 槽位；
   - `sys_set_information_file()` 对 VFAT 句柄实现：
     - class 10（`FileRenameInformation`）：解析 `ReplaceIfExists`/`RootDirectory`/`FileNameLength`/UTF-16 文件名，支持绝对路径、D: 相对路径、相对当前目录文件名，调用 `nt10_vfat_rename()` 后同步句柄宽/窄路径与显示名；
     - class 13（`FileDispositionInformation`）：设置/清除 `delete_pending`；目录在标记删除前检查是否为空，非空返回 `STATUS_DIRECTORY_NOT_EMPTY`（`0xC0000101`）；
     - class 20（`FileEndOfFileInformation`）：调用 `nt10_vfat_truncate()` 并更新句柄大小；
     - class 4 保持成功返回；
   - `sys_close()`：VFAT 句柄关闭时若 `delete_pending` 置位则调用 `nt10_vfat_delete()`；
   - `sys_query_information_file()`：
     - 查询前对 VFAT 文件刷新真实大小与槽位偏移；
     - class 9（`FileNameInformation`）输出 UTF-16 `\??\D:\` + 宽字符相对路径，长度按真实字符数×2，缓冲区不足返回 `STATUS_BUFFER_TOO_SMALL` 和所需长度；
     - class 59（`FileIdInformation`）：VolumeSerialNumber 取 BPB 卷序列号（FAT12/16 偏移 39，FAT32 偏移 67），FileId 低 64 位为真实目录槽位派生 ID，高 64 位为 0；
   - `fs_vfat_query_dir_w()` / 宽字符通配符匹配 `fs_pattern_match_w()`、`fs_read_ustr_wide()`：目录记录名称直接写 `de.wname` 的 UTF-16 字符，FileNameLength 按 UTF-16 字节数；class 37/38 的 FileId 与 class 1/2/3/37/38 的 FileIndex 均使用真实槽位派生 ID；
   - `reactos_vfat_vfs_selftest()` 增加宽字符 LFN 创建、UTF-16 目录记录、真实 FileId 与 FileIndex 一致性检查。
3. 本地测试夹具（位于 `build/tool`，不提交 Git）
   - `build/tool/sqlmap_root/r38_vfat_rw_test.py`、`build/tool/cmdline_r38_vfat_rw.txt`；
   - 重新生成 `build/tool/tree.pak`（794 files）。

## 三、验证结果

1. 内核构建
   - `bash env/build_nt10.sh > logs/build_round38_vfat_rw.log 2>&1`，退出码 0。
   - PE 指标：节数 `33/33`；导出 `3333`；异常函数 `2008`（Round 37 为 `1984`）；重定位 `10266`，blocks `63/68`。
2. M1 QEMU 整机自测
   - `timeout 180 bash env/run_qemu_m1.sh > logs/run_round38_vfat_rw_m1.out 2>&1`，退出码 0；输出 `NT10_SELFTEST_PASS`、`QEMU_M1_PASS`。
   - 串口 VFAT 自测仍为 PASS（解析器自测包含新增读写用例，VFS 自测包含宽字符 LFN 与 FileId 用例）：
     - `[reactos-port] VFAT/FAT12/16/32 parser (...) : PASS`
     - `[reactos-port] VFAT VFS directory query (...) : PASS`
3. 原版 `python.exe` / `ntdll.dll` 端到端（`R38`）
   - 命令：`bash env/run_qemu_cmdline.sh build/tool/cmdline_r38_vfat_rw.txt 120 r38vfatrw`（日志 `logs/qemu_r38vfatrw_serial.log`）。
   - 36 个 PASS 检查全部通过，结尾 `R38_VFAT_RW_DONE PASS`，`PYTHON_ATTEMPT_EXIT status=0`，关键项：
     - `R38_HELLO_READ`：原有 `D:\HELLO.TXT` 读取未回归；
     - `R38_CREATE_WIDE` / `R38_CREATE_EXCL_COLLISION`：中文 LFN 文件创建成功，独占创建重复返回 `0xC0000035`；
     - `R38_WRITE_700` / `R38_SIZE_700` / `R38_READ_700` / `R38_READ_OFFSET`：700 字节跨簇写入与偏移读取一致；
     - `R38_NAMEINFO_WIDE`：`FileNameInformation` 返回原始大小写 UTF-16 `\??\D:\R38测试报告 Long File Name.txt`；
     - `R38_ENUM_WIDE_LFN` / `R38_ENUM_WIDE_PATTERN`：目录查询 class 37 返回完整 UTF-16 LFN，中文通配符 `R38测试*` 精确命中；
     - `R38_FILEID_NONZERO` / `R38_DIRFILEID_MATCH` / `R38_FILEID_STABLE`：`FileIdInformation` 返回真实 FileId `0x135`，与目录查询 FileId 一致且重复打开稳定；
     - `R38_OVERWRITE_MID` / `R38_SPARSE_EXTEND` / `R38_TRUNCATE_300` / `R38_EOF_EXTEND_ZERO` / `R38_REWRITE_AFTER_TRUNC0`：覆盖、稀疏补零到 1004 字节、EOF 截断到 300、扩展补零到 320、截断到 0 后重写；
     - `R38_RENAME` / `R38_RENAME_OLD_GONE` / `R38_RENAME_NEW_OPEN` / `R38_RENAME_NAMEINFO` / `R38_RENAME_DATA` / `R38_RENAME_FILEID`：宽字符 LFN 重命名后旧名不可打开、新名可打开、数据保留、FileNameInformation 为新路径、FileId 非零；
     - `R38_DISPOSITION_SET` / `R38_DELETE_GONE` / `R38_DELETE_NOT_ENUM`：delete-on-close 删除后无法打开且目录枚举消失；
     - `R38_MKDIR_WIDE` / `R38_CREATE_IN_WIDEDIR` / `R38_RW_IN_WIDEDIR` / `R38_RMDIR_NONEMPTY_REJECT` / `R38_WIDEDIR_CHILD_NAMEINFO` / `R38_WIDEDIR_ENUM` / `R38_RMDIR_AFTER_EMPTY`：中文目录创建、子文件读写与 UTF-16 路径、非空目录删除被拒绝（`0xC0000101`）、清空后可删除；
     - `R38_CPYTHON_OPEN_RW`：原版 Python 原生 `open('D:\\r38_highlevel_中文.txt','wb'/'rb')` 与 `os.unlink()` 完整通过。
4. 旧回归
   - 重新运行 Round 37 `r37_vfat_dir_test.py`：`R37_VFAT_DIR_DONE PASS`，`PYTHON_ATTEMPT_EXIT status=0`，原有目录查询、通配符、`FileNameInformation` 行为未回归。

## 四、调试记录

1. 首次端到端创建全部返回 `0xC0000225`：`reactos_vfat.c` 中 `STATUS_NOT_FOUND` 被 `nt10.h` 预先定义为 `0xC0000225`，`#ifndef` 没有覆盖成功；改为 `#undef STATUS_NOT_FOUND` 后重新定义为 `0xC0000034`（`STATUS_OBJECT_NAME_NOT_FOUND`），创建/删除/重命名路径恢复正常。
2. 首次端到端 LFN 名称全部变成小写：`fs_oa_lower_w()` 初期把所有 ASCII 大写转小写，导致创建时写入了小写 LFN；改为保留原始大小写（VFAT 查找本身大小写不敏感），`FileNameInformation`、目录记录和宽字符通配符立即通过。
3. 目录查询 `FileId` 初次显示为 0：实际是同一问题导致过滤 `hit` 为空，测试条件用 `if hit else 0` 打印出 0；大小写修复后与 class 59 的 `0x135` 一致。
4. 非空目录删除最初在关闭时才失败且 `NtClose` 仍返回成功；补上 `nt10_vfat_dir_is_empty()` 并在 `FileDispositionInformation` 阶段检查，直接返回 `STATUS_DIRECTORY_NOT_EMPTY`，已由 `R38_RMDIR_NONEMPTY_REJECT` 验证。

## 五、已知边界（如实保留）

- VFAT 写操作只修改内核内存中的卷镜像；本轮的验证在同一次启动内完成，尚未把修改后的镜像回写到 RAMFS 中的 `sqlmap\vfat.img` 文件或底层块设备持久化，重启后原始镜像内容不变。
- 本轮端到端实测集中在 FAT12 1.44MB 镜像；FAT16/FAT32 的读写与簇分配代码共用同一实现，但目前主要覆盖 FAT32 只读解析自测，尚未逐一做 FAT16/FAT32 写盘端到端测试。
- 没有实现 fsck/chkdsk 级别的卷一致性修复；写路径按正常关闭与正常目录项约束工作。
- 目录项的时间戳字段新建时写入 0，`FileBasicInformation` 设置（class 4）仍为成功空操作；未实现文件属性修改。
- `FileRenameInformation` 的 `RootDirectory` 字段当前按 `FileName` 为完整路径/相对卷根处理，未实现相对任意已打开目录句柄的解析。
- 目录查询带模式但无匹配时仍返回 `STATUS_NO_MORE_FILES`（与仓库现有实现一致），未细分为 `STATUS_NO_SUCH_FILE`。
- 历史缺口不变：lwIP IPv4-only；真实 SYSTEM hive 启动自动加载/块设备持久化未完成；AFD `QUERY_HANDLES` 非 TDI 原生句柄；Edge 启动仍受 Win32k/GDI/USER/CSRSS/COM/WinRT/USER32 导出与 256MB syscall / 240MB mm 限制；Nmap PE32 i386 缺 WoW64；非内核对象句柄 `NtQueryObject` 返回 `NOT_IMPLEMENTED`；已迁移 ReactOS 库仍需逐步替换原有真实内核路径。

## 六、构建产物 SHA256（`dist/SHA256SUMS.txt`）

- `dist/nt10krnl.exe`：`3a5f0a3ce1e8bc43c62b48edc3bf51b24f2109ca25fce3d12028b100c6b2054d`
- `dist/nt10krnl.pdb`：`33840949fbe81ceaddd17a65503df9b45763684680368affdcff40db542550b7`
- `dist/BOOTX64.EFI`：`f49803cab93bdb9e4cfea1dc3f9240a106b05ab29afd661fe237637f51547b0a`
- `dist/nt10krnl-esp.img`：`47e7df43cead3000640f43409d5e4041700082aee4b6a44f242050bb0f27c397`
