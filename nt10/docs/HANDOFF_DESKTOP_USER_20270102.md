# NT10 桌面 / 部分用户态 交接文档（2027-01-02，round29 最终）

> 接手对象：Agent-DesktopUser（桌面与部分用户态、Win32k USER/GDI 方向）
> 仓库：`/home/user/Doubao/chats/38463205363599362/nt10`（分支 `cyril-nt10`，本轮在 `nt10/nt10/` 工作）
> 原则：保留自研 NT10 私有 PE10 内核，**严禁 Wine / 任何兼容层 / ReactOS 整包替换**；只定向参考 ReactOS 源码并按 NT10 ABI 改造；不越界修改共享文件或他人文件。
> 本轮 round29 已按用户“做完之后提交github”的明确授权提交并推送 GitHub `Cyril-caibao/cyril-nt10` 的 `cyril-nt10` 分支（提交信息：`NT10 desktop round29: Win10 RTM 24-bit LZSS hero wallpaper, 16x16 Start glyph, Win32k/GDI/USER compat APIs`，最终 SHA 见 `git log -1`）。本文件最前面的 round29 是最终状态，后面的 round28/27/26… 为历史留档。

---

## 0. round29 本轮增量（最终交付，2027-01-02）

用户对 round28 的反馈：① Windows 开始图标仍不像原版 Win10；② 壁纸与原版还有细微差距；③ 不但桌面，其他软件兼容方面也要逐步完善；④ 本轮工作满 40 分钟、持续打磨；⑤ 做完提交 GitHub。round29 全部落地并回归：

### 0.1 壁纸原版化 + 24-bit 无损嵌入（解决内核 4MiB loader 限制）

- 旧 round28 壁纸是 46KB 的 1920×1080 压缩图，再转 RGB565（丢色）；本轮从官方归档取得 Windows 10 RTM (OLD) hero 4K 原图 `assets/win10_img0_old_4k.jpg`（3840×2160，692,503 B，sha256 `f557b32e251e8726737edb88369c5d541bf2f102f657fdadd39b316837849124`），覆盖为 `assets/win10_wallpaper_src.jpg`（旧图备份 `assets/win10_wallpaper_src_round28.jpg`），用 Pillow LANCZOS 生成基准 `assets/win10_wallpaper_round29_1280x720.png`（1280×720，752KB）。
- 壁纸改为**真实 24-bit RGB**（不再 RGB565 量化）：原始 1280×720×3 = 2,764,800 B，经 `env/gen_wallpaper_round29.py` 无损 LZSS 压缩（4096 字节窗口、匹配长度 3..18、控制字节 LSB-first 8 token、backref 为 16-bit `((len-3)<<12)|(offset-1)`）得到 1,561,109 B（56.5%），脚本内已做解压回环逐字节校验；生成 `src/desktop_wallpaper_win10.c`（`nt10_win10_wallpaper_lz[]`/`_lz_len`/`_raw_len`）。
- `src/win32k_display.c` 启动首次使用时 `disp_wp_decode()` 解压到静态 BSS `g_wp_rgb[1280*720*3]`，`win32k_display_wallpaper_pixel()` 返回 `(r<<16)|(g<<8)|b`，`disp_init_wallpaper()` 直接把 24-bit 像素复制到 32bpp DIB 壁纸缓存；合成主表面像素与基准 PNG 在未被图标/窗口遮挡区域逐字节一致（本轮核对了 250×650 区域，仅 Recycle Bin 图标区域自然有差异）。
- 这样 `dist/nt10krnl.exe` 从 4,935,824 B 降到 **2,811,024 B**，满足 UEFI loader 的 `<4 MiB` 限制（round29 第一次构建 4.94MB 时 QEMU 报 `loader: kernel file > 4 MiB`，已解决）。
- 顺带按 Win10 22H2 参考图把任务栏搜索框改成原版浅色样式：白底 `0xffffff` + `0x0078d7` 蓝边 + 灰色放大镜/占位文字 `0x6b6b6b`/`0x404040`（外观对照 `assets/ref_win10_desktop_baike.png`、`assets/ref_win10_desktop_kdacg.png`）。

### 0.2 Windows 10 开始图标按原版重画为 16×16

- 重新量测 100% 参考图 `assets/ref_win10_desktop_baike.png`（40px 任务栏）：原版 glyph 实际为 x16..31、y12..27 的 **16×16px 纯白 `#ffffff`** 四窗格，左列宽约 6px、右列约 9px，中缝约 1.25px；左列高约 14px（上下各收缩 1px），右列满 16px，横缝约 1.25px；上下外缘向右张开；参考 `assets/ref_win10_desktop_kdacg.png`（150%）交叉核对。
- `src/win32k_explorer.c` 的 `ex_draw_win10_start_logo()` 按上述几何重写：16×16 墨迹盒、8×8 定点超采样抗锯齿、左列 6.25px/右列 8.75px、竖缝 6.25..7.25px、横缝局部高度 44%..54%、右列高 16px/左列高 14px，前景纯白，在 48×40 Start 按钮内居中（x16..31, y12..27）；`ex_startbutton_proc` 仍按是否打开 Start 菜单切 `0x1f1f1f`/`0x333333` 背景。
- 像素级核对：新截图 Start glyph 的 ASCII 掩码与原版参考一致（左 6 列 + 1 列缝 + 右 9 列、右列上下各多 1 行、右缘斜角）；截图见 `artifacts/nt10_desktop_round29b_1.png`/`_2.png`/`_3.png`。

### 0.3 从底层补 Win32/GDI/USER 兼容 API（无任何兼容层、无桩）

- **REA 反汇编原版**（串行执行，证据在 `analysis/`）：
  - `analysis/rea_round29_win32kbase_NtGdiGetDeviceCaps.json`：`NtGdiGetDeviceCaps` 仅尾调 `GreGetDeviceCaps`；
  - `analysis/rea_round29_win32kbase_GreGetDeviceCaps.json`：转发到内部 `FUN_1c00cf804`；
  - `analysis/rea_round29_win32kbase_DispCapsImpl.json`：完整 `GetDeviceCaps` switch 语义与常量；
  - `analysis/rea_round29_win32kfull_NtGdiExtTextOutW.json`：内部 9 参包装，param5 为 16B RECT*、param6 宽字符串、param7 count、param8 `lpDx`；
  - `analysis/rea_round29_user32_GetSystemMetrics.json`：成功（7KB 反编译结果）；`analysis/rea_round29_user32_LoadCursorW.json`：REA 两次返回 cancelled（上游分析服务取消，非成功证据），该函数按 Win32 语义与 NT10 实际状态实现，已在文档诚实标注。
