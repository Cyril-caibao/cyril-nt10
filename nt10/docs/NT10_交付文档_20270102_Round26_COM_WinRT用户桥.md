# NT10 交付文档（2027-01-02，Round 26）：COM/WinRT 用户态桥（syscall 0x1e1）

## 1. 本轮结论

本轮把上一轮（Round 23）已经落在内核里的 COM/WinRT 激活核心真正接出了用户态：

- 内核新增自定义系统调用 **`0x1e1`**（COM/WinRT 用户桥），把 `ole32.dll` / `oleaut32.dll` / `api-ms-win-core-winrt-*` 的调用转发到 `src/reactos_com.c` 的类注册表、GUID/ProgID 转换、WinRT 激活工厂表。
- 用户态不再是“一律 `return 0`”的假桩：`ole32.dll` 20 个导出、`oleaut32.dll` 7 个导出、WinRT l1 4 个导出 + 字符串 5 个导出全部改为真实 shim，能完成 GUID 解析/格式化、工厂注册/撤销、`CoCreateInstance` 走 COM vtable、`CoTaskMemAlloc`/BSTR 分配、HSTRING 创建/引用/比较、`RoInitialize`/`RoGetActivationFactory` 整条链路。
- 修复了 **PE 装载器的 API-set 别名优先级**：`pe_find_module()` 现在先匹配模块包里的精确模块名，再回退到 `api-ms-win-* -> KernelBase.dll` 别名。修复前 `msedge_elf.dll` 的 8 个 WinRT 延迟导入会被别名到 `KernelBase.dll` 后查不到，静默落成返回 0 的桩；修复后 `msedge_elf.dll` 延迟导入解析从 **99/109** 提升到 **107/109**（剩余 2 个是其他转发导出，非 COM/WinRT 函数）。
- 回归通过：QEMU M1 内核自测 `failures=0 / QEMU_M1_PASS`；Python COM 用户态实测、Python WinRT 用户态实测均 `exit_status=0`；sqlmap 仍输出 `1.10.12.501#dev`、`PYTHON_ATTEMPT_EXIT status=0`。
- Edge 探针仍停在 `NtTerminateProcess(exit_status=13)`（无用户态异常，探针包未带 365MB 的 `msedge.dll`，也未进入完整 Edge 启动流程）；本轮没有把它误报成“Edge 已启动”。

## 2. 本 Agent 修改范围（未碰共享只读文件 / DesktopUser 文件）

本轮只修改了 `docs/AGENT_OWNERSHIP.md` 允许本 Agent 写入的文件：

| 文件 | 改动 |
|---|---|
| `src/reactos_com.h` | 新增 `COM_USER_OP_*`（1~9）op 常量与 `com_user_*` 原型 |
| `src/reactos_com.c` | 新增 32 槽用户态类表 `g_user_classes[]`、cookie 生成（从 `0x4000` 起）及注册/撤销/ProgID/类工厂/WinRT 工厂接口；扩展内核自测覆盖用户表 |
| `src/syscall.c` | `#include "reactos_com.h"`；新增 `sys_com_user(op,args)` 做用户指针校验、字符串/16 字节 GUID 拷贝；在 `case 0x1e0` 后加 `case 0x1e1` 派发 |
| `src/pe.c` | `pe_find_module()` 先精确匹配已装载模块名，再走 API-set 别名；使专用 `api-ms-win-core-winrt-*` 桩真正被 Edge/其他模块导入绑定命中 |
| `env/build_stub_dlls.py` | `ole32.dll` / `oleaut32.dll` / `api-ms-win-core-winrt-l1-1-0.dll` / `api-ms-win-core-winrt-string-l1-1-0.dll` 改为真实用户态 shim（`noinline` syscall 封装、COM/GUID/BSTR/HSTRING 实现） |
| `env/make_compat_pak.py` | Python 模式 `modules.pak` 增加 `api-ms-win-core-winrt-l1-1-0.dll`、`api-ms-win-core-winrt-string-l1-1-0.dll` 以及测试宿主别名 `combase.dll`、`winrtstring.dll` |

