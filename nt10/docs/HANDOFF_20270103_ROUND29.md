# NT10 第 29 轮交接（2027-01-03）——Edge 过了 MessageWindow，卡在 Chrome_WidgetWin_0 之后

## 一句话结论
本轮把 Edge 又往前推了一大步：Chromium 现在能注册类、能创建 `Chrome_MessageWindow` / `Base_PowerMessageWindow` / `Chrome_WidgetWin_0` 窗口、能加载 OLEAUT32/dwrite 并通过它的按序号取函数表检查、开始创建 BrowserMetrics 文件。但还没到画面：最新一次 QEMU 跑完在 `msedge.dll+0x90e56ab` 触发 `int3` 崩溃（vector=13，`rbx=0x3011c` 就是刚创建的 Chrome_WidgetWin_0 窗口句柄）。**没有窗口截图，不能算成功。**

PowerShell 本轮没有新进展：仍停在 CoreCLR `coreclr_initialize` 返回 S_OK 后抛 `0xe0434352`，VEH/SEH 没接住，进程退出码 0xE0434352，没有提示符。

## 本轮改了什么（全部是本轮新改，未提交的都在这里）

### 1. 内核 `src/win32k_syscall.c`（CreateWindowExW，syscall 0x1F3A）
- 允许 0 尺寸窗口（Chromium 的 message-only window 是 0x0），负值归 0。
- `lpClassName` 支持类原子（小于 0x10000 的值）：走 `w32k_class_name_by_atom()`；Chromium 传的是 `0xb`。
- `parent == HWND_MESSAGE(-3)` 或 `-1` 时创建时当 0 处理（消息窗口没有真实父窗口）。
- 加了 `[1f3a] cls="..." parent=... style=... w=... h=... -> hwnd=...` 调试打印。

### 2. 内核 `src/win32k_user.c`
- `w32k_class_name_by_atom()` 同时认 `g_class[i].atom`（0xC0xx）和 `w32k_register_class_ex` 实际返回的“类槽索引”（1 起，例如 0xb）。之前只认 0xC0xx，所以 `0xb` 永远找不到类名。

### 3. 用户态 `src/usermode_desktop/user32_extra.c`
- `r3_class_entry_t` 增加 `atom` 字段，`RegisterClassExW` 把内核返回的原子记下来。
- `r3_find_class_ptr()` 遇到 `< 0x10000` 的值按原子查类，不再拿它当 `WCHAR*` 去解引用（上一跑就是读地址 0xb 缺页）。
- `CreateWindowExW` 里在调用 wndproc 时按 Windows 顺序先发 `WM_NCCREATE(0x81)` 再发 `WM_CREATE(0x01)`，`lParam` 指向真实布局的 `CREATESTRUCTW`（80 字节，`lpCreateParams=param`）。之前 `lParam=0`，Chromium `MessageWindow::WndProc` 从 `lParam->lpCreateParams` 取 this 直接空指针缺页。

### 4. 用户态 OLEAUT32（`src/usermode_desktop/oleaut32_user.c` + 构建脚本）
- 新增 `env/oleaut32_all_ordinals.txt`（387 个按 ReactOS `dll/win32/oleaut32/oleaut32.spec` 的序号表）、`env/oleaut32_ordinals.txt`（已单独实现函数的序号）、自动生成的 `src/usermode_desktop/oleaut32_auto_stubs.c`（没实现的按序号导出占位，返回 E_NOTIMPL）。
- `env/build_usermode_desktop.sh` 的 `build_c_dll`：oleaut32 的 .def 按序号表逐个写 `名字 @序号`，把自动占位 obj 一起链接，导出校验数从 31 改为 387。
- 新实现（按序号对得上）：SafeArrayCreate/Lock/Unlock/AccessData/UnaccessData/GetElement/Copy/DestroyDescriptor/DestroyData/Redim、VariantCopy/VariantCopyInd、VariantTimeToDosDateTime、DosDateTimeToVariantTime、VarBstrCmp、VarBstrCat、VarCat、GetActiveObject（ordinal 35，返回 MK_E_UNAVAILABLE）。
- 原因：Chromium 用 `GetProcAddress(h, MAKEINTRESOURCE(n))` 逐项检查 OLEAUT32 序号，缺一个就 `int3`；日志里依次出现过 35、200、162、23、314、185 等，最后整表通过。