- **`src/win32k_syscall.c`**：
  - 新增 `ws_gdi_get_device_caps()` 与 `case 0x12b3`（先 `gdi_dc_get_bitmap()` 校验 DC）：返回与 NT10 1280×720 桌面一致的真实能力值——HORZRES/VERTRES 1280/720、DESKTOPHORZRES/DESKTOPVERTRES 1280/720、BITSPIXEL 32、PLANES 1、HORZSIZE 339/VERTSIZE 191、LOGPIXELS 96/96、NUMCOLORS -1、NUMPENS -1、NUMFONTS 2、CURVECAPS 0x1ff、LINECAPS 0xfe、POLYGONALCAPS 0xff、TEXTCAPS 0x5800、CLIPCAPS 1、RASTERCAPS 1、ASPECT 1/1/1、NUMRESERVED 20、COLORRES 24、PHYSICALWIDTH/HEIGHT 1280/720、SCALING 1/1、VREFRESH 60、DRIVERVERSION 0x000a0000、TECHNOLOGY 1，未知索引 0，无效 DC 返回 0；
  - 新增 `case 0x1F3D` 接收 8 参 ExtTextOutW 的 56B 描述符（+0 hdc、+8 x、+12 y、+16 opts、+24 rect*、+32 wide*、+40 count、+48 lpDx），解包后调用真实 `gdi_dc_ext_text_out()`；同时把 `0x1F08` 从简化 text_out 升级为带 opts 的 `gdi_dc_ext_text_out()`；`0x1F3D` 已加入 GDI 路由 switch（此前落到 USER 路由会 NOT_IMPLEMENTED）。
- **新增 `src/usermode_desktop/gdi32_extra.c`**：`TextOutW`、`ExtTextOutW` 通过 `0x1F3D` 描述符调用（规避 NT10 syscall ABI 仅 6 个寄存器参数的限制）；`GetTextExtentPoint32W` 调用 `0x1F09` 并返回正确 BOOL=1（旧 stub 返回宽度）；`env/build_usermode_desktop.sh` 去掉旧 stub 并给 gdi32 链接 `user32_syscall_asm.obj`。
- **`src/usermode_desktop/user32_extra.c`** 新增：`GetSystemMetrics`（SM_CXSCREEN/YSCREEN 1280/720、SM_CYCAPTION 31、SM_CXBORDER 1、SM_CXSMICON/CYSMICON 16、SM_CMONITORS 1、SM_MOUSEWHEELPRESENT 1、SM_CXVIRTUALSCREEN/CYVIRTUALSCREEN 1280/720 等，未知索引 0）、`LoadCursorW`/`LoadIconW`（stock ID → 稳定非零伪句柄 `0x70000000|id` / `0x71000000|id`，NULL 返回 0，命名资源回退默认箭头/图标）、`FillRect`（0x1F06 切 brush + 0x1059 PatBlt + 还原）、`DrawTextW`（真实排版：单行/DT_WORDBREAK 多行换行、左/中/右、顶/垂直居中/底、DT_CALCRECT，内部调用 0x1F09/0x1F08）、`GetWindowLongW`/`SetWindowLongW` 转发 Ptr 版本。
- **ring3 探针扩展** `src/usermode_desktop/win32u_r3_test.c` 第 9 组（fail codes 100–152，共 50+ 断言）：`GetDeviceCaps` 22 项（含水平/垂直分辨率、bpp、planes、LOGPIXELS、caps、NUMCOLORS/COLORRES、PHYSICALWIDTH/HEIGHT、VREFRESH、无效 DC=0）、`GetSystemMetrics`、`LoadCursorW`/`LoadIconW`、`CreateCompatibleDC`/`CreateCompatibleBitmap`、`FillRect` 白色填充、`TextOutW` 红字像素、`GetTextExtentPoint32W`、`ExtTextOutW(ETO_OPAQUE)` 绿底蓝字、`DrawTextW` CALCRECT/居中/DT_WORDBREAK。全部通过（`WIN32U_R3_PASS`，无 fail code）。
- 构建后的用户态 DLL：`nt10_win32u.dll` 64,512 B / 1316 exports；`nt10_user32.dll` 12,288 B / 90 exports；`nt10_gdi32.dll` 3,072 B / 31 exports（均 `dist/usermode_desktop/`）。

### 0.4 本轮构建与回归结果（最终版）

| 项 | 结果 |
|---|---|
| `./env/build_usermode_desktop.sh` | rc=0；`logs/build_usermode_round29.log`；三份 DLL 如上 |
| `./env/build_nt10.sh` | rc=0；`logs/build_round29_f.log`；33 节、exports 3332 names、reloc 10078→10270 blocks 63/67、exception 1621；`dist/nt10krnl.exe` 2,811,024 B sha256 `d6aff20e3d6bb8f0a41dfc53b8321c19759e7221d6d8aabd2c7c883c61a585f1`；`BOOTX64.EFI` `f9f76286…`；`nt10krnl-esp.img` `280de51b…` |
| `./env/run_qemu_m1.sh` | `QEMU_M1_PASS`（`NT10_R3_SYSCALL_PASS` + `NT10_SELFTEST_PASS`，`logs/run_round29_m1_c.out`） |
| `./src/usermode_desktop/run_win32u_r3.sh` | `R3_USER32_PASS`（kernel selftest failures=0；`WIN32U_R3_PASS`；`PYTHON_ATTEMPT_EXIT status=0`；`logs/run_round29_r3_c.out`/`logs/qemu_r3_user32_serial.log`）。注：曾有一次 r3 运行在共享 `reactos-port Ke DPC/timer queue` 50ms 定时用例偶发 FAIL（时序抖动，非桌面文件），同内核重跑即 PASS；未改共享文件。 |
| `./src/usermode_desktop/run_desktop_shot.sh` | `DESKTOP_SHOT_PASS`（`logs/run_round29_shot_b.out`/`logs/qemu_desktop_shot_serial.log`，kernel selftest failures=0，3 幅 1280×720 快照） |
| 截图 | `artifacts/nt10_desktop_round29b_1.png`（桌面+Notepad，hero 壁纸/新 16×16 Start 图标/白搜索框）、`_2.png`（Start 菜单）、`_3.png`（File Explorer）；sha256 分别 `451e6a97…`、`91eeed11…`、`03c6314c…` |
| 新壁纸验证 | `src/desktop_wallpaper_win10.c` 生成源 7.5MB；内核最终 2.81MB < 4MiB；截图中未遮挡壁纸区域与 `assets/win10_wallpaper_round29_1280x720.png` 逐像素一致 |

### 0.5 本轮诚实边界 / 下一轮建议

