# NT10 自研内核项目 — 并行交接文档（2026-12-30）

> **2027-01-02 第二十四轮（当前最新）**：修复 Edge 探针 `msedge_elf.dll+0x290b34` 的 `NT10_USER_EXCEPTION vector=13`。根因是 PartitionAlloc 通过 `VirtualAlloc` 请求约 32 GiB 纯 `MEM_RESERVE` 地址空间笼子，被内核 `sys_allocate_virtual_memory()` 的 256 MiB 上限拒绝后进入 OOM `int3` 分支。本轮扩展用户页表到低半 47-bit（128 TiB）、支持大地址保留/提交/释放（按页表层级遍历），纯保留上限放宽到 47-bit，`MEM_COMMIT` 仍限 256 MiB；`alloc_type`/`protect` 按 32 位截断；新增启动自测 `VMM 47-bit user cage reserve/commit/release` PASS。QEMU M1 `failures=0`、`NT10_SELFTEST_PASS`；Python exit 0；sqlmap `1.10.12.501#dev`/exit 0；Edge 探针成功保留 32 GiB + 16 GiB 并完成 `msedge_elf.dll` DllMain，`NT10_USER_EXCEPTION` 归零（不再出现 `vector=13`），但 `msedge.exe` 入口随后主动 `NtTerminateProcess(exit_status=13)`，Edge 仍未启动、无截图；Nmap 仍 `UNSUPPORTED_MACHINE`。最终 `dist/nt10krnl.exe` 1,128,592 B SHA-256 `d8596b31e90e72c516bd66482fdf180c7792a7c3ade92f7592d5edbae835b84c`。详见 `docs/HANDOFF_20270102_ROUND24.md` 与 `docs/REACTOS_SELECTIVE_PORT.md` §17。
>
> **2027-01-02 第二十三轮（历史）**：新增内核 AFD 端点层（`reactos_afd.c`，基于 lwIP loopback 的 TCP stream + UDP datagram，16 端点/状态机/accept/EOF/would-block 自测 PASS）与软件显示表面/桌面合成（`win32k_display.c`，32/24/16bpp DIB、背景/任务栏/开始按钮、顶层/子窗口裁剪合成，像素自测 PASS），`win32k_core.c` 补窗口矩形读写 API；导出 3,332，QEMU M1 `failures=0`、`[reactos-afd] PASS`、`[win32k-display] PASS`，Python exit 0、sqlmap `1.10.12.501#dev`；Edge 仍停在 `msedge_elf.dll+0x290b34` 无截图，Nmap 仍 `UNSUPPORTED_MACHINE`。详见 `docs/HANDOFF_20270102_ROUND23.md` 与 `docs/REACTOS_SELECTIVE_PORT.md` §16。
>
> **2027-01-01 第二十二轮（当前最新）**：新增 Win32k USER 消息/类/定时器核心（`win32k_user.c`：类+WndProc、Post/Peek/Get/Dispatch/SendMessage、WM_QUIT、SetTimer）与 GDI 几何绘制原语（`win32k_gdi_draw.c`：Bresenham 直线/矩形/椭圆填充+轮廓/多边形/折线）；建立两个并行 Agent 互斥钩子（`agent_sources_*.txt` + `agent_selftest_*.c`）与 `docs/AGENT_OWNERSHIP.md`，并按互斥范围生成两个交接 zip。导出 3,332，QEMU M1 `failures=0`、两项新自测 PASS，Python exit 0、sqlmap `1.10.12.501#dev`；Edge 仍停在 `msedge_elf.dll+0x290b34` 无截图，Nmap 仍 `UNSUPPORTED_MACHINE`。详见 `docs/HANDOFF_20270101_ROUND22.md` 与 `docs/REACTOS_SELECTIVE_PORT.md` §15。
>
> **2027-01-01 第二十一轮（当前最新）**：移植 ReactOS 完整 NTSTATUS->Win32 错误码映射表（`reactos_error.c`，19 表/1,236 项）、完整 IPv4/IPv6 地址转换（`reactos_network.c`，17 函数，修复上游 ExW 长度笔误）、ntstrsafe/byteswap/ULONG 溢出辅助（`reactos_strsafe.c`）；导出 3,332，QEMU M1 `failures=0`、三项新自测 PASS，Python/sqlmap exit 0；Edge 仍停在 `msedge_elf.dll+0x290b34` 无截图，Nmap 仍 `UNSUPPORTED_MACHINE`。详见 `docs/HANDOFF_20270101_ROUND21.md` 与 `docs/REACTOS_SELECTIVE_PORT.md` §14。
>
> **2027-01-01 第二十轮（当前最新）**：移植 ReactOS PE 资源目录加载与 `RtlFindMessage`（`reactos_res.c`）、完整 RTL Range List（`reactos_rangelist.c`）、15 个 Large Integer 导出（`reactos_largeint.c`）；导出 3,320，QEMU M1 `failures=0`、三项新自测 PASS，Python/sqlmap exit 0；Edge 仍停在 `msedge_elf.dll+0x290b34` 无截图，Nmap 仍 `UNSUPPORTED_MACHINE`。详见 `docs/HANDOFF_20270101_ROUND20.md` 与 `docs/REACTOS_SELECTIVE_PORT.md` §13。
>
> **2027-01-01 第十九轮（当前最新）**：移植 ReactOS LZNT1 压缩/解压（`reactos_lznt1.c`）、真实三队列内核 worker 工作队列（`reactos_workqueue.c`）、调度器阻塞式 KEVENT 等待/唤醒与超时（`sched.c`/`compat_ke.c`）；QEMU M1 `failures=0`、三项新自测 PASS，Python exit 0、sqlmap `1.10.12.501#dev`；Edge 仍停在 `msedge_elf.dll+0x290b34` 无截图，Nmap 仍 `UNSUPPORTED_MACHINE`。详见 `docs/HANDOFF_20270101_ROUND19.md` 与 `docs/REACTOS_SELECTIVE_PORT.md` §12。
>
> **2027-01-01 第十八轮（当前最新）**：并入 ReactOS 风格 RTL 扩展（路径/名称/PE RVA/handle table/FLS/memory stream/condvar，约 70 余导出）、Rtl timer queue、Win32k GDI 核心（REGION/DIB/DC）、NTH1 注册表 hive 镜像；导出 3,305，QEMU M1 `failures=0`、`NT10_SELFTEST_PASS`，Python exit 0、sqlmap 输出 `1.10.12.501#dev`；Edge 仍停在 `msedge_elf.dll+0x290b34` 无截图，Nmap 仍 `UNSUPPORTED_MACHINE`。详见 `docs/HANDOFF_20270101_ROUND18.md` 与 `docs/REACTOS_SELECTIVE_PORT.md` §11。
>
> **2027-01-01 合并轮（最新）**：已合并 `origin/nt10-exc-seh-port`（ReactOS I/O 管理器/RAMFS、运行时 DLL/扩展加载桥、sqlmap/Edge/Nmap 测试脚本）到 `cyril-nt10`，合并后 M1 `failures=0`、Python `stdlib-ok ... 55`/exit 0、sqlmap `1.10.12.501#dev`/exit 0 均实测通过；Edge 仍未启动（探针停在 `msedge_elf.dll+0x290b34` ImmediateCrash，无截图）。详见 `docs/HANDOFF_20270101_MERGED.md`。

> 项目根目录：`/home/user/Doubao/chats/38462684163848450/nt10`
> 配套压缩包：`dist/nt10_handoff_20261230.zip`（历史包）；最新状态见文末 §9.11 与 `docs/REACTOS_SELECTIVE_PORT.md`。
>
> **2027-01-01 第十七轮（当前最新）**：(1) **Edge 私有 DLL 真实加载证明**：`src/reactos_edge_loader.c` 在 rootfs 含真实 Edge 159 `msedge_elf.dll`（3,800,904 B）时调用 NT10 动态加载器，实测映射到 `0x240000000`、image `0x3cd000`、relocs=6330、3/3 导入 DLL、239/239 导入函数 0 missing、delay imports 67 resolved + 42 stub，并成功按名查找 Edge 私有 C++ 导出 `??0PwaHelperImpl@edge_pwahelper@@QEAA@XZ`；打印 `[edge-dll] real msedge_elf.dll ... : PASS`。仅加载/绑定，未执行 Edge DLL 入口、未启动 msedge.exe。(2) **Win32k 内核核心对象层**：新增 `src/win32k_core.c`（语义参考 ReactOS `win32ss/user/ntuser/{winsta,desktop,window}.c`），实现 WindowStation/Desktop/Window 句柄表、父子窗口、标题/样式/枚举/销毁，自测创建 `WinSta0`→`Default`→`Chrome_WidgetWin_1` 顶层+`Chrome_RenderWidgetHostHWND` 子窗并校验；`[win32k-core] ... : PASS`。边界：仅内核对象表，**无 GDI/USER 用户态、无消息循环/DC/显示驱动/explorer**。QEMU M1：21 项 reactos-port PASS + win32k-core PASS + edge-dll PASS，`failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`；Python 回归 `stdlib-ok ... 55`/exit 0。`dist/nt10krnl.exe` 959,632 B SHA-256 `44f7972c5076cb826e5a7813e06d32e8e7e0b057ae6054531b2b1277fe878315`。仍无 WoW64/i386 执行、MSI/COM/SCM/WMI、外部网卡/TLS，Edge 仍未启动/无界面截图。详见 `docs/ROUND17_EDGE_DLL_WIN32K_CORE_REPORT.md`。
>
> **2027-01-01 第十六轮（当前最新）**：从 ReactOS `drivers/network/tcpip/lwip` 直接引入 **lwIP 2.2.0** 核心（BSD-3-Clause，`src/lwip/`，21 个 C 文件 + 头文件），以 `NO_SYS=1` freestanding 端口编译进 NT10；新增 `src/reactos_lwip.c`（`sys_now`/`sys_jiffies`/`lwip_port_rand`/diag/assert、127.0.0.1 loopback netif 自测），完成真实 TCP 监听/连接/`hello`→`world` 双向收发（1 次 netif poll 完成）。QEMU M1 **21 项** reactos-port PASS、`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`；原版 Python 回归 `stdlib-ok ... 55`/exit 0。`dist/nt10krnl.exe` 955,024 B SHA-256 `01d0591f8269d478a979187c5e340d686b185c6091b864136112a6523398a5f4`。边界：仅内核 lwIP loopback TCP/IP 核心，**无** virtio-net 网卡驱动、AFD/Winsock 用户态 API、TLS、ICMP/外部网络，Edge 仍不能启动；Win32k/GDI/USER/explorer、WoW64/i386、MSI/COM/SCM/WMI 仍未实装。详见 `docs/ROUND16_LWIP_REPORT.md`。
>
> **2027-01-01 第十五轮（当前最新）**：定向移植 ReactOS `sdk/lib/rtl/ppb.c` 的 4 个进程参数实现（`RtlCreateProcessParameters`/`RtlDestroyProcessParameters`/`RtlNormalizeProcessParams`/`RtlDeNormalizeProcessParams`，NT10 pool + 环境块复制 + 规范化往返）和 `sdk/lib/rtl/wow64.c` 的 `RtlWow64GetProcessMachines`（NT10 当前无 WoW64，统一报告 native AMD64），新增 `src/reactos_ppb.c`，**+5 导出 → 3,194**。QEMU M1 **20 项** reactos-port PASS、`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`；原版 Python 回归 `stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`/exit 0。`dist/nt10krnl.exe` 899,728 B SHA-256 `24f6456f90b125da233fd8045df419a794a49cb079328d843967bd2b0575f26a`。详见 `docs/ROUND15_PROCESS_PARAMS_REPORT.md`。
>
> **2027-01-01 第十四轮（当前最新）**：ReactOS `sdk/lib/rtl/slist.c` + `amd64/slist.S` 16 字节 x64 SLIST 真实 `lock cmpxchg16b` 移植（`src/reactos_slist.c`、`src/reactos_slist_asm.S`），并补齐 `RtlGetCurrentPeb`/`RtlGetNtVersionNumbers`/`RtlQueryPerformanceCounter`/`RtlQueryPerformanceFrequency`/`RtlIsProcessorFeaturePresent`/`RtlGetCurrentProcessorNumber(Ex)`/`RtlWaitOnAddress`/`RtlWakeAddress*`、PEB `RtlTryAcquirePebLock` 与临界区查询 5 项，共 **+25 导出 → 3,189**（ntdll 缺失 1,398，Rtl 缺失 490）；QEMU **19 项** reactos-port PASS、`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`、Python `stdlib-ok ... 55`/exit 0。`dist/nt10krnl.exe` 896,144 B SHA-256 `e5c3216aef89c41db6324caffa725fc6f5a84cc1630bb9ca5e01a457746258db`。Edge 159 实测：从官方独立安装器经 7-Zip 26.07 正确解出真实 x64 `msedge.exe`（5,400,944 B，SHA 对齐 manifest `92c25d6b…`）和 494 文件 payload；NT10 QEMU 诊断槽解析 `msedge.exe`（11 节、3 导入 DLL/269 函数、`STAGE=PE_PARSE_OK, RUN=NOT_ATTEMPTED`）后 `NT10_SELFTEST_PASS`；Wine 6.0.3 运行安装器/`msedge.exe` 均 `0x80000003`/exit 3。**未安装、未启动 Edge**（缺 WoW64/i386、MSI、Win32k/GDI/USER/explorer、用户态 DLL/进程/网络栈）。详见 `docs/ROUND14_SLIST_EDGE_REPORT.md`。
>
> **2027-01-01 第十二轮（历史）**：在第十一轮基础上新增 sqlmap 运行链修复（CRYPT32 证书桩、最小 x64 `ws2_32.dll`、`NtWriteFile` Length u32 修复→`sqlmap --version --non-interactive` 输出 `1.10.12.501#dev` 且 exit 0）、ReactOS `env.c/critical.c/srw.c/sid.c/acl.c` 定向移植（`reactos_env_sync.c`、`reactos_sid.c`，新增 30 个导出；`RtlFreeSid` 真释放；审计 ACE 改真实 SYSTEM_AUDIT_ACE）、REA round13 四个 ntdll 导出反编译对照；nmap/Edge 受 x86/WoW64、Win32k、网络栈/Npcap、MSI 安装器阻塞，未伪造运行。最终 `dist/nt10krnl.exe` 889,488 B，SHA-256 `5e874c9f412b54d28ecd2aa92c09dcd5eec7d31d9081162b779b5c7a6b5f681a`；PE10 33/33 节、导出 3,164、重定位 64 块/10,106 项、异常函数 1,084、GFIDS 3,427。QEMU：18 项 reactos-port PASS、`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`、Python `stdlib-ok ... 55`/exit 0、sqlmap exit 0。详见文末 §9.13、`docs/ROUND13_COMPAT_TEST_REPORT.md`、`analysis/rea/round13/README.md`。
>
> **2027-01-01 第十一轮（历史）**：在保留自研 NT10 PE10 内核前提下，补齐 SEH 异常分发/`RtlUnwind(Ex)`/`RtlRestoreContext`/动态函数表、RB/AVL 扩展接口、动态 Ke DPC/Timer（512 桶时间轮 + 8 槽 DPC）、lookaside、对象管理器、FsRtl 扩展（动态 MCB/tunnel/per-file context/file byte lock）、注册表内存 hive 核心 + 11 个 syscall 桥、桌面适配层（只适配不实装 Win32k/explorer），并修复延迟导入 `TermsrvOpenRegEntry` 空指针崩溃（`pe.c` 延迟导入预绑定安全桩）。最终构建 `dist/nt10krnl.exe` 852,624 B，SHA-256 `16dd5c9633450d8a95a21c7a063b44958acf55cb25fa158dbd4ebdd1814665db`；PE10：33/33 节、导出 3,131、重定位 63 块/10,084 项、异常函数 1,047、GFIDS 3,374。QEMU：15 项 reactos-port 自测全 PASS、`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`、Python `stdlib-ok ... 55` / `PYTHON_ATTEMPT_EXIT status=0`。详见文末 §9.12 与 `docs/REACTOS_SELECTIVE_PORT.md`。
>
> **2027-01-01 第十轮（历史）**：在保留自研 NT10 内核前提下，选择性移植 ReactOS RTL AVL/splay Generic Table、AMD64 unwind 核心、Ke DPC/Timer 队列；QEMU ring3 与 Python 回归全通过（`kernel selftest failures=0`，三项移植自测 PASS），最终 `dist/nt10krnl.exe` SHA-256 `d444eb9f…8f1a`，PE10 保持 33/33 节、3,099 导出、10,078 重定位。详见 §9.11 与 `docs/REACTOS_SELECTIVE_PORT.md`。