### 5. 模块包 `env/make_edge_pak.py`
- 模块表加入 `OLEAUT32.dll`（`dist/usermode_desktop/nt10_oleaut32.dll`）、`OLE32.dll`（`nt10_ole32.dll`）、`dwrite.dll`（`build/compat/stubs/dwrite.dll`）。
- 之前没放 OLEAUT32/OLE32，Chromium 加载失败就崩；没放 dwrite 时 `DWriteCreateFactory` 走到空壳返回 S_OK 但没给 factory，随后解引用空指针；现在 dwrite 正常加载（日志 `[imports] dwrite.dll : no import directory` 是正常的，因为它是 blob stub）。

### 6. `src/arch.c`
- 用户异常 dump 增加 `stack-ascii:`（扫 rsp..+0x700，每 8 字节可打印就按 ASCII 打出来）。本轮靠它读出了上一轮的 Chromium FATAL 文本 “Failed to create message-only Window”。

## 最新实测（r17，`logs/run_round29_edge_r17.out`，串口 `logs/qemu_edge_serial.log` 已同步到 `/tmp/e29q.txt`）
按顺序：
1. 内核 selftest failures=0；
2. `GetProcAddress(msedge.dll,"ChromeMain") OK`；
3. `[1f3a] cls="Chrome_MessageWindow" ... -> hwnd=0x30110`、第二次 -> `0x30114`、`Base_PowerMessageWindow -> 0x30118`、`Chrome_WidgetWin_0 style=0x2cf0000 -> hwnd=0x3011c`；
4. OLEAUT32 序号检查全部通过，dwrite.dll 已加载，创建 `BrowserMetrics-*.pma` 文件；
5. 崩溃：`NT10_USER_EXCEPTION vector=13 rip=0x20b8e56ab` = `msedge.dll+0x90e56ab`（字节 `cc 0f 0b`），寄存器 `rbx=0x3011c rbp=0x80000000 r12=0x80000000 r14=0x80000000 r15=0x80000000`，`stack-ascii: [2d8]"BrowserM"`。

## 下一步查哪里（没做完，别当结论）
- `msedge.dll+0x90e56ab` 是一个 `int3/ud2` 立即崩溃点；崩溃前的栈上没有清晰的返回地址指向调用者（疑似 PartitionAlloc 内存校验或 CHECK 失败）。建议用 REA/反汇编找 `0x18090e56ab` 的交叉引用，看它前面判断了什么（`rbx` 是 Chrome_WidgetWin_0 的 hwnd，`rbp/r12/r14/r15=0x80000000` 像是某个 style/尺寸值）。
- 也可查 `Chrome_WidgetWin_0` 创建后紧跟的一串 syscall：0x1f32、0x1523、0x1f36(SendMessage?)、0x1f26、0x1f36、0x1f40、0x104c、0x1f26，看看哪个返回值不对（例如 GetWindowRect/AdjustWindowRect/SetWindowPos 结果 0）。
- 注意：`CreateWindowExW` 现在在 ring3 同步调用 Chromium 的 wndproc（WM_NCCREATE/WM_CREATE），如果 Chromium 在 WM_NCCREATE 返回 FALSE 我们目前没处理“销毁窗口并返回 0”的语义，可补。

## 构建/运行命令（和上一轮一样）
```
cd nt10
bash env/bootstrap_tools.sh
./env/build_usermode_desktop.sh
python3 env/make_edge_pak.py --with-msedge-dll build/compat/edge_modules_full.pak
./env/build_nt10.sh
timeout 150 ./env/run_qemu_edge.sh > logs/run_roundXX_edge.out 2>&1   # 约 60–90 秒看串口
```
运行前 `pkill qemu-system-x86_64 2>/dev/null`、`rm -f logs/run_*.done`。
PowerShell：`python3 env/make_powershell_pak.py` 后 `./env/run_qemu_powershell.sh`（本轮未改动相关代码）。

## 还没做的（别说过头）
- Edge 还没有窗口/截图；PowerShell 还没提示符。
- ReactOS 全量搬入远未完成：Win32k 完整 USER/explorer/显示驱动、输入队列、字体文本、WoW64、MSI/COM/SCM/WMI、Winsock/TLS 用户态、virtio-net、CMLIB/regf、FAT/VFAT 等仍是缺口，不能声称与 ReactOS 对齐。