- 视觉：桌面壁纸/Start 图标/搜索框已按原版参考校正；仍无真实 Segoe UI TTF/ClearType（仍为 16×16 点阵字体）、Start 磁贴图标为简化矢量、File Explorer 为演示列表、无 Acrylic/动画；窗口标题栏尺寸/按钮布局已对齐 Win10 浅色 31px/46px，但字体与非客户区按下态仍未像素级还原。
- 兼容性：新增 API 均走内核真实 GDI/USER 路径、无兼容层、无假桩；`LoadCursorW` 命名资源解析、真实光标位图/图标资源加载、`MessageBoxW`/`GetSysColor` 等仍未实现；`GetDeviceCaps` 值来自 REA 常量与 NT10 实际窗面参数匹配，个别 caps 位（如 TEXTCAPS）是按当前点阵 GDI 能力填的，下一轮继续对照 `DispCapsImpl` 收紧。
- 工具链：本轮环境曾两次重启导致 `/usr` 下 clang/lld/qemu/mtools/ovmf 丢失并一度构建中断；已用 `sudo` 将 `/etc/apt/sources.list` 切到 `https://mirrors.aliyun.com/ubuntu` 重装 `clang lld mingw-w64 qemu-system-x86 qemu-utils mtools dosfstools ovmf osslsigncode` 后完成全部构建与回归（重装包不随工作区持久化，接手若遇到命令缺失按同一方式重装即可）。
- Git：本轮改动已按授权提交并推送 GitHub（分支 `cyril-nt10` 最新提交，提交信息见上，最终 SHA 见 `git log -1`）；`nt10/compat`、`nt10/extract` 为外部 symlink 未跟踪；`dist/*.img` 按 `.gitignore` 不提交。

---

## 1. 本轮结论（round28：按 Win10 22H2 视觉重做桌面与窗口）

round27 的旧视觉（自定义深蓝渐变 + 大字 NT10 壁纸、40px 纯黑任务栏、蓝底 Start 文字按钮、28px 蓝标题栏白字 + 4px 边框 Notepad）被用户否决，认为“和原版 Windows 10 桌面差距有亿点点大，而且窗口也和 Windows 10 不一样”。**round28 按用户要求对照 ReactOS 源码并参考原版 Windows 10 22H2 桌面/窗口外观完成视觉重做，重新构建、跑完回归并导出三幅真实桌面截图。**

1. **真实 Win10 默认壁纸**：下载 1920×1080 Win10 默认发光窗徽标壁纸，Pillow LANCZOS 缩到 1280×720，转 RGB565 嵌入新文件 `src/desktop_wallpaper_win10.c`（`nt10_win10_wallpaper_rgb565[1280*720]`）；`win32k_display.c` 启动时展开为 32bpp DIB 壁纸缓存，`win32k_display_composite()` 用它铺底；Progman 直接用 `win32k_display_paint_wallpaper_dc()` 绘制；Recycle Bin 图标与文字阴影标签重新绘制（修掉旧的硬编码坐标偏移）。
2. **窗口标题栏/边框全面改成 Win10 22H2 浅色样式**（`win32k_display.c`）：1px 可见外框、标题总高 31px（含顶部 1px 边框，标题区 30px）、46px 宽标题按钮、白色标题栏、活动边框 `0x0078d7`、非活动边框 `0x00a6a6a6`、活动标题黑字/非活动灰字 `0x006d6d6d`；应用图标（Notepad/文件夹/终端/设置齿轮/默认）、细线最小化/最大化/还原/关闭 X、标题按钮悬停浅灰、关闭按钮悬停红底 `0xe81123`。NC metrics 在 `win32k_core.c` 从 `4/28/32` 改为 `1/31/46`，selftest 的客户区/命中点全部同步为 `(21,61,1299,749)` 等新几何。
3. **按 ReactOS `nonclient.c` 对齐标题按钮布局与命中**：`UserDrawCaptionBar` / `UserDrawCaptionButton` 的按钮顺序是从右到左 Close、Maximize、Minimize（tool window 不画 min/max），`GetNCHitEx` 先判断 caption 按钮条再判断 caption/client；NT10 的 `disp_paint_frame` 与 `w32k_window_hit_test` 按这个顺序和 Win10 46px 宽度实现，并在源码注释标明 ReactOS 参考位置。
4. **按 Win10 22H2 重写内核内 Explorer 外壳**（`win32k_explorer.c`，约 1200 行）：
   - **任务栏**：高 40、`EX_TASKBAR_Y 680`、底色 `0x1f1f1f`；Start 按钮 48×40（白色四格 Windows logo，打开/悬停 `0x333333`）；搜索框 `(52,4,228,32)` 底色 `0x303030`/边框 `0x555555` + 放大镜 + “Type here to search”；Task View 重叠框；4 个固定图标 Edge 蓝圆白 e / File Explorer 文件夹 / Microsoft Store 购物袋 / Mail 信封；托盘向上 chevron、网络地球、音量喇叭、ENG、两行时钟（12 小时制 `9:00 AM` + `1/2/2027`，右对齐锚点 x=1256）与通知气泡。
   - **任务按钮**：`EX_TASK_BTN_X0 468`、步进 152、宽 148、高 36（y=682）；活动底色 `0x3c3c3c` + 底部 2px `0x76b9ed` 高亮线，非活动 `0x2a2a2a`，16×16 图标 + 标题；任务按钮在前后台切换/最小化状态变化时自动重绘（本轮修掉了两个任务按钮同时显示活动蓝线的问题）。
   - **Start 菜单**：`(0,80,560,600)`，底色 `0x242424`，左侧栏 48px `0x1b1b1b`（汉堡菜单、用户/文档/图片/设置/电源图标），应用列表列 x=48..232，磁贴区 x=232..560 底色 `0x191919`、外框 `0x434343`。应用列表 Recently added 四项（File Explorer/Settings/Terminal/Notepad）+ All apps 12 项；磁贴三列 84×84：Life at a glance（Edge/Mail/Calendar、File Explorer/Settings/Notepad、Store/Photos/Calculator）、Play（Xbox/Groove Music/Movies & TV）、Explore（Weather/OneNote/Paint 3D），磁贴图标改为矢量绘制（Edge e、信封、Calendar 31、文件夹、齿轮、Notepad、购物袋、照片画框+山、计算器、交叉 X、音乐音符、播放三角、太阳、N、P），不再是旧 round28b 的字符占位。
   - **Notepad**：窗口 `(260,100,640×480)`，客户区 638×448 白底；菜单栏 File/Edit/Format/View/Help + 分隔线；编辑区 20px 行距、末行行尾真实竖线光标；17px 竖直滚动条；24px 状态栏 `Ln 1, Col 1`、`100%`、`Windows (CRLF)`、`UTF-8`；WM_CHAR 支持退格/回车/可打印字符；演示 4 行约 70–75 字符长文本。
   - **File Explorer** `(180,110,720×480)`：浅色 Ribbon 标签 File/Home/Share/View、地址栏 `> This PC > Local Disk (C:)`、左侧导航 Quick access/Desktop/Downloads/Documents/This PC/Network、文件列表 Local Disk (C:)/System Reserved/Users/Windows。
   - **Settings** `(220,130,640×440)`：白/浅灰侧栏 + Display 信息；**Terminal** `(240,140,660×420)`：深底 `0x0c0c0c`（保持旧 selftest 像素期望）。
