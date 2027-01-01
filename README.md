# cyril-nt10

`cyril-nt10` 是基于 ReactOS 仓库的 **NT10 自研内核 + ReactOS 定向移植**工作分支。

- 当前主线分支：`cyril-nt10`（默认分支）
- 上游参考：`reactos/reactos`（本仓库保留了完整 fork 关系，便于对照/挑选 ReactOS 实现）
- 当前内核完整交接与源码快照：`nt10/`（原 NT10 项目 r7w，未丢弃）
- ReactOS 定向移植说明：`nt10/docs/REACTOS_SELECTIVE_PORT.md`

## 路线说明

NT10 主线仍是自研 x64 PE10 内核 `nt10krnl.exe`，不是全量 ReactOS 替换。
ReactOS 只作为**定向移植来源**：把对当前内核真实有帮助、边界清晰的子系统/算法搬进
`nt10/src/`，同时保留原有启动链、PE10 布局、ring3 系统调用、调度与原版 Python 回归。

已挑选的 ReactOS 移植项（详见 `nt10/docs/REACTOS_SELECTIVE_PORT.md`）：

1. ReactOS AMD64 `RtlLookupFunctionEntry` / `RtlVirtualUnwind` / `RtlWalkFrameChain`（MIT）真实栈展开；
2. ReactOS RTL AVL / Generic Table 真实树实现（BSD）；
3. ReactOS lookaside list 缓存分配器语义（GPL，按 NT10 结构适配）；
4. ReactOS DPC/Timer 队列语义（GPL，按 NT10 中断与调度适配）。

未移植桌面前端、explorer、Win32k、完整内核对象管理器/文件系统/注册表等大块代码；
这些继续由 NT10 原生路径与后续迭代处理。

## 目录

- `nt10/`：NT10 自研内核源码、脚本、文档、测试证据与成品
  - `src/`、`env/`、`docs/`、`logs/`、`analysis/`
  - `dist/`：`nt10krnl.exe`、`nt10krnl.pdb`、`BOOTX64.EFI`、`SHA256SUMS.txt`
- `nt10/docs/HANDOFF.md`：NT10 完整交接文档（历史 + 最新 §9.10）
- `nt10/docs/PE10_ALIGNMENT.md`：与 Win10 19045 `ntoskrnl.exe` 的 PE10 对齐报告
- 其余目录：ReactOS 上游源码树（未全量搬入 NT10，保留用于对照与溯源）

## 重建与回归

```bash
cd nt10
./env/build_nt10.sh
timeout 130 ./env/run_qemu_m1.sh
timeout 230 ./env/run_qemu_python.sh
```

Linux 依赖见 `nt10/docs/ENV_STATUS.md` 与 `nt10/env/setup_env.sh`。
原版 Python/JRE 与 Win10 提取文件不纳入 git，按 `nt10/docs/HANDOFF.md` 从既有资产/官方来源恢复。

## 许可证

本仓库是 ReactOS fork，整体受 ReactOS 根目录 `COPYING` 约束。
从 ReactOS 定向移植的文件保留原文件头许可证：`sdk/lib/rtl/amd64/unwind.c` 为 MIT，
`sdk/lib/rtl/avltable.c` 与 `rtlavl.h` 为 BSD，其余 ReactOS 内核代码为 GPL。
