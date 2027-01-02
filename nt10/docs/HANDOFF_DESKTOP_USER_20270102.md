# NT10 桌面 / 部分用户态 交接文档（2027-01-02，round25）

> 接手对象：Agent-DesktopUser（桌面与部分用户态、Win32k USER/GDI 方向）
> 仓库：`/home/user/Doubao/chats/38463205363599362/nt10`（分支 `cyril-nt10`，本轮在 `nt10/nt10/` 工作，基线 commit `88078929ebaeb3c2ffe54348ef3cce2d8bdaacb9`，本轮未做任何 git 提交/推送）
> 原则：保留自研 NT10 私有 PE10 内核，**严禁 Wine / ReactOS 整包替换 / 任何兼容层**；只做定向实现与按 ABI 适配；不越界改共享文件。

---

## 1. 本轮结论（一句话）

round23 已把 **Win32k 窗口核心 → GDI 对象/绘制 → 1280×720 软件显示合成 → 输入路由 → Explorer 外壳 → win32u 真实系统调用号调度 + 私有桥 ABI** 整条桌面链在内核内跑通；round24 补齐了一批真实 win32u 编号与私有桥 0x1F36..0x1F39、user32 扩到 72 导出，并用 REA 定位 Edge 探针 OOM fastfail 根因；**round25 新增软件箭头光标合成、`ShowCursor` 显示计数语义、`GetCursorInfo` 可见标志、`GetUpdateRect` 客户区脏矩形查询、真实编号 `0x1060 NtUserGetSystemMenu` / `0x10ae NtUserGetDoubleClickTime`，user32 用户态桥导出扩到 74 个；并首次让自建 ring3 PE64 探针（被启动链当作 `\compat\python.exe`）真正导入并执行 `nt10_user32.dll`，通过真实 win32u 系统调用号跑通 `GetDoubleClickTime`/`ShowCursor`/`GetProcessWindowStation`/`GetKeyboardLayoutList`。** `build_usermode_desktop.sh`、`build_usermode_desktop_r3.sh`、`build_nt10.sh`、`run_qemu_m1.sh`、`run_win32u_r3.sh` 全部 PASS（0 失败）。Edge 探针根因与共享侧修法建议保留在第 4 节，本 Agent 按边界未改共享文件。

---

## 2. 已完成模块与文件

### 2.1 round23 新增（专用清单 `env/agent_sources_desktop.txt` 追加，不改 `build_nt10.sh`/`syscall.c`）

| 文件 | 作用 |
|---|---|
| `src/win32k_display.c` | 软件显示/合成层：1280×720 32bpp 主表面（桌面背景 `0x78d7`）；每顶层窗口 `disp_surf_t g_wsurf[128]` 独立表面；标题栏高 28、边框 4、按钮宽 32、active caption `0x2b5799`/inactive `0x787878`；`win32k_display_composite` 先铺桌面再按 Z 序（底→顶）blit 顶层窗口，再 blit 可见子窗口；`set_window_bg`/`paint_window`/`detach_window`/`window_pixel`/`pixel`/`primary_dc` 等 API；**round25 末尾按可见性绘制 12×19 软件光标**（见 2.2）。 |
| `src/win32k_input.c` | 输入子系统：鼠标位置默认 (640,360)，`mouse_move`/`mouse_button`/`inject_click`/`inject_key`；NC 命中发 `WM_NCLBUTTONDOWN/UP`（wparam=hit test，lparam=屏幕坐标）；`HTCLOSE`→`SC_CLOSE`+destroy、`HTMINBUTTON`→`SC_MINIMIZE`+`show(6)`、`HTMAXBUTTON`→`SC_MAXIMIZE`+`show(3)`+`WM_SIZE`；客户区点击设置 foreground/focus；`WS_EX_NOACTIVATE` 不抢前台；键盘 `WM_KEYDOWN/UP`、Alt→`WM_SYSKEY*`、`WM_CHAR`；`get_key_state`=0x8000；capture 路由；**round25 增加 `ShowCursor` 显示计数**。 |
| `src/win32k_explorer.c` | Explorer 外壳（类注册 `Progman`/`Shell_TrayWnd`/`StartButton`/`TrayTaskButton`/`StartMenu`/`Notepad`/`CabinetWClass`/`ConsoleWindowClass`/`ApplicationFrameWindow`）：全屏 Progman 桌面渐变（16 带）+ “NT10”大字；topmost 任务栏 (0,680,1280,720)；StartButton (4,684,64,32)；StartMenu (4,380,356×296) 4 项（File Explorer / Settings / Terminal / Notepad，每项 44px）；任务按钮 160×32、x=76+slot*164、最多 8 槽；Notepad 窗口 (260,120,500×400) 白底；Terminal 深色 (240,140,660×420)；`explorer_pump` 泵 timer/消息并刷新。 |
| `src/win32k_syscall.c` | SYSTEMCALL 调度：真实 win32u 编号 0x1000..0x1523 的 USER/GDI 常用子集 + 私有桥 `0x1F00..0x1F3F`；6 寄存器 ABI `u64(u32 nr,u64 a1..a6)`；`win32k_syscall_install(enable)`/`installed()`/`call_count()`/`unhandled_count()`/`last_nr()`/`init()`；未实现编号返回 `STATUS_NOT_IMPLEMENTED (0xC0000002)`。含 `win32k_syscall_selftest`。 |
| `src/desktop_font12.c` | 内核内嵌 12 号 ASCII 点阵字库（95 字形，16×16 1bpp，`nt10_font12_rows[95][16]` bit N=列 N，`nt10_font12_adv[95]` 字宽），由 Python PIL `ImageFont.load_default(size=12)` 生成。 |
| `src/agent_selftest_desktop.c` | 调整入口顺序：先跑 legacy `rp_test_registry_desktop`，随后 `win32k_core/gdi/user/gdi_draw` 自测，最后 `nt10_agent_selftest_desktop()` 顺序跑 `display→input→explorer→syscall` 并验证 opt-in 在线钩子（`win32k_syscall_install(1)` 后经 `reactos_desktop_syscall` 调 0x1000/0x1001/0x10b0/0x1023/0x1F2D）。 |
| `env/build_usermode_desktop.sh` | 由 `analysis/win32u_syscall_map.csv` 生成 win32u 1316 个 syscall stub 汇编与 `.def`，并链接三份用户态 DLL；pefile 校验导出数。round25 注释更新为“已由 ring3 探针实际执行 user32”。 |

