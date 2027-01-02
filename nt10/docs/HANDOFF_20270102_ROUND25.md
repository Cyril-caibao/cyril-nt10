# NT10 第二十五轮交接（2027-01-02 晚）

## 本轮结论（实测）
- Edge 字体递归环已打破：重写 dwrite.dll stub（env/build_stub_dlls.py `_dq` 区块）为最小 DirectWrite 对象模型（factory/collection/family/font/fontface/localizedstrings/fallback），vtable 顺序按 mingw-w64 dwrite*.h 核对。
- r149 发现并修复 NT10 syscall 入口破坏 rdx/r8/r9/r10（src/arch.S：kstack 帧 0x60，保存恢复 rdx/r8/r9/r10）。
- r153（最新 dist）：ChromeMain 已被调用，启动流程推进到：rpcrt4 动态加载、注册表读取、User Data 目录查询、Locales/en-US.pak 读取（1003843 字节）。
- 当前失败点：ChromeMain 中某处 raise 异常（栈上 EXCEPTION_RECORD code=0xC0000002 STATUS_NOT_IMPLEMENTED，疑与 unhandled nr=0xf7 NtGetMUIRegistryInfo、0x1c NtSetInformationProcess class 0x6a/0xc 返回 NOT_IMPLEMENTED 有关）→ ntdll RtlRaiseException 内含 RtlVirtualUnwind/QVM(class=6) 栈回溯，反复重入 LoadLibraryW("rpcrt4.dll") 循环 → __chkstk vector=14 栈溢出（用户栈 128KB）。内核目前没有用户态 SEH 派发（arch.c 只打印 NT10_USER_EXCEPTION 后停），异常无法被 Chromium 处理器接住。

## 下一步建议
1. 实现 NtGetMUIRegistryInfo、NtSetInformationProcess(0x1c) 常见 class（0x6a/0xc/0x6c 返回成功）、0xca NtCreateWaitCompletionPacket（stub 成功句柄）、0xa0 NtConnectPort、NtRaiseException 用户派发（KiUserExceptionDispatcher）。
2. 给 RtlRaiseException 路径加日志/栈采样定位首个 raise 源头。
3. dwrite stub 剩余槽（IDWriteFontFace1/2/4 的 22/30/31/32/37/38/39/53/55/56；CreateTextFormat；MapCharacters）后续可能需补。
4. 长期缺口不变：Win32k USER/explorer/显示驱动、WoW64、MSI/COM/SCM/WMI、Winsock/TLS、virtio-net、CMLIB/regf、FAT/VFAT。

## 合并另一 agent（桌面线 round23-36）后的状态
- 已把 origin/cyril-nt10（4f548dc4）合入本线，冲突处理：reactos_desktop.c 采用桌面线版本（ReactOS win32ss/FreeType/GDI/USER），make_edge_pak.py 合并（保留桌面线 nt10_user32/win32u/gdi32/ole32/oleaut32/shell32/shlwapi 与我们的 ws2_32/crypt32/dwrite stub）。syscall.c 0x05 NtCallbackReturn 改为返回 0xC0000002（桌面线无 w32k_callback_return）。
- 合并后 ./env/build_nt10.sh 构建通过（dist 已更新）。
- 未解决：合并版内核在 QEMU/OVMF 下落到 UEFI Shell（串口 18 行后 Shell>，未进内核），需下一步定位 BOOTX64.EFI/内核装载问题；本次未验证合并版桌面线/Edge。
