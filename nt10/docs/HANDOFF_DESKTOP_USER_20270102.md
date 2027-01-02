# NT10 桌面 / 部分用户态 交接文档（2027-01-02，round37 最终）

> 接手对象：Agent-DesktopUser（桌面与部分用户态、Win32k USER/GDI 方向）
> 仓库：`/home/user/Doubao/chats/38463205363599362/nt10`（分支 `cyril-nt10`，本轮在 `nt10/nt10/` 工作）
> 原则：保留自研 NT10 私有 PE10 内核，**严禁 Wine / 任何兼容层 / ReactOS 整包替换**；只定向参考 ReactOS 源码并按 NT10 ABI 改造；不越界修改共享文件或他人文件。
> 本轮 round37 在 round35/36（提交 `4f548dc4`）之后继续推进：在桌面 / 部分用户态允许范围内把真实 PowerShell 7.4.6 / CoreCLR 探针推进到 **`coreclr_initialize` 返回 S_OK**，新增用户态 PE 映像映射器、CoreCLR 启动所需 IAT 桥与 `NtRaiseException` 第二机会终止垫片；中文交接见下方 **0G round37**。历史已推送基线：round36 `4f548dc4`、round34 `5b3f01fe`、round33 `ef75611e`、round32 `da1bfe9c`、round30 `16b833c3`；round36 及之前记录保留为历史留档。

---

## 0G. round37 最终（合并远端 round28 交接）：真实 PowerShell 7.4.6 / CoreCLR 探针到达 `coreclr_initialize` = S_OK，全量回归 PASS

> 本轮最终工作树基于 GitHub `cyril-nt10` 最新远端提交 `526e9531`（round28，已包含 round27 `e8b70934` 通过 `11a59dce` 合并桌面线原 round37 提交 `dd6cc1d4` 及另一 agent 的 round25/26/27/28 改动），合并提交见 `5dd04f8e`。已阅读远端 `docs/HANDOFF_20270102_ROUND26.md`、`ROUND27.md`、`ROUND28.md`。保留并接受其共享修复：`uefi_loader.c` 读取缓冲 4→16 MiB、`pe.c` entry_rva==0 返回 0、`syscall.c` compact user32 seed 门控 `nt10_mod_has_rva`、仅加载 msedge.dll 时覆盖 Edge 路径、PowerShell 保留默认 `C:\Python312\python.exe`、round28 共享内核对 `NtRaiseException`(0x167) 的真实派发（first!=0 复制 CONTEXT/EXCEPTION_RECORD 到用户栈并改 rip/rsp 到 ntdll`!KiUserExceptionDispatcher`(RVA 0xa0ee0)，first==0 按 ExceptionCode 终止进程）。本 agent 不修改共享文件，只在其上补齐桌面/用户态负责范围。

### 0G.1 本轮改了什么

