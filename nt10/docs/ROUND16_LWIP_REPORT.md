# NT10 Round 16 — lwIP 2.2.0 核心移植报告

日期：2027-01-01

## 本轮完成
- 直接把 ReactOS `drivers/network/tcpip/lwip`（lwIP 2.2.0，BSD-3-Clause）核心复制到 `src/lwip/`：
  - `src/lwip/include/**`（lwIP 公共/私有头）
  - `src/lwip/core/`：`init/def/inet_chksum/ip/mem/memp/netif/pbuf/raw/stats/tcp/tcp_in/tcp_out/timeouts/udp`
  - `src/lwip/core/ipv4/`：`etharp/icmp/ip4/ip4_addr/ip4_frag`
  - `src/lwip/netif/ethernet.c`
  - `src/lwip/port/`：NT10 freestanding `lwipopts.h`、`arch/cc.h` 及最小 libc shim（string/stdlib/stdio/errno）
- 新增 `src/reactos_lwip.c`：`sys_now/sys_jiffies/sys_init`、`lwip_port_diag/assert/rand`、127.0.0.1 loopback TCP 双向收发自测。
- `env/build_nt10.sh` 增加 lwIP 编译循环并链接 21 个目标文件；`src/reactos_port_selftest.c` 调用 `reactos_lwip_selftest()`。

## 验证
- 构建：`logs/build_round16_d.log`/`logs/build_round16_e.log`（rc=0，PE10 33 节，导出 3,194，异常函数 1,249，重定位 10,164）
- QEMU M1：`logs/qemu_m1_serial.log`、`logs/run_m1_r16.out`
  - `[reactos-port] lwIP 2.2.0 loopback TCP (connect/hello/world/1 iters) : PASS`
  - 21 项 reactos-port PASS、`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`
- 原版 Python 回归：`logs/qemu_python_serial.log`、`logs/run_python_r16.out`
  - `stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`、`PYTHON_ATTEMPT_EXIT status=0`
- 最终哈希（`dist/SHA256SUMS.txt`）：
  - `dist/nt10krnl.exe` 955,024 B `01d0591f8269d478a979187c5e340d686b185c6091b864136112a6523398a5f4`
  - `dist/nt10krnl.pdb` `4bbfcd16c7f947a42ebfc1fd8835d04aeee9181144f30003c4a5116c88a10c4c`
  - `dist/BOOTX64.EFI` `916d59ed8355af91e5e6195ca74372fb1807f6897c6fec700fc469ed5638db5d`
  - `dist/nt10krnl-esp.img` `0b5b217cdcf5bb3370d9908001e9f811f92d273370aef2c2bdbc2280a19a1953`

## 仍未完成（不夸大）
- 只有 lwIP 协议栈 loopback 核心：没有 virtio-net 网卡驱动、ARP/DHCP 外部链路、AFD 设备、Winsock 用户态 socket API、TLS/证书栈。
- Win32k/GDI/USER/explorer、运行时用户态 DLL（Edge 私有 DLL）、WoW64/i386 执行、MSI/COM/SCM/WMI 仍未实现；Edge 未安装、未启动、无截图。
