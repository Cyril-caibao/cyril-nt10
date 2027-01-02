# NT10 第二十四轮交接文档（2027-01-02）

本轮聚焦修复 Edge 探针的 `NT10_USER_EXCEPTION vector=13`（`msedge_elf.dll+0x290b34`）。保留自研 NT10 PE10 内核，未改用 Wine 或 ReactOS 内核。

## 问题定位
- `vector=13` 是 `int3`（断点异常），不是缺页或权限异常。对真实 `msedge_elf.dll` 的反汇编确认崩溃 RIP `0x201390b34` = 映像基址 `0x201100000` + RVA `0x290b34`。
- 调用链从 `msedge_elf!0x1800daa50`（PartitionAlloc 系统分配初始化）进入 `0x1800eb050 -> 0x1800eb080 -> 0x1800eb160 -> 0x1800eae70 -> 0x1800eae00`，最终调用 `VirtualAlloc`（IAT `0x180335530`）。请求是一个约 32 GiB 的 `MEM_RESERVE` + `PAGE_NOACCESS` 地址空间笼子（调用前用随机 32 GiB 对齐 hint）。
- 自研内核 `src/syscall.c:sys_allocate_virtual_memory()` 在对 `alloc_type` 分支前无条件检查 `aligned_size > 0x10000000`（256 MiB），把 32 GiB 纯保留拒绝为 `STATUS_NO_MEMORY`。Chromium 收 `GetLastError()==8`（`ERROR_NOT_ENOUGH_MEMORY`）后进入 OOM fastfail 分支，在 `0x290b20` 写入记录后执行 `int3`。

## 本轮修复
1. `src/mm.c`
   - 用户页表从仅 `PML4[0]`（512 GiB）扩展到低半 47-bit 用户地址空间（`PML4[0..255]`，128 TiB）；非 0 的 PML4 项按需分配 PDPT，保留 `PML4[0]` 复用启动 PDPT。
   - `vmm_user_pte()` / `vmm_map_user_page()` 支持 47-bit 用户虚拟地址；映射时拒绝拆分 supervisor 的 1 GiB / 2 MiB 大页，避免覆盖低端内核恒等映射。
   - `range_has_mapped_user()` 改为按 PML4/PDPT/PD/PT 层级跳过缺失项（32 GiB 不再逐 4 KiB 遍历 800 万页）；遇到已存在的 supervisor 大页直接判定“已占用”，防止保留区落在内核大页上。
   - `vmm_user_reserve()`：hint 路径允许 `base + size <= 1ULL<<47`；无 hint 时小请求（≤240 MiB）继续使用 `0x50000000..0x5F000000`，大于 240 MiB 的请求在 `4 GiB..512 GiB` 搜索。
   - `vmm_user_release()` 增加按页表层级遍历的 `vmm_user_unmap_range()`，释放 32 GiB 保留区时只处理真实存在的 PTE。
2. `src/syscall.c`
   - `sys_allocate_virtual_memory()` 入口把 `alloc_type`、`protect` 截断为低 32 位（修正 Win32 shim 传入的高 32 位未初始化值污染串口日志）；纯 `MEM_RESERVE` 上限放宽到 47-bit 地址空间，并在 REJECT/FAIL 时打印原因；纯 `MEM_COMMIT` 与 `MEM_RESERVE|MEM_COMMIT` 仍保留 256 MiB 物理提交上限。
3. `src/nt10krnl.c`
   - 新增 `test_user_large_reserve()` 启动自测：`vmm_user_reserve(0x7db800000000, 32 GiB)` 成功、commit 2 个 4 KiB 页成功、release 后页表项释放且重新保留 16 GiB 成功。