5. **修掉 GDI 右对齐真 bug**（`src/win32k_gdi.c`）：`if (g_dc[di].text_align & TA_CENTER)` 原先会让 `TA_RIGHT(2)` 也命中 `TA_CENTER(6)`，导致任务栏时钟/Notepad 状态栏被右边缘裁掉；改为 `(text_align & TA_CENTER) == TA_CENTER` 后右对齐文字完整显示。
6. **截图展示链路扩展为三幅**：`explorer_showcase(3)` 新增 File Explorer 场景（先最小化 Notepad 再打开 File Explorer，任务栏正确显示 Notepad 非活动、File Explorer 活动）；`desktop_shot.c` 循环 1..3 导出三幅 1280×720 主表面快照；`snap_to_png.py` 解码为 3 张 PNG。最终截图：`artifacts/nt10_desktop_round28f_1.png`、`_2.png`、`_3.png`。
7. **回归全部 PASS**：内核构建、M1 selftest、用户态 DLL 构建、ring3 win32u/WindowProc 回归、桌面截图 QEMU 全部通过（数据见第 4 节）。

---

## 2. round28 新增/修改文件

| 文件 | 本轮内容 |
|---|---|
| `assets/win10_wallpaper_src.jpg` | 下载的原版 Win10 默认壁纸原图（1920×1080）。 |
| `assets/win10_wallpaper_1280x720.png`、`assets/win10_wallpaper_640_nearest.png` | 缩放预览/核对用壁纸资产。 |
| `assets/ref_notepad.png` | Win10 Notepad 参考截图（309×232），用于量测标题栏约 30px、1px 蓝框、菜单栏约 21px。 |
| `src/desktop_wallpaper_win10.c` | 新文件，嵌入 `nt10_win10_wallpaper_rgb565[1280*720]` RGB565 壁纸数组（约 6.3MB）；已加入 `env/agent_sources_desktop.txt`。 |
| `env/agent_sources_desktop.txt` | 加入 `desktop_wallpaper_win10` 编译源。 |
| `src/win32k_display.c` | 壁纸 32bpp DIB 缓存/合成、`win32k_display_wallpaper_pixel()`、`win32k_display_paint_wallpaper_dc()`；`disp_paint_frame` 重写为 Win10 浅色标题栏/1px 边框/31px 标题/46px 按钮/矢量图标与按钮 glyph/悬停色/关闭红底；新增 `disp_draw_icon`、`disp_point_in_screen_rect`；selftest 改为断言壁纸像素/白标题/灰标题文字/灰非活动边框。 |
| `src/win32k_core.c` | NC metrics 改为 `W32K_NC_BORDER 1 / W32K_NC_CAPTION 31 / W32K_BTN_W 46`；selftest 客户区坐标、客户区尺寸、屏幕到客户区、按钮命中点同步更新；`w32k_window_hit_test` 补 ReactOS 顺序注释。 |
| `src/win32k_gdi.c` | 修 `TA_CENTER` 位判断错误（`TA_RIGHT` 误命中居中）导致右对齐文字被裁切。 |
| `src/win32k_input.c`、`src/win32k_user.c`、`src/win32k_syscall.c` | selftest 适配 Win10 46×30 标题按钮/198 宽客户区/子窗口新坐标/隐藏游标后壁纸像素比较；`win32k_syscall.c` 新增 `win32k_display_wallpaper_pixel` extern 引用。 |
| `src/win32k_explorer.c` | 全量重写为 Win10 22H2 桌面/任务栏/Start 菜单/Notepad/File Explorer/Settings/Terminal；`explorer_init` 更新几何；`explorer_click_start` 点击 `(24,700)`，`explorer_click_task_slot` 用任务按钮几何；`explorer_showcase` 支持 mode 1/2/3（mode3 最小化 Notepad 后开 File Explorer）；`explorer_refresh` 在前台/最小化状态变化时让任务按钮失效重绘；`win32k_explorer_selftest` 全部按新几何/颜色/壁纸断言重写。 |
| `src/usermode_desktop/desktop_shot.c` | 截图探针从两幅（mode 1..2）扩展为三幅（mode 1..3），提示串口文案同步。 |
| `docs/HANDOFF_DESKTOP_USER_20270102.md` | 本文件，更新为 round28 中文交接。 |
| `artifacts/nt10_desktop_round28f_1.png` / `_2.png` / `_3.png` | 最终三幅 1280×720 QEMU 实际桌面截图（见 4.3）。 |
| `logs/build_round28_h.log`、`logs/run_round28_m1_h.out`、`logs/build_usermode_round28.log`、`logs/build_usermode_r3_round28.log`、`logs/run_round28_r3_user32_final.out`、`logs/run_round28_desktop_shot_h.out`、`logs/qemu_desktop_shot_serial.log`、`logs/qemu_m1_serial.log`、`logs/qemu_r3_user32_serial.log` | round28 最终构建/回归/截图日志。 |

> 仍在工作区未提交的 round27 文件（`src/win32k_user.c` 的 DefWindowProc 对齐、`src/usermode_desktop/user32_extra.c`/`user32_syscall_asm.S`、`env/build_usermode_desktop*.sh`、`src/usermode_desktop/win32u_r3_test.c`、`analysis/rea_round27_*` 等）与 round28 改动是叠加关系，提交时需一起处理；round27 旧截图 `artifacts/nt10_desktop_round27_*.png`、round28a/b/c/d/e 中间截图保留在本地作对比，不作为最终交付。
>
> 未修改共享/他人文件：`src/syscall.c`、`src/ntapi.c`、`src/mm.c`、`src/nt10krnl.c`、`src/nt10.h`、`compat_abi.h`、`src/ps.c`、`src/sched.c`、`src/arch.c`、`src/arch.S`、`src/pe.c`、`src/reactos_port_selftest.c`、`src/reactos_lwip.c`、`src/lwip/**`、`src/reactos_afd.c`、`src/reactos_iomgr.c`、`src/reactos_io_file.c`、`src/reactos_ramfs.c`、`src/reactos_registry.c`、`src/reactos_hive.c`、`src/reactos_virtio_net.c`、`src/reactos_wow64.c`、`src/reactos_msi.c`、`src/agent_selftest_kernel.c`、`env/agent_sources_kernel.txt`、`env/build_nt10.sh`、`env/run_qemu_m1.sh`、`env/run_qemu_python.sh`、`env/build_stub_dlls.py`、`env/make_compat_pak.py`、`env/make_rootfs_pak.py`、`env/run_qemu_sqlmap.sh`、`env/run_qemu_nmap.sh`、`env/pe10_post.py` 等均未手工改动。`nt10/compat`、`nt10/extract` 是外部符号链接，保持未跟踪、不提交。