> **2026-12-31 更新**：第 2–5 节是 2026-12-30 的历史快照。最新状态：原版 `python.exe` 3.12.7 已在自研 NT10 内核上真实执行 `-c` 脚本（`json/math/re/collections/functools`，exit 0），详见 `docs/MILESTONE_20261231.md` 与 `logs/qemu_python_stdlib_proof.log`；本文件末尾新增第 9 节（最新状态 + REA 逆向指引）。
> **2026-12-31 PE10 第二轮**：`dist/nt10krnl.exe` 已补 `DllCharacteristics=0x4160`、280 字节 LoadConfig、排序 GFIDS 表（172×5）、`.rsrc` 版本资源、Debug REPRO、`-fstack-protector-strong` 栈保护，并用 REA + QEMU 复测通过（`logs/qemu_python_pe10_final.log`、`docs/PE10_ALIGNMENT.md` §5）。
> **2026-12-31 线程轮**：已实现真实内核线程、每线程 16 KiB 内核栈、Windows x64 上下文切换汇编、PIT 100 Hz 抢占式优先级/时间片调度、阻塞 join/exit/yield/sleep 与 idle 回退；原版 Python 3.12.7 回归 exit 0。详见 `docs/THREADS_20261231.md`、`logs/qemu_python_threads_final.log`。
> **2026-12-31 PE10 第三轮**：真实 GFIDS 二分校验的 CFG check/dispatch 入口、40 个已实现 syscall 的 80 个 Nt*/Zw* 真实导出（总计 95 个导出）、RT_MANIFEST 资源（2 个资源项）、`g_nt10_image_base/gfids_table/gfids_count` 经 DIR64 重定位；QEMU 与 REA 复核通过。最新 `dist/nt10krnl.exe` 112,128 B，SHA-256 `4a81154c80c77eb41ef9c82fe09b97386b102d84241233fba979f061532dcd3e`；详见 `docs/PE10_ALIGNMENT.md` §6、`logs/qemu_python_pe10_r3_final.log`。
> **2027-01-01 PE10 第四轮（历史）**：clang `-Xclang -cfguard` 全量 CFG 插桩 + `CF_INSTRUMENTED`、真实 CodeView/PDB、真实自签 Authenticode（PKCS#7）、自生成 Rich 头、独立 `.edata`/`.bss`、RT_MESSAGETABLE、以及原版 19045 全部 256 个具名 Zw 系统调用 ABI 导出（+92 个 Nt 名，共 379 个导出，364 个系统调用入口函数）；`dist/nt10krnl.exe` 164,496 B，SHA-256 `fbcefadd7d093c640f073747babcddbfc6b69143dc218063c09df2d76855e27d`；QEMU 回归 `kernel selftest failures=0`、原版 Python `PYTHON_ATTEMPT_EXIT status=0`。详见 `docs/PE10_ALIGNMENT.md` §7、`logs/qemu_python_pe10_r4c.log`。

## 1. 目标与硬约束（所有子智能体必须先读）

- **目标**：从内核底层对齐 Windows 10 22H2 x64（build 19045）的 NT 内核 ABI 与 PE 格式，先做命令行版；最终目标是能实际运行**原版 Windows `python.exe`（Python 3）**，其次 Java。
- **绝对禁止**：
  1. 禁止 Wine、任何兼容层、任何用户态 PE 兼容中间层来“模拟”Windows；必须走自研内核的原生路径。
  2. 禁止用迷你内核/玩具壳替换目标、禁止伪造 `PASS`、禁止把“只解析/只映射 PE”表述成“Python 已运行”。
  3. 未经用户明确批准，不向 GitHub 或任何远程仓库提交/推送/建 PR/发 Release；只在本地修改与打包。
  4. 不改动 `compat/` 和 `extract/` 里的微软原版二进制；不改动旧轮已交付的 `dist/nt10krnl-pe10-round.zip`。
- **汇报**：长任务在阶段节点以及约每 10–15 分钟主动汇报：已完成 / 正在做 / 下一步 / 阻塞项。
- **环境限制**：4 GB 内存、无 swap；**不要跑全量 `rea function` 反编译**（曾 OOM）。每次 VM 重置可能丢 apt 安装层，但 `/home/user` 保留；用 `env/setup_env.sh` 可一键恢复依赖。
- **用户偏好**：优先给可执行、可验证的结果；事实准确并附证据；界面/实现类约束以用户最新消息为准。

## 2. 当前已验证状态（不要夸大）

最新构建时间 2026-12-30，`./env/build_nt10.sh` 与 `./env/run_qemu_m1.sh` 均成功，串口日志同时出现：

```
NT10_R3_SYSCALL_PASS
NT10_SELFTEST_PASS
```

最新产物与 SHA256（`dist/SHA256SUMS.txt`）：

| 文件 | 大小 | SHA256 |
|---|---|---|
| `dist/nt10krnl.exe` | 34,304 B | `bfcc2c24683590899d68a5413a03d17a63f417392334b255e43464442c375d67` |
| `dist/BOOTX64.EFI` | 14,053 B | `1c2d5ef7f91152c3d1289da4411cd4c891405b96de51e3b205b160060a940331` |
| `dist/nt10krnl-esp.img` | 64 MiB FAT16 | `31d7ec91a3eb68af1f890bd4da3c4adcb7c8c6ca0a7a35cded05574420553944` |

### 已经真实完成的内核能力

- **UEFI 引导**：`BOOTX64.EFI` 把自研 PE10 内核映射/重定位并读取 UEFI 内存图，调用 `ExitBootServices`，预载 4 个原版 PE（`python.exe`、`python312.dll`、`java.exe`、`jvm.dll`）到 EfiLoaderData，经 `NT10_BOOT_INFO` 传给内核。
- **CPU/中断基础**：自建 GDT/TSS/IDT（256 项）、异常/IRQ stub、PIC 重映射、PIT 100 Hz；自测 #DE/#UD/#GP/#PF/#BP 全部 PASS。
- **内存管理**：按 UEFI 内存图的 4 GB 位图 PMM；自建 4 级页表 CR3（低 1 GiB 2 MiB 恒等映射 + `0xFFFF800000000000` 直接映射）；4 MiB 内核堆 first-fit/free-list；自测 PASS。
- **ring3 + 原生 SYSCALL/SYSRET**：
  - 使用真实 Windows 10 19045 系统调用号；SYSCALL 入口保存用户非易失寄存器（RBX/RBP/RDI/RSI/R12–R15），支持从用户栈 `[rsp+0x28]`/`[rsp+0x30]` 取第 5/6 个参数。
  - 已实现：`NtAllocateVirtualMemory`（0x18）、`NtFreeVirtualMemory`（0x1E）、`NtQueryVirtualMemory`（0x23）、`NtProtectVirtualMemory`（0x50）、`NtQuerySystemTime`（0x5A）、`NtDelayExecution`（0x34）、`NtDisplayString`（0xDC）、`NtTerminateProcess`（0x2C）。其中 0x5A/0x34 尚未纳入 ring3 自测。
  - ring3 测试本身是**真实 PE64 可执行文件**：`build/user/nt10r3.exe` 由 MinGW 链接、被内核 `pe_load_image()` 重新映射到 `0x60000000`、应用 4 项 DIR64 重定位后进入 CPL3；它调用 `NtAllocateVirtualMemory` → 写读校验 → `NtQueryVirtualMemory` → `NtProtectVirtualMemory` → `NtFreeVirtualMemory` → `NtDisplayString` → `NtTerminateProcess`，并验证非易失寄存器 RDI/R12 跨系统调用保持，CPL3 期间 PIT 中断（TSS.RSP0 切栈）计数 > 0。
- **原版 PE 探测与镜像映射**：
  - 核内解析原版 `python.exe`（8 DLL/44 函数导入，PE32+ AMD64，入口 RVA 0x12a0，镜像 0x1a000）、`python312.dll`（7 节，入口 0x1a6880，镜像 0x6a5000）、`java.exe`、`jvm.dll` 的头/节/导入描述符。
  - 内核 PE64 映射器 `src/pe.c` 已能把原版 `python.exe` 映射到用户 VA `0x180000000`（20 项重定位）和 `python312.dll` 映射到 `0x190000000`（42,659 项重定位），完成节复制 + DIR64 重定位。
  - **但是尚未绑定导入、尚未调用任何原版 DLL 入口、尚未创建进程/线程/TEB/PEB；原版 Python 3 和 Java 目前均未运行。** 当前准确兼容度阶段：**PE 解析/映射阶段**，不是“Python 可用”。

### 已验证日志

- 最新完整串口证据：`logs/qemu_m1_serial.log`
- 构建日志：`logs/build_m3b.log`；QEMU 运行日志：`logs/run_m3b.out`
- 关键行示例：

```
[compat] python.exe : PE_MAP_OK base=0x180000000 entry=0x1800012a0 image=0x1a000 sections=6 relocs=20 (preferred=0x140000000)
[compat] python312.dll : PE_MAP_OK base=0x190000000 entry=0x1901a6880 image=0x6a5000 sections=7 relocs=42659 (preferred=0x180000000)
[r3] PE64 test mapped @0x60000000 entry=0x60001000 image=0x5000 sections=4 relocs=4 (preferred=0x140000000)
[syscall] ring3 memory syscalls: alloc=1 protect=1 query=1 free=1
NT10_R3_SYSCALL_PASS
NT10_SELFTEST_PASS
```

## 3. 目录与关键文件地图

