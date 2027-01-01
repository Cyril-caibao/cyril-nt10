# NT10 第二十二轮交接文档（2027-01-01）

## 本轮完成
1. `src/win32k_user.c`：在自研 NT10 内核的 Win32k 对象层上新增 **USER 消息/窗口类/定时器核心**（语义参考 ReactOS `win32ss/user/ntuser/{message.c,queue.c,class.c,timer.c}`）：
   - 窗口类注册表（最多 32 类）：`w32k_register_class` / `w32k_unregister_class`，保存类名与 `WndProc`；
   - `w32k_def_window_proc`：实现 `WM_ERASEBKGND`、`WM_SETTEXT`、`WM_GETTEXT`、`WM_GETTEXTLENGTH`、`WM_CLOSE`、默认返回 0；
   - 全局窗口消息队列（128 项）：`w32k_post_message`（校验目标 HWND 存在）、`w32k_peek_message`（支持 `W32K_PM_REMOVE`/`W32K_PM_NOYIELD` 与 HWND/消息区间过滤）、`w32k_get_message`（阻塞式取消息语义）、`w32k_dispatch_message`（按窗口类查找 WndProc 派发）；
   - 同步消息：`w32k_send_message` 直接调用窗口类 WndProc（或默认窗口过程）并返回结果；
   - 退出消息：`w32k_post_quit_message` 投递 `WM_QUIT`（`hwnd=0`、`wParam=exit_code`），`w32k_quit_code`；
   - 窗口定时器（32 个）：`w32k_set_timer`（重复设置返回旧间隔并重置）、`w32k_kill_timer`、`w32k_pump_timers`（到期投递 `WM_TIMER` 并重排），以及测试/时钟驱动 `w32k_get_tick_count`、`w32k_advance_tick`；
   - 自测 `win32k_user_selftest`：类注册 + `WM_CREATE` 参数/返回值、`WM_SETTEXT`/`WM_GETTEXTLENGTH`/`WM_GETTEXT`、Peek 不移除、Get 移除、Dispatch 到 WndProc、跨 HWND 过滤、同步 `SendMessage`、定时器未到期/到期/改间隔/销毁、`WM_QUIT`、销毁窗口后拒绝投递全部 PASS。
2. `src/win32k_gdi_draw.c`：在 `win32k_gdi.c` 的 DC/DIB 对象表上新增 **GDI 几何绘制原语**（语义参考 ReactOS `win32ss/gdi/ntgdi/{line.c,region.c}`、`win32ss/gdi/eng/{engline.c,engpaint.c}`）：
   - `gdi_dc_put_pixel`、`gdi_dc_draw_line`（Bresenham，水平/垂直连续填充优化）；
   - `gdi_dc_draw_rect`（frame/fill）、`gdi_dc_draw_polyline`；
   - `gdi_dc_fill_ellipse`（整数平方根扫描线填充 + 边界校正）；
   - `gdi_dc_frame_ellipse`（4 倍缩放判别式整数中点椭圆，修正初版退化问题）；
   - `gdi_dc_fill_polygon`（偶奇规则、像素中心 y+0.5 采样、精确有理数交点排序、整数 ceil/floor 起止列）；
   - 自测 `win32k_gdi_draw_selftest`：Bresenham 水平/对角、矩形框/填充、椭圆填充/轮廓、三角形多边形填充、折线、单像素写读全部 PASS。
3. **并行子 Agent 无冲突协作钩子**（本轮建立，供后续两个交接包使用）：
   - `env/agent_sources_kernel.txt` / `env/agent_sources_desktop.txt`：各自只编辑自己的源文件清单，`env/build_nt10.sh` 自动编译并把对象加入内核链接；
   - `src/agent_selftest_kernel.c` / `src/agent_selftest_desktop.c`：各自只编辑自己的自测入口，`reactos_port_selftest.c` 末尾自动调用并累计失败数；
   - 共享文件（`build_nt10.sh`、`reactos_port_selftest.c`、`nt10.h`、`compat_abi.h`、`run_qemu_m1.sh`、`run_qemu_python.sh`）后续为只读，避免两个 Agent 同改冲突。
4. `docs/AGENT_OWNERSHIP.md`：记录两个交接 Agent 的互斥写入文件清单与只读共享文件；本轮两个交接 zip 按此拆分。

## 验证结果
- 构建成功：`dist/nt10krnl.exe` 1,116,816 B，SHA-256 `2073cdec43f39982291175a8e01dceaf53d64d5da14460d8e0dd22a6f2808816`。
- PE10：33 节、**3,332 导出**（无新增导出；本轮为内核内部 USER/GDI 核心 API）、66 重定位块/10,230 项、GFIDS 3,973。
- 产物摘要：PDB `57e01885…030e0`（完整 `5701885758c94d824e9d9785cb18e09efc65f98378c356307728c01a061030e0`）、BOOTX64.EFI `e74b66002d42bfe7e85ffed7fdc7b922865345d544b60fde219bff60d7de4398`、esp.img `e6024ef4b920f487e3859239bebf5f06023697595bf7246dfd773927223e24af`。
- QEMU M1：`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`；新增 `[win32k-user] ... PASS`、`[win32k-gdi-draw] ... PASS`，既有 `win32k-core`/`win32k-gdi` 等全部 PASS。
- 原版 Python 3.12.7：`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`，`PYTHON_ATTEMPT_EXIT status=0`。
- sqlmap：串口输出 `1.10.12.501#dev`。
- Edge 探针：`msedge_elf.dll` 映射/导入仍通过，进入入口后仍 `NT10_USER_EXCEPTION vector=13 rip=0x201390b34`，未安装/未启动，无截图。
- Nmap：仍 PE32 i386 `UNSUPPORTED_MACHINE`，无 WoW64 执行。

## 仍缺（如实）
- Win32k USER：消息队列目前是内核侧全局队列（无每线程输入队列、键盘/鼠标输入驱动、explorer 外壳窗口、窗口合成/重绘）；显示驱动仍未实装。
- 用户态 `user32.dll`/`gdi32.dll`/`win32u.dll` 与 NtUser/NtGdi syscall 桥仍未实装；GDI 仍无字体文本/笔画/画刷对象。
- WoW64/i386 执行、MSI/COM/SCM/WMI、AFD/Winsock/TLS、virtio-net、完整 CMLIB/regf、FAT/VFAT 磁盘驱动仍未实装。
- Edge 仍未安装、未启动，不能提供浏览器界面截图；没有伪造 PASS/截图。
- 本轮交付两个互斥交接 zip：见 `docs/AGENT_OWNERSHIP.md` 与两个 zip 内 `HANDOFF_README_CN.md`。

## 关键文件
- 新增：`src/win32k_user.c`、`src/win32k_gdi_draw.c`、`src/agent_selftest_kernel.c`、`src/agent_selftest_desktop.c`、`env/agent_sources_kernel.txt`、`env/agent_sources_desktop.txt`、`docs/AGENT_OWNERSHIP.md`
- 修改：`env/build_nt10.sh`、`src/reactos_port_selftest.c`
- 日志：`logs/build_round22_final.log`、`logs/run_round22_final_m1.out`、`logs/run_round22_final_python.out`、`logs/run_round22_final_sqlmap.out`、`logs/run_round22_final_edge.out`、`logs/run_round22_final_nmap.out` 及对应 `logs/qemu_*_serial.log`