## 验证结果
- 构建成功（`logs/build_round24_r5.log`）：`dist/nt10krnl.exe` 1,128,592 B，SHA-256 `d8596b31e90e72c516bd66482fdf180c7792a7c3ade92f7592d5edbae835b84c`；33 节、3,332 导出（`.edata` 3,333 函数项含 1 个无名项）、66 重定位块/10,230 项、GFIDS 4,010。
- 其他产物：`dist/nt10krnl.pdb` `accf2cca0e4179b3c7e719408b23c21e4f97127cbe756b071b7eb373c5822245`；`dist/BOOTX64.EFI` `d28a6baa8766fa2833d2953a44e8bbd2d05806a128159b23373be338d16d097c`；`dist/nt10krnl-esp.img` `ae191b29b483bf6c588a1b105832bd804df4c5a156cb7bd1bd5e3789e83d0e0c`。
- QEMU M1（`logs/run_round24_m1_r3.out` / `logs/qemu_m1_serial.log`）：`[test] VMM 47-bit user cage reserve/commit/release : PASS`，`kernel selftest failures=0`，`NT10_R3_SYSCALL_PASS`，`NT10_SELFTEST_PASS`，`QEMU_M1_PASS`。
- 原版 Python 3.12.7（`logs/run_round24_python_r1.out` / `logs/qemu_python_serial.log`）：`PYTHON_ATTEMPT_EXIT status=0`，`kernel selftest failures=0`。
- sqlmap（`logs/run_round24_sqlmap_r1.out` / `logs/qemu_sqlmap_serial.log`）：输出 `1.10.12.501#dev`，`PYTHON_ATTEMPT_EXIT status=0`。
- Edge 探针（`logs/run_round24_edge_r2.out` / `logs/qemu_edge_serial.log`）：
  - 32 GiB 保留成功：`reserve base=0x7db800000000 size=0x800000000`；16 GiB 保留成功：`reserve base=0xd2f8c8d0000 size=0x400000000`；后续在该保留区内 `MEM_COMMIT` 成功，例如 `commit base=0x7dbc00098000 size=0x14000`。
  - `msedge_elf.dll` 的 DllMain 完成（`[python] post-init msedge_elf.dll: DllMain @ 0x20122cf20`），随后继续执行大量系统调用；串口日志中 `NT10_USER_EXCEPTION` / `USER-MODE EXCEPTION` 次数为 **0**，`msedge_elf.dll+0x290b34` 的 `vector=13` 已不再出现。
  - 探针最终 `PYTHON_ATTEMPT_EXIT status=13`：这是 `msedge.exe` 入口主动调用 `NtTerminateProcess(exit_status=13)`，**不是**异常崩溃，也不是浏览器启动成功。当前探针未包含 `msedge.dll`（382 MB）等完整 Edge 运行时，尚未定位退出码 13 的具体业务判定；仍无 Edge 界面、无截图。
- Nmap（`logs/run_round24_nmap_r1.out`）：PE32 i386 仍 `UNSUPPORTED_MACHINE`，无 WoW64/32 位执行。

## 仍缺（如实）
- Edge 仍未真正启动，无浏览器窗口/界面截图；下一步需要分析 `msedge.exe` 返回 13 的路径，并把完整 `msedge.dll` 等运行时纳入可加载的 rootfs/磁盘方案（当前 ESP 64 MiB、探针包不含 382 MB `msedge.dll`）。
- 用户态 `user32/gdi32/win32u` 与 NtUser/NtGdi syscall 桥、真实显示驱动/GOP framebuffer、键鼠输入/每线程输入队列、explorer、字体文本/画刷。
- WoW64/i386、MSI/COM/SCM/WMI、用户态 Winsock/TLS、virtio-net、完整 CMLIB/regf、FAT/VFAT 磁盘驱动。

## 关键文件
- 修改：`src/mm.c`、`src/syscall.c`、`src/nt10krnl.c`、`docs/HANDOFF.md`、`docs/REACTOS_SELECTIVE_PORT.md`、`dist/*`、`analysis/pe10_compare.json`
- 新增：`docs/HANDOFF_20270102_ROUND24.md`
- 日志：`logs/build_round24_r5.log`、`logs/run_round24_m1_r3.out`、`logs/qemu_m1_serial.log`、`logs/run_round24_python_r1.out`、`logs/run_round24_sqlmap_r1.out`、`logs/run_round24_edge_r2.out`、`logs/run_round24_nmap_r1.out`
