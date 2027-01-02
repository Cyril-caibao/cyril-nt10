# NT10 第二十三轮交接文档（2027-01-02）

本轮继续保留自研 NT10 PE10 内核，只定向移植 ReactOS 可独立验证的内核模块；本轮新增 AFD 端点层和软件桌面合成层。

## 本轮完成
1. `src/reactos_afd.c`：**内核 AFD 端点层**（语义参考 ReactOS `drivers/network/afd/` 的端点/收发/状态模型），基于已编入内核的 ReactOS lwIP 2.2.0：
   - 16 个端点槽（句柄基址 `0x000AFD00`、步进 4）、2 KiB 接收缓冲、4 项 accept 队列；状态机 `FREE/OPEN/BOUND/LISTEN/CONNECTING/CONNECTED/CLOSED/ERROR`，等待标志 `READABLE/WRITABLE/EOF/ERROR/ACCEPT/CONNECTED`。
   - API：`nt10_afd_init`、`nt10_afd_pump`、`nt10_afd_wait_flags`、`nt10_afd_wait`、`nt10_afd_socket`、`bind`、`listen`、`accept`、`connect`、`send`、`recv`、`sendto`、`get_peer`、`close`、`last_error`。
   - TCP stream：`tcp_new/tcp_bind/tcp_listen_with_backlog/tcp_accept/tcp_connect/tcp_write/tcp_output/tcp_recv/tcp_sent/tcp_err/tcp_recved/tcp_close/tcp_abort`；UDP datagram：`udp_new/udp_bind/udp_sendto/udp_recv/udp_remove` 并记录发送方 peer。
   - 自测 `reactos_afd_selftest`：在 lwIP 已初始化后运行；TCP 127.0.0.1:24711 bind/listen/accept/connect、client→server `"ping"`、server→client `"pong"`、空 recv 返回 `AFD_ERR_WOULDBLOCK`、close 后客户端收到 EOF 且 recv 返回 0；UDP 127.0.0.1:24712 bind/sendto `"udp"`/recv/peer=127.0.0.1 非零端口，全部 PASS。
   - 排错记录：最初在 AFD 自测里再次调用 `lwip_init()` 导致 QEMU 串口停在 lwIP PASS 后挂死；移除重复初始化后 PASS。`iters=0` 表示 loopback 第一轮 pump 就完成，不是未执行循环。
2. `src/win32k_display.c`：**软件 primary surface 与桌面/窗口合成**（语义参考 ReactOS `win32ss/drv/eng` 与 `win32ss/user/ntuser/desktop.c`）：
   - `nt10_display_init(desktop,width,height,bpp)` 支持 32/24/16 bpp，复用 `gdi_create_dib`/`gdi_create_dc`；另提供 `nt10_display_shutdown/present/width/height/surface/present_count/window_count`。
   - `present` 填桌面背景 `0x00162b45`，底部绘制任务栏 `0x0020202c` 和开始按钮 `0x003a7ad4`；通过 `w32k_enum_desktop_windows` 枚举窗口，按 `W32K_WS_VISIBLE`/`W32K_WS_CHILD` 合成顶层窗口与子窗口，子窗口裁剪到父窗口矩形，用 GDI 矩形填充/边框绘制。
   - 自测 `win32k_display_selftest`：创建 WinSta0/Default、顶层窗口 (20,16)-(220,136) 与子窗口 (30,30)-(170,100)，初始化 320x240 32bpp，断言 present 次数=2，背景/任务栏/开始按钮/顶层/边框/子窗口像素与窗口矩形 getter/setter 全部 PASS。
3. `src/win32k_core.c`：新增 `w32k_window_rect` 与 `w32k_set_window_rect`，补齐窗口矩形读取/修改（此前只有创建/标题/查询/枚举/销毁）。
4. 构建/自测接入：`reactos_afd`、`win32k_display` 加入 `env/build_nt10.sh` 主源文件与链接列表；`reactos_port_selftest.c` 在 `reactos_lwip_selftest` 后调用 `reactos_afd_selftest`，在 `win32k_gdi_draw_selftest` 后调用 `win32k_display_selftest`。`win32k_display.c` 的隐式声明警告已补 extern 原型并删除未用函数，新文件零警告。

