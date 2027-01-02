# NT10 交付文档（2027-01-02，Round 27）—— 原生 `\Device\Afd` + `NtDeviceIoControlFile` I/O 路径

这轮继续按“保留 NT10 私有内核，能改造 ReactOS 就基于它改造，ReactOS 没有的就按 Windows/REA 对齐”的路线推进。重点是把此前只在自定义 syscall 里可用的 AFD/lwIP 网络端点，接到真正的 NT 设备对象、EA 创建和 IRP 分发路径上。

## 1. 本轮完成的内容

### 1.1 内核 I/O 管理补齐：`NtCreateFile` 支持 EA（扩展属性）
- `src/reactos_io_file.c`：`iopf_create_object()` / `IoCreateFile()` / `IoCreateFileSpecifyDeviceObjectHint()` 现在会保存并传递 EA 缓冲区；创建请求的 `IO_STACK_LOCATION.Parameters.Create.EaLength` 和 `IRP.Tail.AuxiliaryBuffer` 能到达驱动分发函数。
- 新增 `nt10_io_sys_create_ea()`；原 `nt10_io_sys_create()` 保持兼容并转调新接口。
- `src/syscall.c`：`NtCreateFile` 系统调用从用户栈读取第 10/11 个参数（`EaBuffer`、`EaLength`），做用户指针范围校验后传入内核。

### 1.2 新增原生 AFD 驱动：`\Device\Afd`
新增 `src/kernel_net_afd_native.c`，并把它接入启动流程和自测（`reactos_afd_selftest()` 初始化设备，`nt10_set_py_files()` 再次确保注册）：
- 注册真实 `DRIVER_OBJECT`（`\Driver\Afd`）和 `DEVICE_OBJECT`（`\Device\Afd`，`FILE_DEVICE_NETWORK`）。
- `IRP_MJ_CREATE` 解析 `FILE_FULL_EA_INFORMATION`，识别 `AfdOpenPacketXX` EA，按 Windows 10 x64 的 `AFD_OPEN_PACKET` 布局读取 `AddressFamily` / `SocketType` / `Protocol`，通过现有 ReactOS 风格 AFD 端点层（`reactos_afd` + lwIP 回环）创建 TCP/UDP 端点。缺少 EA 返回 `STATUS_INVALID_PARAMETER (0xc000000d)`，不再静默成功。
- `IRP_MJ_DEVICE_CONTROL` 走 `NtDeviceIoControlFile -> nt10_io_device_ioctl -> IRP` 原生 IRP 路径，按 Windows 10 TLI `AFD_*_INFO_TL` 结构实现了以下 IOCTL：
  - 连接/端点生命周期：`IOCTL_AFD_BIND (0x12003)`、`CONNECT (0x12007)`、`START_LISTEN (0x1200b)`、`WAIT_FOR_LISTEN (0x1200c)`、`ACCEPT (0x12010)`（接受句柄绑到预先用 EA 创建的 AFD 文件对象）、`PARTIAL_DISCONNECT (0x1202b)`
  - 数据收发：`RECEIVE (0x12017)`、`RECEIVE_DATAGRAM (0x1201b)`、`SEND (0x1201f)`、`SEND_DATAGRAM (0x12023)`（多段 `WSABUF`）
  - 轮询/查询/上下文：`POLL (0x12024)`（含超时、按句柄返回 AFD 事件位）、`GET_ADDRESS (0x1202f)`、`GET_REMOTE_ADDRESS (0x1203f)`、`QUERY_RECEIVE_INFO (0x12033)`、`GET_CONTEXT (0x12043)` / `SET_CONTEXT (0x12047)`（Windows 10 `SOCK_SHARED_INFO` 0x78 字节布局）、`GET_INFORMATION (0x1207b)` / `SET_INFORMATION (0x1203b)`、`NO_OPERATION (0x1209f)`