没有修改 `nt10.h`、`mm.c`、`ps.c`、`nt10krnl.c`、`reactos_port_selftest.c`、`win32k_*`、`reactos_desktop.c`、`make_edge_pak.py`、`run_qemu_edge.sh` 等只读或 DesktopUser 文件。

## 3. syscall `0x1e1` 协议与用户态 shim

调用约定沿用自定义 syscall 区域：用户态 `RAX=0x1e1`，`R10=op`，`RDX=&args[8]`（8 个 u64 的用户态参数数组）；返回 HRESULT/状态零扩展为 u64。内核 `sys_com_user()` 对每个用户指针执行 `user_ptr_ok` 校验，GUID 按 16 字节整体拷贝。

| op | 名称 | args 约定 | 用户态导出 |
|---|---|---|---|
| 1 | `REGISTER_CLASS` | `[0]=&clsid(16B)` `[1]=ProgID 字符串` `[2]=factory(user ptr)` `[3]=&u32 cookie` | `CoRegisterClassObject` |
| 2 | `REVOKE_CLASS` | `[0]=cookie` | `CoRevokeClassObject` |
| 3 | `CLSID_FROM_PROGID` | `[0]=ProgID 字符串` `[1]=&clsid` | `CLSIDFromProgID` |
| 4 | `PROGID_FROM_CLSID` | `[0]=&clsid` `[1]=buf` `[2]=buflen` | `ProgIDFromCLSID` |
| 5 | `GET_CLASS_OBJECT` | `[0]=&clsid` `[1]=&iid` `[2]=&u64 factory` | `CoGetClassObject` / `CoCreateInstance` |
| 6 | `WINRT_INIT` | 无 | `RoInitialize` |
| 7 | `WINRT_UNINIT` | 无 | `RoUninitialize` |
| 8 | `WINRT_REGISTER` | `[0]=类名 ASCII` `[1]=factory(user ptr)` | `RoRegisterActivatableClassForTest`（测试辅助导出） |
| 9 | `WINRT_GET_FACTORY` | `[0]=类名 ASCII` `[1]=&iid` `[2]=&u64 factory` | `RoGetActivationFactory` |

用户态实现细节：

- **ole32.dll（20 个导出）**：`CoInitializeEx/CoUninitialize`（进程内引用计数，二次初始化返回 `S_FALSE`）、`CoRegisterClassObject/CoRevokeClassObject`、`CLSIDFromProgID/ProgIDFromCLSID`（缺失类映射为 `REGDB_E_CLASSNOTREG`）、`CoGetClassObject/CoCreateInstance`（按标准 COM 对象布局取 `vtable[0]` QueryInterface、`vtable[3]` CreateInstance 调用）、`CoTaskMemAlloc/CoTaskMemRealloc/CoTaskMemFree`（256KB 静态 arena）、`StringFromGUID2/StringFromCLSID/CLSIDFromString/IIDFromString/CoCreateGuid`、`CoRegisterInitializeSpy/CoRevokeInitializeSpy/CoWaitForMultipleHandles/CoCreateFreeThreadedMarshaler`，以及测试辅助导出 `Nt10TestCreateInstance/Nt10TestQueryInterface`。
- **oleaut32.dll（7 个导出）**：`SysAllocStringLen/SysAllocString/SysAllocStringByteLen/SysStringLen/SysFreeString`（标准 4 字节字节长度前缀 BSTR）、`GetErrorInfo/SetErrorInfo`。
- **WinRT 字符串（5 个导出）**：`WindowsCreateString`（拷贝到 arena）、`WindowsCreateStringReference`（零拷贝引用）、`WindowsGetStringRawBuffer`、`WindowsDeleteString`、`WindowsCompareStringOrdinal`（支持大小写不敏感）。HSTRING 采用无状态编码：`handle = buffer_ptr | (len << 48)`（用户虚拟地址 < 2^48），因此 l1 与 string 两个独立 stub DLL 无需共享表即可互认同一个 HSTRING；空字符串/引用/复制字符串可跨 DLL 比较。
- **WinRT 运行时（4 个导出）**：`RoInitialize/RoUninitialize`（用户侧引用计数 + 内核 WinRT 初始化状态）、`RoGetActivationFactory`（类不存在时映射为 `REGDB_E_CLASSNOTREG=0x80040154`）、`RoOriginateLanguageException`（返回 S_OK 占位）、`RoRegisterActivatableClassForTest`。
- **syscall 封装**：沿用 ws2 stub 已验证的写法，`com_sys()` 为 `__attribute__((noinline))` 汇编 `syscall`，参数数组放在栈上再传指针，避免 syscall 入口不清 r8/r9/rdx/r10 导致活跃值损坏。