### 2.2 round25 增量（均在允许文件内）

| 文件 | 增量内容 |
|---|---|
| `src/win32k_input.c` | 新增 `static int g_show_count`（初值 0）、`win32k_input_show_cursor(int bshow)`：TRUE 递增 / FALSE 递减，钳制在 ±0x7fff，返回新计数；`win32k_input_cursor_visible()` 返回 `g_show_count >= 0`；`win32k_input_show_count()`。与 Win32 `ShowCursor` 语义一致（显示计数 >=0 才可见）。 |
| `src/win32k_display.c` | 新增 12×19 单色箭头光标 sprite `g_cursor_sprite[19]`（`'X'`=黑色描边 `0x000000`，`'.'`=白色填充 `0x00ffffff`，`' '`=透明；第 0 行 `"X           "`、第 1 行 `"XX          "`、第 2 行 `"X.X         "`、第 3 行 `"X..X        "`、第 4 行 `"X...X       "`、第 5 行 `"X....X      "`、第 6 行 `"X.....X     "`、第 7 行 `"X......X    "`、第 8 行 `"X.......X   "`、第 9 行 `"X........X  "`、第 10 行 `"X.........X "`、第 11 行 `"X.....XXXXXX"`、第 12 行 `"X..X..X     "`、第 13 行 `"X.X X..X    "`、第 14 行 `"XX  X..X    "`、第 15 行 `"X    X..X   "`、第 16 行 `"     X..X   "`、第 17 行 `"      X..X  "`、第 18 行 `"       XX   "`）；`disp_draw_cursor()` 在 `win32k_display_composite()` 所有窗口/子窗口 blit 之后按 `win32k_input_cursor_visible()` 叠加到主表面。 |
| `src/win32k_syscall.c` | 新增真实编号：`0x1053 NtUserGetUpdateRect(hwnd, rect*, erase)`（调 `w32k_window_dirty_rect`，把 window-surface 脏矩形减去客户区偏移 `cl-wl`/`ct-wt` 转客户区坐标并裁剪到客户区，无脏区写 `(0,0,0,0)` 返回 0）；`0x1060 NtUserGetSystemMenu` 返回 `a1`；`0x10ae NtUserGetDoubleClickTime` 返回 500。`0x13ff GetCursorInfo` 的 flags 改为 `win32k_input_cursor_visible()?1:0`；`0x14fc NtUserShowCursor` 改为返回 `(i64)(i32)win32k_input_show_cursor((int)a1)`。 |
| `src/win32k_syscall.c` selftest | 新增断言：创建 `WS_VISIBLE` 的 SysTest 窗口先 `ValidateRect(0x10c1)` 清初始脏区；`GetUpdateRect(0x1053)==0`；全屏 `InvalidateRect(0x1004)` 后 `GetUpdateRect==1` 且 `ur=(0,0,192,88)`；`ValidateRect` → 局部 `InvalidateRect(10,20,30,40)` → `GetUpdateRect==1` 且 `ur=(10,20,30,40)`；`ValidateRect` 后 `GetUpdateRect==0` 且 ur 清零；再全屏 invalidate 后走原 `BeginPaint(0x1017)`/`EndPaint(0x1019)` 断言；`0x1060(hwnd)==hwnd`、`0x10ae==500`。DestroyWindow 后 `SetCursorPos(600,500)==1` → `composite` → `display_pixel(600,500)==0x00000000`（描边）、`display_pixel(601,502)==0x00ffffff`（第 2 行 `"X.X"` 的白色填充）；`ShowCursor(0)` 返回 `-1` → `GetCursorInfo` flags==0 → composite 后 `display_pixel(600,500)==0x000078d7` 桌面背景；`ShowCursor(1)` 返回 `0` → flags==1 且坐标 (600,500) → composite 后像素重新为黑；最后 `SetCursorPos(640,360)` + composite 复位。 |
| `env/build_usermode_desktop.sh` | user32 导出从 72 扩到 74：追加 `GetDoubleClickTime`(0x10ae)、`GetUpdateRect`(0x1053)。 |
| `src/usermode_desktop/win32u_r3_test.S` | 新增极简 ring3 PE64 探针汇编：不依赖 CRT，`mainCRTStartup` 通过导入表调用 `nt10_user32.dll!GetDoubleClickTime`（期望 500）、`ShowCursor(0)`（期望 -1）、`ShowCursor(1)`（期望 0）、`GetProcessWindowStation`（期望非零）、`GetKeyboardLayoutList(1,&hkl)`（期望 1 且 HKL=0x04090409）；成功用 `syscall 0xDC NtDisplayString` 打印 `WIN32U_R3_PASS`，再用 `syscall 0x2C NtTerminateProcess(status=0)` 退出；失败打印 `WIN32U_R3_FAIL` 并退出 1。 |
| `env/build_usermode_desktop_r3.sh` | 新增构建脚本：用 `clang -target x86_64-pc-windows-msvc` + `lld-link /entry:mainCRTStartup /subsystem:console /nodefaultlib /base:0x180000000` 链接 `win32u_r3_test.obj` 与 `dist/usermode_desktop/nt10_user32.lib` 生成 `build/usermode_desktop/win32u_r3_test.exe`（3072B），并打单模块 NT10PK01 包 `dist/usermode_desktop/r3_user32_test.pak`（含 `nt10_user32.dll`，4192B）。 |
| `src/usermode_desktop/run_win32u_r3.sh` | 新增 ring3 回归 runner：复制 `dist/nt10krnl-esp.img` → 删 `\compat\python312.dll` 避免原版 Python 运行时 DllMain 干扰 → 把探针 exe 复制为 `\compat\python.exe`、把 `r3_user32_test.pak` 复制为 `\compat\modules.pak`、写 `\compat\python_mode.flag`，QEMU 启动；验收 grep 串口 `WIN32U_R3_PASS` 与 `PYTHON_ATTEMPT_EXIT status=0` 后打印 `R3_USER32_PASS`。 |