- `IRP_MJ_CLEANUP` / `IRP_MJ_CLOSE` 释放端点并清理每文件上下文。
- 未实现的 AFD 接口（`EVENT_SELECT`、`ENUM_NETWORK_EVENTS`、`QUERY_HANDLES`、`ENUM_ADDRESS_LIST` 等）明确返回 `STATUS_NOT_SUPPORTED`，没有伪造成功。

### 1.3 底层 AFD 端点层小补充（`src/reactos_afd.c/h`）
- `afd_peek_accept_addr()`：`WAIT_FOR_LISTEN` 返回排队连接的远端地址。
- `afd_partial_disconnect()`：支持 TCP 半关闭/abort。

## 2. 实测结果（均为本轮重新构建后的运行记录）

### 2.1 内核启动自测（`logs/run_round27_m1.out`、`logs/qemu_m1_serial.log`）
- `AFD kernel endpoints over lwIP loopback ... : PASS`
- `AFD native \Device\Afd + NtDeviceIoControlFile IOCTLs (EA create, bind/listen/connect/accept, send/recv, poll, context/info, getaddr, close) : PASS` —— 内核态也通过真实 I/O 管理器和 IRP 走完同一条 AFD 路径。
- `kernel selftest failures=0 total_ticks=158`、`NT10_SELFTEST_PASS`、`QEMU_M1_PASS`

### 2.2 用户态 Python 通过原始 `ntdll` 系统调用实测（关键验证）
测试脚本 `build/tool/sqlmap_root/r27_afd_test.py`，在 QEMU 中启动原始 `python.exe`，用 `ctypes` 调用原始 `ntdll.dll` 的 `NtCreateFile` / `NtDeviceIoControlFile` / `NtClose`，没有走自定义 `0x1e0` Winsock 桥。日志：`logs/run_round27_afd_user.out`、`logs/qemu_r27afd_serial.log`。实测输出：
```
R27_AFD_START
NOEA 0xc000000d 0x0                         # 无 EA 被真实拒绝
OPEN_LS 0x0 0x50000 0x0
CTX 0x0 0x0 120 (0, 2, 1, 6)                # GET_CONTEXT: AF_INET/SOCK_STREAM/TCP/IPPROTO_TCP
BIND 0x0 0x0 0
LISTEN 0x0 0x0 0
OPEN_CLI 0x0 0x50004
CONNECT 0x0 0x0 0
WAITLISTEN 0x0 0x0 20 (2, 58535, '127.0.0.1')
OPEN_SRV 0x0 0x50008
ACCEPT 0x0 0x0 0
SEND 0x0 0x0 13
POLL 0x0 0x0 32 1 0x0                       # 返回 0x20 字节 POLL_INFO，RECEIVE 就绪
QRECVINFO 0x0 0x0 8 (13, 0)                # BytesAvailable=13
RECV 0x0 0x0 13 b'hello-afd-r27'
SEND2 0x0 0x0 11
RECV2 0x0 0x0 11 b'nt10-afd-ok'
GETADDR 0x0 0x0 16 (2, 25800, '127.0.0.1')
GETREMOTE 0x0 0x0 16 (2, 58535, '127.0.0.1')
SETINFO 0x0 0x0 0
GETINFO 0x0 0x0 16 b'\x01'                  # 非阻塞标志往返正确
OPEN_UDP 0x0 0x5000c 0x0 0x50010
UBIND 0x0 0x0 0
SENDDGRAM 0x0 0x0 10
UPOLL 0x0 0x0 32 1
RECVDGRAM 0x0 0x0 10 b'udp-afd-27' 16 (2, 55974, '127.0.0.1')
CLOSE ls 0x0 / cli 0x0 / srv 0x0 / us 0x0 / uc 0x0
R27_AFD_DONE
```
说明：内核自测使用端口 24800 后连接进入 lwIP TIME_WAIT，用户态第二次绑定同一端口会得到 `STATUS_UNSUCCESSFUL`；因此用户态测试改用 25800/25801，这是端口占用行为而不是 AFD 路径失败。