## 4. 验证结果（全部在本机 QEMU NT10 中实测）

### 4.1 内核 selftest / QEMU M1
命令：`bash env/run_qemu_m1.sh`，日志：`logs/run_round26_m1_final.out`、`logs/qemu_m1_serial.log`
- `[reactos-port] COM/WinRT activation core + user bridge (GUID, COM registry/ProgID/CoCreateInstance, WinRT, opaque user factory table) : PASS`
- `[result] kernel selftest failures=0 total_ticks=152`
- `NT10_SELFTEST_PASS`
- `QEMU_M1_PASS`

### 4.2 Python COM 用户态链路
测试脚本：`build/tool/sqlmap_root/r26_com_test.py`，命令：`bash env/run_qemu_cmdline.sh build/tool/cmdline_r26_com.txt 60 r26com_final`，日志：`logs/qemu_r26com_final_serial.log`
- `S2 39 {44332211-6655-8877-99AA-BBCCDDEEFF00}`（`StringFromGUID2` 格式化）
- `C2S 0 True`（`CLSIDFromString` 解析回原 16 字节）
- `CG 0 True`（`CoCreateGuid` 生成非零 GUID）
- `TMA 0x202604020 65`（`CoTaskMemAlloc` 返回 64 位用户指针，可写 `0x41` 并读回 65）
- `BSTR 0x202703014 2 'Hi'`（`SysAllocStringLen` / `SysStringLen` 返回 2，内容 `Hi`）
- `REG 0 16386`（`CoRegisterClassObject` 成功，cookie `0x4002`）
- `CI 0 0x12345678`（`CoCreateInstance` 经工厂 vtable `CreateInstance` 返回哨兵指针）
- `GCF 0 0x5036a898`（`CoGetClassObject` 返回同族工厂对象指针）
- `REV 0`（`CoRevokeClassObject` 成功）
- `CI-rev 0x80040154`（撤销后 `CoCreateInstance` 返回 `REGDB_E_CLASSNOTREG`）
- `R26_COM_DONE`；`[python] original python.exe called NtTerminateProcess: handle=0x0 exit_status=0`

### 4.3 Python WinRT 用户态链路
测试脚本：`build/tool/sqlmap_root/r26_winrt_test.py`，命令：`bash env/run_qemu_cmdline.sh build/tool/cmdline_r26_winrt.txt 60 r26winrt_final`，日志：`logs/qemu_r26winrt_final_serial.log`
- `WCS 0 0x11000202f03010`：`WindowsCreateString("NT10.Test.Runtime", 17)` 成功，HSTRING 编码长度 17
- `RAW 17 'NT10.Test.Runtime'`：`WindowsGetStringRawBuffer` 取回 17 个宽字符
- `CMP 0 0`：与全大写副本做大小写不敏感比较结果为 0
- `REF 0 0x11000050357600`：`WindowsCreateStringReference` 成功
- `CMP2 0 0`：创建字符串与引用字符串跨 API 比较相等
- `ROI 0 1`：首次 `RoInitialize` 返回 S_OK，第二次返回 S_FALSE
- `RR 0`：`RoRegisterActivatableClassForTest("NT10.Test.Runtime", 0x11223344)` 写入内核 WinRT 用户工厂表
- `RGA 0 0x11223344`：`RoGetActivationFactory` 取回注册的工厂指针
- `RGA2 0x80040154`：未注册类返回 `REGDB_E_CLASSNOTREG`
- `R26_WINRT_DONE`；`exit_status=0`

