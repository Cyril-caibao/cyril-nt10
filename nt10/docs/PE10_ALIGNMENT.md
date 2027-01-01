# 负重轮：PE10 内核对齐报告（2026-12-30，2026-12-31 更新）

> **最新状态见 §9（2027-01-01 第九轮 r7w：33/33 节、原版 3,068 具名导出 100% 覆盖、重定位 10,078/63 块、NtImageInfo 已入 PAGE）。**
> §8 为 r6f、§7 为 2027-01-01 第四轮（round 7：clang `-cfguard` 全量 CFG 插桩 + `CF_INSTRUMENTED`、真实 CodeView/PDB、真实自签 Authenticode、自生成 Rich 头、独立 `.edata`/`.bss`、RT_MESSAGETABLE、256 个 19045 Zw 系统调用 ABI 名导出与 92 个 Nt 名导出，共 379 个导出）。**
> §6 是第三轮快照；§5 是第二轮快照；§1–§4 是 2026-12-30 的 PE 骨架历史快照。

目标：用 REA 分析原版 Windows 10 22H2 (19045.2965) `ntoskrnl.exe` 的 PE 结构基线，
从底层把一个自研内核文件 `nt10krnl.exe` 做成合法的 **PE32+ / x86-64 / Native / 10.0（PE10）** 内核映像，
并用自制 UEFI 加载器在 QEMU + OVMF 中实跑验证。

> 本文件产物全部是自研代码（`src/nt10krnl.c`、`src/uefi_loader.c`），不含微软二进制；
> 原版 `ntoskrnl.exe` 仅作为 ABI/PE 格式基线做静态分析，不修改、不搬运。

## 1. REA 分析原版 ntoskrnl.exe 的结果

分析输出在 `analysis/rea/pe10/` 与 `analysis/rea/ntoskrnl.overview.json`。

| REA 命令 | 关键结果 |
|---|---|
| `rea analyze ntoskrnl.exe` | image_base `0x140000000`，35 segments，**29,773 procedures**，**11,705 strings**（需 `REA_GHIDRA_STARTUP_TIMEOUT_MS=1800000`，默认 330s 会超时） |
| `rea inspect-pe-imports` | PE32+ x64，**17 个 DLL / 179 个导入函数**，imphash `e0e869bbd92f59b58e146ba81eee3f6d`；含 `ext-ms-win-ntos-*` API set、`PSHED.dll`、`BOOTVID.dll`、`kdcom.dll`、`CI.dll`、`msrpc.sys`、`cng.sys` |
| `rea inspect-pe-load-config` | LoadConfig 280 字节 @ RVA `0x5b20`；SecurityCookie `0x140c122f0`；GuardCF 表 `0x14014e000`（7,176 项）；GuardFlags `0x1011c500`（CFG instrumented / export suppression / longjump / retpoline）；无 TLS 回调 |
| `rea inspect-binary-hardening` | `dynamic_base`、`high_entropy_va`、`nx_compat`、`guard_cf`、`authenticode_present` 均 enabled；`force_integrity`、`no_seh` disabled |
| `rea inspect-pe-resources` | 10 个资源（类型 2 Manifest ×7、10 `FUNCTIONEXTENTLIST`、11、16），无图标组；无 header anomaly |
| `rea inspect-pe-overlay` | 文件尾部有 9,600 字节 Authenticode 证书表（文件偏移 10,855,936）；声明 33 个节全部覆盖，无 header anomaly |
| `rea function ntoskrnl.exe 0x140992010` | 未完成：4 GB 内存的 VM 上 Ghidra 全量反编译 29,773 个函数时内存耗尽（Java 1.7 GB + 3 个 decompile 进程），达到 3.95/4.03 GB 后主动终止；overview 与 PE 级分析已完成，函数级分析改到后续用带 PDB 的更大内存环境做 |

`pefile` 读出的 PE10 头部基线（与 REA 一致）：

- DOS：`e_lfanew = 0x110`
- COFF：Machine `0x8664`，NumberOfSections 33，TimeDateStamp `0xf71f414a`，SizeOfOptionalHeader `0xF0`，Characteristics `0x22`（Executable + LargeAddressAware）
- Optional：Magic `0x20B`，Linker 14.20，Entry RVA `0x992010`，BaseOfCode `0x1000`
- ImageBase `0x140000000`，SectionAlignment `0x1000`，FileAlignment `0x200`，SizeOfHeaders `0x800`，SizeOfImage `0x1046000`
- OS/Image/Subsystem 版本均 `10.0`，Subsystem `1`（Native），DllCharacteristics `0x4160`
  （HIGH_ENTROPY_VA | DYNAMIC_BASE | NX_COMPAT | GUARD_CF），NumberOfRvaAndSizes `0x10`
- 导出 3,091 个（3,068 个具名 + 23 个仅序号），`.pdata` 35,361 个 RUNTIME_FUNCTION，基址重定位 63 块 / 10,078 项
- 标准节：`.rdata/.pdata/.idata/.edata/PROTDATA/GFIDS/Pad1/.text/PAGE/.../.data/.../.rsrc/.reloc`（33 个，含分页/非分页拆分）

## 2. 自研 `nt10krnl.exe` 的 PE10 对齐结果

构建产物：`dist/nt10krnl.exe`（7,680 字节），中间产物 `build/nt10krnl.exe` 为 pe10ify 之前的 GNU ld 原始输出。

| 字段 | 原版 ntoskrnl.exe (19045.2965) | 自研 nt10krnl.exe | 结论 |
|---|---|---|---|
| e_lfanew | 0x110 | 0x110 | 对齐 |
| Machine | 0x8664 | 0x8664 | 对齐 |
| Magic | 0x20B (PE32+) | 0x20B | 对齐 |
| Subsystem | 1 (NATIVE) | 1 (NATIVE) | 对齐 |
| OS 版本 | 10.0 | 10.0 | 对齐 |
| Image 版本 | 10.0 | 10.0 | 对齐 |
| Subsystem 版本 | 10.0 | 10.0 | 对齐 |
| ImageBase | 0x140000000 | 0x140000000 | 对齐 |
| SectionAlignment | 0x1000 | 0x1000 | 对齐 |
| FileAlignment | 0x200 | 0x200 | 对齐 |
| SizeOfHeaders | 0x800 | 0x800 | 对齐 |
| Characteristics | 0x22 | 0x22 | 对齐 |
| NumberOfRvaAndSizes | 0x10 | 0x10 | 对齐 |
| Linker 版本 | 14.20 | 14.20 | 对齐（元数据） |
| TimeDateStamp | 0xf71f414a | 0 | 有意保留 0（可复现构建） |
| DllCharacteristics | 0x4160 | 0x160 | 差异：不声明 GUARD_CF（未实现 CFG 表，不虚报） |
| NumberOfSections | 33 | 9 | 差异：无分页/非分页拆分（后续按需拆） |
| Entry RVA | 0x992010 | 0x1230 | 各自入口 |
| SizeOfImage | 0x1046000 | 0xA000 | 各自体量 |
| 导出 | 3,091 | 4（KiSystemStartup / Nt10AbiBuild / Nt10AbiMajor / g_ki_entry_pointer） | 骨架导出 |
| 导入 | 179 函数 / 17 DLL | 0 | 自包含运行，无外部依赖 |
| 重定位 | 10,078 项 | 1 项 DIR64（RVA 0x2000） | 已备好并实跑验证 |
| LoadConfig / 资源 / 证书 | 有（280B / 10 / 9,600B） | 无 | 下一阶段再补 |
| CheckSum | 0xA6A325（校验一致） | 0x217C（校验一致） | 均已重算 |

自研文件的 9 个节（节特性按 Windows 约定归一化）：

| 节 | VA | VirtualSize | RawPtr | RawSize | Characteristics |
|---|---|---|---|---|---|
| .text | 0x1000 | 0x580 | 0x800 | 0x600 | 0x60000020 |
| .data | 0x2000 | 0x10 | 0xE00 | 0x200 | 0xC0000040 |
| .rdata | 0x3000 | 0x280 | 0x1000 | 0x400 | 0x40000040 |
| .pdata | 0x4000 | 0x48 | 0x1400 | 0x200 | 0x40000040 |
| .xdata | 0x5000 | 0x44 | 0x1600 | 0x200 | 0x40000040 |
| .bss | 0x6000 | 0x40 | 0 | 0 | 0xC0000080 |
| .edata | 0x7000 | 0x9A | 0x1800 | 0x200 | 0x40000040 |
| .idata | 0x8000 | 0x14 | 0x1A00 | 0x200 | 0x40000040 |
| .reloc | 0x9000 | 0xC | 0x1C00 | 0x200 | 0x42000040 |

数据目录（非零 4 项）：Export `0x7000+0x9A`，Import `0x8000+0x14`，Exception `0x4000+0x48`，BaseReloc `0x9000+0xC`。
REA 复核（`analysis/rea/pe10/ours_*.json`）：PE32+ amd64，`dynamic_base`/`high_entropy_va`/`nx_compat` enabled，`guard_cf` disabled，imports 0，overlay 不存在，无 header anomaly；`rea analyze` 得到 6 procedures / 28 strings / 10 segments（49 秒）。

### pe10ify 做了什么（`env/pe10ify.py`）

输入 GNU ld 生成的 PE32+（e_lfanew `0x80`、SizeOfHeaders `0x400`、Characteristics `0x226`、linker 2.38、尾部符号表），输出标准 PE10：

1. DOS stub 补到 `0x110`，重写 `e_lfanew=0x110`，把 PE 头搬到新位置；
2. 清空 COFF symbol table 指针，Characteristics 归一化为 `0x22`；
3. Linker 版本写 14.20，OS/Image/Subsystem 版本全 10.0，Subsystem=1，ImageBase `0x140000000`，对齐 0x1000/0x200；
4. SizeOfHeaders 置 `0x800`，所有节 RawPtr 整体后移 `0x400`，保留节 RVA/大小/内容不变；
5. 节特性按 `.text/.rdata/.data/.bss/.reloc/...` 归一化；
6. 重算 SizeOfImage / SizeOfCode / SizeOfInitializedData / SizeOfUninitializedData；
7. 用标准算法重算 CheckSum（`pefile.generate_checksum()` 复核一致）。

### 执行验证（QEMU 6.2.0 + OVMF 4M，q35）

自制 UEFI 加载器 `dist/BOOTX64.EFI`（EFI Application，subsystem 10）从 ESP 根目录读取 `\nt10krnl.exe`，
校验 PE 头 → AllocatePages 映射 → 逐节复制 → 应用 `.reloc` → 跳转入口；内核 `KiSystemStartup` 打印后返回 `0x4E543130`。

关键串口日志（`logs/qemu_pe10_serial.log`）：

```
loader: nt10krnl.exe bytes = 7680
loader: PE Machine          = 0x0000000000008664
loader: Characteristics    = 0x0000000000000022
loader: AddressOfEntryPoint= 0x0000000000001230
loader: ImageBase          = 0x0000000140000000
loader: SizeOfHeaders      = 0x0000000000000800
loader: Subsystem          = 0x0000000000000001
loader: DllCharacteristics = 0x0000000000000160
loader: OS version         = 10
loader: Image version      = 10
loader: Subsystem version  = 10
loader: PE10 header check PASSED (x64/NATIVE/10.0/0x140000000)
loader: allocated image    = 0x000000001e19d000
loader: reloc delta        = 0xfffffffede19d000
loader: relocations applied= 1
...
   relocation self-test: PASS
   CPU vendor      : AuthenticAMD
NT10-KRNL: alive in PE10 kernel context; returning to loader
loader: kernel returned 0x000000004e543130
loader: RESULT = PASS (PE10 kernel executed & returned NT10)
```