### 2.3 round24 增量（保留记录，均在允许文件内）

| 文件 | 增量内容 |
|---|---|
| `src/win32k_core.c` | 新增 `w32k_current_winsta()`（返回当前 winsta 句柄/指针，非零）；`w32k_window_set_parent(hwnd,new_parent,old_parent_out)`（拒绝自环/亲缘成环，返回 1/0 并输出旧父）；`w32k_child_window_from_point_ex(parent,x,y,flags)`（点按父客户区坐标，支持 `CWP_SKIPINVISIBLE=1`/`CWP_SKIPDISABLED=2`，跳过最小化窗口，返回 Z 序最高命中子窗口）。 |
| `src/win32k_syscall.c` | 新增真实编号：`0x1007 NtUserMessageCall(hwnd,msg,wp,lp,resultOut,type)`；`0x1014 NtUserWindowFromPoint(x,y)`；`0x1022 NtUserGetProcessWindowStation()`；`0x1055 GetClipboardSequenceNumber()` 返回静态 0；`0x1058 GetKeyboardLayoutList` 写 HKL `0x04090409` 返回 1；`0x1075 NtUserSetParent` 返回旧父；`0x13b1 NtUserChildWindowFromPointEx`；`0x13fe NtUserGetCursor()` 返回 1；`0x1108 NtUserPaintDesktop` 触发 `win32k_display_composite()` 返回 1；GDI `0x1009 NtGdiGetCharSet` 返回 1。私有桥新增 `0x1F36 SendMessageW(hwnd,msg,wp,lp)`、`0x1F37 WindowFromPoint(POINT packed x\|y<<32)`、`0x1F38 ChildWindowFromPointEx(hwnd, POINT packed, flags)`、`0x1F39 GetSystemMenu` 返回 a1。 |
| `env/build_usermode_desktop.sh` | 注释更正（`arch.S` 已转发 a5/a6）；user32 导出从 60 扩到 72（`GetProcessWindowStation`/`WindowFromPoint`/`ChildWindowFromPointEx`/`SetParent`/`GetCursor`/`GetClipboardSequenceNumber`/`GetKeyboardLayoutList`/`PaintDesktop`/`SendMessageW`/`GetMessageW`/`PeekMessageW`/`GetSystemMenu`）。 |

### 2.4 round23 改造（允许范围内）

| 文件 | 改造内容 |
|---|---|
| `src/win32k_core.c` | 重写/补齐 winsta/desktop/window 核心：容量 128 窗口；`w32k_create_window` 按 `WS_VISIBLE` 初始化 `visible`；`w32k_window_show` 返回旧 visible；`w32k_window_client_rect`；NC hit test（CLOSE 20/MAX 9/MIN 8/CAPTION 2/SYSMENU 3/CLIENT 1）；`w32k_enum_top_windows_z` 升序（底→顶，非 topmost 在前）；`w32k_window_at_point` 逆序命中顶层并递归子窗口；全套 selftest。 |
| `src/win32k_gdi.c` | 重写 GDI：RGN 32/BMP 64/DC 64/PEN 32/BRUSH 32/FONT 16；句柄基址 `0x40100`(RGN)/`0x40200`(DC)/`0x40300`(BMP)/`0x40400`(PEN)/`0x40500`(BRUSH)/`0x40600`(FONT)，步长 4；**大 DIB（bytes ≥ 64KB）改用 `pmm_alloc_pages` 连续物理页并直接当指针用，`gdi_delete_bitmap` 用 `pmm_free_pages` 释放**（共享 `src/mm.c` 的 kmalloc 堆只有 4MiB，放不下第二个 1280×720 窗口表面）；小 DIB 仍走 kmalloc。 |
| `src/win32k_user.c` | 重写 USER 消息/窗口过程/线程队列/焦点/激活/绘制状态/定时器/WM_QUIT；`BeginPaint` 返回客户区坐标并裁剪到客户区。 |
| `src/win32k_gdi_draw.c` | 未改（基线已存在并通过）。 |
| `src/reactos_desktop.c` | **仅新增 opt-in 在线钩子**：`reactos_desktop_syscall()` 开头当 `win32k_syscall_installed()` 为真时转调 `win32k_syscall_dispatch((u32)nr, a1..a6)`；默认关闭以保持旧断言不变，自测末尾才 `win32k_syscall_install(1)` 并保持 installed（这也是 ring3 探针能直接走真实 win32u 编号的前提）。 |
| `env/agent_sources_desktop.txt` | 追加 `win32k_display`、`win32k_input`、`win32k_explorer`、`win32k_syscall`、`desktop_font12`。 |