1. **合并后保留/补齐 `GetModuleFileNameW` 用户态桥（`src/usermode_desktop/user32_edge.c`）**
   - 远端 round27 把 PowerShell 默认镜像路径恢复为 `C:\Python312\python.exe`（匹配 round37 tree pak 的 `python312\` 目录）。本 agent 在 `Nt10EdgeGetModuleFileNameW` 中保留整路径规范化：当 `hostfxr.dll` 已加载且返回路径尾部为 `python.exe` 时，整条改写为 `C:\Python312\pwsh.exe`（21 字符）；`msedge_elf.dll` 已加载时改写等长 `msedge.exe`；`hostfxr/hostpolicy/coreclr/clrjit/msedge_elf` 等 pack DLL 统一归到 `C:\Python312\` 前缀。即使共享层返回旧的 `C:\compat\python.exe` 也能正常解析到 `C:\Python312\pwsh.exe`。
2. **round37 原提交（已随 `11a59dce` 合入远端）**
   - 恢复并补齐 `user32_edge.c` 的 `TlsAlloc/TlsGetValue/TlsSetValue/TlsFree`、`VirtualAlloc`、`HeapAlloc` 导出及 `edge_patch_coreclr()` 调用；`nt10_user32.dll` 导出数 273 → 284。
   - CoreCLR 启动所需用户态 IAT 桥（REA/objdump 定位）：`CreateMutexW`/`ReleaseMutex` 伪句柄 `0x60000001`；`CreateThread`/`ResumeThread` 伪句柄 `0x60000010+`；`AddVectoredExceptionHandler` → `Nt10VehWrap` → ntdll `RtlAddVectoredExceptionHandler`(RVA 0x81780)；`GetSystemInfo` 桥接；`EnableWriteXorExecute=0`；ntdll `RtlDefaultNpAcl`(RVA 0xd6a90) 12 字节跳转补丁。
   - 动态函数表全局初始化 `INIT_DFT`：回放 `LdrInitializeThunk`(RVA 0x74c10) 的写入（`[nt+0x1812b8]=nt+0x1812b8`、`[nt+0x1812c0]=nt+0x1812b8`、`[nt+0x1812c8..1812d0]=0`、`[nt+0x1812b0/1812a8/16b450]=0`），修复 `RtlInstallFunctionTableCallback` 链表头为 0 崩溃。
   - 用户态 PE 映像映射器 `edge_map_image_from_file`：经 KernelBase `CreateFileW/ReadFile/GetFileSize/CloseHandle` 读取 RAMFS，解析 PE、`NtAllocateVirtualMemory`(0x18) 保留/提交、复制节、应用 `.reloc`（DIR64/HIGHLOW，delta=实际基址−`0x180000000`）、`NtProtectVirtualMemory`(0x50) 设页保护，日志 `MAP_IMG_OK`；`Nt10EdgeLoadLibraryW/ExW` 失败回退调用。
   - ntdll `NtRaiseException`(syscall 0x167) 用户态垫片：`edge_patch_coreclr` 改写 ntdll RVA `0x9fd20` 为 `mov rax, imm64; jmp rax` → `Nt10NtRaiseException`，记录 `NTRAISE/NTRAISE_RIP` 后按第二机会未处理异常调用 `NtTerminateProcess(-1, ExceptionCode)`，避免 `RtlRaiseException` → `RtlRaiseStatus` 栈溢出递归。
   - `src/reactos_edge_loader.c` 的 `edge_patch_module_iat` 扩到 16 个 hook 并识别 PowerShell pack；`env/make_powershell_pak.py` 打包 9 个 tree 文件到 `python312\`；`env/run_qemu_powershell.sh` 输出 CoreCLR 里程碑摘要。
3. **合并后小修**：`env/make_edge_pak.py` 的 `CFGMGR32.dll` 路径改为与 `env/build_stub_dlls.py` 实际生成的 `build/compat/stubs/CFGMGR32.dll` 同大小写（Linux 区分大小写；缺少 stubs 时先运行 `python3 env/build_stub_dlls.py`）。

### 0G.2 本轮实测结果（2027-01-02 最终工作树）

- `./env/build_usermode_desktop.sh > logs/build_usermode_round37_final2.log 2>&1`：**EXIT=0**；`dist/usermode_desktop/nt10_user32.dll` **53,248 B、exports=284**、sha256 `33fef2066f144267d661a4550cbecc048c63e9ff367913c7d79e6287823ea792`；win32u(1316)/gdi32(102)/shell32(9)/shlwapi(14)/oleaut32(31)/ole32(24)。
- `./env/build_nt10.sh > logs/build_round37_final2.log 2>&1`：**EXIT=0**；`dist/nt10krnl.exe` **4,137,104 B**、sha256 `bea511c28bb8993a98d1b792b34c7c81b612a9b74cc4eef1dd7e448678bdf418`；PDB sha256 `6a79a714d4f04180dcbe7c61298e87894daf036ffa64f5094450144ce4cce26d`；`BOOTX64.EFI` sha256 `4a3da29ccba25f643ca3fedb1c08069ae9f7a332dbc71ccd930f13a4312bbcb3`；`nt10krnl-esp.img` sha256 `97dc46a2d818fb5ce92ccdd8acb236fd8a30f1a83e2d218c2352555ea7c36eb8`。PE10 对比：sections **33**、exports **3335**、reloc_entries **12388**、exception_functions **4282**，`SizeOfHeaders/ImageBase/SectionAlignment/FileAlignment/Machine/Characteristics` 等同原版检查项全部 true。
- PowerShell 探针（合并 round28 内核后重跑：`./env/run_qemu_powershell.sh > logs/run_round37_final2_ps.out 2>&1`，完整串口 `logs/qemu_ps_serial_round37_final2.log`；round27 基线日志为 `logs/run_round37_final_ps.out` / `logs/qemu_ps_serial_round37_final.log`）：
  - `HOOK_NTRAISE 200000000 20009fd20 200d0a970`、`INIT_DFT 200000000 2001812b8 2001812b8`；
  - `MAP_IMG_OK 52600000 c8d000 fffffffed2600000`（System.Private.CoreLib.dll）；
  - **`CLRINIT_HR 0 5043ec30 1`** —— 真实 CoreCLR `coreclr_initialize` 返回 **S_OK**，AppDomain 句柄 `0x5043ec30`、domain id 1；
  - `MAP_IMG_OK 53f00000 24000 fffffffed3f00000`（pwsh.dll）；随后缺少 `C:\Python312\System.Runtime.dll`（tree pak 只含 9 文件），CoreCLR 抛托管异常 `e0434352`：`RAISE_EXC e0434352 1 5` → `VEH_IN e0434352 1 201663c00` → `VEH_RET e0434352 1 0` → `NTRAISE e0434352 0 1` → `NTRAISE_RIP 20032cf19 7001f1c0 7001eb60` → 内核 round28 日志 `[raise] NtRaiseException code=0xe0434352 addr=0x20032cf19 first=0 ctx=0x7001eb60` → `PYTHON_ATTEMPT_EXIT status=3762504530`（**0xE0434352**），无栈溢出递归。按远端 round28 反汇编结论，`ntdll!RtlRaiseException` 自己先调 `RtlDispatchException`(0x51260) 返回 FALSE 后才以 first=0 调 `NtRaiseException`，后续需解决 `RtlDispatchException` 未命中 CoreCLR SEH/VEH 处理器的问题（共享内核/ntdll 层）。
- `./env/run_qemu_m1.sh > logs/run_round37_final2_m1.out 2>&1`（round28 合并内核重跑）：**QEMU_M1_PASS / NT10_SELFTEST_PASS**，`kernel selftest failures=0`；串口 `logs/qemu_m1_serial.log` 中 `[win32k-user] PASS (fail=0)`、`[win32k-input] PASS`、`[win32k-display] PASS`、`[agent-desktop] Win32k USER/GDI display/input/explorer/syscall selftests fail=0`、`NT10_R3_SYSCALL_PASS`。
- `./env/build_usermode_desktop_r3.sh` + `./src/usermode_desktop/run_win32u_r3.sh > logs/run_round37_final2_r3.out 2>&1`：**R3_USER32_PASS / WIN32U_R3_PASS**，`PYTHON_ATTEMPT_EXIT status=0`。
- `./src/usermode_desktop/run_desktop_shot.sh > logs/run_round37_final2_shot.out 2>&1` + `snap_to_png.py`：**DESKTOP_SHOT_PASS**；生成 `artifacts/nt10_desktop_round37_final2_{1,2,3}.png`（round27 基线为 `..._final_{1,2,3}.png`），与 round36/round33 三张图同哈希（本轮未改桌面绘制像素）：`e0df48d62bda0beafe204b1692b26f04e963198d313f1acc9905a3809be90ebf`（桌面+Notepad）/`8775860d00ccab024e7e7ae561c12ceb760902d23568ff528da36b139f933530`（Start 菜单）/`d6a5fc749dffd8c963919fe006aa4959c8eb31418f9380bc0e47ddb3444ea8de`（File Explorer）。
- Edge 大 payload 探针（`python3 env/make_edge_pak.py --with-msedge-dll build/compat/edge_modules_full.pak` + `./env/run_qemu_edge.sh > logs/run_round37_final2_edge.out 2>&1`，完整串口 `logs/qemu_edge_serial_round37_final2.log`；合并 round28 前后两次运行结果一致，round27 基线日志为 `logs/run_round37_final_edge.out` / `logs/qemu_edge_serial_round37_final.log`）：
  - 380 MB module pack（35 模块，含真实 365 MB `msedge.dll`、`msedge_elf.dll`、`gdi32full.dll` 等），600 MB FAT32 ESP、2560 MiB RAM；成功 post-init `msedge_elf.dll`/`msedge.dll` DllMain，`LoadLibraryW("C:\compat\msedge.dll") -> 0x202500000`，`GetProcAddress(msedge.dll, "ChromeMain") -> 0x2039c5470 OK`；
  - 进入 msedge.dll 后在 `msedge.dll+0x8e75469`（字节 `cc 0f 0b`）触发 `NT10_USER_EXCEPTION vector=13 err=0x32`，当时栈上正在构造 `C:\compat\icudtl.dat` 宽字符路径（本地工作区没有 Edge 的 `icudtl.dat/resources.pak/*.pak/v8_context_snapshot.bin/en-US.pak` 资源文件，无法完成资源加载）。远端 round27 在带完整资源文件的机器上记录的是同一 ChromeMain 之后 `msedge.dll+0x8db0541`（`cc 0f 0b cc`）`FATAL:base\message_pump_win...` + `vector=13 err=0x32`。两处都表明 Edge 真实进入 365 MB `msedge.dll`，但尚未到窗口/无截图，不能宣称 Edge 启动成功。

### 0G.3 诚实边界（未完成，不隐瞒）

- **PowerShell 仍未完整启动**：已证明真实 `pwsh.exe` → hostfxr/hostpolicy → CoreCLR `coreclr_initialize = S_OK`；执行 `pwsh.dll` 需 128 个托管程序集约 83.5 MB，而共享 `uefi_loader.c` 固定 tree/rootfs 各 24 MiB、共享 `pe.c` rootfs 最多 64 项，本职责范围不能改共享限制，也不能伪造成功，所以停在缺失 `System.Runtime.dll` 的托管异常；合并 round28 后 `NtRaiseException` 已经转发真实内核 syscall 0x167，内核日志确认 `first=0` 终止（first!=0 派发路径代码已在共享 `syscall.c`，但本次未走到 first!=0 的 KiUserExceptionDispatcher 帧），`RtlDispatchException` 命中 CoreCLR SEH/VEH 的真实用户态异常派发链仍未打通（共享内核/ntdll 层）。
- `NtCreateThreadEx`/`NtCreateMutant` 仍是用户态伪句柄，CLR 终结器线程/第二线程未真实运行；`NtRaiseException`(0x167) 仅在 PowerShell 探针路径 patch ntdll stub，共享 `syscall.c` 通用路径仍未实现用户态异常派发（`KiUserExceptionDispatcher`/`RtlDispatchException` 链）。
- Edge 完整启动仍被共享内核/用户态缺口的 FATAL failfast 阻挡：本工作区实测 `msedge.dll+0x8e75469`（缺 Edge 资源数据导致 `icudtl.dat` 路径加载失败路径）；远端 round27 实测 `msedge.dll+0x8db0541` `message_pump_win` FATAL 后被 `__security_check_cookie` failfast。根因（栈 cookie / LoadConfig / DllMain 顺序或资源路径）需后续在共享内核与 Edge 专项继续定位，本轮不伪造窗口或截图。
- 桌面视觉像素本轮未变；ReactOS 完整 USER/GDI 启动链等边界与 0E/0F 相同（共享内核桩限制）。

### 0G.4 本轮复现命令

```bash
cd /home/user/Doubao/chats/38463205363599362/nt10/nt10
./env/build_usermode_desktop.sh > logs/build_usermode_round37_final2.log 2>&1
./env/build_nt10.sh > logs/build_round37_final2.log 2>&1
./env/run_qemu_powershell.sh > logs/run_round37_final2_ps.out 2>&1
cp logs/qemu_ps_serial.log logs/qemu_ps_serial_round37_final2.log
./env/run_qemu_m1.sh > logs/run_round37_final2_m1.out 2>&1
./env/build_usermode_desktop_r3.sh > logs/build_r3_round37_final2.log 2>&1
./src/usermode_desktop/run_win32u_r3.sh > logs/run_round37_final2_r3.out 2>&1
./src/usermode_desktop/run_desktop_shot.sh > logs/run_round37_final2_shot.out 2>&1
python3 src/usermode_desktop/snap_to_png.py logs/qemu_desktop_shot_serial.log artifacts/nt10_desktop_round37_final2
python3 env/build_stub_dlls.py > logs/stubs_round37_final.log 2>&1   # 需要时补 CFGMGR32 等 stub
python3 env/make_edge_pak.py --with-msedge-dll build/compat/edge_modules_full.pak
./env/run_qemu_edge.sh > logs/run_round37_final2_edge.out 2>&1
cp logs/qemu_edge_serial.log logs/qemu_edge_serial_round37_final2.log
```

---

## 0F. round35/36 本轮增量（最终交付，2027-01-02）：Edge API-set/AppModel 用户态桥 + `exit_status=13` 根因修复

用户要求：继续完善，并把 Edge 探针 `exit_status=13` 在职责范围内修复；保留 NT10 私有 PE10 内核与启动链，严禁 Wine / 任何兼容层，只改桌面 / 部分用户态允许文件，不改共享 `syscall.c`/`pe.c`/`uefi_loader.c` 等。

### 0F.1 本轮改了什么

1. **原生 API-set / AppModel 用户态解析器（round35，`src/usermode_desktop/user32_edge.c`）**
   - 新增 USER32 导出：`Nt10EdgeLoadLibraryW/ExW/A/ExA`、`AppPolicyGetProcessTerminationMethod`、`AppPolicyGetThreadInitializationType`、`AppPolicyGetShowDeveloperDiagnostic`、`AppPolicyGetWindowingModel`、`AppPolicyGetMediaFoundationCodecLoading`。
   - `api-ms-win-appmodel-*` 解析到本 USER32 模块；`api-ms-win-*`/`ext-ms-*` 其他契约解析到 KernelBase / SHELL32 / ucrtbase（与 PEB ApiSetMap 路由一致）；真实 DLL 路径回退到 NT10 动态加载 syscall 0x1F0/0x1F7。
   - `src/reactos_edge_loader.c` 在 Edge pack 场景（主镜像导入 `msedge_elf.dll`）把主镜像 `python.exe(msedge.exe)` 与 `msedge_elf.dll` 的 KERNEL32 `LoadLibrary*` IAT 槽改接到上述原生 USER32 导出，不引入任何兼容 DLL。
2. **REA 静态逆向定位 `exit_status=13`（round36）**
   - 对 `compat/tools/edge/extracted/msedge.exe` 反汇编确认：`main` 在 `0x76f96` 调用 `0x78be1` 做启动路径校验；`0x78ecb` 调 `0x617a0` 取模块路径，`0x2c950` 取 basename，必须与 RVA `0x3c37b0` 的 UTF-16 `L"msedge.exe"` 大小写不敏感相等（长度 10），否则写 error code `0xd` 并让 `main` 直接返回 13；此前日志里 `AppPolicyGetProcessTerminationMethod` 的延迟解析发生在 CRT `exit()`，只是退出路径，不是 13 的原因。
   - 根因有两层：① 探针把 `msedge.exe` 放在 `\compat\python.exe` 启动，模块名是 `python.exe`；② 共享 `syscall.c` 的 `sys_dyn_get_module_filename`（0x1F6）对 `hModule=NULL` 会查 base==0 失败并静默返回 0（Windows 语义应返回主模块路径）。
3. **`GetModuleFileNameW` 用户态桥 + IAT 扩槽（round36）**
   - `nt10_user32.dll` 新增导出 `Nt10EdgeGetModuleFileNameW`：`hmod==0` 映射到主镜像基址 `0x180000000` 后调 0x1F6；若返回路径尾部 10 字符为 `python.exe`，就地改写为等长 `msedge.exe`（同时解决 NULL hModule 和探针改名两个问题）；非零 hModule 原样转发。
   - `src/reactos_edge_loader.c` 的 `edge_patch_module_iat` 由 4 个 hook 扩到 5 个（新增 `GetModuleFileNameW`），主镜像和 `msedge_elf.dll` 各重定向 4 个 KERNEL32 IAT 槽（共 8 槽：主镜像 4 槽 + `msedge_elf.dll` 4 槽）。
4. **高地址用户指针绕行（round36，实测发现后当场修复）**
   - Edge CRT 堆使用高位 top-down 地址（日志可见 `0x7dbc000d8000` 等），超过共享 syscall `user_ptr_ok` 的 `< 1<<39` 检查上限，导致修完路径比较后 `LoadLibraryExW` 的路径在共享 syscall 0x1F0 里静默失败（第一版 Edge 日志只有 `nr=0x1f0` 而无 `[dynload]` 行）。
   - `user32_edge.c` 的 `edge_resolve_wide` 与 `Nt10EdgeGetModuleFileNameW` 增加 USER32 镜像内低地址静态缓冲区中转：宽/ANSI 路径先拷贝到低地址再调 0x1F0/0x1F7；`GetModuleFileNameW` 先写到低地址临时缓冲区、改写尾部并检查大小后拷回调用方缓冲区。

### 0F.2 本轮实测结果（2027-01-02）

- `./env/build_usermode_desktop.sh`：**EXIT=0**；`nt10_user32.dll` exports=**273**，**39,936 B**，sha256 `108dc1e9930514cafc3e61ce54d47573fcb727bd7726f163a922d4b0a5a12853`；同时重建 win32u(1316)/gdi32(102)/shell32(9)/shlwapi(14)/oleaut32(31)/ole32(24)。
- `./env/build_nt10.sh > logs/build_round36_full.log 2>&1`：**EXIT=0**；`dist/nt10krnl.exe` **4,112,016 B**（低于共享 loader 上限 4,128,768 B，余量 16,752 B），sha256 `f5aa243fb5837d2d524b6b51cac014d8a75277704b2d428a132eb476d4c8f2bd`；PDB sha256 `e346eb77…`；`BOOTX64.EFI` sha256 `b1580314…`；`nt10krnl-esp.img` sha256 `c97f4b3e…`；PE10 对比：sections 33、exports 3335、reloc 12356、exception_functions 4276。
- Edge 探针：先 `python3 env/make_edge_pak.py`（重建 28 模块 pack），再 `./env/run_qemu_edge.sh > logs/run_round36_edge_2.out 2>&1`：
  - `[edge-iat] python.exe(msedge.exe): redirected 4 ...`、`[edge-iat] msedge_elf.dll: redirected 4 ...`、`[edge-iat] API-set bridge PASS (slots=8, resolver=0x200907c10)`；
  - `[dynload] GetModuleFileNameW(0x180000000) -> "C:\Python312\python.exe" (23 chars)` 经用户态桥改写为 `...\msedge.exe` 后通过 `0x78be1` 的 basename 校验；
  - `[dynload] LoadLibraryW("C:\Python312\msedge.dll")` → `[dynload] msedge.dll : NOT_IN_ROOTFS` → `FAILED`，随后 Edge 自己输出 `Failed to load Chrome DLL from C:\Python312\msedge.dll: Error (0x1) while retrieving error. (0x2)`；
  - 最终 `[python] original python.exe called NtTerminateProcess: handle=0x0 exit_status=7, ticks_while_CPL3=26`。**`exit_status=13` 已消除**（不再进入 13 分支），当前停在真实加载 `msedge.dll` 失败返回 7。
- `./env/run_qemu_m1.sh > logs/run_round36_m1.out 2>&1`：**QEMU_M1_PASS / NT10_SELFTEST_PASS**，`[result] kernel selftest failures=0`；`[win32k-user] ... PASS (fail=0)`、`[agent-desktop] ... fail=0`、`NT10_R3_SYSCALL_PASS`。
- `./src/usermode_desktop/run_desktop_shot.sh > logs/run_round36_shot.out 2>&1`：**DESKTOP_SHOT_PASS**；生成 `artifacts/nt10_desktop_round36_{1,2,3}.png`，与 round34/33 三张图 sha256 完全一致（本轮未改桌面绘制像素）：`e0df48d6…` / `8775860d…` / `d6a5fc74…`。
- `./env/build_usermode_desktop_r3.sh` + `./src/usermode_desktop/run_win32u_r3.sh > logs/run_round36_r3.out 2>&1`：**R3_USER32_PASS / WIN32U_R3_PASS**，`PYTHON_ATTEMPT_EXIT status=0`。

### 0F.3 诚实边界（未完成，不隐瞒）

- **`msedge.dll` 无法在本职责范围内送入内存**：该 DLL 为 365 MB，而共享 `src/uefi_loader.c` 固定只把 `\compat\modules.pak`（上限 32 MB）、`\compat\rootfs.pak`（上限 24 MB）等加载给内核，共享 `src/pe.c` 的动态加载也只从 `rootfs.pak` 查找；ESP 当前剩余约 70 MB 且 loader 上限不可改。因此 Edge 在 `LoadLibraryExW("C:\Python312\msedge.dll")` 处得到 `NOT_IN_ROOTFS` 并返回 7。要越过这一层需要修改共享 loader/PE 文件或引入新的内核磁盘加载通道，超出本轮桌面允许修改范围，本轮没有擅自改共享文件，也没有用假 DLL/兼容层伪造成功。
- Edge 完整启动仍受共享 loader、API-set 之外的 Win32 用户态 API 缺口限制；本轮只宣称 `exit_status=13` 根因修复到退出码 7 且真实发起 `msedge.dll` 动态加载，不宣称 Edge 启动成功。
- ReactOS 完整 USER/GDI 启动链缺口与 round34 边界相同（共享内核桩 `PsGetCurrentThreadWin32Thread`、`PsSetThreadWin32Thread`/`PsEstablishWin32Callouts` 等不在本 Agent 可改文件）。

### 0F.4 本轮复现命令

```bash
cd /home/user/Doubao/chats/38463205363599362/nt10/nt10
./env/build_usermode_desktop.sh > /tmp/build_um_r36b.log 2>&1
./env/build_nt10.sh > logs/build_round36_full.log 2>&1
python3 env/make_edge_pak.py
./env/run_qemu_edge.sh > logs/run_round36_edge_2.out 2>&1
./env/run_qemu_m1.sh > logs/run_round36_m1.out 2>&1
./src/usermode_desktop/run_desktop_shot.sh > logs/run_round36_shot.out 2>&1
python3 src/usermode_desktop/snap_to_png.py logs/qemu_desktop_shot_serial.log artifacts/nt10_desktop_round36
./env/build_usermode_desktop_r3.sh
./src/usermode_desktop/run_win32u_r3.sh > logs/run_round36_r3.out 2>&1
```

---

## 0E. round34 本轮增量（最终交付，2027-01-02）：ReactOS DefWindowProc / 非客户区剩余语义接入 NT10 USER

用户要求：round33 推送 GitHub 后继续完善，把 ReactOS 在工作范围内的优势继续迁到 NT10；保留自研 NT10 私有 PE10 内核与启动链，严禁 Wine/任何兼容层，不越出桌面 / 部分用户态职责边界。本轮不改 ReactOS 全量树文件，也不改共享内核文件，只在允许范围内把 ReactOS `ntuser/defwnd.c`、`ntuser/nonclient.c` 仍缺的默认窗口过程语义补进 NT10 自研 Win32k USER。

### 0E.1 本轮改了什么

1. **`src/win32k_user.c`：DefWindowProc 补齐 ReactOS 语义**
   - `WM_SYSCOMMAND`：按 `wParam & 0xfff0` 匹配命令；`SC_MINIMIZE`/`SC_MAXIMIZE`/`SC_RESTORE` 调 `w32k_user_show_window` 真实改变窗口状态；`SC_CLOSE` 发送 `WM_CLOSE` 并返回结果；`SC_SIZE`/`SC_MOVE` 返回 0（模态移动/缩放循环未建模，与现有输入路由边界一致）。
   - `WM_GETICON` / `WM_SETICON`：新增每窗口图标属性表（64 项，`ICON_SMALL=0`、`ICON_BIG=1`、`ICON_SMALL2=2`），支持 `ICON_SMALL2`、非法索引返回 0、未设置时回退窗口类 `hicon`/`hicon_sm`；`WM_SETICON` 返回旧图标（首次为类图标），与 ReactOS `DefWndGetIcon`/`DefWndSetIcon` 及 `atomIconProp`/`atomIconSmProp` 对齐；`WM_NCDESTROY` 与窗口销毁清理属性。
   - `WM_NCLBUTTONDBLCLK`：标题栏（`HTCAPTION`）且存在 `WS_CAPTION | WS_MAXIMIZEBOX` 时在 `SC_MAXIMIZE` / `SC_RESTORE` 间切换，参考 ReactOS `NC_HandleNCLButtonDblClk`。
   - `WM_NCLBUTTONDOWN`：标题栏左键按下发送 `SC_MOVE + HTCAPTION`（`SC_MOVE+2`），供消息钩子/应用观察；实际拖动循环仍由 `win32k_input.c` 的鼠标捕获路由负责。
   - `WM_PRINT` / `WM_PRINTCLIENT`：按 `PRF_CHECKVISIBLE` 跳过隐藏窗口、`PRF_ERASEBKGND` 发送 `WM_ERASEBKGND`、`PRF_CLIENT` 发送 `WM_PRINTCLIENT`、`PRF_CHILDREN` 递归子窗口；`PRF_NONCLIENT`/`PRF_OWNED` 保持与 ReactOS `DefWndPrint` 相同的 TODO 边界。
   - `WM_SYSCOLORCHANGE`：递归使本窗口及所有子窗口 invalidate（带擦除）；`WM_DEVICECHANGE` 返回 TRUE；`WM_DESTROY`/`WM_NCDESTROY` 清理。
2. **`src/win32k_user.c`：`ShowWindow` 的 `WM_SIZE` 参数**：`wParam` 按当前状态发送 `SIZE_MINIMIZED(1)` / `SIZE_MAXIMIZED(2)` / `SIZE_RESTORED(0)`，不再恒为 0。
3. **`src/win32k_core.c`：维护真实 `WS_MAXIMIZE` 样式位**：新增 `WS_MAXIMIZE 0x01000000`；窗口最大化置位、最小化/还原/显示清除，并同步清 `WS_MINIMIZE`。这既对齐 Win32 `IsZoomed` 所依赖的窗口样式语义，也让标题栏双击能根据当前样式正确切换最大化/还原（本轮首轮自检即因缺该位导致第二次双击无法还原，已当场修复）。
4. **`src/win32k_input.c`：非客户区按钮命令去重**：`in_perform_nc_command` 发送 `WM_SYSCOMMAND` 后检查窗口状态/是否仍存在；若 `DefWindowProc` 已处理 `SC_CLOSE`/`SC_MINIMIZE`/`SC_MAXIMIZE`，输入层不再重复销毁或重复 `ShowWindow`，同时保留“应用吞掉 `WM_SYSCOMMAND` 时输入层兜底”的旧行为（输入自检的 `it_wndproc` 覆盖此分支）。
5. **自检**：`win32k_user_selftest` 新增 `NT10IconCls`（类图标 0x111/0x222，覆盖 `WM_GETICON`/`WM_SETICON`/`ICON_SMALL2`/非法索引、`SC_MINIMIZE`/`SC_RESTORE`、标题栏双击最大化并再还原、`WM_DEVICECHANGE`、`SC_CLOSE` 销毁）与 `NT10PrintCls`（`PRF_ERASEBKGND`/`PRF_CLIENT`/`PRF_CHECKVISIBLE`/`PRF_CHILDREN` 父子共 2 次 `WM_PRINTCLIENT`、隐藏窗口不绘制、`WM_SYSCOLORCHANGE` 使父子 dirty）。

### 0E.2 本轮实测结果（2027-01-02）

- `./env/build_nt10.sh > logs/build_round34_full3.log 2>&1`：**EXIT=0**；`dist/nt10krnl.exe` **4,109,968 B**（`0x3EB5D0`；低于共享 loader 有效上限 `0x3F0000`=4,128,768 B，余量 18,800 B）；sha256 `29f8b3d19180f7e65b52c33ed8a4a4c9d0b2c6f4cbe0d7f16fee15fa8b6e92e8`；PDB sha256 `a0385fea…`；`BOOTX64.EFI` sha256 `e9dd1283…`；`nt10krnl-esp.img` sha256 `7d73ae59…`；PE10 对比：sections 33、exports 3335、reloc_entries 12356、exception_functions 4275。
- `./env/run_qemu_m1.sh > logs/run_round34_m1.out 2>&1`：**QEMU_M1_PASS / NT10_SELFTEST_PASS**，`[result] kernel selftest failures=0`；`[win32k-user] ... PASS (fail=0)`（round34 新用例全部通过），`win32k-display`/`win32k-input` 等全部 PASS，`NT10_R3_SYSCALL_PASS`。
- `./src/usermode_desktop/run_desktop_shot.sh > logs/run_round34_shot.out 2>&1`：**DESKTOP_SHOT_PASS**；生成 `artifacts/nt10_desktop_round34_{1,2,3}.png`，sha256 与 round33 三张图完全一致（`e0df48d6…` / `8775860d…` / `d6a5fc74…`），因为本轮只补窗口过程/状态语义，不改变桌面绘制布局。
- `./src/usermode_desktop/run_win32u_r3.sh > logs/run_round34_r3.out 2>&1`：**R3_USER32_PASS / WIN32U_R3_PASS**，`PYTHON_ATTEMPT_EXIT status=0`。
- Edge 探针回归 `./env/run_qemu_edge.sh > logs/run_round34_edge.out 2>&1`：`python.exe exit_status=13`，与 round33/32/30 相同，没有新增回归；Edge 完整启动仍受职责边界外共享 loader/API-SET/syscall 缺口限制，本轮未宣称解决。

### 0E.3 诚实边界（未完成，不拖到下一轮隐瞒）

- `SC_MOVE` / `SC_SIZE` 的模态移动/缩放消息循环（ReactOS `DefWndDoSizeMove`）未在 DefWindowProc 中建模；标题栏/边框拖动仍由 `win32k_input.c` 的捕获与 hit-test 路由完成。
- `WM_PRINT` 的 `PRF_NONCLIENT` / `PRF_OWNED` 与 ReactOS `DefWndPrint` 一样保持 TODO；`PrintWindow` syscall（0x1490）仍走已有的窗口表面 BitBlt 实现。
- 图标句柄按不透明 HICON 值保存/回传，与现有 GDI 图标句柄模型一致；未新增真实图标资源解码器。
- ReactOS 完整 USER/GDI 启动链仍被共享内核桩阻挡（`PsGetCurrentThreadWin32Thread` 返回 0、`PsSetThreadWin32Thread`/`PsEstablishWin32Callouts` 为空、`MmCreateSection`/`MmMapViewInSessionSpace` 未实现），不属于本 Agent 可改文件；当前桌面仍由 NT10 自研 Win32k + Explorer 合成器提供，ReactOS 全量 `win32ss` 继续常驻链接并通过桥接/FreType 参与。

### 0E.4 本轮复现命令

```bash
cd /home/user/Doubao/chats/38463205363599362/nt10/nt10
./env/build_nt10.sh > logs/build_round34_full3.log 2>&1
./env/run_qemu_m1.sh > logs/run_round34_m1.out 2>&1
./src/usermode_desktop/run_desktop_shot.sh > logs/run_round34_shot.out 2>&1
python3 src/usermode_desktop/snap_to_png.py logs/qemu_desktop_shot_serial.log artifacts/nt10_desktop_round34
./src/usermode_desktop/run_win32u_r3.sh > logs/run_round34_r3.out 2>&1
./env/run_qemu_edge.sh > logs/run_round34_edge.out 2>&1
```

---

## 0D. round33 本轮增量（最终交付，2027-01-02）：ReactOS FreeType 真正接管 NT10 GDI 文本绘制

用户要求：在 round32 已提交并推送 GitHub 后继续完善，把 ReactOS 在工作范围内的优势继续迁移到 NT10；保留自研私有 PE10 内核与启动链，严禁 Wine/任何兼容层，不越出桌面 / 部分用户态职责边界。round32 的 ReactOS FreeType 仅完成 `InitFontSupport()` 初始化，没有参与真实文字输出；本轮把“ReactOS FreeType 字体引擎”接入 NT10 自研 GDI 的文本绘制与度量链路，并把全桌面/窗口/控件文字切到真实 FreeType 抗锯齿字形（旧 1bpp 点阵字体保留为失败回退）。

### 0D.1 本轮改了什么

1. **内置 ASCII 子集 TrueType 字体**：用系统 Noto Sans Regular（SIL OFL 1.1）经 fontTools `pyftsubset` 生成 ASCII 32..126 子集（去除 hinting/布局等表，**7,956 B**），以 C 数组形式编入 `src/ros_win32ss/nt10_ros_font_ascii.c`；不额外占用启动磁盘。字体数据由 ReactOS 链接进来的 FreeType 直接解析，不经过任何兼容层或 GDI 兼容 DLL。
2. **桥接口扩展** `src/ros_win32ss/nt10_ros_bridge.{c,h}`：新增
   - `nt10_ros_win32ss_ft_glyph(codepoint, pixel_size, out)`：调用 FreeType `FT_New_Memory_Face` / `FT_Set_Pixel_Sizes` / `FT_Get_Char_Index` / `FT_Load_Glyph(..., FT_LOAD_RENDER)`，输出真实 8-bit 灰度覆盖率位图、`advance`、`ascender`、`left/top` 等度量；按 12px 与 24px（GDI 字体 2x 缩放）分别设置像素尺寸。
   - `nt10_ros_font_ascii_ttf[]` 作为 ReactOS FreeType 的唯一内置字体源；失败/非 ASCII 时返回 0，由调用方回退旧点阵表。
3. **NT10 自研 GDI 文本路径切换**（`src/win32k_gdi.c`）：
   - `gdi_draw_text_clip()` 现在优先取 ReactOS FreeType 字形，按 `pen + ascender - top` 基线定位，逐像素用覆盖率做真实 alpha 混合（`gdi_blend_px`）写入 DC 的 DIB；`BK_OPAQUE` 背景清除、剪裁矩形、透明背景语义保持；FreeType 不可用或非 ASCII 自动回退原有 `nt10_font12_rows` 1bpp 点阵绘制。
   - `gdi_dc_text_extent()` 与居中/右对齐预度量统一改用 FreeType `advance`（`gdi_char_adv`），避免文字度量与绘制错位；仍保留 `h_out=16*scale`、`cy_out=12*scale` 的既有行高语义。
4. **构建与自检接入**：`env/agent_sources_desktop.txt` 登记 `ros_win32ss/nt10_ros_font_ascii`（`ros_win32ss` 条目 199 -> 200）；`src/agent_selftest_desktop.c` 新增 FreeType 'A' 12px 渲染断言并输出 `[agent-desktop] ReactOS FreeType glyph: ok=1 A 8x9 adv=8 asc=13`。
5. **测试适配抗锯齿**：文字从 1bpp 纯色变成 FreeType 灰度覆盖后，`src/win32k_display.c` 非活动标题文字检查改为接受 `0x6d..0xff` 灰阶混合像素；`src/usermode_desktop/win32u_r3_test.c` 红/蓝文字计数改为检查红/蓝主导的抗锯齿像素（不再要求纯 `0xff0000`/`0x0000ff` 单色），其余断言原样保留，并重新编译 `r3_user32_test.pak`。

### 0D.2 本轮实测结果（2027-01-02）

- `./env/build_nt10.sh > logs/build_round33_full2.log 2>&1`：**EXIT=0**；`dist/nt10krnl.exe` **4,103,824 B**（`0x3E9E90`；仍低于共享 loader 有效上限 `0x3F0000`=4,128,768 B，余量 24,944 B），sha256 `9ec2edddcd14ea45d3ba61a0e2e846c841b1f313b6e6b1f5feb089f16116728b`；PDB sha256 `046afbac…`；`BOOTX64.EFI` sha256 `efc17587…`；`nt10krnl-esp.img` sha256 `437dc53f…`；PE10 对比：sections 33、exports 3335、reloc 12356、exception_functions 4273。
- `./env/run_qemu_m1.sh > logs/run_round33_m1.out 2>&1`：**QEMU_M1_PASS / NT10_SELFTEST_PASS**，`[result] kernel selftest failures=0`；串口出现 `ReactOS FreeType glyph: ok=1 A 8x9 adv=8 asc=13` 与 `bridge: status=0xf (gdiInit+engMath+freetype) eng(100*3/7)=43`，`win32k-display` 及其他 win32k 自检全部 PASS。
- `./src/usermode_desktop/run_desktop_shot.sh > logs/run_round33_shot.out 2>&1`：**DESKTOP_SHOT_PASS**，实时内核合成三张新图：
  - `artifacts/nt10_desktop_round33_1.png`（桌面 + Notepad；sha256 `e0df48d6…`）
  - `artifacts/nt10_desktop_round33_2.png`（开始菜单；sha256 `8775860d…`）
  - `artifacts/nt10_desktop_round33_3.png`（File Explorer；sha256 `d6a5fc74…`）
  画面中标题栏、菜单、Notepad 正文、开始菜单磁贴、任务栏和资源管理器文字均已变为 Noto Sans 抗锯齿 FreeType 字形；窗口几何、壁纸、任务栏、开始菜单布局不变。
- `./env/build_usermode_desktop_r3.sh` + `./src/usermode_desktop/run_win32u_r3.sh > logs/run_round33_r3.out 2>&1`：**R3_USER32_PASS / WIN32U_R3_PASS**，`PYTHON_ATTEMPT_EXIT status=0`（ring3 完成文字绘制、GetPixel、GetTextExtentPoint32W、DrawTextW 等全部检查）。
- Edge 探针回归 `./env/run_qemu_edge.sh > logs/run_round33_edge.out 2>&1`：`python.exe exit_status=13`，与 round32/round30 相同，没有新增回归；Edge 完整启动仍受职责边界外共享 loader/API-SET/syscall 缺口限制，本轮未宣称解决。

### 0D.3 诚实边界（未完成，不拖到下一轮隐瞒）

- **ReactOS 完整 USER/GDI 子系统初始化仍未在启动时接管**：与 round32 相同，`PsGetCurrentThreadWin32Thread`/`PsSetThreadWin32Thread`/`PsEstablishWin32Callouts`/`MmCreateSection`/`MmMapViewInSessionSpace` 等共享内核桩不在本 Agent 可改范围；因此本轮只把 ReactOS FreeType 引擎真实用于 NT10 自研 GDI 文本，未宣称 ReactOS `NtUser*` 窗口管理器已接管桌面。
- **内置字体范围**：当前 FreeType 实际渲染的是内置 Noto Sans ASCII 32..126 子集（7,956 B），非 ASCII 字符仍走旧点阵/空白回退；若要完整多语言字体还需更大字体数据，受共享 loader 4MB 上限约束。FreeType 14 个可选格式模块仍未编入二进制（源码全保留，原因同 0C.4）。
- **桌面视觉**：FreeType 字形与原 1bpp 点阵字形相比像素宽度/字重略有变化（实测全部布局与窗口尺寸未变，截图确认），但未与商业 Windows 10 22H2 的 Segoe UI 逐像素对齐；仍不做兼容层或整包替换。

### 0D.4 本轮复现命令

```bash
cd /home/user/Doubao/chats/38463205363599362/nt10/nt10
./env/build_nt10.sh > logs/build_round33_full2.log 2>&1
./env/run_qemu_m1.sh > logs/run_round33_m1.out 2>&1
./src/usermode_desktop/run_desktop_shot.sh > logs/run_round33_shot.out 2>&1
python3 src/usermode_desktop/snap_to_png.py logs/qemu_desktop_shot_serial.log artifacts/nt10_desktop_round33
./env/build_usermode_desktop_r3.sh
./src/usermode_desktop/run_win32u_r3.sh > logs/run_round33_r3.out 2>&1
./env/run_qemu_edge.sh > logs/run_round33_edge.out 2>&1
```

---

## 0C. round32 本轮增量（最终交付，2027-01-02）：ReactOS 全量 win32ss 接入 NT10 私有内核

用户要求：把 ReactOS（用户称“react OS 原版”）**全量搬过来**并与 NT10 合并，绝对不能删减，从底层适配当前自研私有内核；同时**必须保留当前 NT10 私有 PE10 内核与启动链**，把 ReactOS 的优势真正连接到当前内核；严禁 Wine 等任何兼容层，不越出桌面 / 部分用户态职责边界。本轮已完成全量源码树、编译链接、内核内桥接与 QEMU 实测；仍有下文“诚实边界”列出的限制，未把未验证的能力说成已完成。

### 0C.1 全量 ReactOS win32ss 源码与编译接入

- **完整源码树** `src/reactos_win32ss_full/`：来自 ReactOS 仓库 `win32ss` 的 **1039 个原始文件（492 个 `.c`、200 个 `.h`，约 14MB）**，另随树保留 `_freetype/`（完整 FreeType 6.7MB 源码）、`_generated/{dib8gen.c,dib16gen.c,dib32gen.c}`、`crt_math/`。清单与每个文件的 size/sha256 在 `analysis/reactos_win32ss_full_inventory.json`（已更新为适配后的当前哈希；原始 win32ss 仍为 1039 文件）。
- **ABI 最小适配**：仅对 9 个 ReactOS 源文件里的 13 行符号做 NT10 私有内核适配（`_NTSYSTEM_` 下 `*PsProcessType` / `*PsThreadType` / `*IoFileObjectType` / `*ExEventObjectType` 去星号），文件为 `gdi/eng/engevent.c`、`user/ntuser/{desktop,kbdlayout,main,message,misc,ntstubs,power,winsta}.c`；未改 ReactOS 窗口管理器/GDI 逻辑。
- **编译包装与适配** `src/ros_win32ss/`：160 个 win32ss `.c` 包装（`ws_*.c`）+ 26 个 FreeType 对象包装（`ft_*.c`，含 TrueType/sfnt/smooth/psnames/pshinter/raster1 与 base）+ 3 个生成的 DIB 包装（`gen_*.c`）+ `brush_port.c`（把原 `brush.cpp` 605 行 1:1 降级成 C，保留全部 `BRUSH_*`/`NtGdi*Brush*` 入口）+ `nt10_ros_crt_adapter.c`（`malloc/free/fopen/fread/fwrite/_vscwprintf/atan2/floor/ceil` 等 22 个链接缺口在 NT10 池/文件系统上实现）+ 7 个 CRT math 包装 + `nt10_ros_bridge.c`。每个包装带 `__attribute__((minsize))`。
- **共享构建接入**：`env/agent_sources_desktop.txt` 新增 **199 个** `ros_win32ss/...` 编译项。`env/build_nt10.sh` 未改动，使用其固定 clang `-Isrc` include 与 `-Xclang -cfguard` 参数即可完整编译并链接。为满足共享 `uefi_loader.c` 的 4MiB 读取窗口（实际因 64KiB 分块检查，最大文件为 `0x3F0000` = 4,128,768 B），在完整保留全部源码的前提下，当前二进制编译的 FreeType 为 **核心子集**：未编译的可选模块对象为 `autofit/type1/cid/pfr/type42/winfnt/pcf/bdf/gzip/lzw/bzip2/cache`（12 个）+ `cff/psaux`（2 个）；对应 C 源、包装和 `src/reactos_win32ss_full/_freetype` 全部源码仍在仓库中，未删除。**这是当前共享 loader 4MiB 硬限制下的二进制裁剪，需在后续扩大 loader/加载方案后把剩余 FreeType 模块全部编译入镜像。**
- 内核内链接结果：全部 160 个 ReactOS win32ss 核心 `.c` 对象 + 3 个生成 DIB 对象 + 26 个 FreeType 对象 + 适配桥/CRT/math/brush 全部无未解析符号、无重复符号冲突；保留 NT10 自身的 PE10 启动链、调度、内存管理、I/O、原生 syscall 表与 Explorer/显示合成器。

### 0C.2 与 NT10 私有内核的真实连接（不是只拷源码）

- 新增 `src/ros_win32ss/nt10_ros_bridge.c`：调用真实 ReactOS 入口 `NtGdiInit()`、`EngMulDiv()`（GDI 引擎数学）、`InitFontSupport()`（初始化 ReactOS 自带 FreeType 字体引擎）；返回状态位 `0x01` 已初始化 / `0x02` NtGdiInit TRUE / `0x04` EngMulDiv 校验通过 / `0x08` FreeType 字体支持 TRUE。
- `reactos_desktop_init()` 在内核桌面子系统初始化时调用桥接；QEMU 串口实测：
  `[agent-desktop] ReactOS win32ss bridge: status=0xf (gdiInit+engMath+freetype) eng(100*3/7)=43`
  即 **status=0xf：NtGdiInit、GDI 引擎数学、FreeType 字体引擎三项真实执行成功**。
- `win32k_explorer.c` 的 Win10 开始徽标亚像素栅格化公式改用 `nt10_ros_win32ss_eng_muldiv()`，桌面真实绘制路径直接消费 ReactOS GDI 引擎数学；本轮新截图与 round30 最终截图逐字节一致（说明视觉无回归）。
- `win32k_syscall.c` 把 Win10 win32u 真实系统调用号 `0x12e2 NtGdiInit` 路由到 ReactOS `NtGdiInit`（返回 1），并加入 `agent_selftest_desktop.c` 自检断言。
- 现有自研 Win32k USER/GDI/Explorer/输入/软件显示合成器继续工作，未被 ReactOS 替换；ReactOS 全量 win32ss 以链接进 NT10 内核的常驻代码 + 桥接方式存在，两者通过桥接口连接。

### 0C.3 本轮实测结果（2027-01-02）

- `./env/build_nt10.sh > logs/build_round32_full2.log 2>&1`：**EXIT=0**；`dist/nt10krnl.exe` **4,094,096 B**（`0x3E7890`，低于 loader 实际有效上限 `0x3F0000`，余量 34,672 B），sha256 `fbfc29a3bbf25e8173ab2ee75dc9e5beab2e05c3ab4b9d92964fa4b2e608cc88`；PE10 对比：sections 33、exports 3335、reloc 12356、exception_functions 4272。
- `./env/run_qemu_m1.sh > logs/run_round32_m1.out 2>&1`：**QEMU_M1_PASS / NT10_SELFTEST_PASS**，`[result] kernel selftest failures=0`；桥状态 `0xf`；`win32k-input` / `win32k-explorer` / `win32k-syscall` 全 PASS；ring3 原生 syscall 自检 `NT10_R3_SYSCALL_PASS`。
- `./src/usermode_desktop/run_desktop_shot.sh > logs/run_round32_shot.out 2>&1`：**DESKTOP_SHOT_PASS**，三张实时内核合成桌面截图输出 `artifacts/nt10_desktop_round32_1.png`（桌面+Notepad）、`_2.png`（开始菜单）、`_3.png`（File Explorer）。三张 sha256 与 round30 最终截图完全一致（`451e6a97…`/`91eeed11…`/`03c6314c…`），说明加入全量 ReactOS 链接和桥接后桌面画面无变化。
- `./src/usermode_desktop/run_win32u_r3.sh > logs/run_round32_r3.out 2>&1`：**R3_USER32_PASS / WIN32U_R3_PASS**（ring3 加载并执行自研 `nt10_win32u/user32/gdi32.dll` 全链路）。
- Edge 探针回归 `./env/run_qemu_edge.sh > logs/run_round32_edge.out 2>&1`：内核正常启动、模块映射/导入解析正常，`python.exe exit_status=13` 与 round30 相同，未引入新的回归；Edge 完整启动仍沿用上一轮记录的职责边界外共享 loader/API-SET/syscall 缺口，不在本轮宣称已解决。

### 0C.4 诚实边界 / 未完成项（不拖到下一轮隐瞒）

- **ReactOS 完整 USER/GDI 子系统初始化尚未在启动时接管**：ReactOS `DriverEntry` / `NtUserInitialize` / `InitializeGreCSRSS` / `UserCreateHeap` / `KeAddSystemServiceTable` 等完整启动链会依赖 NT10 **共享内核文件**中目前仍是桩/返回 0 的 `PsGetCurrentThreadWin32Thread`（`src/compat_ps.c:80` 返回 0）、`PsSetThreadWin32Thread`（`:238` 空实现）、`PsEstablishWin32Callouts`（`src/compat_more_sys.c:210` 空实现）等 win32 线程字段与 callout。这些共享文件不在本 Agent 允许修改范围内，因此本轮没有强行执行完整 `NtUserInitialize`（强行调用会因 `gptiCurrent == NULL` 崩溃），而是把全量 win32ss 链接进内核、让 ReactOS GDI 引擎初始化/数学/FreeType 字体引擎真实运行，并把 `NtGdiInit` 系统调用接入；后续需共享内核维护方补齐 win32 线程字段/`PsEstablishWin32Callouts`，再继续接 `NtUserInitialize`/USER 窗口管理器。
- **FreeType 可选模块的二进制裁剪**：如 0C.1 所述，为适配共享 loader 4MiB 限制，14 个 FreeType 可选模块（12 个此前已禁用 + cff/psaux）未编入当前内核镜像；全部源码和包装仍保留。若“绝对不能有任何删减”要求连可执行镜像也包含全部 FreeType 格式驱动，需先获准扩大/替换共享 `uefi_loader.c` 的 4MiB 窗口，再恢复这 14 个对象编译。
- 尚未进行 ReactOS 完整窗口管理器端到端（ReactOS `NtUser*` 接管桌面、ReactOS 窗口创建/消息循环/GDI 绘制）实测；当前窗口/桌面/输入/合成仍由自研 NT10 Win32k 提供并通过 selftest 与照片采集验证。`brush_port.c` 为 C 移植，尚未在 ReactOS 完整初始化路径中运行验证；`IoSynchronousInvalidateDeviceRelations` 为兼容适配（返回成功）；`nt10_ros_crt_adapter.c` 中 `_vscwprintf` 变参宽度和 `fopen/fread` 的 NT10 运行时行为仍待完整 USER 初始化后续验证。
- 源码树提交范围：`src/reactos_win32ss_full/**`、`src/ros_win32ss/**`、为共享 `-Isrc` 构建复制到 `src/` 根的 ReactOS SDK/PSDK/DDK/NDK/FreeType 头文件与 freestanding shim（`string.h`/`stdlib.h`/`stdio.h`/`math.h`/`assert.h`/`intrin.h`/`excpt.h` 等），以及上述构建脚本列表、内核改动、桥接文件、文档、截图和日志。

### 0C.5 本轮复现命令

```bash
cd /home/user/Doubao/chats/38463205363599362/nt10/nt10
./env/build_nt10.sh > logs/build_round32_full2.log 2>&1
./env/run_qemu_m1.sh > logs/run_round32_m1.out 2>&1
./src/usermode_desktop/run_desktop_shot.sh > logs/run_round32_shot.out 2>&1
python3 src/usermode_desktop/snap_to_png.py logs/qemu_desktop_shot_serial.log artifacts/nt10_desktop_round32
./src/usermode_desktop/run_win32u_r3.sh > logs/run_round32_r3.out 2>&1
```

---

## 0. round31 本轮增量（最终交付，2027-01-02）

用户要求：继续实现其他用户态，并真实尝试运行 PowerShell；如果 PowerShell 不能正常运行，要修改本工作区内的报错；严禁任何兼容层，必须从底层实现并用 REA 分析原版，不得越出“桌面 / 部分用户态”职责边界。本轮已落地四个无 CRT/无 CRT 依赖的自研 user-mode DLL、PowerShell 7.4.6 真实启动探针、ring3 实测与失败根因定位；PowerShell 目前卡在**职责边界之外的共享 loader/syscall**，这不是本轮交付自研 DLL 能绕过的，文档如实标注。

### 0.1 新增四个自研 user-mode DLL（源码 + 导出 + 语义）

- `src/usermode_desktop/shell32_user.c` → `dist/usermode_desktop/nt10_shell32.dll`（5120 B，9 exports，sha256 前缀 `07c7e48a78709144`）：`SHGetFolderPathW/A`、`SHGetSpecialFolderPathW/A`（CSIDL 映射到 NT10 单用户 `C:\Users\User...` 路径）、`ShellExecuteW/A`（诚实返回 `SE_ERR_FNF=2`，NT10 暂无 CreateProcess）、`ShellExecuteExW`（清 hInstApp@+56 返回 0）、`SHGetKnownFolderPath`（`E_NOTIMPL`）；**`CommandLineToArgvW` 本轮已实现真实解析**：读 `PEB->ProcessParameters.CommandLine`，按 Windows 引号/反斜杠规则拆分，使用 `PEB->ProcessHeap` 调用 `ntdll!RtlAllocateHeap` 分配 `[argv 指针数组][UTF-16 字符串]` 块，调用方可用 `LocalFree`/`HeapFree` 正常释放（此前返回静态/C 空指针会导致 `LocalFree` 触发 `STATUS_HEAP_CORRUPTION`，已修）。该 DLL 新增唯一静态导入 `ntdll.dll!RtlAllocateHeap`。
- `src/usermode_desktop/shlwapi_user.c` → `nt10_shlwapi.dll`（3584 B，14 exports，sha256 前缀 `8fad30f7e04723ac`）：`PathMatchSpecW/A`、`PathIsRelativeW`、`PathFindFileNameW`、`PathRemoveFileSpecW`、`PathCombineW`、`PathAppendW`、`PathFileExistsW`(0)、`PathIsDirectoryW`(0)、`PathIsFileSpecW`、`StrCmpIW`、`StrCmpNIW`、`StrStrIW`、`StrStrW`。
- `src/usermode_desktop/oleaut32_user.c` → `nt10_oleaut32.dll`（6656 B，31 exports，sha256 前缀 `b3f4a3765f1591eb`）：BSTR 池（`SysAllocStringLen/SysAllocString/SysAllocStringByteLen/SysFreeString/SysStringLen/SysStringByteLen/SysReAllocString/SysReAllocStringLen`，LIFO 回收）、`GetErrorInfo`(S_FALSE)/`SetErrorInfo`、SafeArray（`SafeArrayCreateVector/AllocDescriptorEx/AllocData/Destroy/GetDim/GetElemsize/GetVartype/GetLBound/GetUBound/PutElement/SetRecordInfo/GetRecordInfoFromTypeInfo`）、Variant（`VariantInit/VariantClear/VariantChangeType/VariantChangeTypeEx/VarCyFromDec`）、`CreateErrorInfo`/`LoadTypeLibEx`/`QueryPathOfRegTypeLib`/`LoadRegTypeLib`；`VT_I4` 等元素大小映射本轮已修正。
- `src/usermode_desktop/ole32_user.c` → `nt10_ole32.dll`（5632 B，24 exports，sha256 前缀 `99ab6997d3d48852`）：`CoInitialize/CoInitializeEx/CoUninitialize`、`CoTaskMemAlloc/Realloc/Free`（16B 头存 size，LIFO）、`StringFromGUID2/CLSIDFromString/IIDFromString/CLSIDFromProgID`(CO_E_CLASSSTRING)、`ProgIDFromCLSID`(REGDB_E_CLASSNOTREG)、`CoCreateGuid`（RDTSC 种子 xorshift v4 GUID）、`CoCreateFreeThreadedMarshaler/CoRevokeInitializeSpy/CoRegisterInitializeSpy/CoGetContextToken/CoGetObjectContext/CoGetClassObject/CoUnmarshalInterface/CoMarshalInterface/CoGetMarshalSizeMax/CoReleaseMarshalData/CoWaitForMultipleHandles/CreateStreamOnHGlobal`（E_NOTIMPL/REGDB_E_CLASSNOTREG 诚实失败）。
- 静态导入核验：coreclr 的 ole32/oleaut32/user32 静态导入 missing=[]（24/31/263 exports 全覆盖）；`nt10_user32.dll` 263、`nt10_gdi32.dll` 102、`nt10_win32u.dll` 1316 exports 仍通过 round30 回归。
- 构建接入：`env/build_usermode_desktop.sh` 新增 `build_c_dll` 分支编译四个 DLL 并生成 export 计数校验；shell32 通过 `llvm-dlltool` 生成 `ntdll.dll!RtlAllocateHeap` 导入库；最新构建日志 `logs/build_usermode_round31_i.log`（`usermode desktop DLL build OK`）。
- 模块包接入：`env/make_edge_pak.py` 把 `ole32/oleaut32/shell32/shlwapi` 指向上述自研 DLL（`build/compat/edge_modules.pak` 28 modules / 14,406,752 B）；新建 `env/make_powershell_pak.py` 生成 PowerShell 三包（`powershell_modules.pak` 20 个模块、`powershell_tree.pak`、`powershell_rootfs.pak`，均低于 UEFI 24 MiB 上限）。

### 0.2 ring3 实测（新增探针 + Edge 回归）

- 新建 `src/usermode_desktop/usermode_r3_test.c`（`r3_main`，复用 `win32u_r3_test_start.obj`）、`env/build_usermode_r3_extra.sh`、`env/run_qemu_usermode_extra.sh`；`r31_usermode_test.pak` 本轮因加入 ntdll 依赖变为 2,050,336 B（注意：`dist/usermode_desktop/r31_usermode_test.pak` 已含原版 ntdll + 四个自研 DLL）。
- 探针覆盖：shlwapi 字符串/路径、shell32 文件夹路径与 **`CommandLineToArgvW` 真实 PEB 命令行解析（argc=3、argv[1]=="-c"、argv[2] 以 "imp" 开头）**、BSTR、SafeArray/Variant/TypeLib、ole32 COM init/CoTaskMem/GUID/CLSID/ProgID/CreateStreamOnHGlobal。
- 最终结果 `logs/run_round31_um_r3_e.out` + `logs/qemu_r31um_serial.log`：`[r3] R31_UM_R3_PASS`、`PYTHON_ATTEMPT_EXIT status=0`、`R31_UM_R3_PASS`（exit_status=0）。
- Edge 回归 `logs/run_round31_edge_c.out`：`[pack] mapped shell32/ole32/oleaut32/shlwapi @0x201b00000/...`，`python.exe SUMMARY: 269/269 resolved`，最终 `PYTHON_ATTEMPT_EXIT status=13`（与 round30 一致，未回归；先前 `status=3221226356 STATUS_HEAP_CORRUPTION` 是 CommandLineToArgvW 返回非堆指针被 LocalFree 导致，本轮改真实 heap 分配后恢复为 status=13）。

### 0.3 PowerShell 7.4.6 真实启动尝试与精确失败根因

- 在 `build/tool/powershell/zip/` 准备官方 PowerShell 7.4.6 win-x64 解压产物（`pwsh.exe` 272K、`hostfxr.dll` 343K、`hostpolicy.dll` 385K、`coreclr.dll` 4.9M、`clrjit.dll` 1.8M、`System.Private.CoreLib.dll` 13M、`System.Management.Automation.dll` 20M；`build/` 被 `.gitignore` 忽略），`env/run_qemu_powershell.sh` 将 `pwsh.exe` 放到 ESP `::/compat/python.exe` 并用专用三包启动 NT10。
- 实测日志 `logs/run_round31_ps_c.out` / `logs/qemu_ps_serial.log`：
  - pwsh.exe 静态导入 `118/118 resolved`；hostfxr `129/129`、hostpolicy `145/145`、coreclr `369/369`、clrjit `135/135` resolved；`[pack] mapped hostfxr/hostpolicy/coreclr/clrjit` 和 20+ 模块全部映射成功，powerShell 相关模块均被 NT10 loader 解析。
  - pwsh apphost 实际执行后向控制台写出 **`Failed to resolve full path of the current executable []`**，随后 `NtTerminateProcess`，出现 `NT10_USER_EXCEPTION vector=14 rip=0x200063526`（ucrtbase base 0x200600000+0x63526）。
  - **精确根因（只读分析 + 隔离 ring3 验证，未改共享文件）**：`pwsh.exe` apphost 在 RVA `0xb670` 循环调用 `GetModuleFileNameW(NULL, buf, 260)`；NT10 共享 `src/pe.c` 把 KERNEL32/KernelBase（含 api-ms alias）的 `GetModuleFileNameW` 重定向到 `0x7ff50000` 动态 trampoline（syscall `0x1F6`），而共享 `src/syscall.c` 的 `sys_dyn_get_module_filename(hmod, buf, size)` 只用 `pe_module_get(i, ...)` 找 `base == hmod`，**`hmod == NULL`（Windows 语义应取主可执行文件）永远匹配不到**，直接 return 0；隔离 ring3 测试确认 NT10 的 `ntdll!LdrGetDllFullName(0,&ustr)` 能返回 len=46 的 `C:\Python312\python.exe`，KernelBase IAT slot = ntdll!LdrGetDllFullName，但 KERNEL32 IAT slot（base 0x200200000 + RVA 0x824e0）被换成 `0x7FF50080` trampoline；即共享 loader 覆盖掉了正常 KernelBase 导出。
  - 另见共享 `pe_load_dynamic_module` 对 CoreCLR 启动时动态 `LoadLibraryW("api-ms-win-core-synch-l1-2-0")` / `LoadLibraryW("api-ms-win-core-fibers-l1-1-1")` 一律打印 `API-SET contract -> NOT A LOADABLE FILE` 并失败（本轮日志重复出现多次）。
  - **本 Agent 未越界修改**：`src/syscall.c`、`src/pe.c` 均属共享内核文件，不在本 Agent 允许修改文件清单内，因此 PowerShell 不能在本轮宣称已启动；需共享内核维护方修复 `sys_dyn_get_module_filename` 对 `hmod==0` 取主 exe（并返回正确完整路径），以及 `pe_load_dynamic_module` 支持 `api-ms-win-*` API-SET contract 映射；修复后下一阶段才会进入 hostfxr/hostpolicy/CoreCLR 托管运行时加载、TLS/线程/异常等验证。

### 0.4 本轮诚实边界 / 待提交

- 仍缺的用户态能力（本职责内）：`shell32` 的 ShellExecute 真正拉起进程需共享 CreateProcess；`SHGetKnownFolderPath` 仍 E_NOTIMPL；`ole32` 的 COM 类工厂/marshal 流仍是诚实失败；`shlwapi` 的 `PathFileExistsW`/`PathIsDirectoryW` 无文件系统后端返回 0；`nt10_user32`/`nt10_gdi32` 其余未实现导出/资源加载/DDE/菜单渲染等延续 round30 边界。
- PowerShell 现阶段被共享 `src/pe.c`/`src/syscall.c` 卡住；本 Agent 只在自身文件中改了 CommandLineToArgvW 等不越界项。
- 待提交文件（本轮未 commit/push）：新增 `src/usermode_desktop/{shell32_user.c,shlwapi_user.c,oleaut32_user.c,ole32_user.c,usermode_r3_test.c}`、`env/{build_usermode_r3_extra.sh,run_qemu_usermode_extra.sh,make_powershell_pak.py,run_qemu_powershell.sh}`、`dist/usermode_desktop/{nt10_shell32.dll,nt10_shlwapi.dll,nt10_oleaut32.dll,nt10_ole32.dll,nt10_*.lib,r31_usermode_test.pak}`、`build/usermode_desktop/usermode_r3_test.exe`（若纳入 dist 约定），修改 `env/{build_usermode_desktop.sh,make_edge_pak.py}`、`dist/usermode_desktop/nt10_{win32u,user32,gdi32}.dll`（重新构建产物）、`docs/HANDOFF_DESKTOP_USER_20270102.md`；日志 `logs/build_usermode_round31_i.log`、`logs/run_round31_um_r3_e.out`、`logs/run_round31_edge_c.out`、`logs/run_round31_ps_c.out`。建议提交信息：`NT10 usermode round31: shell32/shlwapi/oleaut32/ole32 DLLs, ring3 PASS, PowerShell apphost probe + shared loader diagnosis`。
- 复现命令（round31）：
```bash
cd /home/user/Doubao/chats/38463205363599362/nt10/nt10
./env/build_usermode_desktop.sh > logs/build_usermode_round31_i.log 2>&1
./env/build_usermode_r3_extra.sh && ./env/run_qemu_usermode_extra.sh > logs/run_round31_um_r3_e.out 2>&1
rm -f build/compat/edge_modules.pak && python3 env/make_edge_pak.py && ./env/run_qemu_edge.sh > logs/run_round31_edge_c.out 2>&1
./env/run_qemu_powershell.sh > logs/run_round31_ps_c.out 2>&1
```

---

## 0B. round30 本轮增量（历史留档，2027-01-02）

用户要求：把自己职责边界（ring3 端到端测试，`nt10_win32u.dll` / `nt10_user32.dll` / `nt10_gdi32.dll` 在 ring3 实际执行）补完；继续对标原版 Windows 10 22H2 用户态、补齐 Edge 浏览器在本职责范围内的依赖；严禁任何兼容层，用 REA 反汇编原版并定向参考 ReactOS；交付桌面截图和中文交接文档。注意：Edge 完整启动仍被职责边界外的共享 loader/syscall 缺口卡住，本轮没有把它宣称为“已启动成功”。

### 0.1 Edge 浏览器 USER32/GDI32 导出缺口闭合

- 盘点来源：`analysis/edge_user_gdi_imports_r30.json`（记录 Edge 的 `msedge.exe` / `msedge_elf.dll` / `msedge.dll` 导入集合：USER32 需 251 个导出、GDI32 需 91 个导出；旧 `nt10_user32.dll` 90 个缺 173，旧 `nt10_gdi32.dll` 31 个缺 71）。
- 新建 `src/usermode_desktop/user32_edge.c`（1471 行）：补齐全部 173 个缺失 USER32 导出，并额外提供 C 版 `GetMessageW` / `PeekMessageW` / `IsWindowVisible` / `FindWindowExW` / `RegisterWindowMessageW` / `SetCursor`；实现真实的矩形运算、`CharUpperW`/编码转换、显示器枚举与 `GetMonitorInfoW`（104B `MONITORINFOEXW`）、`DisplayConfigGetDeviceInfo`（x64 420B `TARGET_DEVICE_NAME`、84B `SOURCE_DEVICE_NAME`、276B `ADAPTER_NAME`）、`GetDisplayConfigBufferSizes`/`QueryDisplayConfig`、`EnumDisplaySettingsExW`（DEVMODEW 220B）、`PhysicalToLogicalPointForPerMonitorDPI`、窗口坐标换算、剪贴板、Raw Input 设备枚举、消息框/菜单/窗口站/桌面/hook 表等。DDE、打印、popup 菜单渲染、`LoadImageW` 文件加载、`LoadStringW` 资源读取、`PrivateExtractIconsW`、触控/笔输入等未实现能力**诚实返回失败/0**，不伪造成功。
- 新建 `src/usermode_desktop/gdi32_edge.c`（408 行）：补齐全部 71 个缺失 GDI32 导出：路径 API 直连、`PolyBezierTo` 用 0x1F73 读取当前点并按 16 段整数三次贝塞尔采样接真实 `LineTo`、区域/裁剪/DC 状态/对象查询、DIB 与 blt 描述符桥、`CreateFontIndirectA/W`、`ExtCreatePen`（仅 PS_SOLID 真实实现）、`GetCharWidthW`、`GetTextFaceA`；EMF/元文件、打印、`GetFontData`、ICM、`GetOutlineTextMetricsW`、`EnumFontFamiliesEx*`、`SelectClipPath`、`ExtEscape`、`GdiComment` 诚实失败/返回 0。
- `env/build_usermode_desktop.sh` 改为从 `analysis/edge_user_gdi_imports_r30.json` 自动计算缺失列表生成 `.def`，编译链接 `user32_edge.c` / `gdi32_edge.c`，并移除 `GetMessageW`/`PeekMessageW`/`IsWindowVisible`/`FindWindowExW` 旧 asm stub 改为 C 实现。
- 构建产物（2027-01-02 15:16 最新）：
  - `dist/usermode_desktop/nt10_win32u.dll` 64512 B，1316 exports，sha256 `413812b9eb71f7f18baa5a9fa90d4712426baeccae184d6de961d8b57ae7b149`；
  - `dist/usermode_desktop/nt10_user32.dll` 37888 B，263 exports，sha256 `68149434c1ed3261f707c3b5dfc68c45f436703ba61e48bd02b10b8e8680d0e5`；
  - `dist/usermode_desktop/nt10_gdi32.dll` 9728 B，102 exports，sha256 `405e768aaddeb355c5af2b8ffa81553e5d96623a31e6ec7ade2f810525e83bd7`。
  - 静态核对（pefile 导出表 vs 导入清单）：USER32 need=251 / exports=263 / missing=0；GDI32 need=91 / exports=102 / missing=0。
- `env/make_edge_pak.py` 已把模块包里的 `USER32.dll` / `GDI32.dll` 从原版 Win10 DLL 切换为 `dist/usermode_desktop/nt10_user32.dll` / `nt10_gdi32.dll`；重新生成 `build/compat/edge_modules.pak`（14,393,952 B，28 modules）。
- Edge 探针实测 `logs/run_round30_edge_c.out`：`[pack] mapped USER32.dll @0x200900000`、`win32u.dll @0x200a00000`、`GDI32.dll @0x200b00000`，均来自 NT10 自研 DLL；`[imports] python.exe SUMMARY: dlls=3 present=3 missing=0 | funcs=269 resolved=269 missing=0`。但 `msedge.exe` 仍在进入原版入口后 `NtTerminateProcess exit_status=13`，`logs/qemu_edge_serial.log` 明确显示卡在共享 loader/共享 syscall 职责边界外：
  - `LoadLibraryW("api-ms-win-downlevel-shell32-l1-1-0.dll")` → `API-SET contract -> NOT a loadable file`；
  - `LoadLibraryW("api-ms-win-appmodel-runtime-l1-1-2")` 同样失败；
  - 共享 syscall `0x164`、`0xca`、`0x2f` 返回 `STATUS_NOT_IMPLEMENTED`，`NtQueryInformationToken (#0x21)` 返回全零；
  - 这属于共享 `src/pe.c` / `src/syscall.c` / token 等范围，本 Agent 未越界修改；本轮结论是“Edge 需要的 USER32/GDI32 导出与 win32u 桥在本职责内已补齐并完成加载解析”，不是“Edge 已完整启动”。

### 0.2 ring3 端到端边界补齐（窗口创建/消息循环/GDI 绘制真实执行）

- `src/usermode_desktop/win32u_r3_test.c` 在原有 round26 全套测试（ring3 真实加载 `nt10_user32.dll`/`nt10_gdi32.dll`/`nt10_win32u.dll`，`CreateWindowExW` → `IsWindow`/`SetWindowText` → `PostMessage`/`PeekMessage`/`GetMessage`/`DispatchMessageW` → ring3 WNDPROC 回调 → `SendMessageW`、`WM_NCHITTEST`、`WM_PAINT`→`BeginPaint`→GDI→`EndPaint`）基础上，新增 round30 测试块（fail 码 160–255），覆盖：DisplayConfig 缓冲区/查询/设备名（含 420B target 布局）、Monitor API、键盘布局、`GetCaretBlinkTime`、RawInput 设备、`GetLastInputInfo`、`GetCursor`/`SetCursor`、`RegisterWindowMessageW`、区域 API（`CreateRectRgnIndirect`/`EqualRgn`/`SetRectRgn`/`GetRgnBox`/`GetRegionData`）、兼容 DC/位图、`BeginPath`/`MoveToEx`/`PolyBezierTo`/`LineTo`/`CloseFigure`/`EndPath`/`StrokePath`、实心刷三角形 `FillPath` 像素校验、`StrokeAndFillPath` 像素校验、对象查询、`ExtCreatePen`、`CreateFontIndirectW`、世界变换、`GetCharWidthW`、`GetTextFaceA`、`CreateDCW("DISPLAY")`、`CreateWindowExW` + `GetGuiResources`、剪贴板全流程（Open/Empty/RegisterFormat/Set/IsAvailable/Get/Seq/Enum/GetFormatName/Close）、`DestroyWindow`。
- 本轮通过 R3 测试真实抓出并修掉的内核 bug：
  1. **路径记录错误**：`gdi_dc_move_to_ex` 未在路径模式下记录起点 op0，`gdi_dc_line_to` 又把每条线段两端都追加成 op0/op1，导致 `CloseFigure` 取到最后一段起点，三角形填充区域缺失，`GetPixel(gdc,30,10)` 失败（fail 214）。修复：`MoveToEx` 记录新 figure 起点 op0；`LineTo` 只追加终点 op1（路径为空时补起点 op0）；`CloseFigure` 回找最近一个 op0 作为当前 figure 起点并连线；`sx/sy` 正确更新。
  2. **StrokePath 误填充**：`gdi_path_fill(di, stroke=1)` 原先也会执行扫描线填充；修复为只在 `!stroke` 时填充，`StrokePath` 只描边，`StrokeAndFillPath` 先填充再描边。
  3. **路径消费语义**：对照 REA `analysis/rea_round30_win32kfull_NtGdiFillPath.json`（原版 `NtGdiFillPath` 调用 `EPATHOBJ::vCloseAllFigures` 后清 DC `hpath` 并清 `DCPATH_ACTIVE`）与 ReactOS `win32ss/gdi/ntgdi/path.c`（`NtGdiFillPath`/`NtGdiStrokePath`/`NtGdiStrokeAndFillPath` 均删除路径并 `hPath=0`），新增 `gdi_path_clear()`，三个 API 绘制后清空当前路径。
  4. **PolyBezierTo 测试参数错误**：R3 测试原先 `bez6[6]` 只有 3 个 POINT（6 个 i32）却把 `count` 传成 6，导致按 POINT 数读 12 个 i32 越界；改为 Win32 语义 `count=3`（3 点=1 段三次贝塞尔），并复测通过。
  5. **GetDisplayConfigBufferSizes 标志语义**：对照 REA `analysis/rea_round30_user32_GetDisplayConfigBufferSizes.json`（原版 `user32!GetDisplayConfigBufferSizes` 0x180028e00 在 `flags & 0x10` 时 `*numMode = *numPath * 3`，否则 `*numPath * 2`），在 `user32_edge.c` 中按此修正，并在 R3 测试中新增 `QDC_VIRTUAL_MODE_AWARE`（flags=0x10）期望 `numPath=1,numMode=3` 的断言。
- 其他 round30 内核/用户态语义修正：
  - `win32k_input.c`：`ShowCursor` 真实显示计数（>=0 可见，增减返回新计数）；`SetCursor`/`GetCursor` 状态与返回前一个句柄语义，默认 stock `IDC_ARROW=0x70007F00`；REA `analysis/rea_round30_win32kfull_NtUserSetCursor.json` 证实原版 `NtUserSetCursor` 返回旧光标句柄；`win32k_input_selftest` 增加 `GetCursor`/`SetCursor`/`ShowCursor` 计数断言。
  - `win32k_gdi.c`：修正 `gdi_fx_to_f32` 定点转浮点移位错误（`msb>=23` 右移否则左移 `23-msb`）；`gdi_set_world_transform` 按 Win32 MWT 语义（1=IDENTITY，2/3=LEFT/RIGHTMULTIPLY 支持平移合成，4=SET；非单位线性矩阵诚实拒绝）；新增 `gdi_get_current_pos`（0x1F73 `GetCurrentPositionEx` 使用）；`GdiAlphaBlend`（0x1F62）slot10 改为按 by-value `BLENDFUNCTION`（u32）取地址传给实现，不再误当指针。
  - `win32k_syscall.c`：新增 GDI private `0x1F73 GetCurrentPositionEx`；`0x1F62 GdiAlphaBlend` 按 by-value 解析；`ws_find_window` 改为真正解析 `PUNICODE_STRING`（`FindWindowW/FindWindowExW/FindWindowExA` 可用 UNICODE_STRING 参数，同时保留 ASCII NUL 旧路径）；USER private `0x1F40..0x1F4F`、GDI private `0x1F50..0x1F73` 及约 100 个 USER/GDI/private case（剪贴板、RawInput、HotKey、DisplayConfig、区域/路径/DC 状态/对象查询/DIB/blt/ABC 文本等）已在前面小步提交中实现，本轮补测通过。
  - 静态审计：`src/usermode_desktop/*.c` 里 `nt_syscall6(0x...ull)` 使用的 131 个 syscall 号全部能在 `src/win32k_syscall.c` 的 278 个 `case` 中找到，缺失 0。
- 最终验证结果（2027-01-02）：
  - `logs/run_round30_r3_f.out` → `[r3] WIN32U_R3_PASS`、`exit_status=0`、`R3_USER32_PASS`（ring3 真实加载并执行三份 NT10 DLL；`bezier`/fill/path/DisplayConfig/GDCBS 全部通过）；
  - `logs/run_round30_m1_final.out` → `NT10_SELFTEST_PASS`、`QEMU_M1_PASS`（内含 `win32k-input` 光标断言、`win32k-gdi`、`win32k-syscall` 全部 PASS）；
  - `logs/run_round30_shot_final2.out` → `[r3] [shot] DESKTOP_SHOT_PASS`、`DESKTOP_SHOT_PASS`；
  - 最新内核 `dist/nt10krnl.exe` 2,866,832 B，sha256 `37829493ff8eb50cd3d77f152760ce26663871928444554c7b055b104202095b`；`dist/nt10krnl-esp.img` 已同步更新；
  - 新桌面截图：`artifacts/nt10_desktop_round30_final_1.png`（桌面+Notepad）、`_2.png`（开始菜单）、`_3.png`（File Explorer），均由真实内核 win32k 软件合成主表面经串口 RLE 导出 PNG，画面与 round29b 一致但使用最新内核/DLL 重新采集。
- 本轮新增 REA 证据（串行执行，原始路径为离线提取的 Win10 19045 原版文件；JSON 为 `--detail complete --json`，`.err` 为 0 字节表示正常完成）：
  - `analysis/rea_round30_user32_GetDisplayConfigBufferSizes.json`（原版 `user32.dll` 0x180028e00，确认 QDC_VIRTUAL_MODE_AWARE 3 倍 mode 计数与空指针 87 返回）；
  - `analysis/rea_round30_win32kfull_NtGdiFillPath.json`（原版 `win32kfull.sys` NtGdiFillPath，确认关闭所有 figure、清 hpath/DCPATH_ACTIVE）；
  - `analysis/rea_round30_win32kfull_NtUserSetCursor.json`（原版 `win32kfull.sys` NtUserSetCursor，确认返回旧 cursor 句柄）。
  - 参考的 ReactOS 源码：`win32ss/gdi/ntgdi/path.c`（FillPath/StrokePath/StrokeAndFillPath 的路径删除与清空逻辑）。
- 仍需诚实标注的边界/未完成项：
  - `user32_edge.c` / `gdi32_edge.c` 的诚实失败项见 0.1；`user32_edge.c` 中菜单 popup 渲染、DDE 会话、资源字符串/图标加载仍是简化/返回失败，`GetClassInfoW` atom 路径为近似实现；
  - `win32k_gdi.c` 世界变换非单位线性矩阵会拒绝（非近似假装成功）；GDI 裁剪区域仍是包围矩形近似；`gdi_set_dibits_to_device` 忽略 `ysrc`；路径容量上限 256 点、扫描线采样和奇偶填充规则适合演示/探针但非完整 GDI 区域引擎；路径描边用现有 1px 实线画线，不实现宽笔/虚线/端点连接；
  - `win32k_input.c` RawInput/HotKey/TrackMouse 的 M1 自测覆盖仍偏少，本轮只新增光标计数/句柄断言，相关系统调用在 R3 中有覆盖；
  - Edge 完整启动仍被共享 `src/pe.c`/`src/syscall.c`/token 的 API-SET contract、`0x164`/`0xca`/`0x2f` 未实现、`NtQueryInformationToken` 全零等卡住（职责外）；本轮未验证“OOM 已修复”后的 Edge 全流程，仅验证 USER32/GDI32/win32u 模块加载与 269/269 导入解析；
  - GitHub 写入：本轮没有新的明确批准，**未 commit、未 push**；待用户批准后再提交本地改动并直推 GitHub `https://github.com/Cyril-caibao/cyril-nt10.git` 的 `cyril-nt10:cyril-nt10`。待提交文件清单：`nt10/src/win32k_{core,user,gdi,input,syscall}.c`、`nt10/src/usermode_desktop/{user32_edge.c,gdi32_edge.c,win32u_r3_test.c}`、`nt10/env/{build_usermode_desktop.sh,make_edge_pak.py}`、`nt10/dist/nt10krnl.exe`、`nt10/dist/usermode_desktop/{nt10_win32u.dll,nt10_user32.dll,nt10_gdi32.dll,*.lib,r3_user32_test.pak}`、`nt10/analysis/edge_*_r30.json`、`nt10/analysis/rea_round30_*`、`nt10/artifacts/nt10_desktop_round30_final_*.png`、`nt10/docs/HANDOFF_DESKTOP_USER_20270102.md`、`nt10/build/usermode_desktop/edge_*_exports.txt` 等。建议提交信息：`NT10 desktop round30: ring3 USER32/GDI32 end-to-end PASS, Edge USER32/GDI32 export gap closed (251+91 imports), GDI path/cursor/DisplayConfig REA-aligned fixes`。
- 复现命令（round30 最终版）：
```bash
cd /home/user/Doubao/chats/38463205363599362/nt10/nt10
./env/build_usermode_desktop.sh > logs/build_usermode_round30_z.log 2>&1
./env/build_nt10.sh > logs/build_round30_aa.log 2>&1
./env/run_qemu_m1.sh > logs/run_round30_m1_final.out 2>&1
./env/build_usermode_desktop_r3.sh > logs/build_r3_round30_z.log 2>&1
./src/usermode_desktop/run_win32u_r3.sh > logs/run_round30_r3_f.out 2>&1
./src/usermode_desktop/run_desktop_shot.sh > logs/run_round30_shot_final2.out 2>&1
python3 src/usermode_desktop/snap_to_png.py logs/qemu_desktop_shot_serial.log artifacts/nt10_desktop_round30_final
rm -f build/compat/edge_modules.pak && python3 env/make_edge_pak.py && ./env/run_qemu_edge.sh > logs/run_round30_edge_c.out 2>&1
```

---

## 0A. round29 本轮增量（历史留档，2027-01-02）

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