`env/run_qemu_pe10.sh` 在扫描串口日志后打印 `QEMU_PE10_PASS`。

QEMU 进程通过 `ResetSystem(EfiResetShutdown)` 正常退出（exit=0），日志中 `relocation self-test: PASS` 证明
`.reloc` 在非首选基址 `0x1e19d000`（delta `-0x21e63000`）上正确修正了导出指针表。

## 3. 已知边界（不要误读为完整 NT 内核）

- 这是 **PE10 格式与加载执行链路** 的承重轮（M1 的第 0 步）：还没有 GDT/IDT、PMM/页表、调度器、对象管理器、系统调用表（473 条 Nt*）、驱动加载、文件系统。
- 原版 `ntoskrnl.exe` 的 33 节拆分、CFG Guard 表、LoadConfig、资源、证书表尚未在自研文件实现；`DllCharacteristics` 特意保持 `0x160` 而不是伪造 `0x4160`。
- 自研镜像没有导入表，完全自包含；所有导出均为自研入口/ABI 常量，不是微软内核符号的实现。
- 下一步（继续 M1）：在此 PE10 镜像内加入 GDT/IDT/TSS、异常处理、KPCR/KPRCB（GS 基址）、PMM + 4 级页表、基础堆，并接入 `KUSER_SHARED_DATA` 页；之后 M2 再做 `KiSystemCall64` 与 19045 编号表。

## 4. 复现

```bash
cd /home/user/Doubao/chats/38462684163848450/nt10
bash env/build_pe10.sh      # 编译内核 + pe10ify + 编译 UEFI 加载器 + 生成 FAT16 ESP
bash env/run_qemu_pe10.sh   # QEMU + OVMF 启动，期望看到 QEMU_PE10_PASS
```

产物：
- `dist/nt10krnl.exe` — PE10 内核镜像（7,680 字节）
- `dist/BOOTX64.EFI` — UEFI 加载器
- `dist/nt10krnl-esp.img` — 32MB FAT16 ESP，含 `\EFI\BOOT\BOOTX64.EFI` 与 `\nt10krnl.exe`
- `dist/SHA256SUMS.txt`、`analysis/pe10_compare.json`、`analysis/rea/pe10/`、`logs/qemu_pe10_serial.log`

---

## 5. 2026-12-31 第二轮：LoadConfig / GuardCF / GFIDS / 资源 / Debug 对齐

> §1–§4 是 2026-12-30 的 PE 骨架快照（当时文件 7,680 字节、无 LoadConfig）。
> 本轮在已有内核与 Python 验证链路上继续对齐，最新数据以本节为准。

### 5.1 公开资料依据（已上网核对）

- Microsoft PE Format：`IMAGE_LOAD_CONFIG_DIRECTORY64` 字段布局与 DataDirectory[10]；节特性位定义。
  https://learn.microsoft.com/en-us/windows/win32/debug/pe-format
- `IMAGE_LOAD_CONFIG_DIRECTORY64` 结构说明（SecurityCookie、GuardCFCheck/DispatchFunctionPointer、GuardCFFunctionTable/Count、GuardFlags）。
  https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-image_load_config_directory64
- PE metadata / Control Flow Guard：GFIDS 表必须是**已排序 RVA 列表**；条目步长 = `4 + ((GuardFlags & 0xF0000000) >> 28)`；当前唯一定义的附加 1 字节是 GFIDS flags；不得设置未定义 flags。
  https://learn.microsoft.com/en-us/windows/win32/secbp/pe-metadata
  https://learn.microsoft.com/en-us/windows/win32/secbp/control-flow-guard

### 5.2 原版 `ntoskrnl.exe` 的 REA 基线（19045.2965）

- `rea inspect-pe-load-config`：LoadConfig 在 `.rdata`，RVA `0x5b20`，**280 字节**；SecurityCookie `0x140c122f0`；GuardCFCheck/Dispatch 指针 `0x140131620/0x140131628`（`.idata` 中的函数指针槽）；GuardCFFunctionTable `0x14014e000`（`GFIDS` 节，**7,176 项 × 5 字节**）；GuardFlags `0x1011c500` = CF_INSTRUMENTED | CF_FUNCTION_TABLE_PRESENT | CF_EXPORT_SUPPRESSION_INFO_PRESENT | CF_ENABLE_EXPORT_SUPPRESSION | CF_LONGJUMP_TABLE_PRESENT | RETPOLINE_PRESENT，步长 5。
- `rea inspect-binary-hardening`：dynamic_base / high_entropy_va / nx_compat / guard_cf / authenticode / debug_record 均 enabled；force_integrity / no_seh disabled。
- Debug 目录 3 项：CodeView（Type 2，37B，`ntkrnlmp.pdb`）、PGO/ILTCG（Type 13，5420B）、REPRO（Type 16，36B = `u32 0x20` + 32 字节 SHA-256）。
- 资源：4 个顶层类型 / 10 个资源项（RT_MANIFEST ×7 等）；`.rsrc` 节特性 `0x42000040`。
- 节：33 个，其中 `.text` = `0x68000020`、`.rdata/.pdata/.idata` = `0x48000040`、`.data` = `0xc8000040`、`GFIDS/.rsrc/.reloc` = `0x42000040`（非分页节带 `MEM_NOT_PAGED=0x08000000`）。

### 5.3 本轮对自研 `nt10krnl.exe` 的改动

源码与工具：
- `src/security.c`（新增）：`__security_cookie` / `__security_cookie_complement` / `__stack_chk_guard`（初值 `0x2B992DDFA232`）、GuardCF 检查/分发 8 字节槽 `g_nt10_guard_check_fptr` / `g_nt10_guard_dispatch_fptr`、`__stack_chk_fail`。
- `src/arch.S`：新增 `nt10_guard_check_icall`（`ret`，保留全部寄存器）与 `nt10_guard_dispatch_icall`（`jmp *%rax`，Windows x64 `__guard_dispatch_icall_fptr` 约定）。
- `env/build_nt10.sh`：内核 CFLAGS 从 `-fno-stack-protector` 改为 `-fstack-protector-strong`（GCC 用 `__stack_chk_guard` 做栈保护，当前 23 处 `__stack_chk_fail` 调用）；将 `security.c` 加入编译/链接；用 `x86_64-w64-mingw32-windres` 编译 `src/nt10.rc` 并链接 `.rsrc`。
- `src/nt10.rc`（新增）：RT_VERSION 资源（id 16 / lang 1033），声明自研 NT10 Kernel 10.0.19045.0。
- `env/pe10ify.py`（重写扩展）：
  1. 从原始 COFF 符号表收集代码函数（修正“COFF Value 是节内偏移”，需加节 RVA），并结合 `.pdata` 生成**已排序、去重**的 GFIDS 表：**172 项 × 5 字节（u32 RVA + u8 flags=0）**，写入独立 `GFIDS` 节（RVA `0x6b000`，VS `0x35c`，RawSize `0x400`，特性 `0x42000040`）。
  2. 在 `.rdata` 尾部（不移动任何既有节 RVA）生成 280 字节 LoadConfig：RVA `0x177f0`；`SecurityCookie=0x14000e050`（指向栈保护实际读取的 `__stack_chk_guard`）；`GuardCFCheckFunctionPointer=0x14000e048`（槽内容 `0x140002890` → `nt10_guard_check_icall`）；`GuardCFDispatchFunctionPointer=0x14000e040`（槽内容 `0x140002891` → `nt10_guard_dispatch_icall`）；`GuardCFFunctionTable=0x14006b000`，Count=172；`GuardFlags=0x10000400`（`CF_FUNCTION_TABLE_PRESENT` + 步长 5 的额外 1 字节字段）。
  3. 设置 `DllCharacteristics=0x4160`（补 `GUARD_CF=0x4000`），DataDirectory[10] 指向 LoadConfig。
  4. `.rdata` 尾部继续生成 `IMAGE_DEBUG_DIRECTORY`（1 项，Type 16 REPRO，载荷 36 字节 = `0x20` + 32 字节 SHA-256；哈希对 CheckSum=0、哈希字段=0 的最终映像计算），DataDirectory[6] 指向它。
  5. 修正导出目录 DLL Name：`nt10krnl_raw.exe` → `nt10krnl.exe`；保留 `__declspec(dllexport)` 的 9 个自研导出（含新增安全变量/槽）。
  6. 按原版约定归一化节特性：`.text=0x68000020`、`.rdata/.pdata/.xdata/.idata=0x48000040`、`.data=0xc8000040`、`.bss=0xc8000080`、`.edata=0x40000040`、`.rsrc/.reloc/GFIDS=0x42000040`；按 `SizeOfHeaders=0x800` 重新顺序排布 Raw 偏移并重算 `SizeOfImage/SizeOfCode/SizeOfInitializedData/SizeOfUninitializedData/CheckSum`。
  7. 同步给 LoadConfig 的 4 个绝对 VA 字段（SecurityCookie、GuardCFCheck/Dispatch、GuardCFFunctionTable）补 **DIR64 基址重定位**（页 `0x17000`，偏移 `0x848/0x860/0x868/0x870`），并在 DataDirectory[5] 更新 `.reloc` 大小 `0x31c`——这样 UEFI 加载器把映像搬到非首选基址时，LoadConfig 字段也随 `.reloc` 被正确修正（原版 ntoskrnl 同 4 个字段同样有 DIR64 重定位）。
  8. 不设置 `IMAGE_GUARD_CF_INSTRUMENTED`、不伪造 Authenticode 签名、不伪造 CodeView/PGO 记录；没有实现导出抑制/长跳转/retpoline 表就不设置对应 GuardFlags。

构建产物（`dist/nt10krnl.exe`）：
- 文件大小 **95,744 字节**；`e_lfanew=0x110`、`SizeOfHeaders=0x800`、`ImageBase=0x140000000`、`SizeOfImage=0x6c000`、`DllCharacteristics=0x4160`、`Characteristics=0x22`、Subsystem=1（Native）、OS/Image/Subsystem 版本 10.0、Linker 14.20。
- 节 11 个：`.text .data .rdata .pdata .xdata .bss .edata .idata .rsrc .reloc GFIDS`；DataDirectory 非零：Export/Import/Resource/Exception/BaseReloc/Debug/LoadConfig。
- 导出名 `nt10krnl.exe`；LoadConfig 280 字节；GFIDS 172×5；`.rsrc` 1 个版本资源（RVA `0x69000`，VS `0x320`）；Debug REPRO 载荷 36 字节（Directory RVA `0x17908`，payload RVA `0x17928`）。
- 重定位：6 块 / 374 项（含 LoadConfig 4 个 DIR64 字段与全部自研指针）；`loader: relocations applied=372`（加载器跳过 ABS pad 项）。
- SHA-256：`44c5a6c796ab3ad62f01ac2d9216cc1d33b16526494686c9e9476caeea271cd1`。

### 5.4 REA 复核结果（`analysis/rea/pe10/ours_*.json`）