### 2.3 回归验证
- SQLmap：`bash env/run_qemu_sqlmap.sh`（`logs/run_round27_sqlmap.out`、`logs/qemu_sqlmap_serial.log`）仍输出 `1.10.12.501#dev`，`PYTHON_ATTEMPT_EXIT status=0`。
- Edge 探针：`bash env/run_qemu_edge.sh`（`logs/run_round27_edge.out`、`logs/qemu_edge_serial.log`），`msedge_elf.dll DELAY_IMPORTS: total=109 resolved=107 stub=2`，仍退出 13，无 `NT10_USER_EXCEPTION`；完整 Edge 仍未启动（见缺口）。
- Nmap 探针：`bash env/run_qemu_nmap.sh`（`logs/run_round27_nmap.out`、`logs/qemu_nmap_serial.log`）仍为 `PE machine=0x14c (I386)`、`RESULT=UNSUPPORTED_MACHINE`，Nmap 仍不能运行。

## 3. 产物与校验（本轮构建）
- `dist/nt10krnl.exe`：1,164,944 字节，SHA256 `44f3c9b2ef923bef002432beb8d21ed55e4cd8b0ea1cfa15b8451c4f0681b257`
- `dist/nt10krnl.pdb`：SHA256 `6ac6430f638fde46fa3f45397e4bdcdcb74a852bb82c7c28880acf0b5ccecb6f`
- `dist/BOOTX64.EFI`：SHA256 `c2a9e1d3aa541a55e74dbf4f9548e04240cf5d214f868376e15b640a49b2f51d`
- `dist/nt10krnl-esp.img`：SHA256 `154dd897b02f04bf522b767ee7c6fe081053f02c03623df3a9a300bf5a2353d6`
- PE 指标：节 33、导出 3333（原版 3091）、异常函数 1525（原版 35361）、重定位 10230（63/65 块；原版 10078）。

## 4. 仍未补齐的缺口（诚实记录，不伪造）
1. **完整 Microsoft Edge 启动**：探针仍缺 365MB `msedge.dll`，且 Win32k/GDI/USER/CSRSS/USER32 大量导出属于 DesktopUser 负责范围（本 agent 按 `AGENT_OWNERSHIP.md` 不改其文件），目前仅到 `msedge_elf.dll` 入口后退出 13。
2. **Nmap 运行**：官方 `nmap.exe` 是 PE32 i386（machine `0x14c`），NT10 目前只有 x64 ring3，没有 WoW64/32 位 TEB、加载器、系统调用翻译；且 Nmap 还依赖 32 位 WS2_32/MSVCP140/libssl/libcrypto/packet.dll/Npcap 等。
3. **AFD 剩余接口**：`EVENT_SELECT` 需要 NT10 里真正可信号的 event 对象（目前事件对象只是占位返回），`QUERY_HANDLES` 需要 TDI handle，`SET_QOS/GET_QOS`、`SIZE_*`、`TRANSMIT_FILE` 等尚未实现；`msafd/ws2_32` 目前仍保留原自定义 `0x1e0` 桥，原生 AFD 路径已可由 `ntdll` 直接使用，后续可把用户态 Winsock 实现切到这条路径。
4. **其他既有缺口**：virtio-net 真实网卡、CMLIB/regf 真实 SYSTEM hive、FAT/VFAT 磁盘驱动、MSI/SCM/WMI、Win32k 实装等。
5. **`windows-nt-internals` skill**：仍找不到可安装来源，未安装/未读。

## 5. 本轮涉及/新增文件
- `src/kernel_net_afd_native.c`（新增，原生 `\Device\Afd` 驱动与 AFD IOCTL 分发、内核自测）
- `src/reactos_afd.h`、`src/reactos_afd.c`（accept 地址查询、半关闭/abort 小接口、启动时初始化原生设备）
- `src/reactos_io.h`、`src/reactos_io_file.c`（EA 创建支持、`nt10_io_sys_create_ea`）
- `src/syscall.c`（`NtCreateFile` 读取 EA 参数并校验；启动时确保 AFD 设备注册）
- `src/agent_selftest_kernel.c`、`env/agent_sources_kernel.txt`（挂接新自测与源文件）