```
nt10/
├─ src/
│  ├─ nt10.h            # 共享类型、NT10_BOOT_INFO、函数声明（改接口需广播）
│  ├─ uefi_loader.c     # UEFI BOOTX64.EFI：ExitBootServices + compat payload 预载
│  ├─ arch.S            # 入口、GDT/IDT 加载、异常/IRQ stub、SYSCALL/SYSRET 入口
│  ├─ arch.c            # GDT/TSS/IDT/PIC/PIT/异常分发/MSR 初始化
│  ├─ mm.c              # PMM、4 级页表、用户页映射 vmm_user_*、内核堆
│  ├─ lib.c             # 串口控制台、kprintf、字符串
│  ├─ pe.c              # 内核 PE32+ 映射器（节 + DIR64 重定位）
│  ├─ syscall.c         # KiSystemService + 已实现的 Nt* 系统调用 + ring3 自测
│  ├─ nt10krnl.c        # 启动、自测、原版 PE 解析/映射探针（pe_map_probe）
│  ├─ user/umtest.S     # ring3 测试程序（现在是 PE64 可执行源码）
│  └─ umtest_blob.S     # .incbin build/user/nt10r3.exe
├─ env/
│  ├─ setup_env.sh      # 一键恢复 apt/pip 构建与 QEMU 环境（Tencent 源）
│  ├─ build_nt10.sh     # 一键构建 kernel + BOOTX64.EFI + ESP + 更新 dist
│  ├─ run_qemu_m1.sh    # QEMU/OVMF 运行 + 串口断言
│  ├─ OVMF_VARS_4M.fd   # 可写 UEFI 变量页
│  ├─ pe10ify.py / pe10_compare.py / parallel_download.py / get_win10_iso.py / fetch_pdb.py
├─ compat/python/       # 原版 Python 3.12.7 embed amd64 解压目录
├─ compat/jre/...       # 原版 Temurin JRE 21.0.5+11 解压目录（完整 JRE 不在交接包内）
├─ extract/win10_19045/System32/  # 从 Win10 22H2 ISO 提取的 61 个系统 PE
├─ analysis/            # syscall CSV、pe10_compare.json、refs/phnt 头文件等
├─ dist/                # 最新内核、BOOTX64.EFI、ESP 镜像、SHA256SUMS.txt
├─ docs/PLAN.md / ENV_STATUS.md / RESEARCH.md / PE10_ALIGNMENT.md
└─ logs/                # 构建与 QEMU 串口证据
```

## 4. 新环境重建步骤

```bash
# 解压交接包后进入 nt10/
sudo bash env/setup_env.sh          # 安装 qemu-system-x86/ovmf/mingw/mtools/dosfstools/pefile 等
./env/build_nt10.sh                 # 需要 build/ 目录可写；生成 dist/nt10krnl.exe 等
./env/run_qemu_m1.sh                # 退出码 0 且串口含 NT10_SELFTEST_PASS + NT10_R3_SYSCALL_PASS
```

- `env/build_nt10.sh` 步骤：MinGW `as/ld` 生成 ring3 PE64（`build/user/nt10r3.exe`）→ 编译 `arch.S`、`umtest_blob.S` 与 C 模块（`nt10krnl arch mm lib syscall pe`）→ `ld` 生成 native PE10 → `pe10ify.py` 对齐头 → 编译 `BOOTX64.EFI` → 建 64 MiB FAT16 ESP 并拷入 4 个 compat 文件。
- 新增 C 文件时必须加入 `env/build_nt10.sh` 的编译循环与链接列表（容易漏，改前先看脚本）。
- `run_qemu_m1.sh` 固定 `-machine q35 -m 512 -smp 1 -display none -serial file:logs/qemu_m1_serial.log`，通过 `isa-debug-exit`（0x501）判定成败；串口日志含 `\r`，查看用 `tr -d '\r'`。
- 原版测试资产（官方来源、sha256）：
  - Python 3.12.7 embed amd64：`python-3.12.7-embed-amd64.zip`，sha256 `0d57bb6cb078b74d23dbfe91f77d6780d45bed328911609f1f7ee2ba1606bf44`
  - Temurin JRE 21.0.5+11 Windows x64：`OpenJDK21U-jre_x64_windows_hotspot_21.0.5_11.zip`，sha256 `1749b36cfac273cee11802bf3e90caada5062de6a3fef1a3814c0568b25fd654`
  - Win10 22H2 ISO sha256 `a6f470ca6d331eb353b815c043e327a347f594f37ff525f17764738fe812852e`（已按用户要求删除 ISO/install.wim；不要擅自重新下载，除非任务需要）。

## 5. 当前已知边界 / 不要踩的坑

- **尚未实现**：PE 导出/导入绑定、API set 映射、ntdll/kernel32/ucrtbase 用户态环境、TEB/PEB/KUSER_SHARED_DATA、进程/线程/调度器、句柄/对象、文件系统/注册表、ALPC/Win32 子系统、DLL 加载器；因此**还不能运行原版 Python/Java**。
- 每个进程/线程共用单一全局用户地址空间（没有独立进程地址空间）；当前 `-smp 1` 单核；没有内核抢占调度。
- `vmm_map_user_page()` 目前只支持 PML4[0]（<512 GB）；用户页分配器 `vmm_user_alloc_pages()` 的 bump 区间是 `0x50000000..0x5F000000`；ring3 测试栈在 `0x40002000..0x40007000`；ring3 PE64 测试映射在 `0x60000000`；原版 python.exe 探针映射在 `0x180000000`，python312.dll 在 `0x190000000`。新增固定映射必须避开这些区间。
- 系统调用第 5/6 参数读取假设用户栈 `[rsp+0x28]`/`[rsp+0x30]` 可读；目前未做 SEH 安全探测（页错误会进 bugcheck）。
- 未开启 SMEP/SMAP；GS swapgs 尚未实现（`nt10_enter_ring3` 目前只是把 GS 选择子设为 0x1B，**没有设置 IA32_GS_BASE**）；syscall 已保存非易失 GPR，但未保存 XMM6–15。
- `extract/win10_19045/System32` 仅 61 个文件；`python312.dll` 需要但当前缺失的 DLL 至少包括 `VERSION.dll`、`WS2_32.dll`、`POWRPROF.dll`、`WINMM.dll`（`api-ms-win-*` 可按 API Set 映射到 `ucrtbase.dll` / `KernelBase.dll`）。`extract/win10_19045` 不含 `jli.dll`（在 `compat/jre/.../bin/` 内）。
- `git` 提交/推送必须等用户批准；不要运行全量 `rea function`（4 GB OOM）；不要删除 `extract/symbols`、`compat/` 原版资产。

## 6. 可并行推进的板块（可直接分派给其他 Agent）

> 并行准则：每个 Agent 只改自己板块的文件；若要改 `src/nt10.h`、`env/build_nt10.sh`、`src/syscall.c`、`src/arch.S`、`src/mm.c`、`src/nt10krnl.c`，先只产出 patch/说明，由主线统一合入，避免互相覆盖。所有改动完成后必须跑 `./env/build_nt10.sh && ./env/run_qemu_m1.sh` 且已有 PASS 不回退。

### 板块 A：PE 导出/导入解析与绑定（高优先，独立文件为主）
- **涉及文件**：`src/pe.c`（可新增 `src/pe_import.c`、`src/pe_export.c`）；原型/接口声明在 `src/nt10.h`（需协调）；测试调用点由主线加。
- **现状**：`pe_load_image()` 已完成节映射 + DIR64 重定位；`pe_map_probe()` 仅映射原版 python.exe / python312.dll，没有解析导出表、没有回填 IAT。
- **任务**：
  1. 实现 `pe_lookup_export(u64 module_base, const char *name)`，支持 `IMAGE_EXPORT_DIRECTORY`：按名字查、序号查、forwarder 链（如 `KERNELBASE.CreateFileW`），返回最终 VA；正确解析 `AddressOfNames/AddressOfNameOrdinals/AddressOfFunctions`。
  2. 实现 import 解析：遍历 `IMAGE_IMPORT_DESCRIPTOR`，支持 OriginalFirstThunk/FirstThunk、按名字与按序号导入；对 API Set 做最小映射表（`api-ms-win-crt-*` → `ucrtbase.dll`、`api-ms-win-core-*` → `KernelBase.dll`；可先做成数据表放 `src/pe_import.c`）。
  3. 给出原版 python.exe 的导入覆盖率报告：8 个导入 DLL / 44 个函数中，多少能在现有 `compat/python` + `extract/win10_19045/System32` 模块中找到导出（缺失的 DLL 要逐项列出，不能算已解析）。
  4. 保持无 Wine/兼容层；这是内核自己的镜像加载器。
- **验收**：`run_qemu_m1.sh` 保持 `NT10_SELFTEST_PASS`/`NT10_R3_SYSCALL_PASS`；串口输出新增 `PE_EXPORT_LOOKUP ...` / `IMPORT_RESOLVE python.exe ... resolved=x/44 missing=...`；若做独立测试，可在 `pe_map_probe` 后调用并打印统计，不改业务逻辑。
- **建议提示词**：“你负责 NT10 内核 PE 导入/导出板块。只修改 `src/pe.c` 及新增 `src/pe_import.c`，接口变更先给 patch；不得使用兼容层。先读 `docs/HANDOFF.md`、`src/pe.c`、`src/nt10.h`，实现导出查找（含 forwarder）与 python.exe/python312.dll 导入解析报告，跑 `./env/build_nt10.sh && ./env/run_qemu_m1.sh` 验证已有 PASS 不回退，汇报串口新增证据。”

### 板块 B：TEB/PEB/KUSER_SHARED_DATA + GS/swapgs（新文件，需主线合入少量入口改动）
- **涉及文件**：新建 `src/ps.c`（或 `src/process_env.c`）；需要主线在 `src/arch.S` 的 `nt10_syscall_entry` 入口/退出加 `swapgs`，并在 `src/syscall.c` 的 `ring3_selftest()` 前调用初始化；`env/build_nt10.sh` 加新模块。
- **任务**：
  1. 用 `vmm_user_alloc_pages(hint, pages, flags)` 映射并填充：TEB `0x7FFDE000`、PEB `0x7FFC0000`、`KUSER_SHARED_DATA` `0x7FFE0000`（只读用户页）。
  2. 关键字段：TEB Self `+0x30`、StackBase `+0x08`、StackLimit `+0x10`、ClientId `+0x40/+0x48`、PEB `+0x60`、LastErrorValue `+0x68`、DeallocationStack `+0x1478`、TlsSlots `+0x1480`；PEB BeingDebugged `+0x02`、ImageBaseAddress `+0x10`、Ldr `+0x18`、ProcessParameters `+0x20`、ProcessHeap `+0x30`、ApiSetMap `+0x68`、OSMajorVersion `+0x118`、OSMinorVersion `+0x11C`、OSBuildNumber `+0x120`（u16）、OSPlatformId `+0x124`；KUSER_SHARED_DATA NtBuildNumber `+0x260`、NtProductType `+0x264`、ProductTypeIsValid `+0x268`、NativeProcessorArchitecture `+0x26A`、NtMajorVersion `+0x26C`、NtMinorVersion `+0x270`、NtSystemRoot `+0x30`、NumberOfPhysicalPages `+0x3A8`。（偏移以 `analysis/refs/phnt` 与 PDB 再核对为准。）
  3. 设置 `IA32_GS_BASE`（用户 TEB）/`IA32_KERNEL_GS_BASE`（内核每 CPU 区，可先用静态页），`nt10_syscall_entry` 入口 `swapgs`、退出前再次 `swapgs`；ISR 从 CPL3 进入时是否 swapgs 在设计中写清楚（当前内核 C 不用 GS，可先保证 syscall 路径）。
  4. 在 ring3 PE 测试中增加断言：读 `%gs:0x60` 等于 PEB VA；PEB 版本字段为 10/0/19045；KUSER_SHARED_DATA 版本字段正确；**系统调用前后 `%gs:0x60` 仍指向同一 PEB**。
- **验收**：串口出现 `[ps] TEB=... PEB=... KUSER=...` 与 `NT10_R3_GS_PEB_PASS`；已有 PASS 不回退；不得引入兼容层。
- **建议提示词**：“你负责 NT10 内核 TEB/PEB/KUSER_SHARED_DATA 与 GS/swapgs 板块。先读 `docs/HANDOFF.md`、`src/arch.S`、`src/mm.c`、`src/syscall.c`、`src/nt10.h`。新建 `src/ps.c` 实现结构映射与 GPA，导出初始化函数；对 `arch.S` 的 swapgs 与 `syscall.c` 调用点只提交最小 patch 说明（或与主线约定后再改）。在 ring3 PE 测试加入 GS/PEB/KUSER 断言并实测。禁止兼容层。”

### 板块 C：Python 3 启动所需的 NT 系统调用兼容矩阵（纯分析，不碰内核代码）
- **涉及文件**：只写 `analysis/syscall_matrix.csv`、`docs/SYSCALL_MATRIX.md`、分析脚本 `analysis/scan_*.py`（不要改 `src/`）。
- **任务**：
  1. 用 `analysis/nt_win10_22h2_x64.csv`、`extract/win10_19045/System32/*.dll`、`compat/python/*` 的导入表，梳理原版 `python.exe` + `python312.dll` 启动路径会调用/间接依赖的 `Nt/Zw` 系统调用（至少覆盖：`NtQueryInformationProcess` 0x19、`NtSetInformationThread` 0xD、`NtCreateSection` 0x4A、`NtMapViewOfSection` 0x28、`NtOpenFile` 0x33、`NtCreateFile` 0x55、`NtReadFile` 0x6、`NtWriteFile` 0x8、`NtQueryInformationFile` 0x11、`NtQueryAttributesFile`（查 CSV 号）、`NtQuerySystemInformation`、`NtCreateEvent` 0x48、`NtWaitForSingleObject` 0x4、`NtClose` 0xF、`NtQueryPerformanceCounter` 0x31、`NtYieldExecution` 0x46、`NtReadVirtualMemory` 0x3F、`NtWriteVirtualMemory` 0x3A 等）。
  2. 输出表格列：`nr_hex,nr_dec,name,current_status(implemented/stub/missing),arg_count,arg_types,why_needed,caller_dlls,priority(P0/P1/P2),notes`；优先级以“让 python.exe 走到入口/初始化/打印版本”为准。
  3. 给出每项的 ABI 参数和最小可实现语义建议（只写设计，不实现），标注风险与依赖。