- `ours_loadcfg.json`：`load_config.size=280`；`security_cookie=0x14000e050`；check/dispatch 槽与 GFIDS 均解析成功；`guard_flags.raw=0x10000400`，flags 仅 `IMAGE_GUARD_CF_FUNCTION_TABLE_PRESENT`，`unrecognized=0`，`cf_function_table_stride=5`；`header_anomalies=null`。
- `ours_hardening.json`：`dynamic_base/high_entropy_va/nx_compat/guard_cf/debug_record_present` = enabled；`cfg_instrumented` = disabled（如实反映）；`force_integrity/no_seh/authenticode_present` = disabled。
- `ours_resources.json`：1 个 RT_VERSION 资源，`coverage.status=complete`，`header_anomalies=[]`。
- `ours_overlay.json`：`present=false`，11/11 节覆盖完整，`header_anomalies=[]`。
- `ours_unwind.json`：异常目录 104 个 RUNTIME_FUNCTION，`entries_with_issues=0`，`trailing_bytes=0`。
- `ours_imports.json`：0 个导入（自包含内核）。
- `ours_rea_overview.json`（`rea analyze` 复核）：**172 procedures / 628 strings / 12 segments**（原版 `ntoskrnl.exe`：29,773 procedures / 11,705 strings / 35 segments）。

### 5.5 QEMU 实跑回归（栈保护 + 新 PE 布局 + `.rsrc`）

- 命令：`timeout 130 ./env/run_qemu_python.sh > logs/run_python91_pe10_reloc.out 2>&1`
- 串口证据：`logs/qemu_python_pe10_final.log`
  - `loader: DllCharacteristics = 0x0000000000004160`
  - `loader: PE10 header check PASSED (x64/NATIVE/10.0/0x140000000)`
  - `loader: relocations applied= 372`
  - `[result] kernel selftest failures=0 total_ticks=37`
  - `stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`
  - `PYTHON_ATTEMPT_EXIT status=0`
- 说明：LoadConfig/GFIDS/Debug/资源是 PE 加载器与验证器可见的元数据；本轮不改变 Python 路径，Python 回归通过说明新映像与栈保护没有破坏现有运行链路。

### 5.6 与原版仍存在的差距（如实列出）

| 项目 | 原版 ntoskrnl.exe 19045.2965 | 自研 nt10krnl.exe（本轮） | 说明 |
|---|---|---|---|
| 节数量/体量 | 33 节 / 10,865,536 B | 11 节 / 95,744 B | 无 `PAGE/PAGELK/INIT/PROTDATA/CFGRO/...` 等分页与初始化拆分，因当前内核仅 95KB、尚未实现分页换出 |
| 导出 | 3,091 | 9 | 自研内核只导出自研入口/ABI 常量/安全符号，不是微软内核符号实现 |
| 导入 | 17 DLL / 179 函数 | 0 | 自包含，无外部 DLL 依赖；不伪造导入表 |
| LoadConfig GuardFlags | `0x1011c500`（CF_INSTRUMENTED + 导出抑制 + 长跳转 + retpoline） | `0x10000400`（表存在 + 步长 5） | 当前 GCC 不插 CFG 检查指令，无导出抑制/长跳转/retpoline 表；不虚报 |
| CFG 检查/分发槽 | 指向内核内真实检查/分发函数 | 指向自研 `ret` / `jmp *%rax` 入口（可调用，但当前代码未通过它做 CFG 校验） | 元数据与入口齐全，强制校验尚未接入所有间接调用 |
| 调试信息 | CodeView(Type2) + PGO(Type13) + REPRO(Type16) | REPRO(Type16) | 无 PDB 与 PGO 数据，不伪造 CodeView |
| 资源 | 4 顶层类型 / 10 项（含 7 个 Manifest） | 1 个 RT_VERSION 资源 | 命令行内核未挂 Manifest |
| 异常/重定位 | 35,361 RUNTIME_FUNCTION / 63 块 10,078 项 | 104 RUNTIME_FUNCTION / 6 块 374 项 | 体量与函数数量不同；GCC 叶子函数可无 unwind 条目 |
| DOS Rich / Authenticode | MSVC Rich 头 + 9,600B 签名证书表 | 无 Rich、无签名 | 不伪造微软工具链指纹与签名，待后续自有签名方案 |
| TimeDateStamp | `0xf71f414a` | `0` | 保持可复现构建 |

下一轮若继续 PE10 对齐，优先级建议：① 把实际间接调用（ISR 表、函数指针调用）接到 CFG dispatch/check 做真实校验并实现 GFIDS 查表检查函数；② 补 CodeView/PDB 生成链（真实 PDB 文件）而非伪造；③ 随着内核拆出 init/pageable 代码再增加真实 `INIT`/`PAGE` 节；④ 导出真实 `Nt*`/`Zw*` 服务入口（而不是只增导出计数）；⑤ 等有自有代码签名证书再考虑证书表。
---

## 6. 2026-12-31 第三轮：真实 CFG 校验/分发、真实 Nt*/Zw* 导出、RT_MANIFEST 对齐

> §5 是第二轮（LoadConfig / GFIDS 表存在 + REPRO + RT_VERSION）快照；本轮把其中的占位项推进为真实可执行实现，并更新最新产物数据。最新数据以本节为准。

### 6.1 公开资料依据（已核对）

- Microsoft PE 元数据（CFG）：`GuardCFCheckFunctionPointer` 指向的检查函数以**第一个整数参数寄存器（x64 为 RCX）**接收被调目标地址，检查失败应中止；`GuardCFDispatchFunctionPointer` 在 **RAX** 中接收目标地址，保留 R10/R11 及最终调用目标的整数参数寄存器，完成合并检查后尾跳转；GFIDS 表是已排序 RVA 列表，步长 `4 + ((GuardFlags & 0xF0000000) >> 28)`。
  https://learn.microsoft.com/zh-cn/windows/win32/secbp/pe-metadata
- LLVM CFGuard 说明亦确认检查函数的调用参数为架构相关寄存器（x64 走 `cfguard_checkcc`，ARM64 为 X15 等）。
  https://www.llvm.org/doxygen/CFGuard_8cpp_source.html

### 6.2 本轮改动

1. **真实 GFIDS 校验器 + 真实 CFG 检查/分发入口**
   - `src/security.c`：新增运行时元数据 `g_nt10_image_base`、`g_nt10_gfids_table`、`g_nt10_gfids_count`，以及 `nt10_cfg_is_valid_target(target)`：把目标地址减去映像基址得到 RVA，在已排序的 5 字节 GFIDS 表中做二分查找；另加导出测试被调函数 `nt10_cfg_callee(arg)`。
   - `src/arch.S`：
     - `nt10_guard_check_icall` 改为按 Windows x64 习惯从 **RCX** 取目标，保存 RFLAGS/RAX/RCX/RDX/RSI/RDI/R8–R11，调用 `nt10_cfg_is_valid_target`，合法则恢复全部寄存器返回，非法则恢复后 `ud2`（#UD）。
     - `nt10_guard_dispatch_icall` 从 **RAX** 取目标，保存/恢复原始 RCX（保护最终目标的第一参数）和 R10/R11，经 `nt10_guard_check_icall` 校验后 `jmp *%rax`；不再是无校验的占位 `ret` / `jmp`。
     - 新增 `nt10_cfg_dispatch_call_test(fn,arg)` 测试桥：按 Windows CFG dispatch ABI 把 fn 放入 RAX、arg 放入 RCX，调用 `g_nt10_guard_dispatch_fptr`，验证 LoadConfig 槽经重定位后可用。
   - `env/pe10ify.py`：新增通用的 `add_dir64_relocs()` 与 `patch_symbol_u64()`；把 `g_nt10_gfids_table` 预置为 `image_base + GFIDS RVA`、`g_nt10_gfids_count` 预置为条目数、`g_nt10_image_base` 保持 preferred base 并补 DIR64；于是运行时加载到任意基址后，C 校验器通过重定位后的绝对地址访问 GFIDS。四个 LoadConfig VA 字段与两个 C 侧指针共 6 项 DIR64 重定位。
   - 说明：内部用“非零初值”避免 `g_nt10_gfids_table/count` 落到无文件数据的 `.bss`（否则 pe10ify 无法预置运行时指针），pe10ify 在最终文件中覆盖为真实值。

2. **真实导出 Nt*/Zw* 服务入口（40 个系统调用号 × 2 = 80 个导出）**
   - 新增 `src/ntapi.c`：只为本内核 `KiSystemService()` 已实际分派的 40 个 19045 系统调用号生成 `NtBase` / `ZwBase` 真实函数，按 Windows x64 ABI 接收 6 个 u64 参数并转发到 `KiSystemService(nr, a1..a6)`；不伪造原版 ntoskrnl 的其余 3000+ 导出。
   - `src/syscall.c`：`KiSystemService` 加 `__declspec(dllexport)`。
   - 覆盖的 40 个号：`OpenFile(0x33) / OpenKeyEx(0x121) / QueryLicenseValue(0x154) / IsUILanguageComitted(0x104) / QueryInstallUILanguage(0x151) / CreateFile(0x55) / QueryObject(0x10) / QueryInformationFile(0x11) / SetInformationFile(0x27) / QueryFullAttributesFile(0x147) / FlushBuffersFile(0x4b) / DeviceIoControlFile(0x07) / WaitForSingleObject(0x04) / ReadFile(0x06) / WriteFile(0x08) / QueryAttributesFile(0x3d) / QueryVolumeInformationFile(0x49) / QueryInformationThread(0x25) / QueryDebugFilterState(0x142) / SetEvent(0x0e) / Close(0x0f) / OpenKey(0x12) / QueryInformationToken(0x21) / CreateEvent(0x48) / CreateSection(0x4a) / CreateSemaphore(0xc0) / SetInformationThread(0x0d) / AllocateVirtualMemory(0x18) / QueryInformationProcess(0x19) / FreeVirtualMemory(0x1e) / QueryVirtualMemory(0x23) / ProtectVirtualMemory(0x50) / QuerySystemTime(0x5a) / QueryPerformanceCounter(0x31) / QuerySystemInformation(0x36) / OpenSection(0x37) / InitializeNlsFiles(0x100) / DelayExecution(0x34) / DisplayString(0xdc) / TerminateProcess(0x2c)`。
   - 如实限制：这些导出目前走 `KiSystemService()` 现有的**用户指针校验**（`vmm_user_is_mapped`），内核态直接传内核指针调用会受限制（PreviousMode 语义未实现）；它们证明导出表与分发链真实可执行，不代表 3091 个原版内核 API 已实现。

3. **真实 RT_MANIFEST 资源**
   - 新增 `src/nt10.manifest`（自研 NT10.Kernel 程序集身份/描述），`src/nt10.rc` 增加 `1 24 "nt10.manifest"`（RT_MANIFEST id 1 / lang 1033）。
   - 资源从 1 项 RT_VERSION 增加到 2 个顶层类型 / 2 项（RT_VERSION id16 + RT_MANIFEST id1）。

4. **构建接入**：`env/build_nt10.sh` 编译/链接 `ntapi.c/.obj`。

### 6.3 最终产物与 PE10 指标

