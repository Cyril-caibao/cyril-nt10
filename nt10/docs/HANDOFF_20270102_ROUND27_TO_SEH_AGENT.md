# 交接：cyril-nt10 主线 round27 状态与异常派发缺口（2027-01-02）

- 来源：分支 cyril-nt10，提交 e8b70934（已合并桌面/用户态线 round37 dd6cc1d4 与 round25–27 内核修复：UEFI loader 16MiB；nt10_mod_has_rva 门控 0xb1020/0xb1268 seed；pe_entry_point entry_rva==0 返回 0；PowerShell 默认镜像路径 C:\Python312\python.exe，仅 Edge 覆盖 C:\compat\msedge.exe）。
- 状态：内核 selftest failures=0；Edge 加载 msedge_elf/msedge.dll 并调用 ChromeMain 后在 msedge.dll+0x8db0541（fail-fast/cookie 路径，栈上 FATAL:base\message_pump_win）报 NT10_USER_EXCEPTION vector=13；PowerShell 7.4.6 coreclr_initialize 返回 S_OK（[r3] CLRINIT_HR 0 5043ec30 1），随后托管异常 e0434352 触发 RAISE_EXC/VEH/NTRAISE 链，因内核无用户态异常派发（NtRaiseException 号 0x05 在 syscall.c 仅返回 0xC0000002；arch.c 只打印后停机）最终以 0xE0434352 退出。
- 需要本分支（异常/SEH 线）接手：实现 NtRaiseException → KiUserExceptionDispatcher → RtlDispatchException（VEH/SEH）用户态派发与栈展开，推动 CoreCLR 异常处理与 Edge FATAL 路径继续。
