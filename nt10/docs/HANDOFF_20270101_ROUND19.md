# NT10 第十九轮交接文档（2027-01-01）

## 本轮完成
1. `src/reactos_lznt1.c`：移植 ReactOS `sdk/lib/rtl/compress.c` 的 LZNT1 解压/压缩实现，替换旧占位；自测 PASS。
2. `src/reactos_workqueue.c`：Delayed/Critical/HyperCritical 三队列真实内核 worker 线程，Ex/Io 工作项异步执行；自测 PASS。
3. `src/sched.c` + `src/compat_ke.c` + `src/reactos_wait_selftest.c`：真正阻塞的 KEVENT 等待/唤醒、通知/同步事件语义与相对超时；自测 PASS。
4. 构建脚本与自测入口接入上述文件。

## 验证结果
- 构建成功：`dist/nt10krnl.exe` 1,083,536 B，SHA-256 `d80f52a3108b7ae9c23ced116eb41a26426aae22510e6f815784ddf1bef03fb2`。
- PE10：33 节、3,305 导出、65 重定位块/10,210 项、异常函数 1,417、GFIDS 3,908。
- QEMU M1：`kernel selftest failures=0`、`NT10_SELFTEST_PASS`；新增 LZNT1/workqueue/KEVENT wait 三项 PASS，既有全部 PASS。
- 原版 Python：`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`，exit 0。
- sqlmap：`1.10.12.501#dev`，exit 0。
- Edge：`msedge_elf.dll` 映射/导入 PASS，但入口仍触发 `NT10_USER_EXCEPTION vector=13 rip=0x201390b34`（+0x290b34），无截图。
- Nmap：仍 `UNSUPPORTED_MACHINE`（PE32 i386）。

## 仍缺（如实）
- Win32k USER/消息循环/explorer/显示驱动与合成、GDI 字体文本与用户态 gdi32。
- WoW64/i386 执行、MSI/COM/SCM/WMI、AFD/Winsock/TLS、virtio-net。
- 完整 CMLIB/regf 二进制格式、FAT/VFAT 磁盘驱动。
- Edge 未安装未启动，不能提供浏览器界面截图。

## 关键文件
- 源码：`src/reactos_lznt1.c`、`src/reactos_workqueue.c`、`src/reactos_wait_selftest.c`，修改 `src/sched.c`、`src/compat_ke.c`、`src/compat_io.c`、`src/compat_more_sys.c`、`src/compat_more_rtl2.c`
- 日志：`logs/build_round19_r3.log`、`logs/run_round19_m1_r3.out`、`logs/qemu_m1_serial.log`、`logs/run_round19_python_r3.out`、`logs/run_round19_sqlmap_r3.out`、`logs/run_round19_edge_r3.out`、`logs/run_round19_nmap_r3.out`