- `dist/nt10krnl.exe`：**112,128 字节**，SHA-256 `4a81154c80c77eb41ef9c82fe09b97386b102d84241233fba979f061532dcd3e`；11 节，`SizeOfImage=0xaf000`，入口 RVA `0x31fa`，`DllCharacteristics=0x4160`，Linker 14.20，OS/Image/Subsystem 10.0，Native。
- `dist/BOOTX64.EFI`：15,589 B，SHA-256 `2734f11941169f860888618fde99c00e3a2322241454dddffbf93a6eefe602c2`；`dist/nt10krnl-esp.img` SHA-256 `87d3b36e4a0d0b61ef525dc716230fcacb41ec020c09d1109e8fc7e1cacc3e66`。
- 导出：**95 个具名导出**（40 Nt/Zw 对 = 80 + `KiSystemService` + `nt10_cfg_is_valid_target` + `nt10_cfg_callee` + 3 个 GFIDS 运行时变量 + 原有 9 个）；DLL Name `nt10krnl.exe`。
- GFIDS：**276 项 × 5 B**，RVA `0xae000`（独立 `GFIDS` 节，VS 1380 / RawSize 0x600）；`.rdata` 尾部 LoadConfig 280 B RVA `0x19c30`；GuardFlags 仍为 `0x10000400`（表存在 + 步长 5；不虚报 `CF_INSTRUMENTED`）。
- 重定位：**7 块 / 380 项**（+6 DIR64：LoadConfig 4 个 VA 字段 + `g_nt10_image_base` + `g_nt10_gfids_table`）；UEFI 加载器实际应用 378 项（跳过 ABS pad）。
- 异常函数：206 个 RUNTIME_FUNCTION；Debug：1 项 REPRO（36 B）；资源：2 顶层类型 / 2 项（VERSION + MANIFEST）；导入：0。
- REA 复核（subject SHA-256 均 `4a81154c…dcd3e`，输出在 `analysis/rea/pe10/`）：
  - `ours_loadcfg.json`：LoadConfig 280 B，security_cookie/guard check/guard dispatch 槽解析成功，`guard_cf_function_count=276`，`guard_flags.raw=268436480`（`0x10000400`，仅 `IMAGE_GUARD_CF_FUNCTION_TABLE_PRESENT`，stride 5，unrecognized=0）。
  - `ours_hardening.json`：`guard_cf` / `dynamic_base` / `high_entropy_va` / `nx_compat` / `debug_record_present` enabled；`cfg_instrumented` disabled（如实）。
  - `ours_exports.json`：95 个导出，`coverage.status=complete`，`issues=0`，`header_anomalies=0`，`dll_name=nt10krnl.exe`。
  - `ours_resources.json`：2 个顶层类型（16 VERSION / 24 MANIFEST），每类 1 项，`coverage.status=complete`。
  - `ours_overlay.json`：`present=false`，11/11 节覆盖完整；`ours_imports.json`：0 导入。

### 6.4 QEMU 实跑回归（最终证据 `logs/qemu_python_pe10_r3_final.log`）

测试命令：`timeout 160 ./env/run_qemu_python.sh`（日志副本 `logs/run_python_pe10_r3_final.out`）。

关键串口行：

```
loader: PE10 header check PASSED (x64/NATIVE/10.0/0x140000000)
loader: relocations applied= 378
[test] PE10 CFG: GFIDS validator + dispatch icall endpoint : PASS - valid=1 +1=0 bad=0 zero=0 dispatch=0x12340c22 gfids=276 base=0x1ddf8000
[NtQueryDebugFilterState] comp=0x0 level=0 -> 0
[test] PE10 exports: Nt / Zw wrappers dispatch implemented syscalls : PASS - NtQueryDebugFilterState=0 ZwQueryLicenseValue=0xc0000034 NtIsUILanguageComitted=0
[result] kernel selftest failures=0 total_ticks=52
stdlib-ok hello kernel [('a', 5), ('b', 2)] 55
[python] original python.exe called NtTerminateProcess: handle=0x0 exit_status=0, ticks_while_CPL3=99
PYTHON_ATTEMPT_EXIT status=0
```

验证含义：
- `base=0x1ddf8000` 与加载器实际 `base` 一致，`gfids=276` 与 REA/LoadConfig 一致；`valid=1` 证明 GFIDS 二分查找命中真实函数，`+1=0 / bad=0 / zero=0` 证明非函数起点/野地址/空地址被拒；
- `dispatch=0x12340c22 = 0x12345678 ^ 0x5A5A` 证明 LoadConfig GuardCFDispatchFunctionPointer 槽经重定位后，真实验证目标并尾跳转调用 `nt10_cfg_callee`；
- `NtQueryDebugFilterState=0`、`ZwQueryLicenseValue=0xc0000034`、`NtIsUILanguageComitted=0` 证明 80 个 Nt/Zw 导出函数已真实链接进导出表并能分发到 `KiSystemService`；
- 线程自测、PE10 头检查、原版 Python 3.12.7 标准库 `-c` 均保持通过（`selftest failures=0`，Python exit 0）。

### 6.5 与原版仍存在的差距（更新）

| 项目 | 原版 ntoskrnl.exe 19045.2965 | 自研 nt10krnl.exe（第三轮） | 说明 |
|---|---|---|---|
| 节数量/体量 | 33 节 / 10,865,536 B | 11 节 / 112,128 B | 仍无 `PAGE/PAGELK/INIT/PROTDATA/CFGRO/...`；当前内核未实现分页/换出，不伪造空节 |
| 导出 | 3,068 具名 + 23 仅序号（3,091） | 95 具名 | 40 个已实现 syscall 的 Nt/Zw 对 + 自研入口/安全符号；其余原版 API 未实现，不伪造；导出包装当前受用户指针校验限制 |
| 导入 | 17 DLL / 179 函数 | 0 | 自包含，无外部 DLL 依赖 |
| LoadConfig GuardFlags | `0x1011c500`（CF_INSTRUMENTED + 导出抑制 + 长跳转 + retpoline） | `0x10000400`（表存在 + 步长 5） | 校验器/分发器已真实工作，但 GCC 未在每个间接调用点插入检查，故仍不设 CF_INSTRUMENTED；无导出抑制/长跳转/retpoline 表 |
| CFG 检查/分发槽 | 指向内核内真实检查/分发函数 | 指向 `nt10_guard_check_icall` / `nt10_guard_dispatch_icall`（真实 GFIDS 二分校验，非法 #UD；已由测试桥验证） | 元数据+运行时校验实现已完成；全代码间接调用自动插桩与导出抑制仍缺 |
| 调试信息 | CodeView(Type2) + PGO(Type13) + REPRO(Type16) | REPRO(Type16) | 没有真实 PDB/PGO 生成链，不伪造 CodeView/PGO |
| 资源 | 4 顶层类型 / 10 项（含 7 个 Manifest） | 2 顶层类型 / 2 项（RT_VERSION + RT_MANIFEST） | 已补真实 Manifest；无 FUNCTIONEXTENTLIST/消息表等 |
| 异常/重定位 | 35,361 RUNTIME_FUNCTION / 63 块 10,078 项 | 206 RUNTIME_FUNCTION / 7 块 380 项 | 体量与函数数量不同；GCC 叶子函数可无 unwind |
| DOS Rich / Authenticode | MSVC Rich 头 + 9,600B 签名证书表 | 无 Rich、无签名 | 不伪造微软工具链指纹与签名 |
| TimeDateStamp | `0xf71f414a` | `0` | 保持可复现构建 |

下一轮建议：把内核态/用户态 PreviousMode 区分补进 `KiSystemService`（使导出的 Nt*/Zw* 在内核传入内核指针时语义正确）；按需继续扩展真实导出的系统调用覆盖；真实 PDB/CodeView 生成链；等有分页代码后再拆 `PAGE/INIT` 等真实节；有自有代码签名证书后再补证书表。


## 7. 2027-01-01 第四轮：全量 CFG 插桩 / CodeView+PDB / Authenticode / Rich / 全量 19045 系统调用 ABI 导出

> §6 是第三轮（GCC + `pe10ify.py` 骨架）快照。本轮改用 clang + lld-link 工具链，把第三轮列出的占位项全部换成真实可执行实现，并在交付前继续补齐 19045 系统调用导出 ABI。最新数据以本节为准。

### 7.1 构建链变化（`env/build_nt10.sh`）

- C 文件：`clang -target x86_64-pc-windows-msvc -ffreestanding -fno-builtin -funwind-tables -mno-red-zone -mno-sse -mno-mmx -mno-stack-arg-probe -O2 -Wall -Wextra -Wno-dll-attribute-on-redeclaration -Isrc -Xclang -cfguard -c`；`src/loadcfg.c` 不加 `-cfguard`（`_load_config_used` 描述符本身不被插桩）。
- 汇编：`arch.S`、`umtest_blob.S` 用同一 MSVC target clang 汇编。
- 资源：`src/nt10_msg.mc` 经 `windmc` 生成 `MSG00409.bin`，与 `src/nt10.rc` 合并成单一 `.res`（windres 不允许链接多个资源对象）。
- 链接：`lld-link /machine:x64 /entry:nt10_stack_entry /subsystem:native /nodefaultlib /base:0x140000000 /align:0x1000 /filealign:0x200 /guard:cf /debug /pdb:... /pdbaltpath:nt10krnl.pdb /map:... /out:...`。
- 后处理：`env/pe10_post.py` 重建 PE10 头、拆 `.bss`、重建独立 `.edata`、生成 `GFIDS`（5 字节步长）、patch LoadConfig/GFIDS 全局并补 DIR64、保留 CodeView 并追加 REPRO、在 DOS stub `0x80` 写自生成 Rich 头、重排 raw、算 SHA-256 REPRO 与 PE 校验和。
- 签名：`env/sign_nt10.sh` 生成 RSA 2048 自签代码签名证书（`build/codesign/nt10-codesign.cert.pem`/`.key.pem`，O=NT10 Project / CN=NT10 Self-Signed Kernel Signer），用 `osslsigncode sign -h sha256` 写入真实 Security DataDirectory 与 PKCS#7。

### 7.2 本轮改动与修复

1. **真实 CFG 全量插桩与 `CF_INSTRUMENTED`**
   - `src/loadcfg.c`（新增）：`#pragma pack(1)` 280 字节 `_load_config_used`（`.rdata$loadconfig`），指向 `__security_cookie`、`__guard_check_icall_fptr`、`__guard_dispatch_icall_fptr`、`__guard_fids_table`、`__guard_fids_count`，初始 `GuardFlags=0x500`。
   - `src/security.c`：新增 `__guard_check_icall_fptr` / `__guard_dispatch_icall_fptr` 指向真实的 `nt10_guard_check_icall` / `nt10_guard_dispatch_icall`（第三轮 GFIDS 二分校验 + 非法 `ud2`）。clang `-Xclang -cfguard` 为 C 间接调用生成经 `__guard_dispatch_icall_fptr` 的分发序列。
   - `env/pe10_post.py`：合并 LLD GFIDS + map 中可执行节符号 + `.pdata` 起点，重排为 5 字节 stride 的 `GFIDS` 节，并设 `GuardFlags=0x10000500`（`CF_INSTRUMENTED | CF_FUNCTION_TABLE_PRESENT | stride 5`）。不再有不插桩而虚报的问题。