### 4.4 SQLmap 回归
命令：`bash env/run_qemu_sqlmap.sh`，日志：`logs/run_round26_sqlmap.out`、`logs/qemu_sqlmap_serial.log`
- 输出 `1.10.12.501#dev`
- `PYTHON_ATTEMPT_EXIT status=0`

### 4.5 Edge 探针
命令：`bash env/run_qemu_edge.sh`（先运行只读脚本 `python3 env/make_edge_pak.py` 用新 stub 重建 `build/compat/edge_modules.pak`），日志：`logs/qemu_edge_serial.log`
- `msedge_elf.dll` 延迟导入：`total=109 resolved=107 stub=2`（修复前为 99 resolved / 10 stub；8 个 WinRT l1/string 延迟导入现已绑定到真实 shim）
- 探针进程由 `NtTerminateProcess(exit_status=13)` 主动结束，无 `NT10_USER_EXCEPTION`；没有观察到 `0x1e1` syscall（探针当前只跑到 `msedge_elf.dll` 早期初始化，尚未进入会调用 WinRT 工厂的完整 `msedge.dll` 流程）
- 已知边界：探针包未包含 365MB `msedge.dll`；完整 Edge 启动仍依赖 DesktopUser 范围的 Win32k/GDI/USER/CSRSS 实现，不能宣称 Edge 已启动。

### 4.6 构建产物指标
- 节数：33（与 Windows 10 19045 x64 原版对齐项保持）
- 导出：3,332（原版 3,091）
- 异常函数：1,510（原版 35,361）
- 重定位：10,230（63/65 块；原版 10,078）
- `dist/nt10krnl.exe`：1,151,120 字节，SHA256 `e42ad47db64ebc6e85dc1ffdc8f29ce15635fd004a6e1a55fbb4813c2006ab32`
- `dist/nt10krnl.pdb`：SHA256 `c2bf7e2c536421ac347713475071510d8a78e322a679a994e09365d420476614`
- `dist/BOOTX64.EFI`：SHA256 `6d963cfc8d697920df80be1ccc56a17cd3809d53a7e748af9f10c8ef5f7299c8`
- `dist/nt10krnl-esp.img`：SHA256 `06f071153f810ac435b1dbafb981292c818f9d4fa342f61cb209197003ff7a6a`

## 5. 尚未补齐 / 下一轮优先项（按交接缺口清单自查）

1. **完整 Edge 启动**：需要把 `msedge.dll` 纳入探针/分阶段加载，并补齐 DesktopUser 范围的 Win32k/GDI/USER/CSRSS/USER32；当前探针只验证到 `msedge_elf.dll` 早期退出。
2. **Nmap**：官方 `nmap.exe` 为 PE32 i386，QEMU 报 `RESULT=UNSUPPORTED_MACHINE`；需 WoW64/32 位 PE 子系统（本轮未假装可运行）。
3. **AFD 原生 DeviceIoControl 路径**：当前 ws2 桥已走 syscall `0x1e0` → AFD/lwIP，但 `\Device\Afd` 的 `NtDeviceIoControlFile` 原生 IOCTL 路径仍缺。
4. **网络/存储/系统服务**：virtio-net 真实网卡、CMLIB/regf 真实 SYSTEM hive（当前 `reactos_hive.c` 是自定义 NTH1 格式）、FAT/VFAT 磁盘驱动挂载、MSI/SCM/WMI。
5. `windows-nt-internals` skill：本环境仍未找到可安装来源，未安装、未阅读，待有可用 skill 源后补读并按其中接口对照。

## 6. Git
- 仓库：`Cyril-caibao/cyril-nt10`，分支 `nt10-exc-seh-port`；本轮提交见紧随其后的提交记录（Round 26）。