---

## 3. ReactOS 源码对照与 REA 证据

### 3.1 round28 对照 ReactOS `win32ss/user/ntuser/nonclient.c`

- `UserDrawCaptionBar`（约 L965）：先画外框/`NC_DrawFrame`，再按 `SM_CYCAPTION` 画标题条，`WS_SYSMENU` 下画关闭按钮，`WS_MAXIMIZEBOX|WS_MINIMIZEBOX` 且非 `WS_EX_TOOLWINDOW` 时画最小化/最大化；`UserDrawCaptionButton`（约 L818）从右向左排布——Close 最右，Maximize 中间，Minimize 靠左，tool window 不画 min/max。
- `GetNCHitEx`（约 L1994）：先判窗口外→`HTNOWHERE`、最小化→`HTCAPTION`、客户区→`HTCLIENT`，再判边框/标题栏和标题按钮（系统菜单/最小化/最大化/关闭）。
- NT10 落地：`src/win32k_display.c` `disp_paint_frame()` 画 1px 边框 + 31px 白标题栏 + 从右向左 Close/Max/Min 46×30 按钮区，带应用图标、悬停/关闭红底；`src/win32k_core.c` `w32k_window_hit_test()` 按标题按钮→标题栏→客户区/边框返回真实命中码，并保留 `WS_EX_TOOLWINDOW` 不画 min/max 的规则。源码注释标明 ReactOS 参考位置。
- round27 已落地的 ReactOS 对照继续保留：`ntuser/class.c` 的 `NtUserRegisterClassExWOW` 参数/校验（`src/win32k_syscall.c` 0x10A8）、`ntuser/defwnd.c` 的 `WM_ERASEBKGND` 类背景刷/`WM_NCHITTEST`/`WM_MOUSEACTIVATE`（`src/win32k_user.c`）、任务栏按钮生命周期清理（`src/win32k_explorer.c` `ex_sync_tasks()`）。

### 3.2 Win10 外观参考与 REA 证据

- 壁纸：原版 Win10 1920×1080 默认发光窗壁纸（`assets/win10_wallpaper_src.jpg`），缩放到 1280×720 作为主表面壁纸。
- Notepad 外观：`assets/ref_notepad.png` 实测参考（309×232），标题栏约 30px、1px 蓝框、菜单栏约 21px；NT10 采用 Win10 22H2 浅色标题栏 31px 总高 + 白底内容 + 状态栏。
- round27 REA 反编译证据保存在 `analysis/rea_round27_user32_*.json/.err`（`RegisterClassExW` cbSize=0x50 校验、`UnregisterClassW` UNICODE_STRING、`DispatchMessageW`、`BeginPaint`）；round28 视觉重做不改变 syscall 参数路径，故未新增 REA 文件。
- 所有绘制均由 NT10 内核 Win32k/GDI 软件主表面真实渲染（非外部贴图合成），壁纸以 RGB565 嵌入内核二进制。

---

## 4. 构建与 QEMU 实测结果（round28 最终）

环境：`/usr/bin/clang`、`lld-link`、`qemu-system-x86_64`、`/usr/share/OVMF/OVMF_CODE_4M.fd`、mtools、python3 + pefile + Pillow、`rea`（`/home/user/.npm-global/bin/rea`）。本环境当前工具链可用。

### 4.1 构建产物与哈希

```text
./env/build_nt10.sh -> exit 0
  sections: orig=33 ours=33
  exports: orig=3091 ours=3332 (name ntoskrnl.exe vs nt10krnl.exe)
  resources: orig=4 ours=3; debug: orig=3 ours=2
  exception_functions: orig=35361 ours=1619
  reloc: orig=10078 ours=10270 blocks=63/67
  dist/nt10krnl.exe 3090576 B
```

round28 最终 sha256：

- `dist/nt10krnl.exe` `23d933838d19661d5e1b484961879b66ac7d1442e8f607903262fbd09782d3b6`（3090576 B）
- `dist/nt10krnl.pdb` `ffea25f58e02ef4f1636f088dbf15f2ae8059abbed679b512c57f38c02765661`
- `dist/BOOTX64.EFI` `52bad366b37622eca5e7413389dbf967042d41da16fec3b05ac966e1246412b9`
- `dist/nt10krnl-esp.img` `92822bfee3732810c45b6febeb73c95049c1af4e61628c6be491f74d315e6c69`
- `dist/usermode_desktop/nt10_win32u.dll` `393f428992bd748e039ff4c3d95138ace53804b6bf2c4f1beb8f8bd4627a730c`（1316 exports，64512 B）
- `dist/usermode_desktop/nt10_user32.dll` `ffa6a031cecf2d399ae3d22148a61e52222da300ad3daab2aa13463f65ddc851`（83 exports，9728 B）
- `dist/usermode_desktop/nt10_gdi32.dll` `d1280f87e723f3ad9ae33ee90040e5d1aafe46536137f33bed566cfaa2248e5b`（29 exports，2560 B）
- `dist/usermode_desktop/r3_user32_test.pak` `71031b9a732386a9bf08a8022155e8c0f13d723935da3f382229693dcef1a8a0`（77056 B，3 模块）
- `build/usermode_desktop/win32u_r3_test.exe` `eaa5049689908952e13218bba173ecc2099f0580e2161e00201ee0eed827f1a9`（8192 B）
- `build/usermode_desktop/desktop_shot.exe` `23ee3fa0325787ae6aebd34f043f0ae1aab82ed55682d10aa272ca38465610a1`（2560 B）
- `artifacts/nt10_desktop_round28f_1.png` `6161e5a763b1326a433c2767acfe07b33d6223922714250eb2e6c78cf05c9613`（73318 B）
- `artifacts/nt10_desktop_round28f_2.png` `7a680b61b85a35eb881317efb45a1ceef0171d6930291651bae10a37c1ed5ee9`（74649 B）
- `artifacts/nt10_desktop_round28f_3.png` `c1d2a6678653c6d4762e6e7565f897d5e5fe3260e0aba83dd1d4c7dd4eea6aec`（71583 B）