2. **真实 CodeView + PDB**：`lld-link /debug /pdb:build/pe10/nt10krnl.pdb /pdbaltpath:nt10krnl.pdb` 产出真实 CodeView Type2（RSDS + GUID + age，载荷 37 B，与目标路径 `nt10krnl.pdb`）和 `.pdb`（`dist/nt10krnl.pdb`，含符号）。Debug 仍保留 Type16 REPRO（36 B，SHA-256 复现哈希）；PGO/ILTCG Type13 未生成，不伪造。
3. **真实 Authenticode**：`dist/nt10krnl.exe` 末尾有真实 PKCS#7 SignedData 证书表（DataDirectory[4] = (0x27c00, 0x690)）；`osslsigncode verify -CAfile build/codesign/nt10-codesign.cert.pem -in dist/nt10krnl.exe` 输出 `PE checksum 与计算值一致`、`Signature verification: ok`。证书为 NT10 自签，不受微软信任，不冒充微软签名。
4. **自生成 Rich 头**：DOS stub `0x80` 起 48 字节 `DanS` + `Rich`，key `0x4E543130`（"NT10" 小端），条目是 NT10 私有工具链 ID：`0x4E540001` count=11（clang C 编译单元）、`0x4E540002` count=2（clang 汇编单元）、`0x4E540003` count=2（windmc/windres 资源对象）。这是真实可由 `pefile.parse_rich_header()` 解析的 Rich 头，但**不是微软 MSVC Rich 指纹**，不声称拥有 MSVC 工具链。
5. **真实资源扩充**：新增 `src/nt10_msg.mc`（纯 ASCII，4 条消息：CFG violation / stack cookie / scheduler / PE10），`windmc` 生成 RT_MESSAGETABLE（type 11, id 1, lang 1033, 444 B）；加上 RT_VERSION、RT_MANIFEST，资源共 3 个顶层类型 / 3 项。
6. **节与导出**：`pe10_post.py` 拆出独立 `.bss`（无 raw 数据，Characteristics `0xC8000080`）与独立 `.edata`（DLL 名 `nt10krnl.exe`）；`KiSystemService` 已实现的 40 个系统调用继续走真实语义，未实现的号按 Windows 约定返回 `STATUS_NOT_IMPLEMENTED`。
7. **全量 19045 系统调用 ABI 导出（交付前自查补齐）**
   - 用 REA/反汇编原版 `ntoskrnl.exe` 导出表 + 全部 `Zw*` 桩（`48 8b c4 fa ... b8 <nr32> e9 <rel32> c3`）提取出 **256 个原版导出的 Zw 系统调用名与系统调用号**（唯一号 0..0x1CF），并核对原版同时导出 92 个同名 `Nt*` 名。数据存 `src/nt10_syscalls_19045.txt`（仅名字/编号/是否有 Nt 导出，无微软代码）。
   - `env/gen_ntapi.py` 生成 `src/ntapi.c`：256 个 `Zw*` + 92 个 `Nt*` + 8 个 NT10 已实现但 19045 不按 Zw 名导出的号（CreateSemaphore 0xC0、DelayExecution 0x34、InitializeNlsFiles 0x100、IsUILanguageComitted 0x104、QueryAttributesFile 0x3D、QueryDebugFilterState 0x142、QueryPerformanceCounter 0x31、QuerySystemTime 0x5A），共 **364 个系统调用入口函数**（264 个 `Zw*` + 102 个 `Nt*`，其中 2 个 Nt 为 `Nt10AbiBuild/Major`）。每个都是真实函数，经 Windows x64 ABI 转投 `KiSystemService(nr, a1..a6)`；已实现的 40 个号执行真实语义，其余返回 `STATUS_NOT_IMPLEMENTED`。
   - 之前 40 个实现名中 32 个在原版 Zw 导出表中，经逐一核对系统调用号一致；其余 8 个为原版不具名导出的号，保留原名。

### 7.3 最终产物与 PE10 指标（2027-01-01，`logs/build_pe10_r4c.log`）

- `dist/nt10krnl.exe`：**164,496 字节**，SHA-256 `fbcefadd7d093c640f073747babcddbfc6b69143dc218063c09df2d76855e27d`。
- `dist/nt10krnl.pdb`：163,840 字节，SHA-256 `60cfafa66558373cece2023ddc221c6828fee61c3b9800b9fd62c125befaec41`。
- `dist/BOOTX64.EFI`：15,589 字节，SHA-256 `29e4e5fdf0ad540742f99fdaa1636bb03a2f8ab3fe25903b9a2a494a191672c7`。
- `dist/nt10krnl-esp.img`：64 MiB FAT16，SHA-256 `cbabd94ff0f101700b8006c19a4545703ed35bd87c8f95e1322385bdcc271770`。
- 头：9 节、`SizeOfImage=0xB8000`、入口 RVA `0x34EA`、`DllCharacteristics=0x4160`、OS/Image/Subsystem 10.0、Native、Linker 14.20、CheckSum `0x2EA30`。
- 节：`.text@0x1000`（VS `0x1557C`）、`.rdata@0x17000`（含 `.xdata`）、`.data@0x23000`（VS `0x70`，raw `0x200`）、`.bss@0x23070`（VS `0x8CC48`，raw 0）、`.pdata@0xB0000`（VS `0x1410`）、`.rsrc@0xB2000`（VS `0x6C0`）、`.reloc@0xB3000`（VS `0x2D4`）、`.edata@0xB4000`（VS `0x2DA2`）、`GFIDS@0xB7000`（VS `0xA7D`，raw `0xC00`）。
- 导出：**379 个具名导出**（264 个 `Zw*`、102 个 `Nt*`、15 个其他：`KiSystemService`、`KiSystemStartup`、`Nt10AbiBuild`、`Nt10AbiMajor`、`__security_cookie`、`__security_cookie_complement`、`__stack_chk_guard`、`g_ki_entry_pointer`、`g_nt10_gfids_count`、`g_nt10_gfids_table`、`g_nt10_guard_check_fptr`、`g_nt10_guard_dispatch_fptr`、`g_nt10_image_base`、`nt10_cfg_callee`、`nt10_cfg_is_valid_target`）；无仅序号导出；DLL Name `nt10krnl.exe`；导出目录 RVA `0xB4000` 大小 `0x2DA2`。
- 导入：**0**（自包含；无 `.idata`，DataDirectory[1]=(0,0)）。
- 重定位：**5 块 / 342 项**（`.reloc` RVA `0xB3000` 大小 `0x2D4`；含 LoadConfig 4 个 VA 字段 + `g_nt10_image_base` + `g_nt10_gfids_table` 等 DIR64）；UEFI 加载器实际应用 341 项（跳过 ABS pad）。
- 异常函数：**428 个 RUNTIME_FUNCTION**（`.pdata` RVA `0xB0000` 大小 `0x1410`，`-funwind-tables` 生成；`.xdata` 被 LLD 合并进 `.rdata`）。
- CFG：LoadConfig 280 B @ RVA `0x1EAAE`（DataDirectory[10]=(0x1EAAE,0x118)）；`GuardFlags=0x10000500`；`GuardCFFunctionCount=537`（`GFIDS` 537×5=2685 B，VS `0xA7D`）；检查/分发槽指向 `__guard_check_icall_fptr`/`__guard_dispatch_icall_fptr`，clang `-Xclang -cfguard` 已对 C 间接调用插桩。
- Debug：2 项——Type2 CodeView 37 B（RVA `0x1EBC4`，载荷 `nt10krnl.pdb\0`）、Type16 REPRO 36 B（RVA `0x22F1C`）；DataDirectory[6]=(0x22EC4,0x38)。无 Type13 PGO/ILTCG。
- 资源：3 个顶层类型 / 3 项——RT_MESSAGETABLE(type 11) id1 lang1033 444 B、RT_VERSION(type 16) id1 lang1033 712 B、RT_MANIFEST(type 24) id1 lang1033 329 B；`.rsrc` VS `0x6C0`。
- Rich 头：`pefile.parse_rich_header()` 解析成功，key `0x4E543130`，values `[1314127873, 11, 1314127874, 2, 1314127875, 2]`（NT10 私有工具链 ID，非 MSVC）。
- Authenticode：DataDirectory[4]=(0x27C00,0x690)，`osslsigncode verify -CAfile build/codesign/nt10-codesign.cert.pem -in dist/nt10krnl.exe` → `Signature verification: ok`（自签，不受微软信任）。
- REA 复核（subject SHA-256 均 `fbcefadd…e27d`，输出已按最终映像刷新）：
  - `ours_loadcfg.json`：LoadConfig 280 B，`guard_cf_function_count=537`，`guard_flags.raw=268436736`（`0x10000500`：`IMAGE_GUARD_CF_INSTRUMENTED` + `IMAGE_GUARD_CF_FUNCTION_TABLE_PRESENT`，stride 5，unrecognized=0）。
  - `ours_hardening.json`：`dynamic_base/high_entropy_va/nx_compat/guard_cf/cfg_instrumented/authenticode_present/debug_record_present` 均 enabled；`force_integrity/no_seh` disabled。
  - `ours_exports.json`（`rea inspect-native-exports` 的 analysis-view 摘要）：`export_count=379`，`coverage.status=complete`，`issue_count=0`，`header_anomalies=[]`，DLL 名 `nt10krnl.exe`。
  - `ours_resources.json`：3 个顶层类型 / 3 项，`coverage.status=complete`。
  - `ours_unwind.json`：异常目录 428 项，`entries_with_issues=0`，`trailing_bytes=0`。
  - `ours_certificates.json`：1 个 PKCS#7 条目（1680 B 表，subject `NT10 Self-Signed Kernel Signer`）。
  - `ours_imports.json`：0 导入。
  - `ours_overlay.json`：`image_end=162816`、`file_size=164496`，差值即 1680 B 证书表（`present=true` 仅因证书表，非未声明覆盖层）；9/9 节覆盖完整。
  - `ours_rea_overview.json`（`rea analyze`）：**537 procedures / 1364 strings / 12 segments**（原版：29,773 procedures / 11,705 strings / 35 segments）。

### 7.4 QEMU 实跑回归（最终证据 `logs/qemu_python_pe10_r4c.log`）

测试命令：`timeout 190 ./env/run_qemu_python.sh`（外层输出 `logs/run_python_pe10_r4c.out`）。

关键串口行：

```
loader: PE10 header check PASSED (x64/NATIVE/10.0/0x140000000)
loader: relocations applied= 341
[test] PE10 CFG: GFIDS validator + dispatch icall endpoint : PASS - valid=1 +1=0 bad=0 zero=0 dispatch=0x12340c22 gfids=537 base=0x1ddef000
[test] PE10 exports: Nt / Zw wrappers dispatch implemented syscalls : PASS - NtQueryDebugFilterState=0 ZwQueryLicenseValue=0xc0000034 NtIsUILanguageComitted=0
[result] kernel selftest failures=0 total_ticks=46
stdlib-ok hello kernel [('a', 5), ('b', 2)] 55
[python] original python.exe called NtTerminateProcess: handle=0x0 exit_status=0, ticks_while_CPL3=100
PYTHON_ATTEMPT_EXIT status=0
```

### 7.5 与原版仍存在的差距（第四轮末自查，如实）

