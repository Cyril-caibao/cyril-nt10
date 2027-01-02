# NT10 交付文档 2027-01-02 Round 25：Edge OOM fastfail 根因修复

## 结论

**这个 Edge 探针 OOM 问题属于本 Agent（Agent-KernelNetFS）的工作范围，现已修复。**

根因确实在共享/自有内存 syscall 路径：

- `src/syscall.c` 的 `NtAllocateVirtualMemory` 原先硬编码单次分配上限 `0x10000000`（256MB）。超过就静默返回 `STATUS_NO_MEMORY`，Edge/Chromium 的 `operator new` 记录 `GetLastError()==8`（`ERROR_NOT_ENOUGH_MEMORY`）后在 `msedge_elf+0x290b34` 走 OOM fastfail `int3`。
- `src/mm.c` 的默认用户 VA 保留区只有 `0x50000000..0x5F000000`（约 240MB）且只有 128 个保留槽。`src/mm.c` 是第二十二轮交接文档规定的两个 Agent 共享只读文件，**本轮没有修改 `src/mm.c`**，而是在本 Agent 可写的 `src/syscall.c` 里用高位 VA 回退池绕开该限制。

## 具体修改（仅 `src/syscall.c`）

1. 去掉 256MB 单次分配上限；改为允许到 256GB 单次分配（`aligned_size > 0x4000000000` 才拒绝），并记录被拒绝的 size 日志。
2. 新增 256 槽高位用户 VA 回退保留池 `g_vm_fb`，范围 `64 GiB..504 GiB`（`0x1000000000..0x7E00000000`，仍在 NT10 已实现的 PML4[0]/512GiB 以内），带冲突检测与释放拆分逻辑。
3. `MEM_RESERVE` 路径：优先走原 `vmm_user_reserve`；失败（240MB 上限/槽满/显式地址超出 512GiB/冲突）则从高位回退池分配，并把**实际返回基址**写回 `BaseAddress`，符合 `VirtualAlloc` 返回实际地址的契约。
4. `MEM_RESERVE|MEM_COMMIT` 路径：≤256MB 仍走原快速路径；大块或低区耗尽时改为“先保留（低区优先、再高位回退池）+ `vmm_user_commit` 逐页提交”，提交失败会释放保留并回退。
5. Chromium/Edge 会用随机 64 位 hint（实测如 `0x15f800000000`、`0x711869710000`，超出 NT10 的 512GiB 页表范围）；对这些 hint 不再让 `vmm_user_reserve` 返回一个随后无法 commit 的假成功地址，而是改放到高位回退池并返回实际地址。
6. `VM_REC_MAX` 128 → 1024；`NtFreeVirtualMemory(MEM_RELEASE)` 清理 `g_vm_fb` 记录；无记录扫描上限从 `0x10000` 页提高到 `0x100000` 页。
7. 对 `AllocationType`/`Protect`/`FreeType` 做低 32 位掩码，避免用户态栈上传入的高 32 位垃圾位影响类型比较（Windows 原 API 这些参数本就是 32 位 ULONG）。
8. 高位回退池冲突检查：显式 hint 若落入回退池已有保留区则不再交给 `vmm_user_reserve`。

## Edge 探针前后对比（QEMU x86_64，`env/run_qemu_edge.sh`，768MB RAM）

### 修复前
- `msedge_elf+0x290b34` 触发 `NT10_USER_EXCEPTION vector=13`（OOM fastfail）。
- 崩溃前 5 次 `NtAllocateVirtualMemory` 全部被 256MB 上限静默拒绝。

### 修复后
- 不再出现 `NT10_USER_EXCEPTION`，不再在 `0x290b34` 触发 fastfail。
- Chromium PartitionAlloc 大块保留成功完成，例如：
  - 512MB 保留 → `0x1000000000`
  - 32GB 保留 ×3 → `0x107ffd0000` / `0x187ffd0000` / `0x207ffd0000` 后释放
  - 64GB（`0xfffff0000`）保留 → `0x287ffd0000` 后释放
  - 32GB 保留 → `0x3000000000`（保留并实际使用）
  - 16GB 保留 → `0x387ffc0000`（保留并实际使用）
  - 后续在 `0x3400002000` 起提交多个 4KB/8KB 页，在 `0x5c00094000` 起提交并读写，均成功。