`dist/SHA256SUMS.txt` 已由构建脚本刷新，首行为上述 `dist/nt10krnl.exe` 哈希（其余条目见文件）。

### 4.2 QEMU 实测

```text
./env/run_qemu_m1.sh -> exit 0
  [win32k-core] winsta/desktop/window + client metrics + show/Z-order + NC hit-test : PASS
  [win32k-gdi] region algebra + DIB32/24 + DC fill/BitBlt + pen/brush/font + text/clip : PASS
  [win32k-user] class/WndProc + post/get/peek/dispatch + SendMessage + timer + WM_QUIT + per-thread queue/focus/activation/paint : PASS (fail=0)
  [win32k-gdi-draw] Bresenham line + rect + ellipse fill/frame + polygon + polyline : PASS (fail=0 first_step=0)
  [win32k-display] 1280x720 Win10 wallpaper + Win10 caption(31px/46px btn)/frame/title/icon + Z composite : PASS
  [win32k-input] cursor/button routing + caption NC close/minimize + WM_SYSCOMMAND + focus key/char + capture : PASS
  [win32k-explorer] Win10 wallpaper/RecycleBin + taskbar/search/tray + StartMenu tiles + Win10 Notepad/caption + task buttons : PASS
  [win32k-syscall] real win32u numbers dispatch (Peek/Post/GetDC/BeginPaint/SetWindowText/FindWindowEx/Rectangle/SetPixel/GetPixel) + private bridge 0x1Fxx + unhandled=1 : PASS
  [result] kernel selftest failures=0 total_ticks=187
  NT10_R3_SYSCALL_PASS / NT10_SELFTEST_PASS / QEMU_M1_PASS
```

```text
./env/build_usermode_desktop.sh -> exit 0
  nt10_win32u.dll: exports=1316 size=64512
  nt10_user32.dll: exports=83   size=9728
  nt10_gdi32.dll:  exports=29   size=2560
  usermode desktop DLL build OK

./env/build_usermode_desktop_r3.sh -> exit 0
  build/usermode_desktop/win32u_r3_test.exe 8192 B
  build/usermode_desktop/desktop_shot.exe 2560 B
  dist/usermode_desktop/r3_user32_test.pak 77056 B, modules 3

./src/usermode_desktop/run_win32u_r3.sh -> exit 0
  [r3] WIN32U_R3_PASS
  PYTHON_ATTEMPT_EXIT status=0
  R3_USER32_PASS
```

```text
./src/usermode_desktop/run_desktop_shot.sh -> exit 0
  tag=1 1280x720 pixels=921600
  tag=2 1280x720 pixels=921600
  tag=3 1280x720 pixels=921600
  [r3] [shot] DESKTOP_SHOT_PASS
  PYTHON_ATTEMPT_EXIT status=0
  DESKTOP_SHOT_PASS
  (runner 里 QEMU isa-debug-exit 原始退出码为 1，属于该设备约定；验收按串口标记判断)
```

### 4.3 最终截图内容（`artifacts/nt10_desktop_round28f_*.png`，均由内核主表面逐像素导出）

- **`nt10_desktop_round28f_1.png`（桌面 + Notepad）**：真实 Win10 蓝色发光窗壁纸、左上 Recycle Bin 图标与白字阴影标签；中央 `Untitled - Notepad` 窗口，1px 活动蓝框、白色 31px 标题栏、Notepad 图标、最小化/最大化/关闭 46px 细线按钮；菜单栏 File/Edit/Format/View/Help + 分隔线；白色客户区四行示例文字（含 `Windows 10 shell: hero wallpaper, dark taskbar, Start tiles and light Notepad.`）及行尾竖线光标；右侧滚动条；底部状态栏 `Ln 1, Col 1`、`100%`、`Windows (CRLF)`、`UTF-8` 完整显示。底部任务栏：Windows logo Start、搜索框（放大镜 + `Type here to search`）、Task View、固定 Edge/File Explorer/Microsoft Store/Mail 图标、活动 Notepad 任务按钮（蓝底线）、托盘 chevron/网络地球/音量/ENG/两行时钟 `9:00 AM` 与 `1/2/2027`/通知气泡；鼠标箭头位于客户区 (620,300) 附近。
- **`nt10_desktop_round28f_2.png`（Start 菜单打开）**：同一壁纸与 Notepad 窗口，左下 Win10 深色 Start 菜单 `(0,80,560×600)` 打开：左侧汉堡 + 用户/文档/图片/设置/电源图标栏；应用列表 Recently added（File Explorer/Settings/Terminal/Notepad）+ All apps 列表（Calculator/Calendar/Camera/Groove Music/Mail/Microsoft Edge/Microsoft Store/Movies & TV/OneNote/Paint/Photos 等）；右侧磁贴分组 Life at a glance / Play / Explore，含 Edge/Mail/Calendar、File Explorer/Settings/Notepad、Store/Photos/Calculator、Xbox/Groove Music/Movies & TV、Weather/OneNote/Paint 3D 的彩色磁贴与矢量图标；鼠标在 Start 按钮上（悬停高亮）；Notepad 在菜单右侧露出长文本与状态栏 `Windows (CRLF)`/`UTF-8`。
- **`nt10_desktop_round28f_3.png`（File Explorer 窗口）**：壁纸 + 前台 `File Explorer` 窗口 `(180,110,720×480)`：黄色文件夹应用图标、白标题栏、最小化/最大化/关闭细线按钮；Ribbon 标签行 `File`（蓝底选中）/`Home`/`Share`/`View`；地址栏 `> This PC > Local Disk (C:)`；左侧导航 `Quick access`（选中浅蓝）/Desktop/Downloads/Documents/This PC/Network；文件列表 `Local Disk (C:)`（浅蓝选中）/System Reserved/Users/Windows；Notepad 已最小化；任务栏 Notepad 任务按钮非活动（深色、无蓝线），File Explorer 任务按钮活动（`0x3c3c3c` + 底部 2px 蓝线），鼠标在文件列表附近。

---

## 5. 用户态 DLL 交付物（round28 最新）

`./env/build_usermode_desktop.sh` 产物位于 `dist/usermode_desktop/`（同时生成 `.lib`）：