> 未修改共享文件：`src/syscall.c`、`src/arch.S`、`src/arch.c`、`src/mm.c`、`src/nt10krnl.c`、`src/pe.c`、`src/reactos_port_selftest.c`、`env/build_nt10.sh` 等均未动。

### 2.5 实际修复过的 bug（勿重蹈）

1. `win32k_core.c`：`w32k_window_at_point` 中 `tops[i]` 越界 → 改 `tops[i-1]`；`w32k_enum_top_windows_z` 插入排序方向反了 → 改升序；`w32k_create_window` 原来 `visible=0` 忽略 `WS_VISIBLE` → 按 style 初始化；selftest 中 `show(SW_SHOW)` 返回值改为旧值 1。
2. `win32k_gdi.c`：4MiB 内核堆放不下第二个 1280×720 表面导致 `disp_ensure_surface` 失败、Explorer 全黑 → 大 DIB 改 `pmm_alloc_pages` 物理页；selftest 中 `gdi_select_bitmap(dc,0)` 后要重新选回 bitmap 才能继续画；SetTextColor 返回值断言/hollow brush 测试修正。
3. `win32k_syscall.c`：路由表漏了 `0x108d`（NtGdiRectangle）→ 补进 GDI 路由 switch。
4. selftest 自身断言修正：`win32k_user` 无效 tid 改 99、`w32k_tq_count(1) != 1`、BeginPaint 客户区 192×118；`win32k_input` 最小化按钮坐标 `rx-64-16`、WM_CHAR 计数记 wparam；调试打印已清理。
5. **round25**：`win32k_syscall` selftest 两处自身错误导致 FAIL：① 新建 `WS_VISIBLE` 窗口在 `w32k_user_create_window` 里已 `w32k_window_invalidate` 全屏，初始 `GetUpdateRect` 必为 1（不是 0）→ 在初始断言前加一次 `ValidateRect(0x10c1)`；② 光标 sprite 第 2 行是 `"X.X"`，`(602,502)` 是黑描边不是白色填充，白色在 `(601,502)` → 断言坐标改 601。修复后 `win32k-syscall` PASS。
6. **round25 环境**：工具链在本轮开始时丢失（`clang` 不存在），已执行 `./env/setup_env.sh > logs/setup_env_round25.log 2>&1` 恢复 clang/lld-link/qemu/OVMF/mtools/pefile 等。

---

## 3. 构建与 QEMU 实测结果（round25 最新）

环境：`/usr/bin/clang`、`lld-link`、`qemu-system-x86_64`、`/usr/share/OVMF/OVMF_CODE_4M.fd`、`/usr/bin/llvm-objdump`、`rea`（`/home/user/.npm-global/bin/rea`，Ghidra 12.2 + JDK 25）。缺工具先跑 `./env/setup_env.sh`。

复现命令（在 `nt10/nt10/` 下）：

```bash
./env/build_usermode_desktop.sh > logs/build_usermode_round25.log 2>&1
./env/build_usermode_desktop_r3.sh
./env/build_nt10.sh > logs/build_round25_desktop.log 2>&1
./env/run_qemu_m1.sh > logs/run_round25_desktop_m1.out 2>&1
./src/usermode_desktop/run_win32u_r3.sh > logs/run_round25_r3_user32.out 2>&1
tr -d '\r' < logs/qemu_m1_serial.log | grep -E "win32k-|agent-desktop|kernel selftest|NT10_SELFTEST|QEMU_M1_PASS"
tr -d '\r' < logs/qemu_r3_user32_serial.log | grep -E "WIN32U_R3|PYTHON_ATTEMPT_EXIT|sys-trace.*(10ae|14fc|1022|1058|dc)"
```

round25 最终实测（全部 exit 0）：

```
win32u 1316 exports / 64512B，user32 74 exports / 4096B，gdi32 29 exports / 2560B
  user32 first: ChildWindowFromPointEx last: WindowFromPoint
usermode desktop DLL build OK
built build/usermode_desktop/win32u_r3_test.exe 3072 -> dist/usermode_desktop/r3_user32_test.pak 4192

[win32k-core] winsta/desktop/window + client metrics + show/Z-order + NC hit-test : PASS
[win32k-gdi] region algebra + DIB32/24 + DC fill/BitBlt + pen/brush/font + text/clip : PASS
[win32k-user] class/WndProc + post/get/peek/dispatch + SendMessage + timer + WM_QUIT + per-thread queue/focus/activation/paint : PASS (fail=0)
[win32k-gdi-draw] Bresenham line + rect + ellipse fill/frame + polygon + polyline : PASS (fail=0 first_step=0)
[win32k-display] 1280x720 primary + per-window DIB surfaces + caption/frame/title + Z composite : PASS
[win32k-input] cursor/button routing + caption NC close/minimize + WM_SYSCOMMAND + focus key/char + capture : PASS
[win32k-explorer] Progman wallpaper + topmost taskbar/Start + StartMenu popup (open/close/launch) + Notepad paint/input/minimize/restore/close + task buttons : PASS
[win32k-syscall] real win32u numbers dispatch (Peek/Post/GetDC/BeginPaint/SetWindowText/FindWindowEx/Rectangle/SetPixel/GetPixel) + private bridge 0x1Fxx + unhandled=1 : PASS
[agent-desktop] Win32k USER/GDI display/input/explorer/syscall selftests fail=0, online syscall hook=installed
[result] kernel selftest failures=0 total_ticks=182
NT10_SELFTEST_PASS
NT10_R3_SYSCALL_PASS
QEMU_M1_PASS
```