- **验收**：交付 CSV + MD，至少覆盖 `python.exe` 8 个导入 DLL 的 44 个导入与 `python312.dll` 的 19 个依赖 DLL；与现有 `src/syscall.c` 实现的 8 个调用对照无遗漏。
- **建议提示词**：“你负责 NT10 原版 Python 3 的 NT 系统调用矩阵分析。只读 `analysis/nt_win10_22h2_x64.csv`、`extract/win10_19045/System32`、`compat/python` 和 `docs/HANDOFF.md`，产出 `analysis/syscall_matrix.csv` 与 `docs/SYSCALL_MATRIX.md`，不要改 `src/`，不要使用兼容层。”

### 板块 D：API Set / 依赖闭包扫描（纯分析，不碰内核代码）
- **涉及文件**：只写 `analysis/scan_deps.py`、`analysis/dependency_report.json`、`docs/DEPENDENCIES.md`。
- **任务**：用 `pefile` 静态扫描 `python.exe`、`python312.dll`、`java.exe`、`jvm.dll` 的完整导入闭包；给出每个 DLL 的来源（`compat/python`、`extract/win10_19045/System32`、缺失）、API Set 逻辑映射（`api-ms-win-crt-*` → `ucrtbase.dll`、`api-ms-win-core-*` → `KernelBase.dll`，其余按实际导出表验证）、按模块统计“可解析导出函数数 / 总导入函数数”；缺失清单精确到 DLL/函数（例如 `VERSION.dll`、`WS2_32.dll`、`POWRPROF.dll`、`WINMM.dll`）。产出可用于后续加载器与测试环境补齐。
- **验收**：`analysis/dependency_report.json` 机器可读；在 `docs/DEPENDENCIES.md` 解释统计口径（缺失 DLL 的函数不算 resolved）。

### 板块 E：自动化验证与打包（只改 `tests/`、`env/verify_*`，不碰内核）
- **任务**：新增 `tests/verify_serial.py`（断言 `NT10_SELFTEST_PASS`、`NT10_R3_SYSCALL_PASS`、无 `BUGCHECK`、检查 `[syscall] ring3 memory syscalls: alloc=1 protect=1 query=1 free=1`）、可选 QEMU 超时/退出码检查；新增 `tests/README.md` 说明如何接入 CI。不能修改 `run_qemu_m1.sh` 的成功判定逻辑，除非主线同意。
- **验收**：对当前 `logs/qemu_m1_serial.log` 运行通过；对人为删掉一条 PASS 的副本应失败。

## 7. 推荐推进顺序（给主线/协调者）

1. **A**（PE 导出/导入）与 **C/D**（分析矩阵/依赖闭包）立即并行；它们与主线当前工作无文件冲突。
2. **B**（TEB/PEB/KUSER + GS/swapgs）作为下一内核里程碑并行设计与原型；这是原版 `ntdll`/CRT 启动前必须补的环境。
3. 主线继续补进程/线程/句柄最小对象、内存映射与启动环境；后续接入原版 `ntdll.dll`/`kernel32.dll`/`ucrtbase.dll` 的加载与启动时，先把 C 矩阵中的 P0 系统调用落地，再逐步推进到能执行 `python.exe -c "import sys; print(sys.version)"`。
4. 每次合并后的必跑检查：`env/build_nt10.sh` → `env/run_qemu_m1.sh` → 核对串口 `NT10_SELFTEST_PASS`、`NT10_R3_SYSCALL_PASS`；更新 `docs/PLAN.md` 与 `dist/SHA256SUMS.txt`。

## 8. 交接包里有什么

- 本文件 `HANDOFF.md`
- `src/`、`env/`（含 `setup_env.sh`、`OVMF_VARS_4M.fd`）、`docs/`、`analysis/`（含 CSV/JSON/`refs/phnt` 头文件）
- `compat/python/` 完整 Python 3.12.7 embed；`compat/jre/jdk-21.0.5+11-jre/` 最小子集（`bin/java.exe`、`bin/jli.dll`、`bin/server/jvm.dll`）
- `extract/win10_19045/System32/`（61 个微软原版系统 PE，供依赖/导入导出分析）
- `prebuilt/nt10krnl.exe`、`prebuilt/BOOTX64.EFI`、`prebuilt/SHA256SUMS.txt`
- `evidence/qemu_m1_serial.log`、`evidence/build_m3b.log`、`evidence/run_m3b.out`
- 未放入包内（可按文档重建/下载）：64 MiB `nt10krnl-esp.img`（由 `build_nt10.sh` 重建）、完整 Temurin JRE、Win10 ISO（已删除）、PDB 符号（`env/fetch_pdb.py` 可重下）、`analysis/refs` 之外的大型临时文件。


## 9. 2026-12-31 补充：最新状态与 REA 逆向指引（给接手 Agent）

### 9.1 最新已达成状态
- 原版微软 `python.exe`（Python 3.12.7 embed amd64，未改二进制）在自研 NT10 内核上真实运行：
  - `-c` 执行 `json/math/re/collections/functools` 等标准库并打印正确结果，`NtTerminateProcess(exit_status=0)`。
  - 证据：`logs/qemu_python_version_json_proof.log`、`logs/qemu_python_stdlib_proof.log`、`logs/run_python86_version_json_proof.out`、`logs/run_python87_stdlib_proof.out`。
- 最新构建：`./env/build_nt10.sh`（成功），测试：`timeout 115 ./env/run_qemu_python.sh`。
- 与 12-30 文档相比已不再是“PE 映射阶段”；但仍是单进程/单线程/最小 RAM FS 的 bring-up 内核，Java 未开始，不要夸大为“完整 Windows/Python 全部可用”。

### 9.2 交接包里有没有 Windows 内核原版程序？
有。交接包/工作目录的 `extract/win10_19045/System32/` 包含微软原版：
- `ntoskrnl.exe`（10,865,536 字节，Win10 22H2 19045.2965）
- `hal.dll`、`ci.dll`、`win32k.sys`、`win32kbase.sys`、`win32kfull.sys`
- `ntdll.dll`、`KernelBase.dll`、`kernel32.dll`、`ucrtbase.dll` 等 65 个 System32 条目
- `drivers/` 下的 `ntfs.sys`、`tcpip.sys`、`acpi.sys`、`pci.sys`、`disk.sys` 等，以及 `config/SYSTEM`、`Boot/winload.efi`

### 9.3 有没有提示接手 Agent 用 REA 逆向？
- 旧版 `HANDOFF.md` **没有明确要求用 REA 做逆向**；它只写了限制“不要跑全量 `rea function` 反编译（4 GB 内存会 OOM）”。
- `docs/PLAN.md`、`docs/PE10_ALIGNMENT.md`、`docs/RESEARCH.md` 提到过 REA 7.2.0 是已使用的分析工具，`analysis/rea/` 有 `ntoskrnl.overview.json`、`ntoskrnl.timeout1.json` 以及 `pe10/*.json` 结果。
- **从本版起明确要求**：接手 Agent 分析原版内核/用户态行为时，优先用 REA 对 `extract/win10_19045/System32/` 下的原版 PE 做定点逆向，而不是猜结构：
  1. 先读 `analysis/rea/*.json` 和 `analysis/refs/phnt/`，能直接查到的结构/系统调用号不要重复分析。
  2. 单函数/单区域使用 `rea`（如 `rea analyze <pe> --format json` 的定点范围，或只对目标函数反编译），**禁止无参数对 `ntoskrnl.exe`/`win32kfull.sys` 全量跑 `rea function`**（历史 OOM）。
  3. 需要符号时：`extract/symbols/` 有 `ntdll.pdb`、`kernelbase.pdb` 等；旧交接包未附带 PDB，可用 `env/fetch_pdb.py` 重新拉取（不要改动 `extract/` 里的原版 PE）。
  4. 如 REA 环境缺失：`docs/ENV_STATUS.md` 记录 REA 7.2.0 + Ghidra 12.2 + JDK 25；恢复命令见 `env/setup_env.sh`。
  5. 当前主线下一步可逆向的重点：`ntoskrnl`/`ntdll`/`KernelBase` 的进程/线程/CSRSS/注册表/文件系统路径；`bcrypt` 的 KsecDD 响应结构；`win32k` 仅当进入桌面阶段再分析。

### 9.4 2026-12-31 PE10 第二轮已落地（LoadConfig / GuardCF / GFIDS / 资源 / Debug）

- 构建：`./env/build_nt10.sh`（已安装 MinGW/QEMU 环境；若 VM 重置先 `bash env/setup_env.sh`）；新增 `src/security.c`、`src/nt10.rc`，`src/arch.S` 新增 CFG 检查/分发入口；`env/pe10ify.py` 负责生成 LoadConfig、GFIDS、Debug REPRO 与节特性归一化。
- 最新 `dist/nt10krnl.exe`：95,744 B，SHA-256 `44c5a6c796ab3ad62f01ac2d9216cc1d33b16526494686c9e9476caeea271cd1`；11 节，`DllCharacteristics=0x4160`，LoadConfig RVA `0x177f0`（280B），GFIDS RVA `0x6b000`（172×5B，已排序），`.rsrc` RT_VERSION 资源，Debug REPRO，导出名 `nt10krnl.exe`，`-fstack-protector-strong` 已启用（23 处栈检查）。
- REA 复核：`analysis/rea/pe10/ours_loadcfg.json`、`ours_hardening.json`、`ours_resources.json`、`ours_overlay.json`、`ours_unwind.json`、`ours_imports.json`、`ours_rea_overview.json`；`guard_cf` enabled、`debug_record_present` enabled、`cfg_instrumented` disabled（如实不虚报）。
- QEMU 回归：`logs/run_python91_pe10_reloc.out`、`logs/qemu_python_pe10_final.log`；`kernel selftest failures=0`，`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`，`PYTHON_ATTEMPT_EXIT status=0`。
- 详细对照、仍存差距（33 节 vs 11 节、3091 导出 vs 9、179 导入 vs 0、无 Authenticode/Rich/CodeView-PGO、CFG 未插桩等）见 `docs/PE10_ALIGNMENT.md` §5.6。


### 9.5 2026-12-31 线程轮已落地（真实内核线程 / 上下文切换 / 抢占调度）

- 新增 `src/sched.c`：16 槽静态线程池（tid 0 main、tid 1 idle、tid 2..15 工作线程），每工作线程独立 16 KiB 内核栈（`.bss` 共 256 KiB），状态机 `FREE/READY/RUNNING/BLOCKED/SLEEPING/ZOMBIE`，优先级 0–31 + FIFO 时间片轮转（默认时间片 3 tick = 30 ms @100 Hz）。
- 新增 `src/arch.S:arch_switch_context`（Windows x64 ABI：RCX=&old_rsp，RDX=new_rsp；保存 RBX/RBP/RDI/RSI/R12–R15 并切栈）与 `src/arch.c:arch_set_tss_rsp0()`；PIT vec32 在 `pic_eoi(0)` 后调用 `sched_tick()`。`src/arch.c` 的 TSS.rsp0 随线程切换更新。
- 阻塞原语：`thread_join()`（单等待者）、`thread_exit(code)`、`sched_yield()`、`thread_sleep(ticks)`；`src/syscall.c:NtDelayExecution` 已改为真实 `thread_sleep()` 阻塞等待（原先为 `sti;hlt;cli` 忙等）。
- 构建列表加入 `sched` 与 `build/m1/sched.obj`；最终产物：`dist/nt10krnl.exe` 100,352 B，SHA-256 `8d5bd1117fc7aaea8cc91575b8679dbc541541a2d0f4fb8eb6579628dc3cd898`；`BOOTX64.EFI` SHA-256 `fb9bf463d4359b9f87077239a5150999656335db2f4bac31c0858f566f005c78`；`nt10krnl-esp.img` SHA-256 `a4d4fdea72e2d7524c015b562db094aabfcb842a702689ecb15608f3adf1f2cf`。
- QEMU 回归证据：`logs/build_threads_final.log`、`logs/run_python_threads_final.out`、`logs/qemu_python_threads_final.log`；串口关键行：
  - `threads: preemptive switch + stack isolation : PASS - switches=6 preempts=3 counts=5969210/6030533 main=8126208`
  - `threads: blocking join + exit code + yield : PASS - tid=2 join=0 exit=0xc0ffee yields=8`
  - `threads: blocking sleep + idle fallback : PASS - sleep(5): ticks 18 -> 23 (delta=5, idle fallback exercised)`
  - `[result] kernel selftest failures=0 total_ticks=51`；`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`；`PYTHON_ATTEMPT_EXIT status=0`。
