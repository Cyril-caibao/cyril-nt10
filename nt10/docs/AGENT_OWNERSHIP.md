# NT10 并行 Agent 文件所有权（第二十二轮，2027-01-01）

两个交接 Agent 必须只写自己名下的文件，避免同文件/同文档冲突。共享框架文件为**只读**；需要扩展构建/自测时只改各自的列表和钩子文件。

## 只读共享文件（两个 Agent 都不得修改）
- `nt10/src/nt10.h`、`nt10/src/compat_abi.h`、`nt10/src/nt10krnl.c`、`nt10/src/ps.c`、`nt10/src/sched.c`、`nt10/src/mm.c`
- `nt10/src/reactos_port_selftest.c`（已包含两个 Agent 自测钩子）
- `nt10/env/build_nt10.sh`（自动读取两个 Agent 源文件清单）
- `nt10/env/run_qemu_m1.sh`、`nt10/env/run_qemu_python.sh`
- `nt10/env/verify.sh`（如存在）、`nt10/env/pe10_post.py`
- 历史文档：`nt10/docs/HANDOFF_20270101_ROUND*.md`、`REACTOS_SELECTIVE_PORT.md`、`HANDOFF.md`

## Agent-KernelNetFS（内核/网络/文件系统/WoW64/MSI）写入范围
**专用入口（只归本 Agent）**
- `nt10/env/agent_sources_kernel.txt`（把自己新增的 `nt10/src` 源文件基名逐行写的清单）
- `nt10/src/agent_selftest_kernel.c`（`nt10_agent_selftest_kernel()` 中调用自己的自测并返回失败数）

**已有代码（只归本 Agent 继续改造）**
- 网络：`nt10/src/reactos_lwip.c`、`nt10/src/lwip/**`、`nt10/env/run_qemu_sqlmap.sh`、`nt10/env/run_qemu_nmap.sh`
- I/O 与文件系统：`nt10/src/reactos_iomgr.c`、`nt10/src/reactos_io_file.c`、`nt10/src/reactos_ramfs.c`、`nt10/src/reactos_io_selftest.c`
- 注册表核心：`nt10/src/reactos_registry.c`、`nt10/src/reactos_hive.c`
- PE/WoW64 所需内核核心（只归本 Agent）：`nt10/src/pe.c`、`nt10/src/syscall.c`、`nt10/src/ntapi.c`（WoW64 32 位 PE 加载/系统调用翻译可在此扩展；Desktop Agent 的 `win32k_syscall.c` 需要入口时由本 Agent 或主 Agent 合并单行钩子）
- RTL 移植辅助（如网络/文件系统需要）：`nt10/src/reactos_error.c`、`nt10/src/reactos_network.c`、`nt10/src/reactos_strsafe.c`、`nt10/src/reactos_res.c`、`nt10/src/reactos_rangelist.c`、`nt10/src/reactos_largeint.c`、`nt10/src/reactos_lznt1.c`
- 兼容载荷打包/桩 DLL：`nt10/env/build_stub_dlls.py`、`nt10/env/make_compat_pak.py`、`nt10/env/make_rootfs_pak.py`

**新增文件（只归本 Agent）**
- `nt10/src/reactos_afd.c`、`reactos_ws2.c`、`reactos_virtio_net.c`、`reactos_tls.c`（及任意 `nt10/src/kernel_net_*.c`）
- `nt10/src/reactos_cmlib.c`、`reactos_vfat.c`（及任意 `nt10/src/kernel_fs_*.c`）
- `nt10/src/reactos_wow64.c`、`wow64_*.c`（及任意 `nt10/src/kernel_wow64_*.c`）
- `nt10/src/reactos_msi.c`、`reactos_com.c`、`reactos_scm.c`、`reactos_wmi.c`（及任意 `nt10/src/kernel_msi_*.c`）
- `nt10/docs/HANDOFF_KERNEL_NET_FS_*.md`

**禁止写入**
- 所有 `win32k_*`、`reactos_desktop.c`、`reactos_edge_loader.c`、`reactos_edge_*`、`env/make_edge_pak.py`、`env/run_qemu_edge.sh`、`src/agent_selftest_desktop.c`、`env/agent_sources_desktop.txt`

## Agent-DesktopUser（桌面/部分用户态）写入范围
**专用入口（只归本 Agent）**
- `nt10/env/agent_sources_desktop.txt`
- `nt10/src/agent_selftest_desktop.c`（`nt10_agent_selftest_desktop()` 中调用自己的自测并返回失败数）

**已有代码（只归本 Agent 继续改造）**
- `nt10/src/win32k_core.c`、`nt10/src/win32k_gdi.c`、`nt10/src/win32k_user.c`、`nt10/src/win32k_gdi_draw.c`
- `nt10/src/reactos_desktop.c`、`nt10/src/reactos_edge_loader.c`
- `nt10/env/make_edge_pak.py`、`nt10/env/run_qemu_edge.sh`

**新增文件（只归本 Agent）**
- `nt10/src/win32k_display.c`、`win32k_explorer.c`、`win32k_input.c`、`win32k_syscall.c`（及任意 `nt10/src/desktop_*.c`）
- `nt10/src/user32_*.c`、`gdi32_*.c`、`win32u_*.c` 或 `nt10/src/usermode_desktop/**`
- `nt10/env/build_usermode_desktop*.sh`
- `nt10/docs/HANDOFF_DESKTOP_USER_*.md`

**禁止写入**
- 所有 `reactos_lwip.c`、`lwip/**`、`reactos_iomgr.c`、`reactos_io_file.c`、`reactos_ramfs.c`、`reactos_io_selftest.c`、`reactos_registry.c`、`reactos_hive.c`、`reactos_afd.c`、`reactos_virtio_net.c`、`reactos_wow64.c`、`reactos_msi.c`、`env/build_stub_dlls.py`、`env/make_compat_pak.py`、`env/make_rootfs_pak.py`、`env/run_qemu_sqlmap.sh`、`env/run_qemu_nmap.sh`、`src/agent_selftest_kernel.c`、`env/agent_sources_kernel.txt`

## 交接 zip 切分
- `nt10_handoff_agent_kernel_net_fs_20270101_round22.zip`：只含 Agent-KernelNetFS 文档 + 内核/网络/FS/REA 原版文件 + 其 owned 起始源文件；不含任何桌面源文件/桌面原版文件。
- `nt10_handoff_agent_desktop_user_20270101_round22.zip`：只含 Agent-DesktopUser 文档 + 桌面/用户态 REA 原版文件 + 其 owned 起始源文件；不含任何内核/网络/FS 源文件/原版文件。
- 两个 zip 的文档各自独立、职责互斥；公共只读文件以 GitHub 仓库 `cyril-nt10` 分支 `cyril-nt10` 第二十二轮最新提交 为准，不在任一 zip 内重复。