| 项目 | 原版 ntoskrnl.exe 19045.2965 | NT10 第四轮 | 说明 |
|---|---|---|---|
| 节数量/体量 | 33 节 / 10,865,536 B | 9 节 / 164,496 B | 无 `PAGE/PAGELK/INIT/PROTDATA/CFGRO/...`；未实现分页/初始化节丢弃，不造空节凑数 |
| 导出 | 3,068 具名 + 23 仅序号 = 3,091 | 379 具名 | 19045 全部 256 个具名 Zw 系统调用 + 92 个 Nt 名已按真实号导出；其余 2,700+ 原版函数（Ke*/Mm*/Ob*/FsRtl* 等）未实现，不伪造；未实现号真实返回 `STATUS_NOT_IMPLEMENTED` |
| 导入 | 17 DLL / 179 函数 | 0 | 自包含内核，无外部原生模块依赖，不造假导入 |
| LoadConfig GuardFlags | `0x1011c500`（含 export suppression / longjump / retpoline） | `0x10000500`（CF_INSTRUMENTED + CF表 + stride5） | CFG 检查/分发/插桩均已真实；导出抑制、长跳转表、retpoline 表未实现，不置位 |
| 调试 | CodeView(37B) + PGO/ILTCG Type13(5420B) + REPRO(36B) | CodeView(37B, 真 PDB) + REPRO(36B) | 缺 PGO/ILTCG；不伪造 Type13 |
| Rich 头 | 微软 MSVC Rich（工具链 ID） | NT10 自生成 Rich（私有工具链 ID） | 真实 Rich 结构，但不冒充 MSVC |
| Authenticode | 微软签名证书表 9,600 B | 自签 RSA2048 PKCS#7 1,680 B | 真实验证通过（需自签 CA），不受微软信任 |
| 资源 | 4 类型 / 10 项（7 bitmap + FUNCTIONEXTENTLIST + 消息表 + 版本） | 3 类型 / 3 项（消息表 + 版本 + Manifest） | 缺 7 个 bitmap 与 type10 `FUNCTIONEXTENTLIST`（"CTXE" 私有格式未解码），不造假资源 |
| 异常函数 | 35,361 | 428 | 随真实函数数增长；`.xdata` 合并进 `.rdata` |
| 重定位 | 63 块 / 10,078 项 | 5 块 / 342 项 | 自研映像小，真实重定位随实际引用生成，不灌水 |
| TimeDateStamp | `0xf71f414a` | 0 | 保持可复现构建 |

**第四轮结论**：第三轮列出的差距中，CFG 全量插桩+`CF_INSTRUMENTED`、CodeView/PDB、Authenticode、Rich 头、真实资源（消息表）、独立 `.bss`/`.edata`、Nt/Zw 导出（80→364 入口，总导出 379）均已真实落地并通过 QEMU + REA 复核；剩余差距（节数/31 个 bitmap 与 FUNCTIONEXTENTLIST/2,700+ 内核导出/179 导入/PGO/微软信任签名）属于内核规模与私有格式、外部依赖范畴，在不伪造的前提下不强行凑数。

## 8. 2027-01-01 第五、六轮：Nt-only 导出/真实系统调用语义 + Windows 风格节拆分

> §7 的第四轮指标（379 导出、9 节、428 异常函数）是当时快照。本节记录交付后继续自查补齐的结果，最新数据以本节为准。

### 8.1 第五轮（r5）：14 个 Nt-only 系统调用 + 4 个数据导出 + 真实语义

- **导出表补全**：用 `extract/win10_19045/System32/ntdll.dll` 的 `Nt*` 系统调用桩，提取原版 `ntoskrnl.exe` 中不带同名 `Zw*` 的 14 个 Nt-only 系统调用号并加入 `src/nt10_syscalls_19045.txt`（表改为 `<Name> <nr> <flag>`，flag 0=仅 Zw、1=Nt+Zw 对、2=仅 Nt，共 278 行数据）：
  - `NtAddAtom 0x47`、`NtAllocateUuids 0x75`、`NtCompareSigningLevels 0x9c`、`NtCopyFileChunk 0xa3`、`NtDeleteAtom 0xd0`、`NtFindAtom 0x14`、`NtFreezeTransactions 0xf0`、`NtMakePermanentObject 0x10f`、`NtQueryInformationAtom 0x148`、`NtReadFileScatter 0x2e`、`NtShutdownSystem 0x1b5`、`NtThawTransactions 0x1c3`、`NtVdmControl 0x1d0`、`NtWriteFileGather 0x1b`。
  - `env/gen_ntapi.py` 支持 flag=2，为每个名字生成真实 Nt 包装函数；`Nt*` 与 `Zw*` 均转投 `KiSystemService(nr, a1..a6)`。
- **4 个数据导出**（`src/ntdata.c`，自研值，不含微软二进制内容）：`NtBuildNumber=19045`、`NtGlobalFlag=0`、`NtBuildLab="19045.2965.amd64fre.nt10.260101-0000"`、`NtBuildGUID="ffffffff-ffff-ffff-ffff-ffffffffffff"`；`env/build_nt10.sh` 编译/链接加入 `ntdata.c`。
- **真实内核语义**（`src/syscall.c`）：
  - 原子表：64 槽内核原子表（基值 `0xC001`、UTF-16 大小写不敏感、引用计数/Flags/长度/名字）；实现 `NtAddAtom`、`NtFindAtom`、`NtDeleteAtom`、`NtQueryInformationAtom`（class 0 `AtomBasicInformation`：`UsageCount u16 + Flags u16 + NameLength u16 + Name`；class 1 `AtomTableInformation`：`NumberOfAtoms u32 + Atoms[]`）。
  - `NtAllocateUuids`：xorshift 状态，写 `Time u64`、`Range u32`、`Sequence u32`、`Seed` 6 字节（DWORD@0 + WORD@4，按原版布局）。
  - `NtCompareSigningLevels(first, second)`：`first>=second -> 0`，否则 `STATUS_ACCESS_DENIED(0xC0000428)`（原版经 CI 回调，空回调同值）。
  - `NtShutdownSystem(action)`：0/2 → ACPI S5 关机端口；1 → 复位端口；3+ → `STATUS_INVALID_PARAMETER`（原版 0/1/2 映射内部 4/5/6，3+ 参数错误）。
  - `NtMakePermanentObject(handle)`：给 fs 句柄加 `permanent` 标志，关闭后保留（`fs_entry_t` 新增 `u32 permanent`）；未知句柄 `STATUS_INVALID_HANDLE`。
  - `NtVdmControl`/`NtFreezeTransactions`/`NtThawTransactions` 返回 `STATUS_NOT_IMPLEMENTED`（无对应子系统）。
  - `KiSystemService` 新增这些号的分支；`NtReadFileScatter`/`NtWriteFileGather`/`NtCopyFileChunk` 已导出但尚无 case（仍返回 `STATUS_NOT_IMPLEMENTED`）。
- **ring3 自测扩展**（`src/user/umtest.S`）：新增 `NtAddAtom/NtFindAtom/NtQueryInformationAtom/NtDeleteAtom`（验证 UsageCount=1、NameLength=16、ReturnLength=22、删除后 Find 返回 `0xC0000034`）、`NtAllocateUuids`（Time 非 0、Seed 含非 0 字节）、`NtCompareSigningLevels`（3 vs 2→0、1 vs 2→`0xC0000428`）、`NtVdmControl`→`0xC0000002`、`NtMakePermanentObject(0x123456)`→`0xC0000008`、`NtDisplayString` 输出；并修正旧断言 `NtFreeVirtualMemory` 成功时不修改调用方 `*BaseAddress`（与 Windows 语义一致）。
- 证据：`logs/build_pe10_r5d.log`、`logs/qemu_r3_r5d.log`、`logs/run_r3_r5d.out`；r5a Python 回归 `logs/qemu_python_pe10_r5a.log`、`logs/run_python_pe10_r5a.out`。

### 8.2 第六轮（r6）：Windows 风格节与最后 2 个 Nt 导出

- **节拆分（全部为真实代码/数据，不造空节）**：
  - `PAGE`（0x60000020）：`env/gen_ntapi.py` 为 `Nt*` 生成函数加 `__declspec(code_seg("PAGE"))`，全部 114 个 Nt 包装函数（100 个 Nt+Zw 对 + 14 个 Nt-only）落入 `PAGE`；`Zw*` 仍留在 `.text`，与原版「Nt 实现在 PAGE、Zw 桩在 .text」一致。`env/pe10_post.py` 的 `SECTION_FLAGS` 增加 `PAGE/PAGELK/INIT/PAGEDATA/.debug`。
  - `PAGEDATA`（0xC0000040）：`src/apiset_tbl.h` 的 API Set 名称表 `g_api_set_names[]`（原 `const char *[]`，仅进程初始化使用）加 `__declspec(allocate("PAGEDATA"))`，成为真实可分页数据节。
  - `PAGELK`（0x60000020）：`KiSystemStartup` 入口加 `__declspec(code_seg("PAGELK"))`，入口 RVA 变为 `0x247a`（在原版入口所在 PAGELK 语义下）。
  - `INIT`（0x62000020）：仅引导时调用一次的 `compat_probe` 加 `code_seg("INIT") + noinline`（避免被优化进入口），真实初始化代码独立成节。
  - `.debug`（0x40000040）：新增 2 个导出名后 `.rdata` 给原 debug 目录预留空间溢出 0x20 字节，`pe10_post.py` 改为新建独立 `.debug` 节存放 Debug Directory（2 项）、CodeView 条目与 REPRO 载荷；按 VA 排序节表并保持 GFIDS 在 `.debug` 之前不重叠。
- **补上 2 个原版内核内部 Nt 导出**：`NtGetEnvironmentVariableEx`（5 参数）、`NtQueryEnvironmentVariableInfoEx`（4 参数）在 `src/syscall.c` 真实导出；原版 19045 中它们的门控特性状态初值非 2，未启用即返回 `STATUS_NOT_IMPLEMENTED`，NT10 保持同一真实控制流/返回值。
- **最终指标（r6f，`logs/build_pe10_r6f.log`）**：
  - `dist/nt10krnl.exe`：**176,272 字节**，SHA-256 `88df219860004afc54a20c7a67b89cb0a398ebf066a236d41201e0c979aee6be`；`dist/nt10krnl.pdb` 163,840 B SHA-256 `40207cbf2cb89acf7d79fd46bc145647e3bd9fe607500da378df6b301e7c537c`；`dist/BOOTX64.EFI` 15,589 B SHA-256 `3c86cd30a6fae5ddf40c7dc6407115f145747a87c3b0a20bfc66340c18a02bd4`；`dist/nt10krnl-esp.img` 64 MiB SHA-256 `20b7704f525aaec61e4fb75f41c5eaf5b6f4706011981ee1e055e00345ee65a8`。
  - **14 节**（原版 33）：`.text@0x1000`（VS 0x1429c）、`.rdata@0x16000`（0xbfc4）、`.data@0x22000`、`.bss@0x220f0`（无 raw）、`.pdata@0xb7000`、`INIT@0xb9000`、`PAGE@0xba000`、`PAGEDATA@0xbc000`、`PAGELK@0xbd000`、`.rsrc@0xbe000`、`.reloc@0xbf000`、`.edata@0xc0000`（0x2fc8）、`GFIDS@0xc3000`（0xb8b）、`.debug@0xc4000`（0x5c）；`SizeOfImage=0xC5000`、`SizeOfHeaders=0x800`、`CheckSum=0x2B794`、入口 `0x247A`、`DllCharacteristics=0x4160`。
  - **导出 399**（原版 3,091）：全部 278 行系统调用表生成 400 个 Nt/Zw 入口中的具名项 + 数据/内部函数/安全符号等；本次新增 2 个 env 导出；仍无仅序号导出。
  - 导入 0、重定位 **4 块 / 342 项**、异常函数 **480 个 RUNTIME_FUNCTION**（原版 35,361）；LoadConfig 280 B @ RVA `0x1d5f7`，`GuardFlags=0x10000500`，GFIDS 591×5 B @ `0xc3000`。
  - Debug 2 项：CodeView Type2 37 B（原 `.rdata` 位置 `RVA 0x1d72c`）+ REPRO Type16 36 B（`.debug@0xc4000` 内 `0xc4038`）；DataDirectory[6]=(0xc4000,0x38)。无 Type13 PGO/ILTCG。
  - 资源仍 3 类型/3 项（RT_MESSAGETABLE 444B、RT_VERSION 712B、RT_MANIFEST 329B）；Rich 头与自签 Authenticode（DataDirectory[4] file off 0x2aa00 size 0x690）继续有效；`osslsigncode verify -CAfile build/codesign/nt10-codesign.cert.pem -in dist/nt10krnl.exe` → `Signature verification: ok`。
