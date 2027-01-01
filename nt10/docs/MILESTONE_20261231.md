# NT10 自研内核 — 2026-12-31 里程碑：原版 CPython 3.12.7 真实执行

## 结论

在不使用 Wine / 任何兼容层的前提下，**微软原版 `python.exe`（Python 3.12.7 embed amd64，未修改二进制）** 已在自研 NT10 内核（PE10 / Win10 19045 ABI）上真实进入 `python312.dll` 主逻辑并执行 `-c` 脚本，串口输出正确结果并以 `NtTerminateProcess(exit_status=0)` 退出。

这不再是“映射 PE / 进入 DllMain / 打印 fatal error”的阶段：Python 已经完成运行时初始化、`encodings` 导入、标准流初始化、命令行解析，并执行了 Python 代码。

## 证据（可复现）

- 版本 / 标准库 / json / math 测试：
  - `logs/run_python86_version_json_proof.out`
  - `logs/qemu_python_version_json_proof.log`
  - 串口输出：
    ```
    3.12.7 (tags/v3.12.7:0b05ead, Oct  1 2024, 03:06:41) [MSC v.1941 64 bit (AMD64)]
    {"sum": [0, 1, 4, 9, 16, 25], "sqrt": 1.414}
    C:\Python312\python.exe
    [python] original python.exe called NtTerminateProcess: handle=0x0 exit_status=0
    PYTHON_ATTEMPT_EXIT status=0
    ```
- `re` / `collections` / `functools` 标准库（从 `python312.zip` 导入）测试：
  - `logs/run_python87_stdlib_proof.out`
  - `logs/qemu_python_stdlib_proof.log`
  - 串口输出：
    ```
    stdlib-ok hello kernel [('a', 5), ('b', 2)] 55
    [python] original python.exe called NtTerminateProcess: handle=0x0 exit_status=0
    PYTHON_ATTEMPT_EXIT status=0
    ```
- 最初的最小 `-c "print(...)"` 里程碑：
  - `logs/run_python85_milestone_hello.out`
  - `logs/qemu_python_milestone_hello.log`

复现命令：
```bash
./env/build_nt10.sh
timeout 115 ./env/run_qemu_python.sh > logs/run_python.out 2>&1
# 当前 src/ps.c 中的测试命令行是 re/collections/functools 版
```

## 本轮关键修复（按遇到顺序）

1. `NtQueryInformationFile` / `NtSetInformationFile` / `NtQueryVolumeInformationFile` 的 class 参数按低 32 位掩码（x64 调用方常把高 32 位留成垃圾，如 `0x80000004`）。
2. 实现 `NtQueryInformationFile` class `59` = `FileIdInformation`（`FILE_ID_INFORMATION` 24 字节），Python 打开 `python312.zip` 后不再早退。
3. 初始化 `KernelBase!ConsoleStateLock`（`KernelBase+0x2b8020`，RTL_CRITICAL_SECTION）；`KernelBase` DllMain 在 `CsrClientConnectToServer` 早退导致该锁为全零，首次进入走争用路径并因 `DebugInfo==0` 访问 `+0x24` 崩溃。
4. `ProcessParameters.ConsoleHandle = 0`（原来是 0x10C 假控制台句柄）：`GetConsoleMode` 失败，CPython 改用普通 `FileIO` + ucrt `_read/_write` → 我们的 `NtReadFile/NtWriteFile`，不再走未实现的 ConDrv IOCTL 控制台路径。
5. `NtQueryVolumeInformationFile(class=4 FileFsDeviceInformation)` 对标准句柄也返回 `DeviceType=7`（FILE_DEVICE_DISK），配合上一条让 CPython 把 0/1/2 当普通文件流。
6. 非文件系统句柄上的 `NtQueryInformationFile`（class 4/5/6/14/18/59）用零值 dummy 文件对象应答，解决 `init_sys_streams` 对 stdin 的 `FileAllInformation(18)` 查询；实现 `NtQueryObject` class 4（ObjectHandleFlagInformation）返回两字节 0。
7. **虚拟内存释放记录表**：`NtAllocateVirtualMemory(MEM_RESERVE|MEM_COMMIT)` 的区域登记 `base,size`；`NtFreeVirtualMemory(MEM_RELEASE, RegionSize=0)` 只释放原始分配范围。此前用“连续已映射页”猜测范围，导致 ucrt 释放 `0x50300000` 的 0x4000 堆块时，把紧邻的 Python obmalloc 1 MiB arena（`0x50304000`）一起 unmap，随后 Python 在遍历 arena 时 `#PF cr2=0x50304000`。
8. `KernelBase!GetCommandLineW/A` 是全局指针（`KernelBase+0x2b7f58` / `+0x2b7f68`），KernelBase DllMain 早退没填。在 `src/ps.c` 里把 `CommandLine` 的 UTF-16 缓冲区与 ANSI 副本分别写入这两个全局。
9. 修复 `src/ps.c` 中 `cmdline` 缓冲区与 `curdir` 重叠（原 `cmdline = str+0x80` 仅 128 字节，152 字节的命令行写穿了 `C:\Python312`）；改为 `cmdline = str+0x400`，ANSI 副本放 `str+0x300`。

## 当前边界（不要夸大）

- 仍然是单进程、单线程、无真正调度器的 bring-up 内核；`NtWaitForSingleObject` 直接返回成功，事件/信号量是假句柄。
- 文件系统只有 `src/syscall.c` 内最小只读 RAM FS：`python312.zip`、`python.exe/python312.dll/python3.dll/vcruntime140*.dll` 名字项、`C:\Python312` 目录、`python._pth` 别名；`C:\Python312\Lib` 目录未提供（纯 Python 标准库从 zip 导入）。
- 已实测原版 Python 3.12.7 的 `-c` 执行、`encodings`、`json`、`math`、`re`、`collections`、`functools`、标准输出/EOF 输入、退出码 0。
- 未验证：交互式 `input()`、真实文件读写、`os`/`subprocess`/`socket`/`ctypes`、多线程、`import site`、完整 `Lib/` 目录、Java/JVM。
- `BCryptGenRandom` 仍由 python312 IAT 的 ring3 RNG stub（`0x70030e00`）提供，未走真实 KsecDD 协议。
- `KernelBase` / `bcrypt` 的 DllMain 仍返回失败（`kb=c0000000 bcrypt=0`）；通过手工初始化 `BaseStaticServerData`、`ConsoleStateLock`、`GetCommandLineW/A` 等补丁运行，后续应继续补真实 CSRSS/共享内存初始化。
