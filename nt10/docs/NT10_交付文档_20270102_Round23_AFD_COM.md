# NT10 第二十三轮交付文档（Agent-KernelNetFS）：AFD 内核端点 + COM/WinRT 激活核心

日期：2027-01-02；基线：`Cyril-caibao/cyril-nt10` 分支 `cyril-nt10` commit `88078929`（第二十二轮交接）。
本轮严格保留自研 NT10 x64 PE10 私有内核，未使用 Wine/兼容层，未整搬 ReactOS；仅修改 Agent-KernelNetFS 归属文件，未触碰另一 Agent 的桌面文件（`src/win32k_*`、`reactos_desktop.c`、`reactos_edge_loader.c`、桌面 selftest 等）。

## 1. 本轮完成内容

### 1.1 ReactOS AFD 内核端点层（`src/reactos_afd.h/.c`）
- 按 ReactOS AFD（`drivers/network/afd`）端点状态机语义，在 NT10 内核内实现 16 个 socket endpoint：INIT/BOUND/LISTEN/CONNECTING/CONNECTED/CLOSE_WAIT/ERROR。
- 直接复用现有 ReactOS lwIP 2.2.0 NO_SYS 移植（`module_init/reactos_lwip.c`）：TCP 回调（recv/sent/err/connected/accept）、UDP recvfrom 回调、非阻塞 connect 返回 `AFD_STATUS_PENDING`。
- API：`afd_socket/bind/listen/accept/connect/send/recv`（支持 `AFD_MSG_PEEK`、`AFD_MSG_DONTWAIT`）、`afd_sendto/recvfrom`、`afd_get_events`、`afd_select`（按 `sys_now()` 超时轮询 `netif_poll_all()+sys_check_timeouts()`）、`afd_close`。
- 自测（`reactos_afd_selftest`）：TCP 127.0.0.1:24700 上 listen/accept/connect/send("hello")/recv/peek 不消费/二次 recv/空队列 PENDING/空 accept PENDING/select 读就绪/关闭；UDP 24701/24702 上 bind/sendto("ping")/recvfrom 来源端口/回 "pong"/客户端 recvfrom 来源端口/关闭。

### 1.2 COM/WinRT 激活核心（`src/reactos_com.h/.c`）
- 参照 ReactOS `dll/win32/ole32`（compobj 的类注册/激活模型）实现内核侧 COM 激活注册表：GUID 文本双向转换、`CoRegisterClassObject` 等价注册（CLSID + ProgID + 工厂）、`CoGetClassObject`/`CoCreateInstance`、`CLSIDFromProgID`/`ProgIDFromCLSID`、`CoRevokeClassObject`。
- 按 Windows WinRT `RoInitialize/RoUninitialize/RoGetActivationFactory` 模型实现可激活类名注册表与激活工厂查询（大小写不敏感类名、引用计数初始化状态）。
- 自测：GUID 字符串往返、ProgID 大小写不敏感互查、IID 不匹配返回 `E_NOINTERFACE`、工厂调用计数、注销后返回 `CLASS_E_CLASSNOTAVAILABLE`、WinRT 初始化前后激活工厂查询。

## 2. 验证结果（真实构建 + QEMU 自测）
- `bash env/build_nt10.sh`：rc=0，生成 `dist/nt10krnl.exe`（1,135,760 B）。
- `bash env/run_qemu_m1.sh`：rc=0，`kernel selftest failures=0 total_ticks=163`，`NT10_SELFTEST_PASS`，`QEMU_M1_PASS`。
  - `[reactos-port] AFD kernel endpoints over lwIP loopback (TCP listen/accept/connect/send/recv/peek/select nonblocking + UDP sendto/recvfrom) : PASS`
  - `[reactos-port] COM/WinRT activation core (GUID text, COM class registry/ProgID/CoCreateInstance, WinRT RoInitialize/RoGetActivationFactory) : PASS`
- 原第二十二轮所有自测（win32k-gdi/user/gdi-draw、I/O、RAMFS、hive、lwip、异常/SEH 等）保持 PASS。
- PE 指标：节 33、导出 3,332、异常函数 1,496、重定位 10,230（63/66 块）、导入 0。

产物 SHA-256：
- `nt10krnl.exe`：`77e3b78bc0bf8669222c4acd0834549a40d3927817753ebc7257549f34275f95`
- `nt10krnl.pdb`：`fb963653e63fc4b294360d2147c10cb4a6f67fba5f93a8b64fa70255a06f5647`
- `BOOTX64.EFI`：`9655292df8a0ceeb32c6fdc2e631ba92d71dd26b793b46de10e5ac742d713e1b`
- `nt10krnl-esp.img`：`f6dc766dac35f6b8a2e4a51122aac0c612f4c1f4360a389f7e788a0e14923b09`

## 3. 本轮修改/新增文件
- 新增 `src/reactos_afd.h`、`src/reactos_afd.c`
- 新增 `src/reactos_com.h`、`src/reactos_com.c`
- 修改 `src/agent_selftest_kernel.c`（注册 `reactos_afd_selftest`、`reactos_com_selftest`）
- 修改 `env/agent_sources_kernel.txt`（追加 `reactos_afd`、`reactos_com`）
- 日志：`logs/build_round23_afd.log`、`logs/run_round23_afd_m1.out`、`logs/round23_qemu_m1_serial.log`、`logs/qemu_m1_serial.log`
- 产物：`dist/nt10krnl.exe`、`dist/nt10krnl.pdb`、`dist/BOOTX64.EFI`、`dist/nt10krnl-esp.img`、`dist/SHA256SUMS.txt`

## 4. 尚未完成（缺口清单）
- AFD 尚未接 `\Device\Afd` 的 `NtDeviceIoControlFile` 用户态 IOCTL 桥，也未把 `ws2_32.dll` stub 桥接到 `afd_*`（用户态 socket 仍不可用）。
- COM/WinRT 为内核侧注册/激活核心，尚未通过自定义 syscall 桥接 `ole32.dll`/`combase.dll`/`api-ms-win-core-winrt-*` 用户态导出。
- virtio-net 真实网卡、CMLIB/regf 解析、FAT/VFAT 挂载、WoW64 PE32（Nmap 仍 `UNSUPPORTED_MACHINE`）、MSI/COM/SCM/WMI 未开始。
- Edge 阻塞项 Win32k/GDI/USER/CSRSS/USER32 实装与桌面加载器属另一 Agent-DesktopUser 的文件，本轮按边界未修改；Edge 仍停在 `msedge_elf.dll+0x290b34` ImmediateCrash；Nmap 仍因 PE32 i386 无 WoW64 不能运行。