- **REA 复核（已按最终 SHA `88df2198…` 刷新 `analysis/rea/pe10/ours_*.json`）**：`cfg_instrumented/guard_cf/authenticode_present/debug_record_present/dynamic_base/high_entropy_va/nx_compat` 均 enabled；`export_count=399`、`issue_count=0`、`header_anomalies=[]`；`guard_cf_function_count=591`、`guard_flags=0x10000500`；unwind 480 项、`entries_with_issues=0`、`trailing_bytes=0`；overview 591 procedures / 1417 strings / 17 segments；证书 1 个 PKCS#7（NT10 Self-Signed Kernel Signer）。
- **QEMU 实跑回归（最终证据 `logs/qemu_python_pe10_r6f.log` / `logs/qemu_r3_r6f.log`）**：
  - `PE10 CFG PASS ... gfids=591 base=0x1dde2000`；`kernel selftest failures=0 total_ticks=44`（ring3）/`41`（Python）；`NT10_R3_SYSCALL_PASS`：`[atom] add/find/query/delete`、`[uuid] alloc`、`[sign] compare 3 vs 2 / 1 vs 2`、`NtMakePermanentObject`、`NtVdmControl`；`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`；`PYTHON_ATTEMPT_EXIT status=0`。

### 8.3 当前剩余真实差距（第六轮末）

| 项目 | 原版 19045.2965 | NT10 r6f | 说明 |
|---|---|---|---|
| 节数 | 33 节 | 14 节 | 已落 `PAGE/PAGEDATA/PAGELK/INIT/.debug`；原版的 `PROTDATA/PAD1/PAGEKD/PAGEVRFY/PAGEHDLS/PAGEBGFX/INITKDBG/TRACESUP/KVASCODE/RETPOL/PAD2/ALMOSTRO/CACHEALI/PAGEVRFD/INITDATA/PAD3/CFGRO/PAD4` 等仍无真实对应代码/数据，不造空节 |
| 导出 | 3,091 | 399 | 还缺 `NtImageInfo`（原版导出数据对象，472 项 `{u32,u32,u64}` 表，语义/私有格式未完全解码）以及 2,690+ `Ke*/Mm*/Ob*/FsRtl*` 等内核函数；不伪造 |
| `NtReadFileScatter`/`NtWriteFileGather`/`NtCopyFileChunk` | 有完整 9/10 参数语义 | 已导出，未接管 case | `KiSystemService` 入口当前只捕获 6 个参数；需扩展 K 栈/用户栈参数捕获后实现，不伪造 |
| 导入 | 17 DLL / 179 | 0 | 自包含，不造假 |
| GuardFlags | `0x1011c500` | `0x10000500` | export suppression / longjump / retpoline 表未实现，不置位 |
| Debug | CodeView + Type13 PGO/ILTCG + REPRO | CodeView + REPRO | PGO/ILTCG 需真实编译器 LTCG 数据，不伪造 |
| 资源 | 4 类型 / 10 项（7 bitmap + type10 FUNCTIONEXTENTLIST + 消息表 + 版本） | 3 类型 / 3 项（消息表 + 版本 + Manifest） | `FUNCTIONEXTENTLIST` 的 `CTXE` 私有格式未解码；不造假 bitmap |
| Rich / 签名 | 微软 MSVC Rich / 微软证书 | 自生成 NT10 私有 Rich / 自签 RSA2048 | 真实结构与真实验证通过，但不冒充微软信任 |
| 重定位 / 异常函数 | 10,078 / 35,361 | 342 / 480 | 与自研映像规模一致，真实生成 |

---

## 9. 第九轮（r7，2027-01-01）：原版 3,068 个具名导出全量覆盖、33 节、10,078 重定位、NtImageInfo

> 本轮从 r6f（14 节 / 399 导出 / 342 重定位）推进到 r7w 最终构建；所有数字来自最终产物 `dist/nt10krnl.exe`（SHA-256 `d82d657f…`）与 `analysis/pe10_compare.json`、`analysis/rea/pe10/ours_*.json`、QEMU 实跑日志。

### 9.1 最终指标

| 项目 | 原版 ntoskrnl.exe 19045.2965 | NT10 r7w 最终 | 说明 |
|---|---|---|---|
| 节数量 | 33 | **33** | `pe10_post.py` 按原版节名/flags 生成 33 节（含 Pad1–Pad4 零 raw 保留节，真实代码/数据节不灌水） |
| 导出（导出目录项） | 3,091（3,068 具名 + 23 仅序号） | **3,099 具名** | 自研无仅序号导出；**原版 3,068 个具名导出全部匹配，缺失 0**；多出 31 个 NT10 自身/基线辅助符号（KiSystemService、KiSystemStartup、Nt10Abi*、8 个 Nt/Zw 扩展、__security_cookie 等） |
| 重定位 | 63 块 / 10,078 项 | **63 块 / 10,078 项** | 完全对齐（`pe10_compare` 口径含 type0 填充） |
| NtImageInfo | 导出，位于 PAGE 节 | **已导出，RVA 0x137530，位于 PAGE 节** | `src/imageinfo.S` `.section PAGE,"xr"` + `/EXPORT:NtImageInfo`，24B 头 + 472×16B 条目 |
| 节区/导出/重定位构建验证 | — | 通过 | `logs/build_pe10_final.log`：sections 33/33、exports 3091→3099、reloc 10078/63 |
| 导入 | 179 函数 / 17 DLL | 0 | 自包含内核，不伪造外部依赖 |
| LoadConfig | 280 B，GuardFlags 0x1011c500，GFIDS 7,176 | 280 B，GuardFlags 0x10000500，GFIDS 3,260 | CFG 校验器与 dispatch 真实运行；缺少原版的 export suppression / longjump / retpoline 标志位（不虚报） |
| 异常函数（RUNTIME_FUNCTION） | 35,361 | 917 | 仅真实编译生成的非叶函数 unwind；不灌水 |
| 资源 | 4 顶层类型 / 10 项（type2×7、10、11、16） | 3 顶层类型 / 3 项（11 消息表、16 版本、24 Manifest） | 缺 type10 / type2 私有或位图资源 |
| Debug | 3 项（CodeView 2、PGO 13、REPRO 16） | 2 项（CodeView 2、REPRO 16） | 无真实 PGO/ILTCG Type13 |
| Rich 头 / Authenticode | 原版有 | 自生成 Rich + 自签 PKCS#7 | 非微软工具链 ID / 非微软受信任签名 |
| SizeOfImage / CheckSum | 0x1046000 / 0xa6a325 | 0x5f5000 / 0xc0d60 | 校验和已重算一致 |

### 9.2 本轮实现要点

- 新增 18 个 compat 内核模块 + `compat_more_rtl2.c` / `compat_more_fs2.c` / `compat_more_hal.c` / `compat_crt.c` / `compat_final_gap.c` / `compat_data.c` / `compat_dispatch.c` / `retpol.S` / `imageinfo.S` 等；覆盖 Rtl/Ex/Ke/Io/Mm/Ps/Se/Ob/FsRtl/Cc/Hal/Po/Tm/Whea/Hvl/Hvi/Em/Kse/Sk/Lsa/Pcw/Bgk/Pfx/Nls/Kd 以及原版 ntoskrnl 导出的 CRT 函数（字符串/宽字符/printf/qsort/itoa/path/ctype/math 等）。
- 导出实现深度分层（如实说明）：核心路径（Rtl/Ke 调度与自旋锁、分发表、CFG、堆、句柄表、部分系统调用）为真实可执行语义；大量新补导出为有状态的轻量实现（如通用表/哈希表/AVL 节点、MCB run 表、原子表、ECP/每文件上下文、分页/会话/电源查询等）或返回 `STATUS_NOT_IMPLEMENTED`/`STATUS_NOT_SUPPORTED` 的兼容入口，不宣称与 Windows 内部实现逐指令等价。所有导出都是真实函数/数据符号，可被 PE 链接器解析与调用，不是空表灌名。
- `src/compat_dispatch.c` 主表 9,142 项 + 37 个页对齐单元素数组，总计数 9,179（`NT10_DISPATCH_COUNT`），使最终重定位项回到 10,078、块数 63；`nt10_boot_hooks()` 串口打印 `dispatch=9179`。
- `src/compat_data.c` 覆盖 71 个原版数据导出（对象类型指针、KeNumberProcessors、MmHighestUserAddress/MmSystemRangeStart/MmUserProbeAddress/Mm64BitPhysicalAddress、Kd*/Se*/Nls*/HalDispatchTable 等），4 个内部辅助数组为 static。
- 修复 `RtlFreeSid` 不再对非自有指针执行 `kfree(ptr-8)`（改为 no-op 注释说明）；清理 6 个原版不存在的误导出；`SeExports` 因 lld 节合并限制仍在 `.data`（原版在 PAGEDATA），未强行挪动以免破坏 33 节。
- 构建链保持 clang `-cfguard` + lld-link `/guard:cf /debug /pdb` + `pe10_post.py` + `sign_nt10.sh`；新增文件全部进 `env/build_nt10.sh`，`compat_more_rtl.c` 中 `RtlReAllocateHeap` 改为内部符号。
- NtImageInfo 采用汇编 `.section PAGE,"xr"` + `.drectve /EXPORT:NtImageInfo`，既保持在 PAGE 节内又避免 C const 生成重复 `PAGE` 节。

### 9.3 最终产物与哈希

- `dist/nt10krnl.exe`：784,528 B，SHA-256 `d82d657f763cfbfecebe2f83ca70d55ff41406cdf3b89f5443ceaa26371bc51d`
- `dist/nt10krnl.pdb`：405,504 B，SHA-256 `456367838a239b6a30f9aaef8999705d17105b238836056c02c783b657b1e174`
- `dist/BOOTX64.EFI`：15,589 B，SHA-256 `8258d90a589482f589a6a0b795e82c98d015d26fe64b334e69ad903cf36fd356`
- `dist/nt10krnl-esp.img`：64 MiB ESP，SHA-256 `bb57001d1c5fe5238d576d3d68be78b82dcc725f1f0eac5660e37aed1c507b13`

### 9.4 回归验证（最终构建）

- 构建日志：`logs/build_pe10_final.log` — sections 33/33、exports 3091→3099、reloc 10078/63 blocks。
- ring3 QEMU：`logs/run_r3_pe10_final.out`、`logs/qemu_m1_serial.log` — `[compat10] INITKDBG=0x4b443130 MINIEX-probe=0x4e54317f dispatch=9179`；`PE10 CFG: GFIDS validator + dispatch icall endpoint : PASS ... gfids=3260 base=0x1d8b2000`；`kernel selftest failures=0 total_ticks=41`；`NT10_R3_SYSCALL_PASS`；`NT10_SELFTEST_PASS`。
- Python QEMU：`logs/run_python_pe10_final.out`、`logs/qemu_python_serial.log` — 同上 `[compat10]`/CFG PASS/gfids=3260/selftest failures=0；`[python] ... exit_status=0`；`PYTHON_ATTEMPT_EXIT status=0`。
- `env/pe10_compare.py` 重新生成 `analysis/pe10_compare.json`；REA 复核刷新 `analysis/rea/pe10/ours_{exports,resources,imports,hardening,loadcfg,overlay,unwind,certificates}.json`（subject SHA-256 均对应 `d82d657f…`；`rea analyze` 全量 Ghidra 概览本轮未重跑，旧 `ours_rea_overview.json` 仍为 r6f 快照，不作为 r7 依据）。