- 差距（不要夸大）：TCB 不是 Windows `KTHREAD/ETHREAD` 布局；未实现 `NtCreateThread/Ex` 用户态线程、用户 TEB、每线程 SYSCALL 栈/保存区（`nt10_syscall_entry` 仍用全局 `g_syscall_kstack_top` + 全局保存区）、XMM/FPU 按线程保存、APC/DPC/等待队列/进程地址空间；固定 16 线程静态栈池，单核调度。详见 `docs/THREADS_20261231.md` §5。


### 9.6 2026-12-31 PE10 第三轮已落地（真实 CFG / Nt-Zw 导出 / Manifest）

- 新增 `src/ntapi.c`：为本内核已分派的 40 个 19045 系统调用号生成 80 个真实 `NtBase`/`ZwBase` 导出包装（Windows x64 ABI 6 参数 → `KiSystemService(nr,a1..a6)`）；`src/syscall.c:KiSystemService` 改为 dllexport。
- `src/security.c`：新增 `g_nt10_image_base`、`g_nt10_gfids_table`、`g_nt10_gfids_count` 运行时元数据与 `nt10_cfg_is_valid_target()`（GFIDS 排序表二分查找）；新增导出测试函数 `nt10_cfg_callee`。
- `src/arch.S`：`nt10_guard_check_icall`（x64 检查器按 Microsoft PE 文档从 RCX 取目标，保存全部 GPR/RFLAGS，调用校验器，非法 #UD）与 `nt10_guard_dispatch_icall`（RAX 取目标、保留原始 RCX 与 R10/R11，校验后 `jmp *%rax`）替换原占位 ret/jmp；新增 `nt10_cfg_dispatch_call_test` 测试桥。
- `env/pe10ify.py`：新增 `add_dir64_relocs()` / `patch_symbol_u64()`，给 LoadConfig 4 个 VA 字段 + `g_nt10_image_base` + `g_nt10_gfids_table` 共 6 项补 DIR64；写入 `g_nt10_gfids_table`/`count`（注意必须用非零初值放进 `.data`，否则落入 `.bss` 无法预置）。
- 新增 `src/nt10.manifest`，`src/nt10.rc` 增加 RT_MANIFEST (type 24, id 1, lang 1033)，资源变为 2 顶层类型/2 项；`env/build_nt10.sh` 编译链接 `ntapi.c/.obj`。
- 最新产物：`dist/nt10krnl.exe` 112,128 B，SHA-256 `4a81154c80c77eb41ef9c82fe09b97386b102d84241233fba979f061532dcd3e`；`BOOTX64.EFI` `2734f11941169f860888618fde99c00e3a2322241454dddffbf93a6eefe602c2`；`nt10krnl-esp.img` `87d3b36e4a0d0b61ef525dc716230fcacb41ec020c09d1109e8fc7e1cacc3e66`。指标：11 节、SizeOfImage `0xaf000`、95 导出、276 项 GFIDS（1380 B，RVA `0xae000`）、LoadConfig 280 B（RVA `0x19c30`）、重定位 7 块 380 项、资源 2、Debug 1（REPRO）、异常函数 206。
- REA 复核输出：`analysis/rea/pe10/ours_loadcfg.json`、`ours_hardening.json`、`ours_resources.json`、`ours_overlay.json`、`ours_imports.json`、`ours_exports.json`（subject SHA 均为 `4a81154c…dcd3e`；loadcfg guard_cf_function_count=276、guard_flags=0x10000400；exports 95/complete/issues 0；resources 2 类型 complete）。
- QEMU 证据：`logs/qemu_python_pe10_r3_final.log`、`logs/run_python_pe10_r3_final.out`；`PE10 CFG: GFIDS validator + dispatch icall endpoint : PASS`；`PE10 exports: Nt / Zw wrappers dispatch implemented syscalls : PASS`；`kernel selftest failures=0 total_ticks=52`；`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`；`PYTHON_ATTEMPT_EXIT status=0`。
- 差距（如实）：11 vs 33 节、95 vs 3091 导出、0 vs 179 导入、380 vs 10,078 重定位、206 vs 35,361 异常函数、2 vs 10 资源项、Debug 仅 REPRO；CFG 校验器真实可用但 GCC 未自动插桩全部间接调用，GuardFlags 不设 CF_INSTRUMENTED；导出包装暂受用户指针校验（PreviousMode 未实现）；无 Rich、无 Authenticode、无 CodeView/PGO。详见 `docs/PE10_ALIGNMENT.md` §6.5。


### 9.7 2027-01-01 PE10 第四轮已落地（全量 CFG 插桩 / CodeView+PDB / Authenticode / Rich / 消息表）

- 构建链从 GCC + `pe10ify.py` 改为 **clang + lld-link + `pe10_post.py` + `sign_nt10.sh`**（`env/build_nt10.sh` 已重写）：
  - C：`clang -target x86_64-pc-windows-msvc ... -funwind-tables -O2 -Xclang -cfguard -c`；`loadcfg.c` 不加 `-cfguard`；汇编同 target clang。
  - `src/loadcfg.c`（新增）：280 字节 `_load_config_used`（SecurityCookie、GuardCFCheck/Dispatch 指针、`__guard_fids_table/count`，初始 GuardFlags 0x500）。
  - `src/security.c`：`__guard_check_icall_fptr`/`__guard_dispatch_icall_fptr` 指向第三轮真实 GFIDS 二分校验 + 非法 #UD 的 `nt10_guard_check_icall`/`nt10_guard_dispatch_icall`；保留 `g_nt10_guard_*` dllexport 兼容别名。
  - `src/nt10_msg.mc`（新增，纯 ASCII 4 条消息）→ `windmc` → `MSG00409.bin`，与 `src/nt10.rc` 合并成单一 `.res`（windres 只允许一个资源对象）。
  - 链接：`lld-link /guard:cf /debug /pdb:... /pdbaltpath:nt10krnl.pdb /map:...`。
  - `env/pe10_post.py`（新增）：重建 PE10 头；拆 `.bss` 与独立 `.edata`（DLL 名 `nt10krnl.exe`）；合并 LLD GFIDS + map 可执行符号 + `.pdata` 起点为 5 字节 stride 的 `GFIDS` 节并设 `GuardFlags=0x10000500`（含 `CF_INSTRUMENTED`）；按 map patch `g_nt10_image_base/gfids_table/count` 并补 DIR64；保留 CodeView 追加 REPRO；DOS stub `0x80` 写入自生成 Rich 头（NT10 私有工具链 ID，非 MSVC）；重排 raw、算 SHA-256 REPRO 与 PE 校验和。
  - `env/sign_nt10.sh`（新增）：openssl 生成 RSA2048 自签代码签名证书（`build/codesign/nt10-codesign.cert.pem`/`.key.pem`），`osslsigncode sign -h sha256` 写入真实 Security DataDirectory + PKCS#7。`osslsigncode verify -CAfile build/codesign/nt10-codesign.cert.pem -in dist/nt10krnl.exe` → `Signature verification: ok`（自签，不受微软信任）。
- 最新产物（`logs/build_pe10_r4c.log`）：
  - `dist/nt10krnl.exe` 164,496 B，SHA-256 `fbcefadd7d093c640f073747babcddbfc6b69143dc218063c09df2d76855e27d`
  - `dist/nt10krnl.pdb` 163,840 B，SHA-256 `60cfafa66558373cece2023ddc221c6828fee61c3b9800b9fd62c125befaec41`（CodeView Type2 37 B，路径 `nt10krnl.pdb`）
  - `dist/BOOTX64.EFI` 15,589 B，SHA-256 `29e4e5fdf0ad540742f99fdaa1636bb03a2f8ab3fe25903b9a2a494a191672c7`
  - `dist/nt10krnl-esp.img` 64 MiB，SHA-256 `cbabd94ff0f101700b8006c19a4545703ed35bd87c8f95e1322385bdcc271770`
- 指标：9 节（`.text/.rdata/.data/.bss/.pdata/.rsrc/.reloc/.edata/GFIDS`），SizeOfImage `0xB8000`，入口 `0x34EA`，CheckSum `0x2EA30`；379 个具名导出（264 Zw + 102 Nt + 15 其他，见 §9.8）；0 导入；5 块/342 项重定位（loader 实际应用 341）；428 个 RUNTIME_FUNCTION；LoadConfig 280 B @ RVA `0x1EAAE`、GuardFlags `0x10000500`、GFIDS 537×5 B；Debug = CodeView(37B)+REPRO(36B)；资源 3 类型/3 项（RT_MESSAGETABLE 444B + RT_VERSION 712B + RT_MANIFEST 329B）；Rich 头 key `0x4E543130` values `[1314127873,11,1314127874,2,1314127875,2]`；Authenticode DataDirectory[4]=(0x27C00,0x690)。
- REA 复核已按最终 SHA 刷新：`analysis/rea/pe10/ours_{loadcfg,hardening,resources,overlay,imports,exports,unwind,certificates,rea_overview}.json`。要点：`cfg_instrumented`/`guard_cf`/`authenticode_present`/`debug_record_present` 均 enabled；`guard_cf_function_count=537`、`guard_flags=0x10000500`；`export_count=379`、complete、issues 0；资源 3 类型 complete；unwind 428 项无 issue；证书 1 个 PKCS#7（NT10 Self-Signed Kernel Signer）；overview 537 procedures / 1364 strings / 12 segments。
- QEMU 回归证据：`logs/build_pe10_r4c.log`、`logs/qemu_python_pe10_r4c.log`、`logs/run_python_pe10_r4c.out`；`PE10 CFG ... PASS - ... gfids=537 base=0x1ddef000`；`kernel selftest failures=0 total_ticks=46`；`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`；`[python] ... exit_status=0`；`PYTHON_ATTEMPT_EXIT status=0`。
- 仍存差距（如实）：9 vs 33 节；379 vs 3,091 导出（其余 Ke*/Mm*/Ob*/FsRtl* 等未实现，不伪造）；0 vs 179 导入（自包含，不造假）；342 vs 10,078 重定位；428 vs 35,361 异常函数；资源缺 7 个 bitmap 与 type10 `FUNCTIONEXTENTLIST`（"CTXE" 私有格式未解码）；Debug 缺 PGO/ILTCG Type13；Rich 为 NT10 自生成工具链 ID（非 MSVC）；签名为自签（不受微软信任）；GuardFlags 缺 export suppression/longjump/retpoline。详见 `docs/PE10_ALIGNMENT.md` §7.5。

### 9.8 第四轮末自查补齐：19045 全部具名 Zw 系统调用 ABI 导出

- 从原版 `extract/win10_19045/System32/ntoskrnl.exe` 导出表 + 全部 `Zw*` 桩（`48 8b c4 fa 48 83 ec 10 50 9c 6a 10 48 8d 05 ... 50 b8 <nr32> e9 ... c3`，`nr` 位于桩内 `mov eax` 立即数）提取 **256 个 Zw 系统调用名/号**（唯一号 0..0x1CF），并核对原版同时导出 92 个同名 `Nt*`；数据落盘 `src/nt10_syscalls_19045.txt`（仅 ABI 名字/编号/是否有 Nt 导出）。
- 新增 `env/gen_ntapi.py`，由该表生成 `src/ntapi.c`：256 个 `Zw*` + 92 个 `Nt*` + 8 个 NT10 已实现但 19045 不按 Zw 名导出的号（CreateSemaphore 0xC0、DelayExecution 0x34、InitializeNlsFiles 0x100、IsUILanguageComitted 0x104、QueryAttributesFile 0x3D、QueryDebugFilterState 0x142、QueryPerformanceCounter 0x31、QuerySystemTime 0x5A），共 **364 个系统调用入口函数**（264 Zw + 102 Nt，其中 2 个 Nt 为 `Nt10AbiBuild/Major`）。每个都是真实函数，经 Windows x64 ABI 转投 `KiSystemService(nr,a1..a6)`；已实现 40 个号走真实语义，其余按 Windows 约定返回 `STATUS_NOT_IMPLEMENTED`。原 40 个实现名中 32 个与原版 Zw 名/号逐一核对一致。
- 导出总数由 95 增至 **379**（364 系统调用入口 + 15 其他）；`nt10_syscalls_19045.txt` 与 `env/gen_ntapi.py` 需随交接包携带，`env/build_nt10.sh` 已编译新的 `ntapi.c`。
- 最终实测仍为：QEMU `PE10 CFG PASS gfids=537`、`kernel selftest failures=0 total_ticks=46`、原版 Python `PYTHON_ATTEMPT_EXIT status=0`（`logs/qemu_python_pe10_r4c.log`）。

### 9.9 2027-01-01 第五、六轮已落地（Nt-only/数据导出 + PAGE/PAGEDATA/PAGELK/INIT/.debug 节）