## 验证结果
- 构建成功：`dist/nt10krnl.exe` 1,128,080 B，SHA-256 `520816783a363c6af4dec2deb75a2b945c502e8cac55ad05c92a282e073829c4`。
- PE10：33 节、3,332 导出、66 重定位块/10,230 项、GFIDS 4,009。
- 其他产物：PDB `85d9fae30a1508226cf522ed187587097ffa8c66009fd5ee9284d57e1d67fd8d`；BOOTX64.EFI `aa2f3e5263c273fa2f470caaaa37f5ea64559d0e0df29c1c86b2b3ad79a65bc3`；nt10krnl-esp.img `faeb0d26606a873d4f3293f17d76735473352a6a21f581e981323253628ab36c`。
- QEMU M1（`logs/run_round23_final_m1.out` / `logs/qemu_m1_serial.log`）：`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`；`[reactos-afd] ... PASS (iters=0)`、`[win32k-display] ... PASS (fail=0)`，既有 `win32k-core`/`win32k-gdi`/`win32k-user`/`win32k-gdi-draw` 等全部 PASS。
- 原版 Python 3.12.7（`logs/run_round23_final_python.out`）：`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`，`PYTHON_ATTEMPT_EXIT status=0`。
- sqlmap（`logs/run_round23_final_sqlmap.out` / `logs/qemu_sqlmap_serial.log`）：串口输出 `1.10.12.501#dev`，`PYTHON_ATTEMPT_EXIT status=0`（脚本仍然在 QEMU 退出码 1 时打印 `SQLMAP_RUN_FINISHED`，与上一轮一致）。
- Edge 探针（`logs/run_round23_final_edge.out`）：`msedge_elf.dll` 映射/导入通过后仍 `NT10_USER_EXCEPTION vector=13 rip=0x201390b34`；Edge 未安装、未启动，无浏览器界面截图。
- Nmap（`logs/run_round23_final_nmap.out`）：PE32 i386 仍 `UNSUPPORTED_MACHINE`，无 WoW64/32 位执行。

## 仍缺（如实）
- AFD 目前是内核内部 API：尚无用户态 `ws2_32.dll`/NtDeviceIoControlFile 桥、TLS/证书栈、virtio-net 网卡驱动、外部网络和 DNS；现有 lwIP 仍是 loopback。
- 显示层只是软件 DIB 合成：尚无 UEFI GOP/framebuffer 输出、真实显示驱动、鼠标键盘输入、每线程输入队列、窗口激活/焦点、explorer 外壳、字体文本与画刷/画笔对象。
- 用户态 `user32.dll`/`gdi32.dll`/`win32u.dll` 与 NtUser/NtGdi syscall 桥仍未实装。
- WoW64/i386 执行、MSI/COM/SCM/WMI、完整 CMLIB/regf 二进制 hive、FAT/VFAT 磁盘驱动仍未实装。
- Edge 仍无真实界面截图；没有伪造 PASS/截图。

## 关键文件
- 新增：`src/reactos_afd.c`、`src/win32k_display.c`、`docs/HANDOFF_20270102_ROUND23.md`
- 修改：`src/win32k_core.c`、`src/reactos_port_selftest.c`、`env/build_nt10.sh`、`docs/HANDOFF.md`、`docs/REACTOS_SELECTIVE_PORT.md`
- 日志：`logs/build_round23_final.log`、`logs/run_round23_final_m1.out`、`logs/run_round23_final_python.out`、`logs/run_round23_final_sqlmap.out`、`logs/run_round23_final_edge.out`、`logs/run_round23_final_nmap.out` 及对应 `logs/qemu_*_serial.log`