ring3 user32 探针实测（日志 `logs/qemu_r3_user32_serial.log` / `logs/run_round25_r3_user32.out`）：

```
[compat] python.exe : PE_MAP_OK base=0x180000000 entry=0x180001000 image=0x5000 sections=4 relocs=0 (preferred=0x180000000)
[pack] mapped nt10_user32.dll @0x200000000 image=0x3000 relocs=0
[imports]   nt10_user32.dll [loaded -> nt10_user32.dll] : 4/4 resolved
[imports] python.exe SUMMARY: dlls=1 present=1 missing=0 | funcs=4 resolved=4 missing=0
[result] kernel selftest failures=0 total_ticks=136
[python] init module missing: KernelBase.dll ... python312.dll
[python] entering ORIGINAL bootstrap stub at 0x70030000 (stack rsp=0x7001ff00), then python.exe entry=0x180001000
[sys-trace] nr=0x10ae stage=0
[sys-trace] nr=0x14fc stage=0
[sys-trace] nr=0x14fc stage=0
[sys-trace] nr=0x1022 stage=0
[sys-trace] nr=0x1058 stage=0
[sys-trace] nr=0xdc stage=0
[r3] WIN32U_R3_PASS
[syscall] NtDisplayString (#0xDC) handled: ustr=0x180003000 len=30
[sys-trace] nr=0x2c stage=0
[python] original python.exe called NtTerminateProcess: handle=0xffffffffffffffff exit_status=0, ticks_while_CPL3=0
PYTHON_ATTEMPT_EXIT status=0
R3_USER32_PASS
```

构建产物（round25，`dist/nt10krnl.exe` 1213072B）：

- `dist/nt10krnl.exe` sha256 `b7d0013549573e328e5ccdb6af76292f8ae98718f70c0bea436cc86276eb5f31`
- `dist/usermode_desktop/nt10_win32u.dll` sha256 `678e4996b00fe173cf59a9ddb773c349b24d101c88d344dd927577efa7d923f1`
- `dist/usermode_desktop/nt10_user32.dll` sha256 `60a1c41a5fc6972693f3429aff498ab89504d2343b6ce5b399402cdfca59b629`
- `dist/usermode_desktop/nt10_gdi32.dll` sha256 `336e4ea4f72e8d83a1b61f203668683e365a47ec16a3910bdef65d2aac0f714c`
- `dist/usermode_desktop/r3_user32_test.pak` sha256 `6b022f5ecd4a5217080d71be2905caafa171a60428a4b616d35c24af6d29bb4a`
- `build/usermode_desktop/win32u_r3_test.exe` sha256 `d877c6b52db74343ee2c8df01d3f8a2806982cfa76e945d82f59066d483b7d1f`

（round24 旧内核 sha256 `f853b0c5977639adbd1d4fc07045a926dbc7febcd1ae0cc7e0ab42ee9ca46961` 与旧 DLL 已被 round25 替代；round23 旧内核 `8df099b3cc2bf04d8539cde3c0c1ceb92c72c45020f45b58d78dd1573d55b81c`。）

---

## 4. REA 逆向证据与 Edge 探针结论

### 4.1 原版 win32u（round23 依据）

- `analysis/rea_win32u_analyze.json`（**注意：实际内容是 REA 的 YAML 风格文本，不是标准 JSON**）：`subject.sha256: 0085c18154a0f16d65c52f87e563a2ca6c91db45b7b261c9377d56235920cd27`，`architecture: x86_64`，`segment_count: 8`，`procedure_count: 1319`，`string_count: 1345`；stderr/耗时见 `analysis/rea_win32u_analyze.err`。
- `analysis/win32u_syscall_map.csv`：1316 条真实 win32u syscall 号映射（`0x1000` `NtUserGetThreadState` … `0x1523` `NtUserSetWindowLongPtr`），是 `win32k_syscall.c` 真实编号路由和 `nt10_win32u.dll` stub 生成的同一份依据。原版文件位于 `extract/win10_19045/System32/win32u.dll` 与交接包 `.../rea_original/desktop/`。

### 4.2 round24 Edge 探针实验（`env/make_edge_pak.py` / `env/run_qemu_edge.sh`）

- 在 paks 的 `USER32.dll` 之后加入 `win32u.dll`（`dist/usermode_desktop/nt10_win32u.dll`）与 `GDI32.dll`（`extract/win10_19045/System32/gdi32.dll`），重建 `build/compat/edge_modules.pak`（16208864B，28 modules），运行 `./env/run_qemu_edge.sh > logs/run_round23_edge.out`（串口 `logs/qemu_edge_serial.log`，旧日志备份 `logs/qemu_edge_serial_round22.log`）。
- 结果：USER32 侧 dlls=41 present=41 missing=0、funcs=984 resolved=984 missing=0；win32u.dll 映射 @0x200b00000、GDI32.dll @0x200c00000，GDI32 201/201 解析。**崩溃偏移完全不变**（`msedge_elf` 基址 0x201300000，rip=0x201590b34，即 RVA 0x290b34 的 int3），崩溃前没有任何 `nr=0x1xxx` 真实 win32u 系统调用。结论：**缺 win32u/GDI32 导入不是崩溃原因**（round25 未重跑 Edge 探针，仍以 round24 日志为准）。

### 4.3 `msedge_elf +0x290b34` 根因（REA + 静态反汇编）

样本：`compat/tools/edge/extracted/msedge_elf.dll`，sha256 `d438da1ab7e8509fbfb98d00dc43031a7ccc10832b788303342bb0808723fc74`。