- **第五轮（r5）**：从原版 `ntdll.dll` Nt* 桩补 14 个 Nt-only 系统调用号并更新 `src/nt10_syscalls_19045.txt`（278 行，flag 0/1/2）与 `env/gen_ntapi.py`；新增 4 个数据导出（`NtBuildNumber/NtGlobalFlag/NtBuildLab/NtBuildGUID`，`src/ntdata.c`）；`src/syscall.c` 真实实现 64 槽原子表（Add/Find/Delete/QueryInformationAtom）、`NtAllocateUuids`、`NtCompareSigningLevels`、`NtShutdownSystem`、`NtMakePermanentObject`（fs 句柄 `permanent` 字段，关闭保留）；`NtVdmControl/NtFreezeTransactions/NtThawTransactions` 返回 `STATUS_NOT_IMPLEMENTED`。`src/user/umtest.S` ring3 自测扩展上述调用，并修正 `NtFreeVirtualMemory` 成功不修改 `*BaseAddress` 的旧断言。
- **第六轮（r6）**：`env/gen_ntapi.py` 给 `Nt*` 包装函数加 `__declspec(code_seg("PAGE"))`（`Zw*` 留 `.text`）；`src/nt10krnl.c` 把 `KiSystemStartup` 放 `PAGELK`（入口 RVA `0x247a`）、把引导一次性 `compat_probe` 放 `INIT`；`src/apiset_tbl.h` 的 `g_api_set_names[]` 放 `PAGEDATA`；`env/pe10_post.py` 增加 `PAGE/PAGELK/INIT/PAGEDATA/.debug` 节标志、新增独立 `.debug` 节放 Debug Directory/REPRO（解决 `.rdata` 溢出，GFIDS 与 `.debug` 不重叠，按 VA 排序节表）；`src/syscall.c` 新增真实导出 `NtGetEnvironmentVariableEx`、`NtQueryEnvironmentVariableInfoEx`（保持原版 19045 门控未启用→`STATUS_NOT_IMPLEMENTED` 的真实控制流）。
- **最终产物（`logs/build_pe10_r6f.log`，`dist/SHA256SUMS.txt`）**：
  - `dist/nt10krnl.exe` 176,272 B，SHA-256 `88df219860004afc54a20c7a67b89cb0a398ebf066a236d41201e0c979aee6be`；**14 节**（`.text/.rdata/.data/.bss/.pdata/INIT/PAGE/PAGEDATA/PAGELK/.rsrc/.reloc/.edata/GFIDS/.debug`），SizeOfImage `0xC5000`，入口 `0x247A`，CheckSum `0x2B794`。
  - `dist/nt10krnl.pdb` 163,840 B，SHA-256 `40207cbf2cb89acf7d79fd46bc145647e3bd9fe607500da378df6b301e7c537c`。
  - `dist/BOOTX64.EFI` 15,589 B，SHA-256 `3c86cd30a6fae5ddf40c7dc6407115f145747a87c3b0a20bfc66340c18a02bd4`；`dist/nt10krnl-esp.img` SHA-256 `20b7704f525aaec61e4fb75f41c5eaf5b6f4706011981ee1e055e00345ee65a8`。
  - 导出 **399**（+14 Nt-only +4 数据 +2 env 导出，相对 r4 379）；0 导入；**4 块/342 项**重定位；**480** 个 RUNTIME_FUNCTION；LoadConfig 280 B @ RVA `0x1d5f7`、`GuardFlags=0x10000500`、GFIDS 591×5 B @ `0xc3000`；Debug = CodeView(37B) + REPRO(36B，在 `.debug` 节)，DataDirectory[6]=(0xc4000,0x38)；资源 3 类型/3 项（消息表/版本/Manifest）；Rich 与自签 Authenticode 保持有效（`osslsigncode verify -CAfile ...` → ok）。
- **REA 已按最终 SHA `88df2198…` 刷新** `analysis/rea/pe10/ours_{loadcfg,hardening,resources,overlay,imports,exports,unwind,certificates,rea_overview}.json`：`export_count=399`、`guard_cf_function_count=591`、`cfg_instrumented/guard_cf/authenticode_present/debug_record_present` enabled、unwind 480 项无 issue、overview 591 procedures/1417 strings/17 segments。
- **QEMU 实测（最终 `logs/qemu_python_pe10_r6f.log`、`logs/qemu_r3_r6f.log`、`logs/run_*_r6f.out`）**：`PE10 CFG PASS ... gfids=591 base=0x1dde2000`；`kernel selftest failures=0 total_ticks=44/41`；ring3 `NT10_R3_SYSCALL_PASS`（原子表/UUID/CompareSigningLevels/MakePermanentObject/VdmControl 均有日志）；Python `stdlib-ok ... 55`、`PYTHON_ATTEMPT_EXIT status=0`。Python 回归与 ring3 回归均在 r6f 重跑通过。
- **仍存差距**：14 vs 33 节（其余原版节无真实代码/数据，不造空节）；399 vs 3,091 导出（缺 `NtImageInfo` 数据表及 2,690+ 内核函数，不伪造）；`NtReadFileScatter/NtWriteFileGather/NtCopyFileChunk` 已导出但未实现 9/10 参数 case；0 vs 179 导入；GuardFlags 缺 export suppression/longjump/retpoline；Debug 缺 Type13 PGO/ILTCG；资源缺 7 bitmap 与 type10 `FUNCTIONEXTENTLIST`（CTXE 私有格式未解码）；签名自签不具微软信任。详见 `docs/PE10_ALIGNMENT.md` §8.3。

### 9.10 2027-01-01 第九轮（r7w 最终）：原版 3,068 具名导出 100% 覆盖 / 33 节 / 10,078 重定位 / NtImageInfo

- **最终构建（`logs/build_pe10_final.log`）**：
  - `dist/nt10krnl.exe` 784,528 B，SHA-256 `d82d657f763cfbfecebe2f83ca70d55ff41406cdf3b89f5443ceaa26371bc51d`
  - `dist/nt10krnl.pdb` 405,504 B，SHA-256 `456367838a239b6a30f9aaef8999705d17105b238836056c02c783b657b1e174`（CodeView Type2，路径 `nt10krnl.pdb`）
  - `dist/BOOTX64.EFI` 15,589 B，SHA-256 `8258d90a589482f589a6a0b795e82c98d015d26fe64b334e69ad903cf36fd356`
  - `dist/nt10krnl-esp.img` SHA-256 `bb57001d1c5fe5238d576d3d68be78b82dcc725f1f0eac5660e37aed1c507b13`
  - 指标：**33/33 节**；导出目录 **3,099 具名**（原版 3,068 具名 **全部匹配、missing=0**；多出 31 个 NT10/基线辅助导出，原版另有 23 个仅序号导出未复制）；**重定位 63 块 / 10,078 项**（`pe10_compare` 对齐）；`NtImageInfo` 导出 RVA `0x137530` 在 PAGE 节；SizeOfImage `0x5f5000`、CheckSum `0xc0d60`（校验一致）；LoadConfig 280 B、GuardFlags `0x10000500`、GFIDS 3,260；异常函数 917；资源 3 类型（11/16/24）；Debug 2 项（CodeView Type2 + REPRO Type16）；Rich 自生成；自签 Authenticode 有效。
- **本轮源码增量**：新增 `src/compat_more_rtl.c`（113）、`compat_more_ke.c`（115）、`compat_more_io.c`（177）、`compat_more_sys.c`（250）、`compat_more_rtl2.c`（204）、`compat_more_fs2.c`（262）、`compat_more_hal.c`（378）、`compat_crt.c`（132）、`compat_final_gap.c`（10）、`compat_data.c`（71 数据导出）、`compat_dispatch.c`（9,142 主表 + 37 额外项 = 9,179，`NT10_DISPATCH_COUNT=9179`）、`retpol.S`、`imageinfo.S`；`env/build_nt10.sh` 已全部编入；`env/pe10_post.py` 完成原版 33 节 flags + Pad1..Pad4；`src/lib.c` 导出 memset/memcpy/memmove/strlen/strcmp/memcmp；`RtlFreeSid` 改为不释放调用方指针。
- **导出覆盖明细**：`Rtl*` 全部补齐（含 204 个表/原子/范围/安全描述符/压缩/开机状态/时间区/功能配置/CRT 等），`FsRtl*` 补齐 ECP/MCB/隧道缓存/每文件上下文/回调占位，`Io/Po/Mm/Cc/Hal/Tm/Whea/Hvl/Hvi/Kse/Sk/Lsa/Pcw/Bgk/Pfx/Nls/Kd/Ke` 及原版导出的 CRT（字符串/宽字符/printf/qsort/itoa/path/ctype/math 等）均有真实可链接符号。**诚实边界**：名称 100% 覆盖，但除核心路径外多数为轻量状态/兼容实现或返回 NOT_IMPLEMENTED/NOT_SUPPORTED，不等同于 Windows 完整语义。
- **REA/对比复核**：`analysis/pe10_compare.json` 已更新（sections 33/33、exports 3091→3099、reloc 10078/63、imports 0 vs 179、resources 3 vs 4、debug 2 vs 3、exception 917 vs 35361）；`analysis/rea/pe10/ours_{exports,resources,imports,hardening,loadcfg,overlay,unwind,certificates}.json` 已按最终 SHA `d82d657f…` 刷新（新建 bundle 格式）；`rea analyze` 全量 Ghidra 概览超时未重跑，`ours_rea_overview.json` 仍为 r6f 旧快照。
- **QEMU 最终实测**：ring3 `logs/run_r3_pe10_final.out` / `logs/qemu_m1_serial.log` 与 Python `logs/run_python_pe10_final.out` / `logs/qemu_python_serial.log` 均通过：`[compat10] INITKDBG=0x4b443130 MINIEX-probe=0x4e54317f dispatch=9179`；`PE10 CFG: GFIDS validator + dispatch icall endpoint : PASS - valid=1 +1=0 bad=0 zero=0 dispatch=0x12340c22 gfids=3260 base=0x1d8b2000`；`kernel selftest failures=0 total_ticks=41`；ring3 `NT10_R3_SYSCALL_PASS` + `NT10_SELFTEST_PASS`；Python `[python] original python.exe called NtTerminateProcess: handle=0x0 exit_status=0`、`PYTHON_ATTEMPT_EXIT status=0`。
- **交付前缺口自查结论**：本轮用户硬目标（导出 ≥1000、节 33、重定位 10,078、NtImageInfo、内核函数补齐）全部达成且导出名 100% 对齐；剩余非硬性缺口为 0 vs 179 导入（自包含）、917 vs 35,361 异常函数（真实生成不灌水）、GFIDS 3,260 vs 7,176 与 GuardFlags 少 3 个位、资源缺 type10/bitmap、Debug 缺 PGO Type13、语义深度有限、无微软信任签名；均已在报告中如实列明，不伪造。


### 9.11 2027-01-01 第十轮：ReactOS 定向移植（保留 NT10 内核，只搬提升项）

- **路线**：保留自研 NT10 PE10 内核（启动链、33 节、导出/重定位、ring3 系统调用、调度、Python 回归均未改动），仅从 `Cyril-caibao/cyril-nt10` fork（ReactOS 基线 `80a10653`）选择性移植三项，源码与许可证说明见 `docs/REACTOS_SELECTIVE_PORT.md`、`docs/NOTICE_REACTOS_PORT.md`。
  1. **RTL splay/AVL Generic Table**：新增 `src/reactos_port.h`、`src/reactos_rtl_tree.c`（改编 `sdk/lib/rtl/{splaytree.c,avlsupp.c,avltable.c,rtlavl.h,generictable.c}`，GPL-2.0/BSD），删除 `compat_more_rtl2.c` 中旧线性数组/空壳表，实现真实平衡树插入/查找/有序枚举/删除。
  2. **AMD64 unwind**：新增 `src/reactos_unwind.h/c`（MIT，来自 `sdk/lib/rtl/amd64/unwind.c`）与 `src/reactos_unwind.S`（自写 `RtlCaptureContext`），实现 `RtlLookupFunctionEntry`（解析内核映像与已加载模块 `.pdata`）、`RtlVirtualUnwind`（含链式与 epilog 扫描）、`RtlWalkFrameChain`。自适应 PE 模块表，不依赖 ReactOS `rtl.h`。
  3. **Ke DPC/Timer 队列**：新增 `src/reactos_ke.h`（x64 `KDPC`/`KTIMER` 各 `0x40` 编译期断言），重写 `src/compat_ke.c` timer/dpc 区块：32 timer 槽 + 64 DPC 槽、绝对/相对 `DueTime`、周期重装、PIT tick 到期处理、FIFO DPC drain、DPC 回调期间 `IRQL=2`；`src/arch.c` 在 PIT IRQ0 `pic_eoi(0)` 后、`sched_tick()` 前调用 `reactos_ke_tick()`。
- **构建集成**：`env/build_nt10.sh` 编译 `reactos_rtl_tree.c`、`reactos_unwind.c`、`reactos_unwind.S`、`reactos_port_selftest.c`；`src/nt10krnl.c` 在 `test_pe10_exports_and_cfg()` 前调用 `reactos_port_selftest()`。最终构建日志 `logs/build_reactos_port11.log`（rc=0）。
- **自测修复记录**：`RtlWalkFrameChain` 原先在最后一帧 unwind 得到 `Rip=0` 时仍写入空调用者，导致 `walk=4` 但末项为 0；已改为空 Rip 停止且不计数。unwind 自测改为在 `rp_unwind_inner` 栈帧仍存活时立即捕获并展开，避免函数返回后死栈帧被后续调用覆盖（此前 `Rip=0` 的根因）。
- **最终指标**：`dist/nt10krnl.exe` 798,352 B，SHA-256 `d444eb9f78ab9cba221641dd3891aaa51d3daf350aab3c372f13c4c74e358f1a`；`nt10krnl.pdb` SHA-256 `23d27121e2d468210081f71c42435210abe03bd92ec2d99e31140425300d5a1a`；`BOOTX64.EFI` SHA-256 `8a0c5a2560a90131f795b84415fb193afcf4ae45a32267d10b45ef8ca981e1df`；`nt10krnl-esp.img` SHA-256 `bcb76066c7ac3c88b4110e97a5f88b0f04b24be914247fb59ffb4c3836daa53c`。PE 指标：33/33 节、导出 3,099、导入 0、重定位 10,078（63 块）、异常函数 942（+25 vs r7w 917）、GFIDS 3,279 @ RVA `0x169000`、`GuardFlags=0x10000500`、SizeOfImage `0x5f9000`、CheckSum `0xc4387`。
- **回归证据**：
  - `logs/qemu_reactos_port_m1_final.log`：`[reactos-port] RTL AVL generic table ... PASS`、`RTL splay generic table ... PASS`、`AMD64 unwind (lookup+virt-unwind frames=5 walk=3) : PASS`、`Ke DPC/timer queue (flush/remove/50ms tick delivery) : PASS`；`[result] kernel selftest failures=0 total_ticks=60`；`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`。
  - `logs/qemu_reactos_port_python_final.log`：四项 ReactOS 移植自测 PASS；`[result] kernel selftest failures=0 total_ticks=60`；`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`；`[python] original python.exe called NtTerminateProcess ... exit_status=0`；`PYTHON_ATTEMPT_EXIT status=0`。
