# NT10 交付文档 Round 39（2027-01-02）
## 原版 Python 高层文件操作实测 + VFAT 属性/时间戳/信息类/控制码补齐

本轮只改内核主线 `nt10-mainline` 的 3 个文件（与 Git 镜像 `nt10-github/nt10` 同步）：
`src/syscall.c`、`src/reactos_vfat.c`、`src/reactos_vfat.h`。保留 NT10 私有 PE10 内核与启动链，未引入 Wine/兼容层，未删减任何已迁移的 ReactOS 模块。

---

## 一、发现并修复的根因（原版 Python 3.12 实测）

### 1. 系统调用栈参数按 64 位读取导致高 32 位垃圾值
原版 Python 经 `ntdll.dll` 发系统调用时，第 7 个及之后的 32 位 `ULONG/BOOLEAN` 参数（放在用户栈槽里）只写低 32 位，高 32 位是上次栈复用的垃圾。旧内核统一按 `u64` 读取，导致：
- `os.listdir()` 第二次 `NtQueryDirectoryFileEx` 的 `Length` 变成 `0x100001000`（实际应为 `4096`），被长度检查拒绝并返回 `STATUS_ACCESS_VIOLATION` → Python 报 `WinError 998 (0x3e6)`；
- `NtCreateFile` 的 `CreateDisposition` 变成 `0x200000001`、`NtOpenFile` 的 `OpenOptions` 变成 `0x100204020`（高 32 位垃圾）。

修复：`NtCreateFile` 的 `ShareAccess/CreateDisposition/CreateOptions`、`NtOpenFile` 的 `ShareAccess/OpenOptions`、`NtReadFile` 的 `Length`、`NtQueryDirectoryFile`/`NtQueryDirectoryFileEx` 的 `Length/Class/Single/Flags/Restart`、`NtDuplicateObject` 的 `Options` 全部按真实位宽截取（`u32`/`u8`）。`NtWriteFile` 的同类问题此前已修，这次一并加注释说明。

### 2. 空目录 / 无匹配的扫描状态码
旧 `fs_vfat_query_dir_w` 在第一次扫描没有任何匹配项时也返回 `STATUS_NO_MORE_FILES (0x80000006)`，Python 收到 `ERROR_NO_MORE_FILES (18)` 当成错误；真实 Windows 对全新扫描返回 `STATUS_NO_SUCH_FILE (0xC000000F)`（对应 `ERROR_FILE_NOT_FOUND`），只有已经枚举完后的续扫才返回 `STATUS_NO_MORE_FILES`。修复后 `os.listdir()` 空目录返回 `[]`，`FindFirstFileW` 行为与原版一致。

### 3. VFAT 属性真正可读写并可生效
- `vfat_fs_lookup_w` 不再把所有文件写成 `FILE_ATTRIBUTE_NORMAL`，保留目录项里的 `READONLY/HIDDEN/SYSTEM/ARCHIVE` 位；
- 新增 `nt10_vfat_set_attrs()`，`NtSetInformationFile(FileBasicInformation, class 4)` 在 VFAT 上真正改写 SFN 目录项属性字节；`FileAttributes==0` 时按 Windows 语义保持不变；
- FAT 只读属性生效：对只读文件以数据写权限 `CreateFile`/`NtOpenFile`，或截断打开（`SUPERSEDE/OVERWRITE/OVERWRITE_IF`），返回 `STATUS_ACCESS_DENIED`；`WriteFile` 也复查只读；属性写权限 `FILE_WRITE_ATTRIBUTES` 和 `DELETE` 仍允许，用于清除只读；
- `NtSetInformationFile` 新增 `FileDispositionInformationEx (class 64)`：支持 `FILE_DISPOSITION_FLAG_DELETE`、`IGNORE_READONLY_ATTRIBUTE (0x10)`，与 class 13 共用空目录检查和只读拒绝逻辑；
- `FileAllocationInformation (class 19)` 在 FAT 上接受（簇按 EOF 跟随，不收缩数据）；标准句柄上的 `FilePositionInformation (class 14)` 返回成功。

