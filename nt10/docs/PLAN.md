# NT10 内核对齐计划（内部）

更新时间：2026-12-30

## 目标与约束

- 从内核底层对齐 Windows 10 22H2 x64（NT 10.0，build 19045.2965）的 ABI 与语义。
- **不采用 Wine 作为兼容层**：用户态走自有 native ntdll / native 子系统；先做命令行版，GUI（win32k/DWM）后续。
- clean-room：只使用公开文档、公开 PDB 符号、公开系统调用表、黑盒观测与公开逆向资料；不搬运微软源码。
- 验证环境：本机 Linux VM + QEMU（TCG）。每轮交付可启动镜像、源码与测试记录。

## 基线资产

- 镜像：`Win10_22H2_English_x64v1.iso`（官方，6,140,975,104 字节，22H2 v1 / 19045.2965，sha256 `a6f470ca…852e` 见 `docs/ISO_SHA256.txt`；提取完成后已按用户要求删除 ISO 与 install.wim，释放约 11 GB）
- 参考内核：`extract/.../ntoskrnl.exe`、`hal.dll`、`win32k*.sys`、驱动样本、`ntdll.dll`、`kernel32.dll`、`kernelbase.dll`、`smss.exe`、`csrss.exe`、`conhost.exe`、`cmd.exe`
- 符号：Microsoft 公共符号服务器 PDB（ntkrnlmp.pdb / ntdll.pdb / ...）
- 系统调用表：j00ru/windows-syscalls（x64）
  - Win10 22H2 ntoskrnl：473 条（0x0..0x1d8）；Server 2003 SP2：296 条 → 新增 181、移除 4
  - Win10 22H2 win32k：1316 条；Server 2003：667 条 → 新增 740、移除 91（GUI 后续）
- 分析工具：REA 7.2.0（`~/.npm-global/bin/rea`）+ Ghidra 12.2（`/home/user/tools/ghidra_12.2_PUBLIC`）+ JDK 25
- 交叉编译：MinGW-w64 x86_64 GCC 10.3 / binutils 2.38（`x86_64-w64-mingw32-gcc/ld`）；QEMU 6.2.0 + OVMF 4M；dosfstools/mtools
- 负重轮产物：`dist/nt10krnl.exe`（自研 PE10 镜像）、`dist/BOOTX64.EFI`（UEFI 加载器）、`dist/nt10krnl-esp.img`；详见 `docs/PE10_ALIGNMENT.md`

## 待追赶清单（按优先级）

### P0 平台与 CPU 基础
- x64 UEFI 引导（同时保留 BIOS/GRUB 路径）；4 级页表、NX、SMEP/SMAP、XSAVE/FPU
- GDT/IDT/TSS、每 CPU 的 KPCR/KPRCB（GS 基址）、MSR、KUSER_SHARED_DATA（0x7FFE0000）
- 异常/中断分发、内核栈、IRQL 模型、DPC/APC 软中断

### P0 Ke（调度与同步）
- `KiSystemCall64`（LSTAR）与 syscall 分发：按 Win10 19045 的 syscall 编号表建的 SSDT，用户参数探测/拷贝
- 线程调度、优先级、量子、就绪队列；定时器、DPC、APC
- Dispatcher 对象：Event/Mutant/Semaphore/Timer/Thread/Process；等待队列
- SMP：APIC/IOAPIC、IPI、自旋锁、亲和性（先单核启动，再 SMP）

### P0 Mm（内存管理）
- PFN 数据库、物理页分配器、页表管理、TLB、系统 PTE、非分页/分页池
- VAD、Section（image/data/pagefile）、MapView、工作集、写时复制、按需调页
- Win10 语义：placeholder / VirtualAlloc2 / 大页 / AWE / commit 记账
- 地址空间布局：用户 0x0..0x7FFFFFFEFFFF、内核 0xFFFF800000000000+、KUSER_SHARED_DATA、KASLR

### P0 Ps（进程与线程）
- 19045 版 `_KPROCESS/_EPROCESS/_KTHREAD/_ETHREAD` 关键字段布局（PDB/Vergilius 校对）
- PEB/TEB（x64）、TLS/FLS、进程/线程创建与终止（NtCreateUserProcess / NtCreateThreadEx）
- Job 对象、进程/线程信息类（NtQueryInformationProcess/Thread 全量 class）

### P1 Ob（对象管理器）
- 对象头/对象类型/对象目录/符号链接/句柄表/引用计数/生命周期
- 命名空间（\Process、\Device、\ObjectTypes…）、安全描述符挂接

