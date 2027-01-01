# NT10 第二十轮交接文档（2027-01-01）

## 本轮完成
1. `src/reactos_res.c`：移植 ReactOS `sdk/lib/rtl/res.c` / `message.c` 的 PE 资源目录访问与消息表查询：
   - `LdrFindResource_U` / `LdrFindResourceEx_U` / `LdrFindResourceDirectory_U` / `LdrAccessResource` / `LdrEnumResources`；
   - `RtlFindMessage`（RT_MESSAGETABLE 块/ID 查找、Unicode/ANSI 标志、语言回退、`STATUS_MESSAGE_NOT_FOUND`）；
   - 移除 `compat_misc.c` 的 5 个 `Ldr*Resource*` 占位和 `compat_more_rtl.c` 的 `RtlFindMessage` 占位；
   - 自测：读取内核自身 PE 资源，`RT_MESSAGETABLE` 类型 11/名称 1/语言 0x409 尺寸 444；消息 ID 1/4 文本校验、未知语言回退、缺失 ID 错误码、枚举全部资源（>=3 项）与按类型过滤（1 项）均 PASS。
2. `src/reactos_rangelist.c`：完整移植 ReactOS `sdk/lib/rtl/rangelist.c`（约 998 行），替换 `compat_more_rtl2.c` 的 32 节点简化数组实现：
   - 真实 `RTL_RANGE_LIST`/`RTL_RANGE`/`RTL_RANGE_LIST_ITERATOR` 结构与 ABI；
   - `RtlInitializeRangeList`/`RtlFreeRangeList`/`RtlAddRange`/`RtlDeleteRange`/`RtlDeleteOwnersRanges`/`RtlCopyRangeList`/`RtlFindRange`/`RtlIsRangeAvailable`/`RtlInvertRangeList(Ex)`/`RtlMergeRangeLists`/`RtlGetFirstRange`/`RtlGetLastRange`/`RtlGetNextRange`；
   - 冲突检测、共享范围、属性掩码/空 Owner/回调例外、区间查找、迭代器 Stamp 校验、范围反转与合并；
   - 自测：添加/冲突拒绝/共享范围/可用性/查找/正向与反向迭代/复制/删除/按 Owner 清理/反转/合并全部 PASS。
3. `src/reactos_largeint.c`：完整移植 ReactOS `sdk/lib/rtl/largeint.c`（15 个导出）：
   - `RtlConvertLongToLargeInteger`、`RtlConvertUlongToLargeInteger`、`RtlEnlargedIntegerMultiply`、`RtlEnlargedUnsignedMultiply`、`RtlEnlargedUnsignedDivide`、`RtlExtendedIntegerMultiply`、`RtlExtendedLargeIntegerDivide`、`RtlExtendedMagicDivide`、`RtlLargeIntegerAdd/Subtract/Negate/Divide`、`RtlLargeIntegerShiftLeft/Right/ArithmeticShift`；
   - 自测：32 位/无符号放宽乘法、64 位除法与余数、MagicDivide、加减取反/移位/算术移位全部 PASS。
4. 构建与自测入口接入 `reactos_res`、`reactos_rangelist`、`reactos_largeint`。

## 验证结果
- 构建成功：`dist/nt10krnl.exe` 1,093,264 B，SHA-256 `1f421cc5f84370c8694b8df0e0c4df594e3589ef350543e597afe4ef6d0584bc`。
- PE10：33 节、**3,320 导出**（较第 19 轮 +15）、65 重定位块/10,210 项、异常函数 1,433、GFIDS 3,928。
- 产物摘要：pdb `2d425421…05790`、BOOTX64.EFI `2b10a0f5…0b`、esp.img `8e0a508d…0e0`。
- QEMU M1：`kernel selftest failures=0`、`NT10_R3_SYSCALL_PASS`、`NT10_SELFTEST_PASS`；新增 PE 资源/RtlFindMessage、RTL range list、RTL large integer 三项 PASS，既有全部 PASS。
- 原版 Python：`stdlib-ok hello kernel [('a', 5), ('b', 2)] 55`，exit 0。
- sqlmap：`1.10.12.501#dev`，exit 0。
- Edge：`msedge_elf.dll` 映射/导入 PASS，仍触发 `NT10_USER_EXCEPTION vector=13 rip=0x201390b34`，无截图。
- Nmap：仍 PE32 i386 `UNSUPPORTED_MACHINE`。

## 仍缺（如实）
- Win32k USER/消息循环/explorer/显示驱动与合成、GDI 字体文本与用户态 gdi32。
- WoW64/i386 执行、MSI/COM/SCM/WMI、AFD/Winsock/TLS、virtio-net。
- 完整 CMLIB/regf 二进制格式、FAT/VFAT 磁盘驱动。
- Edge 未安装未启动，不能提供浏览器界面截图；没有伪造 PASS/截图。

## 关键文件
- 新增：`src/reactos_res.c`、`src/reactos_rangelist.c`、`src/reactos_largeint.c`
- 修改：`src/compat_misc.c`、`src/compat_more_rtl.c`、`src/compat_more_rtl2.c`、`src/reactos_port_selftest.c`、`env/build_nt10.sh`
- 日志：`logs/build_round20_r5.log`、`logs/run_round20_m1_final.out`、`logs/qemu_m1_serial.log`、`logs/run_round20_python_final.out`、`logs/qemu_python_serial.log`、`logs/run_round20_sqlmap_final.out`、`logs/qemu_sqlmap_serial.log`、`logs/run_round20_edge_final.out`、`logs/qemu_edge_serial.log`、`logs/run_round20_nmap_final.out`、`logs/qemu_nmap_serial.log`