### 4. VFAT 目录项时间戳（真实读写）
- 在 `reactos_vfat.c` 内实现 FAT DOS 日期/时间与 NT `FILETIME` 的双向换算（儒略/格里历换算，按 `KeQuerySystemTime` 取内核当前时间）；
- `nt10_vfat_create` 建文件/目录时写入创建时间、访问日期、写入时间；`nt10_vfat_write`/`nt10_vfat_truncate` 更新写入时间/访问日期；`nt10_vfat_rename` 保留原目录项时间；
- 新增 `nt10_vfat_set_times()` 与 `nt10_vfat_dos_to_filetime()` / `nt10_vfat_filetime_to_dos()` / `nt10_vfat_now_filetime()` 导出；
- `NtQueryInformationFile` 的 class 4（`FileBasicInformation`）、class 18（`FileAllInformation`）、class 34（`FileNetworkOpenInformation`）与目录枚举记录（class 1/2/3/37/38）现在返回实际 FAT 时间，而不是固定的 `0x01D0000000000000`；
- `NtSetInformationFile(FileBasicInformation)` 写入非零的创建/访问/写入时间（`0` 与 `~0ULL` 视为不变），FAT 最后访问时间只有日期、没有时间，因此 `st_atime` 会取整到当天（FAT 本身的限制）。

### 5. 其他文件信息/控制类补齐
- `FileAttributeTagInformation (class 35)`：返回真实属性字，`ReparseTag=0`（消除 Python 操作中大量 `NOT_IMPLEMENTED`）；
- `FileNetworkOpenInformation (class 34)`：返回 4 个时间、分配大小、文件大小、属性、保留字；
- `FileModeInformation (16)`、`FileAlignmentInformation (17)` 返回成功；
- `FileInternalInformation (6)` 对 VFAT 返回真实 SFN 槽位 FileId（`slot_off/32+1`），不再恒为 1；
- 新增 `NtFsControlFile (0x39)` 最小实现：`FSCTL_GET_REPARSE_POINT (0x000900A8)` 返回 `STATUS_NOT_A_REPARSE_POINT`，其他控制码返回 `STATUS_NOT_SUPPORTED` 并写 IoStatusBlock；
- 修正 Rename 日志打印旧路径/新路径（之前两处都打印改名后的路径）；`FileDisposition(Ex)` 不再回退到旧路径。

---

## 二、实测结果

工具链：本轮开始时执行容器系统包被重建（`clang/qemu/mcopy` 缺失），已重新执行 `env/setup_env.sh` 恢复 Ubuntu 工具链、OVMF、mtools、pefile，仓库文件未丢失。

### 1. 构建（`env/build_nt10.sh`）
退出码 0。PE 关键指标：
- sections：33 / 33
- exports：3333（原版 3091）
- exception_functions：2018
- reloc：10266 blocks=63/67

### 2. M1 内核自测（`env/run_qemu_m1.sh`）
`NT10_SELFTEST_PASS`、`QEMU_M1_PASS`；VFAT parser、VFAT VFS directory query 自测均通过。