- **仍存真实缺口**：`RtlUnwind`/`RtlUnwindEx`/`RtlRestoreContext` 仍占位（无 SEH 分发/动态函数表）；`RtlEnumerateGenericTableLikeADirectory` 未实现、`RtlAvlInsertNodeEx`/`RtlAvlRemoveNode`/`RtlRb*` 占位；Ke DPC/Timer 为单核固定槽 PIT 适配；未移植 lookaside list 算法（根 README 已移除该误列，NT10 保留原有 `compat_ex.c` 轻量兼容）；未移植 explorer/Win32k/完整对象管理器/文件系统/注册表。其余 PE10 历史差距见 §9.10 与 `docs/PE10_ALIGNMENT.md` §10。
- **交付**：NT10 源码/文档/日志/成品及本轮定向移植已同步到 GitHub `Cyril-caibao/cyril-nt10` 的 `cyril-nt10` 分支；另一个 agent 的交接文档随后交付。


### 9.12 2027-01-01 第十一轮（当前最新）：SEH/动态函数表、RTL/Ke 扩展、lookaside、对象管理器、FsRtl、注册表 syscall、桌面适配

- **路线不变**：保留 NT10 自研 x64 PE10 内核（33 节、启动链、ring3、调度、原版 Python 回归），只从 ReactOS 定向移植对本内核有真实提升的部件，不全量迁移、不抛弃原内核。源码/许可证说明见 `docs/REACTOS_SELECTIVE_PORT.md`、`docs/NOTICE_REACTOS_PORT.md`。
- **新增/改动模块**：
  1. **SEH + 动态函数表**：`src/reactos_dynfntbl.c`（`RtlAddFunctionTable`/`RtlInstallFunctionTableCallback`/`RtlDeleteFunctionTable` 等）；`src/reactos_except.c`（VEH/Continue handler、`RtlDispatchException`、`RtlRaiseException`/`RtlRaiseStatus`、内核 ISR 异常分发）；`src/reactos_unwind.c/.S` 补齐 `RtlpUnwindInternal`/`RtlUnwindEx`/`RtlUnwind`/`RtlRestoreContext`；`src/sched.c` 栈范围；`src/arch.c` 内核异常入口接入 SEH 分发。
  2. **RTL 树补齐**：`src/reactos_rtl_ext.c`（`RtlRb*` 红黑树节点接口，`RTL_BALANCED_NODE`/`RTL_RB_TREE` 适配）；`src/reactos_rtl_tree.c` 增加 `RtlEnumerateGenericTableLikeADirectory`、`RtlAvlInsertNodeEx`、`RtlAvlRemoveNode`、`RtlGetElementGenericTableAvl`；`src/reactos_port.h` 补类型。
  3. **Ke DPC/Timer 动态化**：`src/compat_ke.c` 重写为 512 桶时间轮 + 8 槽位 DPC 队列；支持动态插入/撤销/重设到期/周期/排空；仍按单活动 CPU、100 Hz PIT 工作。`src/reactos_ke.h` 布局断言保留。
  4. **Lookaside**：新增 `src/reactos_lookas.h/.c`（Windows x64 `GENERAL_LOOKASIDE`/`LOOKASIDE_LIST_EX` 布局、无锁缓存栈、缓存深度上限、统计、Ex/经典/Paged/NPaged 接口、`Nt10LookasideDepth/MaxDepth`）。
  5. **对象管理器**：`src/compat_ob.c` 重写（真实 `OB_HEADER`/`OB_TYPE`、引用计数、全局名称路径、256 槽句柄表、类型/名称查询、`ObDuplicateObject`、`ObFindHandleForObject` 等）。
  6. **FsRtl 扩展**：`src/compat_fsrtl.c`、`src/compat_more_fs2.c` 升级为动态 MCB run 表、动态 tunnel cache 节点、真实双向链表 per-file context、字节范围文件锁（插入/解锁/查询/删除/拆分/截断）。
  7. **注册表核心 + syscall 桥**：新增 `src/reactos_registry.h/.c`（内存 hive 树、大小写不敏感查找、键值创建/删除/枚举/统计/全路径、512 槽句柄表、种子键 `\Registry\Machine\Software\Microsoft\Windows NT\CurrentVersion`、`\Registry\Machine\System\CurrentControlSet\Control\Session Manager\Environment`）；`src/syscall.c` 启用 NtOpenKey(0x12)、NtOpenKeyEx(0x121)、NtQueryKey(0x16，class 7 HandleTags)、NtQueryValueKey(0x17)、NtCreateKey(0x1d)、NtEnumerateKey(0x32)、NtSetValueKey(0x60)、NtEnumerateValueKey(0x13)、NtDeleteKey(0xd4)、NtDeleteValueKey(0xd7)、NtFlushKey(0xea)，并支持 `OBJECT_ATTRIBUTES.RootDirectory` 相对查找/创建。
  8. **桌面适配层（只适配不实装）**：新增 `src/reactos_desktop.h/.c`，注册 Session/Desktop 对象类型，状态 `adapted-not-installed`（`NT10_DESKTOP_ADAPTED_NOT_INSTALLED=1`）；导出 `MmSessionGetWin32Callouts(NULL)`、`MmGetSessionId(Ex)=0`、`MmIsSessionAddress=0`、`MmSessionCreate/Delete=STATUS_NOT_IMPLEMENTED`；`NtUser/NtGdi` 0x1000..0x1fff 在 `KiSystemService` 被门控返回 `STATUS_NOT_IMPLEMENTED`；无 Win32k/GDI/USER/explorer。
  9. **兼容层延迟导入预绑定修复**：启用注册表 syscall 后 Python 启动在 KernelBase+0xb482f 调 `TermsrvOpenRegEntry`（`ext-ms-win-kernel32-registry-l1-1-0.dll` 延迟导入）因模块缺失解析为 NULL，跳到 RIP=0 触发 #PF（vector=14 err=0x15）。`src/pe.c` 新增 `pe_bind_delay_imports()`：各模块绑定导入时顺带预绑定延迟导入表，可解析符号正常写入 IAT，无法解析的 `api-ms-win-*`/`ext-ms-*` 符号指向用户态小桩 `0x7ff60000`（`xor eax,eax; ret`，可执行非 NX，权限 0x7）。实测 7 个模块共 454 项（解析 121、桩 333）；`TermsrvOpenRegEntry` 返回 0 后 KernelBase 保留原失败状态，不再崩溃。
- **本轮排错记录**：
  - `reactos_registry.c` 种子键静态 WCHAR 数组缺少 NUL 终止符，clang -O2 下 `reg_seed_str/dword` 越界 UB 并在初始化末尾生成 `int3`（#BP）；已给所有静态数组补 `,0` 终止符。
  - `compat_ob.c` 句柄分配原先返回 `BASE+(i+1)*4` 而查找按 `(h-BASE)/4`，off-by-one；统一为 0-based。`reactos_registry.c` 同样问题一并修正。
  - `reactos_port_selftest.c` FsRtl 截断测试期望 run 数按前序 remove/split 修正为 22（原 20 是测试期望错误，非实现错误）。
  - 延迟导入桩页初次用 `0x7 | (1<<63)` 被标成 NX，执行时报 #PF err=0x15（I/D=1）；改为 `0x7` 后可执行。
  - 自测日志中 Ob/registry/FsRtl 仍保留 `(stage=...)` 诊断后缀，属无害诊断输出。
- **构建集成**：`env/build_nt10.sh` 已编译 `reactos_rtl_ext.c`、`reactos_dynfntbl.c`、`reactos_except.c`、`reactos_unwind.c/.S`、`reactos_lookas.c`、`reactos_registry.c`、`reactos_desktop.c`、`reactos_port_selftest.c` 等；`src/nt10krnl.c` 在 `test_pe10_exports_and_cfg()` 前调用 `reactos_port_selftest()`；最终构建日志 `logs/build_reactos_port11_final.log`（rc=0）。
- **最终指标**：`dist/nt10krnl.exe` 852,624 B / SHA-256 `16dd5c9633450d8a95a21c7a063b44958acf55cb25fa158dbd4ebdd1814665db`；`nt10krnl.pdb` 417,792 B / `53b9d4db…3b9567f`；`BOOTX64.EFI` 15,589 B / `554f8d12…896a4f96`；`nt10krnl-esp.img` 64 MiB / `58bef172…47fc764fa`。PE10：33/33 节、导出 3,131、导入 0、重定位 63 块/10,084 项、异常函数 1,047、GFIDS 3,374（5 字节 stride @ RVA `0x17b000`）、`GuardFlags=0x10000500`、SizeOfImage `0x60b000`、CheckSum `0xdd27d`。
- **QEMU 实测证据**：
  - `logs/qemu_reactos_port11_m1_final.log`（及 `logs/qemu_m1_serial.log`）：15 项 `[reactos-port] ... : PASS`（AVL/RB/AVL-Ex/LikeADirectory/splay/unwind/DPC 基础/DPC 动态 80 timers + 96 DPCs/lookaside/Ob/registry+desktop/FsRtl/dynamic function table/SEH dispatch ret=0x5678/VEH ret=0x2468）；`[result] kernel selftest failures=0 total_ticks=106`；`NT10_R3_SYSCALL_PASS`；`NT10_SELFTEST_PASS`；`QEMU_M1_PASS`。
  - `logs/qemu_reactos_port11_python_final.log`（及 `logs/qemu_python_serial.log`）：15 项 PASS；`kernel selftest failures=0 total_ticks=108`；注册表 syscall 命中 `NtOpenKey` 21 次、`NtQueryValueKey` 2 次等；`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`；`PYTHON_ATTEMPT_EXIT status=0`。
- **仍存真实边界**：异常分发主要在内核自测/内核异常路径，用户态完整 SEH 帧未完全对齐；对象管理器为兼容对象模型（256 槽句柄表，无安全描述符审计/OB 回调/完整对象目录）；FsRtl 仅内存辅助结构，无 NTFS/FAT 驱动/IRP/缓存管理器；注册表为内存 hive 不落盘、`NtCreateKey` 桥按 6 参处理、访问控制最小化；Ke DPC/Timer 为单活动 CPU + 100 Hz PIT（512 桶时间轮 + 8 槽 DPC 队列），无多核时钟/affinity/线程化 DPC 池；lookaside 为单活动 CPU 无锁共享缓存，无 per-CPU 列表；桌面仅适配未实装 Win32k/GDI/USER/explorer；PE10 历史差距（导入 0 vs 179、异常函数 1,047 vs 35,361、资源 3 类型 vs 4、Debug 2 项 vs 3、GFIDS 3,374 vs 7,176、GuardFlags 缺 3 位、自签证书）仍在。详见 `docs/REACTOS_SELECTIVE_PORT.md` §5 与 `docs/PE10_ALIGNMENT.md` §11。


### 9.13 2027-01-01 第十二轮（当前最新）：sqlmap 可运行、ReactOS env/sync/SID 移植、REA round13、nmap/Edge 阻塞核查

- **sqlmap 1.10.12.501#dev 已跑通**：
  - `src/pe.c` 缺失模块导入分流：`CRYPT32.dll` 的 `CertOpenStore`/`CertOpenSystemStoreW/A`/`CertAddStoreToCollection`/`CertCloseStore` 绑定动态桩槽 7（`0x7FF50000+0xE0`，`mov eax,1; ret`）；其余证书枚举/释放函数保持返回 0 → `ssl.create_default_context()` 成功返回 `SSLContext`。
  - 新增最小 x64 `compat/system32/ws2_32.dll`（`DllMain`、`WSAGetLastError`=10093、`WSAStartup`、`WSACleanup`、`InetPtonW`、`InetNtopW`、`select @18`、`ws2_stub111 @111`），`env/make_rootfs_pak.py` 打包进 `rootfs.pak`，sqlmap `thirdparty.wininetpton` 不再抛异常。
  - `src/syscall.c` `sys_write_file()` 的 `NtWriteFile` Length 改按 u32 读栈槽（高 32 位残留垃圾导致 `OSError: [Errno 22]`/exit 120）；修复后 `PYTHON_ATTEMPT_EXIT status=0`。
  - 最终实测：`build/cmd_sqlmap_ver_ni.txt`（`-m sqlmap --version --non-interactive`），日志 `logs/qemu_sqlmapver18_serial.log`：`1.10.12.501#dev` + `[WARNING] your sqlmap version is outdated` + `PYTHON_ATTEMPT_EXIT status=0`，无 Traceback、无 Press Enter EOF 错误。
  - 清理：`compat/python/python312.zip` 已删除调试 `probe.py`（1,339 项全 ZIP_STORED），`build/cmd_probe.txt` 删除。
