# NT10 第二十一轮交接文档（2027-01-01）

## 本轮完成
1. `src/reactos_error.c`：移植 ReactOS `sdk/lib/rtl/error.c` 完整 NTSTATUS -> Win32 错误码映射表：
   - 19 张查找表、1,236 个表项，覆盖 `0x00000102`、`0x40000002`、`0x80000001`、`0x80090300`、`0xC0000001`～`0xC0150027` 等区间；
   - `RtlNtStatusToDosError` / `NoTeb`、`RtlGetLastNtStatus`、`RtlGetLastWin32Error`、`RtlSetLastWin32Error`、`RtlRestoreLastWin32Error`、`RtlSetLastWin32ErrorAndNtStatusFromNtStatus` 统一由本文件提供，替换旧的 switch 小表和 `reactos_rtl_extra.c` 中分散实现；
   - 新增 `RtlSetThreadErrorMode` / `RtlGetThreadErrorMode`（模式校验、旧值返回）。
   - 自测：ACCESS_DENIED/INVALID_HANDLE/INVALID_PARAMETER/INFO_LENGTH_MISMATCH/NO_MORE_ENTRIES/BUFFER_OVERFLOW/GEN_FAILURE/TIMEOUT/DLL_INIT_FAILED/未知值 317/最后错误值/错误模式全部 PASS。
2. `src/reactos_network.c`：完整移植 ReactOS `sdk/lib/rtl/network.c` 的 IPv4/IPv6 地址字符串转换（17 个函数，含 Wine 9.6 IPv6 解析器）：
   - `RtlIpv4AddressToStringA/W`、`ExA/W`，`RtlIpv4StringToAddressA/W`、`ExA/W`；
   - `RtlIpv6AddressToStringA/W`、`ExA/W`，`RtlIpv6StringToAddressA/W`、`ExA/W`；
   - 替换 `compat_more_rtl.c` 的简化 IPv4/IPv6 实现（保留 Ethernet 转换）；修复 ReactOS 上游 `RtlIpv4AddressToStringExW` 中 `Length = End - AddressString` 的笔误为 `End - Buffer`（自测发现）。
   - 自测：IPv4 双向转换、IPv6 `2001:db8::1`、IPv4 映射 `::ffff:192.0.2.128`、带端口 Ex 输出、非法地址拒绝全部 PASS。
3. `src/reactos_strsafe.c`：
   - 实现网络移植所需的 `RtlStringCchPrintfExA/W`（支持 `%u/%d/%x/%s/%ls/%c/%%`）、`RtlStringCchCopyA/W`；
   - 移植 ReactOS `sdk/lib/rtl/byteswap.c` 的 `RtlUshortByteSwap`、`RtlUlongByteSwap`、`RtlUlonglongByteSwap`；
   - 实现 `RtlULongAdd`、`RtlULongMult` 溢出检查；
   - 自测：字节交换、溢出拒绝、格式化 A/W 输出、截断行为全部 PASS。
4. 构建与自测入口接入 `reactos_error`、`reactos_strsafe`、`reactos_network`。

## 验证结果
- 构建成功：`dist/nt10krnl.exe` 1,104,016 B，SHA-256 `c296674940c207a7e159b44228c6eb61aa776dc933bffac97a22ebe178f8f17a`。
- PE10：33 节、**3,332 导出**（较第 20 轮 +12）、65 重定位块/10,230 项、异常函数 1,445、GFIDS 3,946。
- 产物摘要：pdb `c9b76a40…5dd35`、BOOTX64.EFI `ed44d74b…39c18`、esp.img `e40ab7ac…94d84`。
- QEMU M1：`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`；新增错误码表、strsafe/byteswap、IPv4/IPv6 三项 PASS，既有全部 PASS。
- 原版 Python：`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`，exit 0。
- sqlmap：`1.10.12.501#dev`，exit 0。
- Edge：`msedge_elf.dll` 映射/导入 PASS，仍触发 `NT10_USER_EXCEPTION vector=13 rip=0x201390b34`，无截图。
- Nmap：仍 PE32 i386 `UNSUPPORTED_MACHINE`。

## 仍缺（如实）
- Win32k USER/消息循环/explorer/显示驱动与合成、GDI 字体文本与用户态 gdi32。
- WoW64/i386 执行、MSI/COM/SCM/WMI、AFD/Winsock/TLS、virtio-net。
- 完整 CMLIB/regf 二进制格式、FAT/VFAT 磁盘驱动。
- Edge 未安装未启动，不能提供浏览器界面截图；没有伪造 PASS/截图。

## 关键文件
- 新增：`src/reactos_error.c`、`src/reactos_network.c`、`src/reactos_strsafe.c`
- 修改：`src/compat_rtl.c`、`src/compat_more_rtl.c`、`src/reactos_rtl_extra.c`、`src/reactos_port_selftest.c`、`env/build_nt10.sh`
- 日志：`logs/build_round21_r8.log`、`logs/run_round21_r8.out`、`logs/qemu_m1_serial.log`、`logs/run_round21_python.out`、`logs/qemu_python_serial.log`、`logs/run_round21_sqlmap.out`、`logs/qemu_sqlmap_serial.log`、`logs/run_round21_edge.out`、`logs/qemu_edge_serial.log`、`logs/run_round21_nmap.out`、`logs/qemu_nmap_serial.log`