### 3. Round 39 原版 Python 高层文件探针（`build/tool/cmdline_r39_pyfs.txt`）
`PYTHON_ATTEMPT_EXIT status=0`，`R39_PYFS_DONE PASS`，共 24 项全部 PASS：
1. `PY_LISTDIR_ROOT` → `['HELLO.TXT', 'SUBDIR']`
2. `PY_STAT_HELLO` → `(16, 33206)`
3. `PY_REALPATH` → `'D:\\HELLO.TXT'`
4. `PY_SAMEFILE` → 同文件 True、不同文件 False
5. `PY_STAT_FIELDS` → `st_ino` 305 / 547（真实目录槽位 FileId）、`st_dev` 0、`st_nlink` 1
6. `PY_MKDIR` → `(True, [])`
7. `PY_FILE_IN_DIR` → 写入并读回 `hello-python-fs`
8. `PY_ERROR_PATHS` → mkdir 已存在 FileExistsError(183)、`xb` 已存在 FileExistsError、stat/open/remove 不存在 FileNotFoundError、非空 rmdir OSError(145)
9. `PY_RPLUS` → `r+b` 定位改写得到 `hello-PYTHON-fs`
10. `PY_LISTDIR_SUB` → `['hello.txt']`
11. `PY_STAT_DIR` → `(True, 0)`
12. `PY_RENAME_FILE` → `['renamed.txt']`
13. `PY_RENAME_DIR` → `['renamed.txt']`
14. `PY_COPYFILE` → `['copy.txt', 'renamed.txt']`
15. `PY_CHMOD` → 0o444 模式 `0o100444`，写入抛 `PermissionError`；改回 0o666 模式 `0o100666`，可追加写入
16. `PY_REPLACE` → `os.replace` 覆盖成功，内容为 `SRC`
17. `PY_TRUNCATE` → 3→2 字节内容 `b'SR'`，再扩展到 6 字节
18. `PY_UTIME` → 读取到创建/写入的真实时间；写入 `1600000100/1600000300` 后精确读回（atime 按 FAT 只取日期）
19. `PY_MAKEDIRS_WALK` → 三级目录 `os.walk` 结果正确
20. `PY_SCANDIR` → `[('A', True, False), ('top.txt', False, True)]`
21. `PY_TREE_RMDIR` → 递归删除目录后 `os.path.exists == False`
22. `PY_REMOVE_FILES` → `[]`
23. `PY_RMDIR` → `None`
24. `PY_LISTDIR_AFTER` → `['HELLO.TXT', 'SUBDIR']`

### 4. 回归
- Round 38 旧探针：`R38_VFAT_RW_DONE PASS`，`PYTHON_ATTEMPT_EXIT status=0`
- Round 37 旧探针：`R37_VFAT_DIR_DONE PASS`，`PYTHON_ATTEMPT_EXIT status=0`

---

## 三、当前构建产物 SHA256
- `dist/nt10krnl.exe` `d847744583e1a53f0990196c185386de52a7637b09dfce05805580fee2f20ca4`
- `dist/nt10krnl.pdb` `195f6f0124d27566bab7111c5b5be1af2579fc4c37d2a513e4de61ed2aa3cba6`
- `dist/BOOTX64.EFI` `7c4763b654bae79d0b71984ee2a333aad561759eae237a0b480f4b9203b031be`
- `dist/nt10krnl-esp.img` `6043fcaac14b98e886af77f6c47856389598545fac3fd6308f0a19a2c6942649`

---

## 四、已知边界（未在本轮声称完成）
- VFAT 的创建/写入/删除/改名/时间戳仍只修改内核 RAM 中的卷镜像，**尚未写回磁盘镜像或跨重启持久化**（需要块设备写回与树镜像更新）。
- 内核 `KeQuerySystemTime` 的时间基仍是固定基准 `2024-01-17 21:20:00 UTC + 开机 ticks`，尚未接 CMOS RTC，因此新建文件时间基于该基准（本次未改共享时间源）。
- FAT 没有 ChangeTime 字段，class 4 的 ChangeTime 返回写入时间；最后访问时间按 FAT 规范只存日期。
- `FileAllInformation` 的 NameInformation 尾部仍为空（现有 Python 负载未触发），`FileNormalizedNameInformation (48)` 未单独实现；`os.path.realpath` 在当前路径上已实测通过。
- 历史大缺口仍未解决：Nmap 为 PE32 i386 且 NT10 无 WoW64/32 位子系统；Microsoft Edge 启动仍受 Win32k/GDI/USER/CSRSS/COM/WinRT 等大量导出缺失与内存限制阻塞。