1. `rea decompile compat/tools/edge/extracted/msedge_elf.dll 0x1800eb050 --format json`（rc=0）输出 `analysis/rea_edge_eb050.json`（5375B，`.err` 0B，旧 `analysis/rea_edge_fastfail.json/.err` 为空未产出）：`FUN_1800eb050` 只是转调 `FUN_1800eb080(0,param_1,param_2,0,param_3,param_4,param_5)` 的包装。
2. 崩溃调用链（RVA）：`0xeb050 → 0xeb080 → 0xeb160 → 0xeae70(operator new 式分配) → 0xeae00(调 KERNEL32!VirtualAlloc) → 0x1e1f97/0x1e1e29 → 0x290ac0 → 0x1c31fd → 0x290b20 → int3 @0x290b34`。
3. **关键点**：`0xeae70` 在 `0xeae00` 返回 NULL 后，于 `0xeaea1` 调 `KERNEL32!GetLastError`，`0xeaea7` 用 `xchg dword ptr [rip+0x29ae53], eax` 把它写入 RVA `0x385d00`（BSS dword，运行时为 `8`）；`0x2985a0` 就是 `mov eax,dword ptr [rip+0xed75a]; ret`（读该全局，唯一调用者 `0x290ad5`）。
4. `0x290ac0`：先设 `[rsp+0x2c]=0x41`，拼 `"error"` 字符串，调 `0x2985a0` 得 esi；若 `esi==0x5af`（1455=ERROR_COMMITMENT_LIMIT）跳 `0x1c320f`，否则走 `0x1c31fd`；`0x1c31fd` 判断 `esi==8`（ERROR_NOT_ENOUGH_MEMORY）成立 → `call 0x290b20`；`0x290b20` 设 `code=0x36` 后 `call 0x9c290`（单字节 `ret`）并执行 `int3`，即崩溃点 `0x290b34`。`0x298500`/`0x298520`/`0x2985a0` 均为同一组 OOM 辅助函数。
5. `0xeae00` 对失败处理：`VirtualAlloc` 返回 NULL 后 `0x1e1e29` 再取 LastError，若属于 `{0x5af,0x5b0,0x5b1,0x27b,8}` 则 `call 0x298500`、`Sleep(50)`、`dec r15d` 重试（`r15d=0x19` 即 25 次），最终返回 0 → `0xeb160`/`0xeb080` 再失败 → OOM handler。
6. **syscall 日志对应**：`logs/qemu_edge_serial.log` 在 stage=29 末尾连续出现 **6 条 `[sys-trace] nr=0x18 stage=29`，但没有任何对应的 `[syscall] NtAllocateVirtualMemory ...` 行**，紧接着就是 `NT10_USER_EXCEPTION vector=13 err=0x32 rip=0x201590b34`，栈中可见 `rsi=8`、`"error"` 字符串（`0x202020726f727265`）、返回点 `0x1c320f`、`0xeb079`、`0x1c319f`。
   - 共享 `src/syscall.c` 的 `sys_allocate_virtual_memory` 只在成功或 commit 失败时 `kprintf`；`aligned_size > 0x10000000ULL`（256MB）直接 `return STATUS_NO_MEMORY` **不打印**（L321）；`vmm_user_reserve(hint=0, size)` 只在 `0x50000000..0x5F000000`（240MB）范围内找空位，超出即返回 0（`src/mm.c` L341-371）；`vmm_user_alloc_pages` 也限制 `pages <= 0x10000`（256MB）、用户区上限 `0x5F000000`（L430-463）。
   - 因此高度吻合：Edge/Chromium 初始化申请大块虚拟地址保留（或大块 `VirtualAlloc`）→ NT10 直接返回 `STATUS_NO_MEMORY` → KernelBase 设 LastError=8 → `operator new` 记录 8 → OOM handler 打印 "error" 并走 `int3` fastfail。**实际请求 size 尚未直接打印确认**（需要 `syscall.c` 失败分支加一行参数日志或调高上限后复测；这属于共享内存/系统调用子系统，不在本 Agent 可写范围）。
   - 另：抓到的是 `vector=13 err=0x32` 而不是 `vector=3`，是因为共享 `src/arch.c` 的 IDT 所有向量 `type_attr=0x8E`（DPL0），ring3 执行 `int3` 被门权限拦截成 #GP；这是**次生现象/共享侧缺口**，不是 OOM 触发原因，但后续若 Edge 正常走到用户态断点仍会暴露，需内核侧把 3 号门设为 DPL3。

**建议内核/共享侧修法（本轮未改）**：在 `src/syscall.c`/`src/mm.c` 放开大额 `MEM_RESERVE`（如允许保留区跨 64 位用户 VA、不按 240MB 窗口限制、不要求预留即映射物理页；`MAX_USER_RESV` 128 槽也需视需要扩容），并在 `sys_allocate_virtual_memory` 所有 `return NT_STATUS_NO_MEMORY` 前打印 `base/size/alloc_type/protect/失败点`；修完后再跑 `./env/run_qemu_edge.sh` 观察 Edge 是否继续前进到真实 win32u 调用。

---

## 5. Win32k 私有桥 ABI v1（合并点）