- **ReactOS 定向移植增量（保留 NT10 内核，只搬提升项）**：新增 `src/reactos_env_sync.c`（`sdk/lib/rtl/env.c`、`critical.c`、`srw.c`）与 `src/reactos_sid.c`（`sid.c`、`acl.c`），`env/build_nt10.sh` 编译/链接列表加入，`reactos_port_selftest.c` 增加 3 项自测（现共 18 行 PASS）：
  - 环境块：`RtlCreate/DestroyEnvironment`、`RtlQueryEnvironmentVariable(_U)`、`RtlSetEnvironmentVariable`、`RtlSetEnvironmentVar`（REA 证实原版薄包装委托它）、`RtlExpandEnvironmentStrings(_U)`、`RtlSetCurrentEnvironment`、`RtlSetEnvironmentStrings`（NOT_IMPLEMENTED）、`RtlAcquirePebLock/RtlReleasePebLock`；kmalloc 环境块登记 capacity，支持大小写不敏感查找、`%VAR%` 展开、扩大/删除、PEB+0x20→pp+0x80 指针同步。
  - 临界区/SRW：x64 布局递归临界区（CAS 原子 LockCount、OwningThread、RecursionCount、SpinCount）；SRW 64 位原子字共享/独占/尝试/释放；单活动 ring3 线程下竞争为 `pause` 自旋。
  - SID/ACL：`RtlAllocateAndInitializeSid`（>8 返回 STATUS_INVALID_SID、8+4*count 分配）、`RtlIdentifierAuthoritySid`、`RtlEqualPrefixSid`、`RtlAddAccessDeniedAce`、`RtlAddAuditAccessAce/Ex`（真实 SYSTEM_AUDIT_ACE 类型 2、0x40/0x80 标志；替换 `compat_more_rtl2.c` 旧占位）、`compat_rtl.c` 的 `RtlFreeSid` 改为真实 kfree 并返回 NULL。本轮导出净增 33 → **3,164**；ntdll 2,432 具名缺失 1,423（Rtl 缺 515）。
- **REA Round13**：对 `extract/win10_19045/System32/ntdll.dll` 反编译 4 个函数（Ghidra 12.2，均 rc=0、stderr 0 B）：`RtlSetEnvironmentVariable`、`RtlEnterCriticalSection`、`RtlAllocateAndInitializeSid`、`RtlAddAuditAccessAceEx`，JSON 与对照表在 `analysis/rea/round13/`；证据指导了 `RtlSetEnvironmentVar` 导出、临界区递归/所有权语义、SID 校验与分配大小、审计 ACE 标志/类型实现。
- **nmap / Edge 实测核查（未达到可运行，诚实记录）**：
  - nmap 7.92 `nmap.exe` 2,611,920 B、PE32 控制台 i386（Machine `0x14c` Magic `0x10b`），导入 `WS2_32/IPHLPAPI/MSVCP140/VCRUNTIME140/libssl/libcrypto/libssh2` 等并依赖 `packet.dll`/Npcap 驱动；官方 Windows 版只提供 x86 安装器（7.993 setup 也是 PE32 i386）。QEMU 临时 ESP 把 nmap.exe 放到 `\compat\jvm.dll` 槽实测：`loader: compat jvm.dll bytes = 2611920` → `[compat] jvm.dll : size=2611920 machine=0x14c magic=0x10b sections=5 subsystem=3 entry=0xbfbf0 image=0x2a4000` → `UNSUPPORTED PE format` → `NT10_SELFTEST_PASS`；未进入执行（NT10 仅 x64 PE32+，无 WoW64/i386、无网络栈/Npcap）。日志 `logs/qemu_nmap_probe_serial.log`。
  - Edge 企业 MSI 159.0.4402.78（295,714,816 B）经 7z 16.02 列出 30 流，`Binary.MicrosoftEdgeInstaller` 295,199,072 B 提取后是 **PE32 i386 GUI** `MicrosoftEdgeUpdateSetup.exe`（FileVersion 1.3.329.19，UpstreamVersion 1.3.99.0），内含 `.rsrc/0/B/102` LZMA 294,985,407 B（原 299,124,574 B）自定义 Edge 更新容器；NT10 缺 MSI 安装引擎、x86 执行、Win32k/GDI/USER/explorer、网络/更新组件，未安装未启动，未伪造结果。详见 `docs/ROUND13_COMPAT_TEST_REPORT.md`。
- **构建与最终度量**：`logs/build_round13_g.log`（rc=0）。`dist/SHA256SUMS.txt`：`nt10krnl.exe` 889,488 B `5e874c9f412b54d28ecd2aa92c09dcd5eec7d31d9081162b779b5c7a6b5f681a`；`nt10krnl.pdb` 430,080 B `03815efe2cceca02c36112218c53d2826d1a2f551d504cb992c0f3610545b577`；`BOOTX64.EFI` 16,613 B `8266c848cbaebf09e3746deff568c79610cc1126ed8e505d10247bb8452222ff`；`nt10krnl-esp.img` 134,217,728 B `805ce2a4a715419d17a97ecce2b484ff5ce81b67c0c39d9fc6ae0637b5d65020`。PE10：33 节、导出 3,164、重定位 64 块/10,106 项、异常函数 1,084、GFIDS 3,427、SizeOfImage `0x613000`、CheckSum `0xe47d6`。`src/nt10krnl.c` 的 `probe_pe` 改为 PE32/PE32+ 都先打印 machine/magic 再报 `UNSUPPORTED PE format`（用于真实拒绝 nmap）。
- **QEMU 最终实测**：
  - M1 `logs/qemu_m1_serial.log` / `logs/run_m1_round13_final.out`：18 项 `[reactos-port] ... PASS`、`kernel selftest failures=0 total_ticks=97`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`。
  - Python `logs/qemu_python_serial.log` / `logs/run_python_round13_final.out`：18 项 PASS、`kernel selftest failures=0 total_ticks=95`、`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`、`PYTHON_ATTEMPT_EXIT status=0`。
- **仍存真实缺口**：临界区/SRW 竞争用自旋、无 dispatcher 等待对象；`RtlSetEnvironmentStrings` 未实现、PEB 锁为内核全局锁；`RtlAcquireReleaseSRWLockExclusive`/SRW 转换、`RtlAllocateAndInitializeSidEx`/`RtlAddMandatoryAce` 等仍缺（ntdll 缺失 1,423）；nmap/Edge 因架构/图形/网络/MSI 依赖不可运行；Win32k/GDI/USER/explorer、NTFS/FAT、持久化 hive、DLL 加载器/WoW64 仍未实装；GitHub 未推送（需用户明确批准）。


### 9.14 2027-01-01 第十四轮（当前最新）：ReactOS 16 字节 SLIST/RTL 查询移植；Edge 159 真实安装器解包与 NT10 解析实测

- **ReactOS 定向移植 +25 导出（3,164 → 3,189）**：
  - 新增 `src/reactos_slist.c`、`src/reactos_slist_asm.S`：8 个 SLIST 导出（`RtlInitializeSListHead`、`RtlFirstEntrySList`、`RtlQueryDepthSList`、`RtlInterlockedPushEntrySList`、`RtlInterlockedPopEntrySList`、`RtlInterlockedFlushSList`、`RtlInterlockedPushListSList`、`RtlInterlockedPushListSListEx`）。x64 16 字节头：qword0 = Depth:16 + Sequence:48，qword1 = HeaderType:1 + Init:1 + Reserved:2 + NextEntry:60；`r14_cmpxchg16b` 使用真实 `lock cmpxchg16b`（RDX:RAX 比较，RCX:RBX 替换，RBX=low、RCX=high；修复了首版操作数高低位顺序错误）；支持零初始化头首次 push 自动转 16 字节模式。
  - 同文件补齐 12 个导出：`RtlGetCurrentPeb`（`ps_get_peb()`）、`RtlGetNtVersionNumbers`（10.0 / `0xF0004A65`=19045）、`RtlQueryPerformanceCounter`、`RtlQueryPerformanceFrequency`（`KeQueryPerformanceCounter`）、`RtlIsProcessorFeaturePresent`（Windows `PF_*` 编号表）、`RtlGetCurrentProcessorNumber(Ex)`、`RtlWaitOnAddress`、`RtlWakeAddress{Single,All}{,NoFence}`。
  - `src/reactos_env_sync.c` 扩展 5 个：`RtlTryAcquirePebLock`、`RtlIsCriticalSectionLocked`、`RtlIsCriticalSectionLockedByThread`、`RtlGetCriticalSectionRecursionCount`、`RtlQueryCriticalSectionOwner`。
  - `src/reactos_port_selftest.c` 调用 `reactos_slist_selftest()`；`env/build_nt10.sh` 两处列表加入 `reactos_slist` + `reactos_slist_asm`；`docs/NOTICE_REACTOS_PORT.md` 补来源/许可证。
  - 导出覆盖：3,189（ntdll 2,432 具名导出，缺失 1,398，其中 Rtl 缺 490）。
- **构建/QEMU**：`logs/build_round14_d.log` rc=0；`dist/nt10krnl.exe` 896,144 B `e5c3216aef89c41db6324caffa725fc6f5a84cc1630bb9ca5e01a457746258db`；`dist/nt10krnl.pdb` 434,176 B `a95b5800c3bdf7599af48308956934aab6ff5127f2ef54b311301ac250214a2e`；`dist/BOOTX64.EFI` 16,613 B `9e114832b047a19750f36a517c9568733bc45c0396ea21f4823a39b9ab571dcd`；`dist/nt10krnl-esp.img` 134,217,728 B `7e6f71ae1c5eec7ce877c47013631ec2c779b78f69a0c6aee5da6aa9fd922300`。PE10 33/33 节、导出 3,189、异常函数 1,093、重定位 64 块/10,106 项。M1 `logs/qemu_m1_serial.log`：**19 项** reactos-port PASS、`kernel selftest failures=0 total_ticks=96`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`。Python `logs/qemu_python_serial.log`：`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`、`PYTHON_ATTEMPT_EXIT status=0`。sqlmap 回归 `logs/qemu_sqlmap_r14_serial.log`（`logs/run_sqlmap_r14.out`）。
- **Edge 159.0.4402.78 实测（未安装/未启动，诚实记录）**：
  - 从 Microsoft Update Catalog 下载 x64 独立安装器 `MicrosoftEdgeStandaloneInstallerX64_159.exe` 299,221,384 B SHA `4d564ac24278c17364102d5a4e9470a72d1a2674df356793ec43204ca73ee62f`（PE32 i386 `MicrosoftEdgeUpdateSetup.exe` 1.3.329.19）；7-Zip 26.07 直接解出 `.rsrc/0/D/102` tar 106 文件，其中 x64 `mini_installer` 287,353,680 B SHA **`92c25d6bdad39adffa6c8d92028a78451fb3c8914d6c249a67a7320b4f5cbbac`** 与 `OfflineManifest.gup` 一致（纠正此前手工切片损坏版本 SHA `22d284fe…`）；再从 `.rsrc/B7/MSEDGE.PACKED.7Z` 正常解出 `MSEDGE.7z` 并解包为 1,011,910,805 B / 494 文件 payload。
  - 真实 `msedge.exe` 5,400,944 B，PE32+ x64，11 节，入口 RVA `0xE97C0`，导入 `KERNEL32.dll` 259、`msedge_elf.dll` 7、`ntdll.dll` 3（269 项）。NT10 QEMU 用临时 ESP `\compat\jvm.dll` 诊断槽实测：`[compat] jvm.dll : size=5400944 machine=0x8664 magic=0x20b sections=11 subsystem=2 entry=0xe97c0 image=0x54e000` + 3 个 import + `IMPORT_SUMMARY dlls=3 functions=269; STAGE=PE_PARSE_OK, RUN=NOT_ATTEMPTED(no ntdll/Win32 yet)`，随后 `kernel selftest failures=0`、`NT10_SELFTEST_PASS`（`logs/qemu_edgeprobe_serial.log`）。**未映射/未执行 Edge**。
  - Linux 主机 Wine 6.0.3 调查：真实 x64 Edge 安装器在 `0x14039C4FE` 触发 `0x80000003` 未处理断点 exit 3；`msedge.exe` 因 `msedge_elf.dll failed to initialize / status 80000003` exit 3（`logs/wine_real_run.log`、`logs/wine_msedge_version.log`）；不是 NT10 运行证据。
  - 真实阻塞：安装器 PE32 i386/WoW64/MSI 缺失；Win32k/GDI/USER/explorer、用户态系统 DLL/私有 80+ DLL 加载、进程/线程/TLS/SEH 完整环境、网络/TLS/更新服务缺失。详见 `docs/ROUND14_SLIST_EDGE_REPORT.md`。
- **其他**：`windows-nt-internals` skill 在本机 Skill 商店与本机 skill 根中不存在（`find_plugin` 精确/关键词均无候选），未安装未阅读；如用户提供来源可补装。