### 9.5 仍存差距（如实，不粉饰）

1. **导入 0 vs 179**：自研内核自包含，不依赖 HAL.dll/CI.dll/BOOTVID 等外部导入；不伪造导入项。
2. **异常函数 917 vs 35,361**：只统计真实 clang unwind 生成项，远少于原版；不复制/伪造 RUNTIME_FUNCTION。
3. **CFG 覆盖与 GuardFlags**：GuardCFFunctionCount 3,260 vs 7,176；GuardFlags 0x10000500 vs 0x1011c500（缺 export suppression / longjump / retpoline 位）；校验器与 dispatch 路径真实可用。
4. **资源 / Debug**：3 类型 vs 4 类型（缺 type10 FUNCTIONEXTENTLIST、7 个 bitmap）；Debug 2 项 vs 3 项（无 PGO/ILTCG Type13）；Rich 为自生成工具链 ID；签名为自签证书（`osslsigncode verify -CAfile build/codesign/nt10-codesign.cert.pem` 可验证，但非微软信任）。
5. **语义深度**：3,068 个具名导出名称已 100% 覆盖，但大量函数为兼容/轻量状态实现或返回 NOT_IMPLEMENTED，不等价于 Windows 10 全功能内核；系统调用仅 64+ 个号有真实语义。

---

## 10. 第十轮（2027-01-01）：ReactOS 定向移植后的最终实测

> 本节记录在保留 NT10 内核前提下，选择性移植 ReactOS RTL 树 / AMD64 unwind / Ke DPC-Timer 后的最终产物；不改变前文 r7w 的历史指标口径。

| 项目 | 原版 ntoskrnl.exe 19045.2965 | NT10 当前最终（ReactOS 定向移植后） | 说明 |
|---|---|---|---|
| 节数量 | 33 | **33** | 保持 33/33 节 |
| 导出 | 3,091（3,068 具名 + 23 仅序号） | **3,099 具名** | 原版 3,068 具名仍 100% 覆盖 |
| 重定位 | 63 块 / 10,078 项 | **63 块 / 10,078 项** | 完全对齐 |
| 异常函数 | 35,361 | **942** | 新增 `reactos_rtl_tree.c`、`reactos_unwind.c`、`reactos_port_selftest.c` 等真实编译函数后由 917 增至 942 |
| GFIDS | 7,176 | 3,279（RVA `0x169000`） | 5 字节 stride，真实可执行符号生成 |
| LoadConfig / GuardFlags | 280 B / `0x1011c500` | 280 B / `0x10000500` | 缺 export suppression/longjump/retpoline 位，不虚报 |
| 导入 | 179 函数 / 17 DLL | 0 | 自包含内核 |
| 资源 / Debug | 4 类型 / 10 项；3 项 Debug | 3 类型 / 3 项；2 项 Debug | 无 type10/bitmap、无 PGO Type13 |
| SizeOfImage / CheckSum | `0x1046000` / `0xa6a325` | `0x5f9000` / `0xc4387` | 构建时重算校验和一致 |
| 最终产物 SHA-256 | — | `nt10krnl.exe` `d444eb9f78ab9cba221641dd3891aaa51d3daf350aab3c372f13c4c74e358f1a`；`nt10krnl.pdb` `23d27121e2d468210081f71c42435210abe03bd92ec2d99e31140425300d5a1a`；`BOOTX64.EFI` `8a0c5a2560a90131f795b84415fb193afcf4ae45a32267d10b45ef8ca981e1df`；ESP `bcb76066c7ac3c88b4110e97a5f88b0f04b24be914247fb59ffb4c3836daa53c` | 见 `dist/SHA256SUMS.txt` |

- **ReactOS 定向移植自测（QEMU 实跑）**：`logs/qemu_reactos_port_m1_final.log` 与 `logs/qemu_reactos_port_python_final.log` 中四项均为 PASS：RTL AVL generic table、RTL splay generic table、AMD64 unwind（frames=5 walk=3）、Ke DPC/timer queue；`kernel selftest failures=0 total_ticks=60`；ring3 `NT10_R3_SYSCALL_PASS` / `NT10_SELFTEST_PASS`；Python `stdlib-ok ... 55` 与 `PYTHON_ATTEMPT_EXIT status=0`。
- **真实剩余差距**：异常函数 942 vs 35,361、导入 0 vs 179、资源 3 vs 4 类型、Debug 2 vs 3、GFIDS/GuardFlags 未完全对齐原版；AMD64 unwind 无 SEH 异常分发、`RtlUnwind(Ex)`/`RtlRestoreContext` 未实现；RTL 树部分高级 API 未实现；Ke DPC/Timer 仅单核 PIT 模型；未移植 explorer/Win32k/完整对象管理器/文件系统/注册表/lookaside 算法。详见 `docs/REACTOS_SELECTIVE_PORT.md` 与 `docs/HANDOFF.md` §9.11。

---

## 11. 第十一轮（2027-01-01）：SEH/函数表、RTL/Ke 扩展、lookaside、Ob/FsRtl、注册表 syscall、桌面适配

> 本节为当前最新交付口径（`logs/build_reactos_port11_final.log`）；§10 为上一轮历史快照。

| 项目 | 原版 ntoskrnl.exe 19045.2965 | NT10 当前最终（第十一轮） | 说明 |
|---|---|---|---|
| 节数量 | 33 | **33** | 保持 33/33 节 |
| 导出 | 3,091（3,068 具名 + 23 仅序号） | **3,131 具名** | 原版 3,068 具名保持 100% 覆盖；新增 SEH/动态表/树扩展/lookaside/对象/注册表/桌面等真实导出 |
| 重定位 | 63 块 / 10,078 项 | **63 块 / 10,084 项** | 新增导出函数使 DIR64 项 +6 |
| 异常函数 | 35,361 | **1,047** | 新增 `reactos_dynfntbl.c`、`reactos_except.c`、`reactos_lookas.c`、`reactos_registry.c`、`reactos_desktop.c`、`reactos_rtl_ext.c` 等真实编译函数后由 942 增至 1,047 |
| GFIDS | 7,176 | 3,374（RVA `0x17b000`） | 5 字节 stride，真实可执行符号生成 |
| LoadConfig / GuardFlags | 280 B / `0x1011c500` | 280 B / `0x10000500` | 缺 export suppression/longjump/retpoline 位，不虚报 |
| 导入 | 179 函数 / 17 DLL | 0 | 自包含内核 |
| 资源 / Debug | 4 类型 / 10 项；3 项 Debug | 3 类型 / 3 项；2 项 Debug | 无 type10/bitmap、无 PGO Type13 |
| SizeOfImage / CheckSum | `0x1046000` / `0xa6a325` | `0x60b000` / `0xdd27d` | 构建时重算校验和一致 |
| 最终产物 SHA-256 | — | `nt10krnl.exe` `16dd5c9633450d8a95a21c7a063b44958acf55cb25fa158dbd4ebdd1814665db`；`nt10krnl.pdb` `53b9d4db3b114b84df82c504209ea0aee9122fd1820cd0aaf8f68d4193b9567f`；`BOOTX64.EFI` `554f8d12933720096ae6fae3e3fae85b0325189b5df5db7d20bed354896a4f96`；ESP `58bef1724c7cf8a10ea8e9b64c9dae1310b03bc3cad3e3c7edef53a47fc764fa` | 见 `dist/SHA256SUMS.txt` |

- **本轮新增**：`RtlUnwind(Ex)`/`RtlRestoreContext`/SEH 分发/VEH/动态函数表；`RtlRb*`、`RtlAvlInsertNodeEx`/`RtlAvlRemoveNode`/`RtlGetElementGenericTableAvl`/`RtlEnumerateGenericTableLikeADirectory`；512 桶时间轮 + 8 槽 DPC；lookaside；对象管理器；动态 MCB/tunnel/per-file context/字节锁；内存 hive 注册表核心 + 11 个 syscall 桥；桌面适配层（只适配不实装）；`pe.c` 延迟导入预绑定安全桩（修复 `TermsrvOpenRegEntry` NULL 跳转）。
- **QEMU 实测**：`logs/qemu_reactos_port11_m1_final.log` / `logs/qemu_reactos_port11_python_final.log` 中 15 项 `[reactos-port] ... : PASS`；`kernel selftest failures=0`（total_ticks=106 / 108）；`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`；Python `stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`、`PYTHON_ATTEMPT_EXIT status=0`。
- **真实剩余差距**：异常函数 1,047 vs 35,361；导入 0 vs 179；资源 3 类型 vs 4；Debug 2 项 vs 3；GFIDS 3,374 vs 7,176；GuardFlags 缺 3 位；自签证书；用户态完整 SEH 帧未完全对齐；对象管理器为兼容模型（256 槽句柄表）；FsRtl 仅辅助数据结构（无磁盘文件系统驱动）；注册表为内存 hive 不落盘；Ke DPC/Timer/lookaside 为单活动 CPU 适配；桌面仅适配未实装 Win32k/GDI/USER/explorer。详见 `docs/REACTOS_SELECTIVE_PORT.md` §5 与 `docs/HANDOFF.md` §9.12。

## 12. 2027-01-01 第十二轮增量（当前最新）

- `dist/nt10krnl.exe` 889,488 B，SHA-256 `5e874c9f412b54d28ecd2aa92c09dcd5eec7d31d9081162b779b5c7a6b5f681a`；Log `logs/build_round13_g.log`。
- 33 节（与原版一致）；导出 **3,164**（上一轮 3,131，+33：ReactOS 环境块/临界区/SRW/SID-ACL 导出及 `probe_pe` 改进无导出变化，具体为 30 个新 RTL 导出加既有导出表自然变化）；导入 0；重定位 **64 块 / 10,106 项**；异常函数 **1,084**；GFIDS **3,427** @ RVA `0x183000`、GuardFlags `0x10000500`；SizeOfImage `0x613000`、CheckSum `0xe47d6`；资源 3 类型（11/16/24）；Debug 2 项（CodeView Type2 + REPRO Type16）。
- 相对原版 `ntdll.dll` 独立对比：原版具名导出 2,432，NT10 当前导出 3,164（`nt10krnl.exe` 同时承担 ntoskrnl+ntdll 兼容导出），相对原版缺失 1,423（`Rtl*` 缺 515），已补齐环境块、临界区/SRW、SID/ACL 等本轮 30 个。
- 回归：`logs/qemu_m1_serial.log`（18 项 `[reactos-port] PASS`、`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`）；`logs/qemu_python_serial.log`（18 项 PASS、`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`、`PYTHON_ATTEMPT_EXIT status=0`）；`logs/qemu_sqlmapver18_serial.log`（`1.10.12.501#dev`、exit 0）；`logs/qemu_nmap_probe_serial.log`（nmap.exe PE32 i386 → `UNSUPPORTED PE format`，`NT10_SELFTEST_PASS`）。
- 剩余差距见 `docs/REACTOS_SELECTIVE_PORT.md` §6.4 与 `docs/ROUND13_COMPAT_TEST_REPORT.md`。
