# REA round13 — 原版 Windows ntdll.dll 反编译对照

日期：2027-01-01  
工具：REA 7.2.0 + Ghidra 12.2，目标：`extract/win10_19045/System32/ntdll.dll`（Win10 22H2 build 19045，x64）  
命令模板：

```bash
rea decompile extract/win10_19045/System32/ntdll.dll --procedure <Name> --format json
```

每个 `<Name>.json` 为 REA `procedure_pseudo_code` 原始证据，`.err` 为空、`.rc` 为 `rc=0`。

| 原版函数 | 证据文件 | evidence_id | 关键观察 | NT10 对照 / 改造 |
|---|---|---|---|---|
| `RtlSetEnvironmentVariable` | `ntdll_RtlSetEnvironmentVariable.json` | `ev_ea8efb2dbb383dcb07533fd6c92702ce86cbd339880cfa9024d91b4adfbe7b5d` | 导出本身是薄包装：取 `Value->Length >> 1`、`Value->Buffer`，直接调用 `RtlSetEnvironmentVar(Environment, Name->Buffer, Name->Length >> 1, ValueBuffer, ValueLength)` | `src/reactos_env_sync.c` 新增长度版 `RtlSetEnvironmentVar`（字符长度参数），并保留 `RtlSetEnvironmentVariable` 的 `UNICODE_STRING` 接口；两者共用同一实现 |
| `RtlEnterCriticalSection` | `ntdll_RtlEnterCriticalSection.json` | `ev_06f8e83769feaf5c88bf7f78613a7fe29ccdad5ef7181aa9a32bcc1e1a47ede0` | 原子递减/清除 LockCount 最低位；若已为当前线程则 `RecursionCount++`；无竞争时写入 `OwningThread=UniqueThread`、`RecursionCount=1`；有竞争走慢路径 `FUN_18002faf0` | x64 布局保持 `+0x08 LockCount / +0x0C RecursionCount / +0x10 OwningThread / +0x18 LockSemaphore / +0x20 SpinCount`；单 ring3 线程模型用原子 CAS + 递归计数，竞争时 `pause` 自旋而非等待 dispatcher |
| `RtlAllocateAndInitializeSid` | `ntdll_RtlAllocateAndInitializeSid.json` | `ev_76ad25bc4a5b6ed19568d513a32603f43c9b9183e9e45340971899a02a0a7975` | `SubAuthorityCount > 8` 返回 `0xC0000078`（STATUS_INVALID_SID）；分配 `count*4+8` 字节；`Revision=1`、`SubAuthorityCount=count`、复制 6 字节 IdentifierAuthority，再仅复制前 `count` 个 SubAuthority；分配失败返回 `0xC0000017` | `src/reactos_sid.c` 对齐：>8 返回 `STATUS_INVALID_SID`、按 `RtlLengthRequiredSid` 分配（8+4*count）、只填前 count 个子权威；额外把 `RtlFreeSid` 改为真正 `kfree` 并返回 NULL |
| `RtlAddAuditAccessAceEx` | `ntdll_RtlAddAuditAccessAceEx.json` | `ev_4c63020535aeaa1ab4c323baa7a5ad2b0398bb2a88b199f813e966c2f906e64c` | 标志位：`flags \|= 0x40`（成功审计，若 succ 非 0），`flags \|= 0x80`（失败审计，若 fail 非 0）；调用内部 helper，ACE 类型参数为 `2`（SYSTEM_AUDIT_ACE_TYPE） | `src/compat_more_rtl2.c` 的旧占位（错误写入 Allowed ACE）替换为真实 8+LengthSid 的 SYSTEM_AUDIT_ACE 构造并调用 `RtlAddAce`；`src/reactos_sid.c` 的 `RtlAddAuditAccessAce` 直接转发该 Ex 接口 |

## 结论

- REA 证据确认本轮 ReactOS 定向移植（环境块、临界区/SRW、SID/ACL）与 Windows 10 19045 导出语义一致。
- 已知与 Windows 的差异：临界区/SRW 的竞争慢路径在 NT10 单活动 ring3 线程下简化为 `pause` 自旋，不进入内核等待对象；`RtlAllocateAndInitializeSid` 用内核 pool 代替 `RtlAllocateHeap` 但分配大小与字段布局一致。
- 上述 4 个函数均已在 NT10 启动自测 `logs/qemu_m1_serial.log` 中通过（环境块、临界区+SRW、SID/ACL 三行 PASS），默认 Python 与 sqlmap 回归也通过。