| 文件 | 导出数 | 大小 | 说明 |
|---|---|---|---|
| `nt10_win32u.dll` | 1316 | 64512 B | 每个导出为 `mov %rcx,%r10; mov $nr,%eax; syscall; ret` 机器码 stub；导出名/编号来自 `analysis/win32u_syscall_map.csv`。 |
| `nt10_user32.dll` | 83 | 9728 B | bridge v1 子集 + freestanding C 扩展：类注册/查询/注销、`CreateWindowExW` 96B 描述符、ring3 WNDPROC 回调的 `DispatchMessageW`/`SendMessageW`/`DefWindowProcW`/`DestroyWindow`/`UpdateWindow`/`GetWindowLongPtrW`/`SetWindowLongPtrW`，以及 `BeginPaint`/`EndPaint` 等；另含截图探针辅助 `R3DesktopShowcase`/`R3DesktopSnapshot`（NT10 私有扩展，仅 `desktop_shot.exe` 使用）。首导出 `BeginPaint`，末导出 `WindowFromPoint`。 |
| `nt10_gdi32.dll` | 29 | 2560 B | bridge v1 子集（BitBlt..SetTextColor）。 |
| `r3_user32_test.pak` | 3 模块 | 77056 B | NT10PK01 包，模块顺序 `nt10_user32.dll`、`nt10_gdi32.dll`、`nt10_win32u.dll`，供 ring3 回归与截图探针作为 `\compat\modules.pak` 加载。 |

三个 DLL 均经 pefile 校验 PE32+ 结构与导出名/数量；`win32u_r3_test.exe`（8192 B）与 `desktop_shot.exe`（2560 B）均为无 CRT freestanding PE64，链接三份 `.lib`，实际在 ring3 加载并执行三份 DLL。

---

## 6. 历史轮次摘要（保留接手上下文）

### round27（本次工作区基线，未单独 commit）

- ring3 真实 WNDPROC 回调端到端：`nt10_user32.dll` 新增 `user32_extra.c` + `user32_syscall_asm.S`（类表 32 槽 + hwnd→proc 64 槽），`CreateWindowExW` 回调 `WM_CREATE`/`WM_SHOWWINDOW`/`WM_SIZE`，`DispatchMessageW`/`SendMessageW` 回调 ring3 WndProc，`UpdateWindow→WM_PAINT→BeginPaint→GDI→EndPaint` 校验主表面像素。
- 按 ReactOS `ntuser/class.c` 对齐 `NtUserRegisterClassExWOW(0x10A8)` 真实参数/校验与 `UnregisterClassW(0x10B3)`；按 `defwnd.c` 补 `WM_ERASEBKGND` 类背景刷、`WM_NCHITTEST` 真实命中码、`WM_MOUSEACTIVATE` 返回值；`ex_sync_tasks()` 清理失效任务按钮。
- 首次新增 `win32k_display_dump_serial(tag)` 串口 RLE 截图链路与 `desktop_shot.exe`/`run_desktop_shot.sh`（两幅 round27 截图，旧视觉已被用户否决）。

### round26（已推送 GitHub `cyril-nt10`，commit `f92a3cb3`）

- 合并远端 `c18cf190`（其他 agent 的 47-bit 用户地址空间/大块 MEM_RESERVE 修复）与 `4ddbb126`（AFD 端点层），解决 9 个冲突；保留本地 `win32k_display.c` 完整实现、`win32k_core.c` 本地 `w32k_window_set_style`/`w32k_destroy_window` 并接纳远端窗口矩形转调；共享 `mm.c`/`syscall.c`/`nt10krnl.c` 用远端新版本。
- `nt10_user32.dll` 自定义 `CreateWindowExW` 96B 描述符 → `0x1F3A`；`win32u_r3_test.c` 跑通 ring3 窗口/消息循环/GDI 主表面回读。

### round25

- `win32k_input.c` 增加 `ShowCursor` 计数 `g_show_count` 与 `win32k_input_show_cursor`；`win32k_display.c` 增加 12×19 软件光标 sprite 并叠到主表面；`win32k_syscall.c` 补 `GetUpdateRect(0x1053)`、`GetSystemMenu(0x1060)`、`GetDoubleClickTime(0x10ae)`、`GetCursorInfo(0x13ff)` flags、`ShowCursor(0x14fc)`。

### round23–24（桌面基础）

- `win32k_core.c`：128 窗口 winsta/desktop/window、客户区坐标、show/Z 序、NC hit-test、WindowFromPoint/ChildWindowFromPointEx。
- `win32k_gdi.c`/`win32k_gdi_draw.c`/`desktop_font12.c`：RGN/BMP/DC/PEN/BRUSH/FONT 对象、DIB 连续物理页分配、线段/矩形/椭圆/多边形/折线、16×16 1bpp 95 字形点阵。
- `win32k_display.c`：1280×720 32bpp 主表面 + 每窗口 DIB 表面、Z 序合成（round28 改为真实壁纸 + Win10 标题栏）。
- `win32k_input.c`：鼠标/键盘注入、NC 按钮 → `WM_SYSCOMMAND`、客户区聚焦、Alt 系统键、WM_CHAR、capture。
- `win32k_explorer.c`：内核内嵌外壳（round28 重做为 Win10 22H2 桌面/任务栏/Start 菜单/Notepad/File Explorer/Settings/Terminal）。
- `win32k_syscall.c`：真实 win32u 编号 `0x1000..0x1523` 桌面常用子集 + 私有桥 `0x1F00..0x1F3F`；`win32k_syscall_install` opt-in 钩子接入共享 `reactos_desktop_syscall`。

---

## 7. 未完成 / 诚实边界（下一轮优先）