- 探针继续加载 API set / 执行 `msedge_elf` 相关路径并调用 `NtTerminateProcess(exit_status=13)` 正常退出，无用户态异常。
- 说明：当前探针模块包只放了 `msedge_elf.dll` 等，未放入 365MB 的 `msedge.dll`，所以**还不是完整 Edge 浏览器启动成功**；但原 OOM fastfail 阻塞点已消除，退出码 13 是应用主动终止而非异常崩溃。完整 Edge 启动仍需桌面/用户态 Agent 补齐 `msedge.dll` 装配及 Win32k/GDI/USER 等。

## 用户态大内存实测（原版 Python 3.12 + ctypes，`run_qemu_cmdline.sh`）

- `VirtualAlloc(NULL, 512MB, MEM_RESERVE, PAGE_NOACCESS)` → `0x1000000000`，`VirtualFree` 返回 1。
- `VirtualAlloc(NULL, 1MB, MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE)` → `0x50404000`，写入 1MB 后末字节读回 65，释放返回 1。
- `VirtualAlloc(NULL, 1GB, MEM_RESERVE, PAGE_NOACCESS)` → `0x1000000000`；随后 `VirtualAlloc(base, 4KB, MEM_COMMIT, PAGE_READWRITE)` 返回同一地址，写入后首字节读回 66，`VirtualFree(base, 0, MEM_RELEASE)` 返回 1。
- `VirtualAlloc(NULL, 32GB, MEM_RESERVE, PAGE_NOACCESS)` → `0x1040000000`，释放返回 1。

## 回归测试

- `bash env/run_qemu_m1.sh`：`kernel selftest failures=0`，`NT10_SELFTEST_PASS`，`QEMU_M1_PASS`。
- `bash env/run_qemu_sqlmap.sh`：`python.exe C:\sqlmap\sqlmap.py --version` 输出 `1.10.12.501#dev`，`PYTHON_ATTEMPT_EXIT status=0`。
- Edge 探针：无 `NT10_USER_EXCEPTION`，`PYTHON_ATTEMPT_EXIT status=13`（应用主动 `NtTerminateProcess`）。
- Round 24 的 ws2_32/AFD TCP/UDP Python 回环链路未改动，代码路径不受影响。

## 产物

- `dist/nt10krnl.exe` SHA256：`2ccc4425abfa783dcbb5083bb0b4bc2b5f28ab6c43ebd54833200bcab711bd3b`（1,144,976 B）
- `dist/nt10krnl.pdb` SHA256：`c9beb5a5b8a88c94d8c0de6f9397ab47094fb499de2590be7623b9cc5800f1eb`
- `dist/BOOTX64.EFI` SHA256：`9418a4dbae9faca13f5e7e72385571bc111f68a03ac884880bd108eb4b431d99`
- `dist/nt10krnl-esp.img` SHA256：`b92324bba84e534ef59e954687b77ff0784a6fad94c7ee6a6960e28cb9671fda`
- PE10 指标：节 33、导出 3,332、异常函数 1,503、重定位 10,230（63/66 块）、导入 0。

## 仍未完成（下一轮优先）

- 完整 Edge 启动：探针包缺 `msedge.dll`；Win32k/GDI/USER/CSRSS/COM/WinRT/USER32 导出补齐仍属 Agent-DesktopUser 负责文件范围。
- Nmap：PE32 i386，`UNSUPPORTED_MACHINE`，仍需 WoW64/PE32 子系统。
- AFD 原生 `\Device\Afd`/`NtDeviceIoControlFile` IOCTL 路径、COM/WinRT 用户态桥、virtio-net、CMLIB/regf 真实 SYSTEM hive 解析、FAT/VFAT 挂载、MSI/SCM/WMI。
- `windows-nt-internals` skill 仍未找到安装来源。