### P1 Io / Ex（I/O 与执行体）
- 对象管理器之上的 I/O 管理器：IRP、设备栈、驱动加载（PE kernel driver）、FastIO
- Pool（lookaside、tag）、push lock、ERESOURCE、work item、定时器
- 配置管理器 Cm / 注册表 hive 持久化
- 文件系统：先 FAT32/exFAT，再 NTFS 读；存储 AHCI/NVMe（QEMU 用 AHCI/VirtIO 先跑通）

### P1 Se（安全）
- Token/SID/ACL/Privilege/Integrity Level、访问检查；UAC 相关语义后续

### P1 LPC / ALPC
- Vista+ ALPC 端口、消息、句柄传递（现代 RPC/服务依赖）

### P2 子系统与命令行
- 自有 native ntdll（Nt/Zw/Rtl 子集，不基于 Wine）
- PE 加载器（x64，含 reloc/import/延迟导入；先 native 子集）
- smss.exe 等价初始化、Console 子系统（csrss/conhost 等价物）、自研命令行 shell
- 运行自建 native 命令行程序；再逐步兼容依赖最小 Win32 的 console 程序

### P3 后续（暂不做）
- win32k / user32 / GDI / DWM / DirectX / 桌面
- WOW64（32 位兼容）、SMP 性能、电源管理、即插即用完整化
- 代码完整性/CI、HVCI、PatchGuard 替代（可选）

## 里程碑

- **M0 环境构建（已完成，2026-12-29）**：QEMU/7z/wimlib/OVMF 安装；Win10 ISO 下载；install.wim 解包；内核与用户态关键文件提取；PDB 拉取；REA 接入；系统调用表处理；参考资料收集。
- **M1 可启动 x64 内核骨架（进行中）**：
  - [x] **M1.0 负重轮（2026-12-30）**：REA 分析原版 ntoskrnl PE10 基线；自研单文件 `src/nt10krnl.c` → `dist/nt10krnl.exe`（PE32+/x64/Native/10.0，ImageBase 0x140000000，e_lfanew 0x110，SizeOfHeaders 0x800，9 节，导出 4，重定位 1）；自制 UEFI 加载器 `src/uefi_loader.c` 在 QEMU+OVMF 中映射、重定位并执行，内核返回 `0x4E543130`，`QEMU_PE10_PASS`
  - [ ] M1.1 自有 GDT/IDT/TSS、异常处理（#PF/#GP/#DF）
  - [ ] M1.2 串口 + 文本控制台驱动（已有 COM1/ConOut 输出，待抽象为内核组件）
  - [ ] M1.3 PIC/PIT/键盘（或 UEFI 后的中断接管）
  - [ ] M1.4 PMM + 4 级页表 + 内核堆
  - [ ] M1.5 bugcheck 屏幕 / 早期故障回显
  - 验收：QEMU 截图与串口日志；回归测试脚本 `env/run_qemu_pe10.sh`
- **M2 Ke/Ps/Ob 核心**：KPCR/KPRCB；线程与调度；DPC/APC；等待对象；对象管理器/句柄；KiSystemCall64 与 Syscall 表（19045 编号）；自建测试 syscall。
- **M3 用户态命令行**：ring3 切换；自有 ntdll；PE 加载器；smss/console 初始化；自制 shell；QEMU 进入 `NT10>` 提示符。
- **M4 核心 ABI 对齐**：Memory/Section、Process/Thread、File/Registry、同步等 Nt* 子集；结构体偏移按 19045 校验；native API 测试套。
- **M5 驱动与 I/O**：加载最小内核驱动；I/O 管理器；PnP；存储 + FAT32；注册表 hive 持久化。
- **M6 命令行应用兼容**：不依赖 Wine，让依赖最小 Win32 子集的 console 程序（含自研 shim）跑起来。
- **M7 GUI（后续）**：win32k 等价、窗口管理、桌面。

## 风险与原则

- “完整体量”风险：只按可验证里程碑推进；每个里程碑必须有 QEMU 启动证据和回归测试。
- ABI 漂移：所有结构体/编号以 19045 的 PDB、公开资料、实测为准，并记录来源与偏移。
- 用户态缺口：早期自建 native 程序验证内核；不把 Wine 代码带进用户态。
- 测试：`qemu-system-x86_64` + OVMF；用 `-serial` 日志与 QEMU monitor `screendump` 留证。