- 调度签名：`u64 win32k_syscall_dispatch(u32 nr, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6)`；入口开关 `win32k_syscall_install(bool)`。
- **共享侧现状已核实（round25 ring3 实测确认）**：
  - `src/arch.S` 的 `nt10_syscall_entry` 已经从用户栈 `0x28(%r11)`/`0x30(%r11)` 读取第 5/6 参数并放到内核 C 栈 `0x28/0x30` 槽，再 `call KiSystemService`；**a5/a6 不再缺失**。
  - `src/syscall.c` `KiSystemService` 开头：`if (nr >= 0x1000 && nr < 0x2000) return reactos_desktop_syscall(nr, a1..a6);`；当 `win32k_syscall_install(1)` 已装时由 `reactos_desktop.c` 的 opt-in 钩子转 `win32k_syscall_dispatch`。round25 ring3 探针已从用户态真正发出 `0x10ae/0x14fc/0x1022/0x1058` 并正确返回（`[sys-trace] nr=...` + `WIN32U_R3_PASS`），证明该路径在 ring3 生效。本 Agent 未改这些共享文件。
- 真实 win32u 编号 `0x1000..0x1523` 覆盖常用 USER/GDI 调用（Peek/GetMessage/PostMessage/MessageCall/DispatchMessage/TranslateMessage/WaitMessage、GetDC/GetWindowDC/BeginPaint/EndPaint/ShowWindow/DestroyWindow/SetWindowPos/MoveWindow/SetFocus/SetActiveWindow/GetForegroundWindow/SetCapture/SetTimer/GetKeyState/GetAsyncKeyState/GetCursorInfo/SendInput/SystemParametersInfo/FindWindowEx/GetWindowText/GetClassName/GetAncestor/SetWindowLong/桌面相关 SetWindowText/SetParent/WindowFromPoint/ChildWindowFromPointEx/PaintDesktop/GetProcessWindowStation/GetCursor/GetClipboardSequenceNumber/GetKeyboardLayoutList/**GetSystemMenu 0x1060/GetDoubleClickTime 0x10ae/GetUpdateRect 0x1053**、GDI Rectangle/CreateSolidBrush/CreatePen/CreateCompatibleDC/CreateCompatibleBitmap/CreateBitmap/CreateDIBSection/DeleteObject/BitBlt/SetPixel/GetPixel/Rectangle/GetCharSet …）；未列出的真实编号返回 `STATUS_NOT_IMPLEMENTED` 并计入 `unhandled_count()`。
- **私有 GDI 桥 `0x1F00..0x1F1F`**：`0x1F00 SetTextColor`、`0x1F01 SetBkColor`、`0x1F02 SetBkMode`、`0x1F03 SetTextAlign`、`0x1F04 CreateFont`、`0x1F05 GetStockObject`、`0x1F06 SelectObject`、`0x1F08 ExtTextOutW`、`0x1F09 GetTextExtentWide`、`0x1F0A GetTextMetrics`、`0x1F0B SetClipRect`、`0x1F0C ResetClip`、`0x1F0D GetPixel`、`0x1F10 BitBlt`（打包参数）。
- **私有 USER 桥 `0x1F20..0x1F39`**：`0x1F20 GetWindowRect`、0x1F21 GetClientRect、0x1F22 SetWindowTextW、0x1F23 GetWindowTextW、0x1F24 GetClassNameW、0x1F25 IsWindow、0x1F26 GetWindowThreadProcessId、0x1F27 GetCursorPos、0x1F28 GetCapture、0x1F29 ReleaseCapture、0x1F2A GetFocus、0x1F2B GetActiveWindow、0x1F2C GetDesktopWindow、0x1F2D GetShellWindow、0x1F2E SetWindowPosEx、0x1F2F EnableWindow、0x1F30 IsWindowVisible、0x1F31 UpdateWindow、0x1F32 GetWindowLongPtr、0x1F34 GetWindowTextLengthW、0x1F36 SendMessageW、0x1F37 WindowFromPoint（packed x|y<<32）、0x1F38 ChildWindowFromPointEx（packed POINT + flags）、**0x1F39 GetSystemMenu**。
- **已知缺口**：
  1. 桥 v1 直接解引用用户指针，**尚未做 ProbeForRead/ProbeForWrite 用户地址校验**（内核自测直接调 dispatch；round25 ring3 探针只用了小 `.data` 与栈指针，未覆盖恶意/越界指针）。
  2. 未实现的真实 win32u 编号返回 `STATUS_NOT_IMPLEMENTED`；显示配置类（如 0x1404）未实现（selftest 验证 unhandled 计数 +1）。
  3. `win32k_syscall.c` 只覆盖桌面常用子集，不是全部 1316 个 win32u API；round25 已让 `nt10_user32.dll` 的 4 个导出在 ring3 实测跑通，但**窗口创建/消息循环/绘制/GetUpdateRect/ShowCursor 光标可见性**仍只在内核 selftest 中验证，尚未由 ring3 进程走完整窗口流程。

---

## 6. 用户态 DLL 交付物与 ring3 探针（round25 最新）

`./env/build_usermode_desktop.sh` 已执行成功（`usermode desktop DLL build OK`），产物在 `dist/usermode_desktop/`（同时生成 `.lib`）：

| 文件 | 导出数 | 大小 | 说明 |
|---|---|---|---|
| `nt10_win32u.dll` | 1316 | 64512 bytes | 每个导出为机器码 `49 89 ca b8 <nr32> 00 00 00 0f 05 c3`（`mov %rcx,%r10; mov $nr,%eax; syscall; ret`），导出名与编号来自 `analysis/win32u_syscall_map.csv`；PE32+ x64。 |
| `nt10_user32.dll` | 74 | 4096 bytes | bridge v1 子集，直接 syscall 到真实 win32u 编号或私有 `0x1Fxx`；round25 新增 `GetDoubleClickTime`(0x10ae)、`GetUpdateRect`(0x1053)，首导出 `ChildWindowFromPointEx`、末导出 `WindowFromPoint`。 |
| `nt10_gdi32.dll` | 29 | 2560 bytes | bridge v1 子集（BitBlt..SetTextColor），首 `BitBlt`、末 `SetTextColor`。 |
| `r3_user32_test.pak` | 1 模块 | 4192 bytes | NT10PK01 包，仅含 `nt10_user32.dll`，供 ring3 探针作为 `\compat\modules.pak` 加载。 |

三份 DLL 均已用 pefile 校验 PE32+ 结构与导出名/数量；round25 新增 ring3 探针：`build/usermode_desktop/win32u_r3_test.exe`（3072B，链接 `nt10_user32.lib`，基址 0x180000000）被 UEFI/内核启动链当作 `\compat\python.exe` 映射并绑定导入（`python.exe SUMMARY: dlls=1 present=1 missing=0 | funcs=4 resolved=4 missing=0`），ring3 执行 `nt10_user32.dll` 导出经真实 `0x1xxx` 系统调用返回正确结果并打印 `WIN32U_R3_PASS`。**边界**：仍只有 `nt10_user32.dll` 在 ring3 被真正执行；`nt10_win32u.dll` 只做过映射/导出校验（未由探针导入执行），`nt10_gdi32.dll` 未在 ring3 执行；尚无 ring3 窗口/消息/绘制端到端。

---

## 7. 未完成 / 诚实边界（下一轮优先）

1. **ring3 端到端仅完成第一阶段**：已证明 `nt10_user32.dll` 的 4 个无窗口 API 在 ring3 + 真实 win32u 编号跑通；仍未从 ring3 创建窗口/注册类/消息循环/BeginPaint/GDI 绘制，也未让 `nt10_win32u.dll`/`nt10_gdi32.dll` 由 ring3 导入执行。下一轮应扩展 `win32u_r3_test.S`：通过 `nt10_user32.dll`/`nt10_gdi32.dll` 导入 `FindWindowExW`/`GetWindowTextLengthW`/`GetDC`/`GetUpdateRect`/`Rectangle` 等，或经 NtUser 编号创建窗口并泵消息。
2. **Edge 探针根因已定位但卡在共享内存上限**：`msedge_elf +0x290b34` 是 OOM fastfail（见 4.3），触发点指向 `src/syscall.c` 的 256MB 上限与 `src/mm.c` 的 240MB 用户保留窗口；round25 未重跑 Edge，需内核/共享侧放开大额 `MEM_RESERVE` 并加失败日志后复测；**本 Agent 按边界未改这两个共享文件**。另外 `src/arch.c` IDT 全 DPL0 会让 ring3 `int3` 变成 vector=13（次生问题），也需内核侧处理。
3. **Win32k 仍属软件级/子集实现**：没有真实内核态到用户态桌面窗口管理器进程（winsta 服务）的完整架构；未实现完整 Win10 win32u 全部 1316 个调用；显示为 CPU 软件合成、无真实显示驱动/GPU；光标为 12×19 固定箭头 sprite（非系统 `.cur` 资源、无热点/删除/动态加载）；Explorer 为内核内嵌外壳，不是独立 `explorer.exe` 进程。
4. **未做任何 git 提交/推送**（按规则对外写操作需用户明确批准；工作区修改均在本职责文件范围内；`analysis/rea_*`、`logs/`、`dist/usermode_desktop/` 等为本轮新增/生成；工作区存在未跟踪的 `nt10/compat`、`nt10/extract` 目录，非本轮创建，勿误删）。

---

## 8. 复现/回归清单（接手先做）

```bash
cd /home/user/Doubao/chats/38463205363599362/nt10/nt10
[ -x /usr/bin/clang ] || ./env/setup_env.sh
./env/build_usermode_desktop.sh > logs/build_usermode_round25.log 2>&1
./env/build_usermode_desktop_r3.sh
./env/build_nt10.sh > logs/build_round25_desktop.log 2>&1 && ./env/run_qemu_m1.sh > logs/run_round25_desktop_m1.out 2>&1; echo $?
tr -d '\r' < logs/qemu_m1_serial.log | grep -E "win32k-|agent-desktop|kernel selftest|NT10_SELFTEST|QEMU_M1_PASS"
sha256sum dist/nt10krnl.exe   # 期望 b7d0013549573e328e5ccdb6af76292f8ae98718f70c0bea436cc86276eb5f31（round25）
./src/usermode_desktop/run_win32u_r3.sh > logs/run_round25_r3_user32.out 2>&1; echo $?   # 期望 0 + R3_USER32_PASS
./env/make_edge_pak.py && ./env/run_qemu_edge.sh > logs/run_round23_edge.out 2>&1   # Edge 探针，见 4.3（round25 未重跑）
```

接手优先顺序建议：
1. 先向用户确认是否授权 git 提交/推送；
2. 读本文件与 `HANDOFF_AGENT_DESKTOP_USER_CN.md`（round22 原交接），确认共享侧 `src/syscall.c`/`src/mm.c` 大额虚拟内存保留修复与 `src/arch.c` IDT DPL 修复（属内核/共享范围）；
3. 扩展 ring3 端到端：让测试进程导入 `nt10_user32.dll`/`nt10_gdi32.dll`，真实发出更多 `0x1xxx` syscall（创建窗口/消息循环/BeginPaint/GDI 绘制/GetUpdateRect/ShowCursor/GetSystemMenu），同时把 `nt10_win32u.dll` 的 stub 也纳入 ring3 调用；
4. 继续用 REA 对原版 `win32kfull.sys`/`user32.dll`/`gdi32.dll` 真实函数补全未实现 win32u 编号与 GDI/字体/光标资源能力；
5. 共享内存上限放开后重跑 Edge 探针，看是否越过 OOM 进入真实 win32u 调用链。
