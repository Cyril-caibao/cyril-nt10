# NT10 第十八轮交接文档（2027-01-01）

## 本轮完成
1. `src/reactos_rtl_extra.c`：ReactOS RTL 路径/字符串/PE RVA/handle table/FLS/memory stream/condvar 等约 70 余个导出；对应 `reactos_rtl_extra_selftest.c` PASS。
2. `src/reactos_timerqueue.c`：Rtl timer queue（one-shot/periodic/update/delete，基于 Ke KTIMER/KDPC）PASS。
3. `src/win32k_gdi.c`：GDI REGION 布尔运算、DIB32/24/16、DC fill/BitBlt PASS。
4. `src/reactos_hive.c`：NTH1 注册表镜像 save/load、删除后恢复、损坏头拒绝 PASS（非 regf/CMLIB）。
5. `env/build_nt10.sh`、`src/reactos_port_selftest.c` 接入新模块。

## 验证结果
- 构建成功：`dist/nt10krnl.exe` 1,077,904 B，SHA-256 `a07dc4daa9327f73b817f004d39d7bf8142c00602fec23fbf7988ab83cce34ec`。
- PE10：33 节、3,305 导出、65 重定位块/10,210 项、异常函数 1,407、GFIDS 3,893。
- QEMU M1：`kernel selftest failures=0`、`NT10_SELFTEST_PASS`；新增 4 项 PASS，原有 reactos-port/win32k-core/lwIP/IO/RAMFS 全部 PASS。
- 原版 Python：`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`，exit 0。
- sqlmap：`1.10.12.501#dev`，exit 0。
- Edge：`msedge_elf.dll` PE 映射/导入绑定 PASS（3/3 DLL，239/239 函数，delay 88 resolved + 21 stub），但入口仍触发用户态异常 `NT10_USER_EXCEPTION vector=13 rip=0x201390b34`（msedge_elf.dll+0x290b34），无截图。
- Nmap：仍为 PE32 i386 `UNSUPPORTED_MACHINE`。

## 仍缺（如实）
- Win32k USER/消息循环/explorer/显示驱动与合成、GDI 字体文本与用户态 gdi32。
- WoW64/i386 执行、MSI/COM/SCM/WMI、AFD/Winsock/TLS、virtio-net。
- 完整 CMLIB/regf 二进制 Format、FAT/VFAT 磁盘驱动。
- Edge 未安装未启动，不能提供浏览器界面截图。

## 关键文件
- 源码：`src/reactos_rtl_extra.c`、`src/reactos_rtl_extra_selftest.c`、`src/reactos_timerqueue.c`、`src/win32k_gdi.c`、`src/reactos_hive.c`
- 日志：`logs/build_round18_r13.log`、`logs/run_round18_m1_r13.out`、`logs/qemu_m1_serial.log`、`logs/run_round18_python.out`、`logs/run_round18_sqlmap.out`、`logs/run_round18_edge.out`、`logs/run_round18_nmap.out`