1. **视觉还原不是像素级 Win10**：本轮已贴近 Win10 22H2 桌面/任务栏/Start/Notepad/File Explorer 外观，但仍是内核内自绘矢量/点阵风格——界面字体只有内嵌 16×16 1bpp 点阵字体（非 Segoe UI ClearType），Start 磁贴/应用列表图标为简化矢量，缺少亚克力/Acrylic 与动画过渡、最近文档/搜索联想、跳转列表/窗口缩略图预览、通知面板、真实 DPI 缩放、光标主题、Segoe 图标字体等；File Explorer 是静态演示列表，无真实文件枚举。继续提升可优先接入真实 TTF/Segoe UI 或更完整的图标位图。
2. **ring3 WNDPROC 是 ring3 DLL 表驱动的回调，不是内核态直接调用用户过程**：`NtUserRegisterClassExWOW` 在核内只保存类元数据并把内核类过程登记为 `w32k_def_window_proc`，ring3 `WndProc` 存在 `nt10_user32.dll` 的 32 槽类表/64 槽 hwnd→proc 表里；跨进程/跨模块类表不共享，也没有 Windows 的 win32k 服务端用户过程调用/异常展开路径。下一步可补类表跨模块/共享句柄语义、`WNDPROC` 抛异常/WM_CREATE 返回 0 销毁等完整语义。
3. **Explorer 仍是内核内嵌演示外壳**，不是独立 `explorer.exe` 进程；窗口、任务栏、开始菜单、Notepad/File Explorer 都跑在内核。截图是真实内核 `win32k_display_composite` 软件主表面，但**不是 QEMU 真实显示驱动/GPU 输出**：当前 QEMU 仍 `-display none`，截图通过串口 hex RLE 导出主表面再离线转 PNG。下一步若接 framebuffer/真实显示驱动可改为直接读前端 framebuffer。
4. **Win32k 仅覆盖桌面常用子集**：真实 win32u 1316 个导出中很多返回 `STATUS_NOT_IMPLEMENTED`；`win32k_syscall.c` 私有桥仍直接解引用用户指针，**未做 ProbeForRead/ProbeForWrite 地址校验**；私有 `0x1F3B/0x1F3C` 与 user32 的 `R3DesktopShowcase`/`R3DesktopSnapshot` 是 NT10 测试辅助，不是 Win32 标准 API。
5. **ReactOS 对齐本轮完成**：`nonclient.c` 标题按钮顺序/标题命中布局；`class.c` 类注册真实签名/校验、任务栏按钮生命周期、`DefWindowProc` 的 `WM_ERASEBKGND` 类背景刷填充与 `WM_NCHITTEST` 命中码。仍未补的 `defwnd.c` 语义包括 `WM_SYSCOMMAND` 完整系统菜单分支、`WM_NCLBUTTONDOWN` 移动/缩放循环、`WM_PRINT`/图标绘制、`WM_SYSCOLORCHANGE` 重绘广播等；`nonclient.c` 仅实现固定 Win10 46×30 按钮度量，未接完整 `SM_CX*`/toolwindow 小标题栏变体、未实现非客户区完整鼠标跟踪/按下态，可继续按 ReactOS 对应源码补。
6. **Edge 探针**：OOM 根因已由其他 agent 在远端 `c18cf190` 修复并随 round26 合入，本轮未重跑 Edge；远端保留的 `logs/qemu_edge_serial.log` 尾部仍为 `PYTHON_ATTEMPT_EXIT status=13`（Edge 尚未完整进入真实 win32u 调用链）。共享 `src/arch.c` IDT 全 DPL0 导致 ring3 `int3` 变 vector=13 的次生问题属共享内核范围，本 Agent 未改。
7. **Git 状态**：round27 + round28 工作区改动（源码、dist、logs、analysis、artifacts、assets、docs）均未 commit/push；`nt10/compat`、`nt10/extract` 为外部 symlink 未跟踪。按用户对外写审批偏好，本轮没有擅自推送 GitHub；待用户明确授权后按第 8 节命令提交并直推 GitHub `https://github.com/Cyril-caibao/cyril-nt10.git` 的 `cyril-nt10:cyril-nt10`（本地 `origin` 指向 `/home/user/Doubao/chats/38462684163848450/cyril-nt10` 且其 checkout `cyril-nt10` 停在 `c18cf190`，直接 `git push origin` 会被拒；`git ls-remote` 已确认 GitHub `cyril-nt10` 当前为 `f92a3cb3`，本地分支领先）。

---

## 8. 复现 / 回归命令

```bash
cd /home/user/Doubao/chats/38463205363599362/nt10/nt10
[ -x /usr/bin/clang ] || ./env/setup_env.sh

# 1) 用户态 DLL + ring3 端到端探针 + desktop shot 探针
./env/build_usermode_desktop.sh > logs/build_usermode_round28.log 2>&1
./env/build_usermode_desktop_r3.sh > logs/build_usermode_r3_round28.log 2>&1

# 2) 内核构建 + M1 selftest
./env/build_nt10.sh > logs/build_round28_h.log 2>&1
./env/run_qemu_m1.sh > logs/run_round28_m1_h.out 2>&1; echo $?
tr -d '\r' < logs/qemu_m1_serial.log | grep -E "win32k-|agent-desktop|kernel selftest|NT10_SELFTEST|QEMU_M1_PASS"

# 3) ring3 回归（三份 DLL 实际加载执行 + WNDPROC/WM_PAINT）
./src/usermode_desktop/run_win32u_r3.sh > logs/run_round28_r3_user32_final.out 2>&1; echo $?
tr -d '\r' < logs/qemu_r3_user32_serial.log | grep -E "mapped nt10_|SUMMARY|WIN32U_R3_PASS|PYTHON_ATTEMPT_EXIT|R3_USER32_PASS"

# 4) 桌面三幅截图导出
./src/usermode_desktop/run_desktop_shot.sh > logs/run_round28_desktop_shot_h.out 2>&1; echo $?
python3 src/usermode_desktop/snap_to_png.py logs/qemu_desktop_shot_serial.log artifacts/nt10_desktop_round28f
sha256sum dist/nt10krnl.exe artifacts/nt10_desktop_round28f_*.png
```

待用户批准后的本地提交 / 推送计划（尚未执行）：

```bash
cd /home/user/Doubao/chats/38463205363599362/nt10
git add -A -- . \
  ':(exclude)nt10/compat' ':(exclude)nt10/extract' \
  ':(exclude)nt10/logs/qemu_*_serial.log' ':(exclude)nt10/build'
# 审核 git status 与 diff 后：
git commit -m "NT10 desktop round27-28: ReactOS-aligned WNDPROC/DefWindowProc, Win10 22H2 wallpaper/taskbar/Start/Notepad/File Explorer visuals and 3-shot showcase"
git push https://github.com/Cyril-caibao/cyril-nt10.git cyril-nt10:cyril-nt10
```

接手优先顺序建议：

1. 先读本文件与 `HANDOFF_AGENT_DESKTOP_USER_CN.md`（round22 原交接）；round28 最终截图已生成，可直接用 `artifacts/nt10_desktop_round28f_1.png`/`_2.png`/`_3.png` 交付用户。
2. 若用户批准 GitHub 写入，按第 8 节计划提交并直推 GitHub `cyril-nt10:cyril-nt10`；**不要把 round27 旧视觉截图当最终交付**。
3. 继续提升视觉/内核方向：真实 TTF/Segoe UI 渲染、完整非客户区鼠标按下态与 `WM_SYSCOMMAND` 系统菜单、framebuffer 真实显示输出、独立 ring3 `explorer.exe`/窗口缩略图；继续用 REA 反编译原版 `win32kfull.sys`/`user32.dll`/`gdi32.dll` 补未实现 win32u 编号与 GDI 字体/光标资源。
