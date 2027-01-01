# REA round14 — 尝试记录（未取得有效反编译结果）

日期：2027-01-01  
目标：`extract/win10_19045/System32/ntdll.dll`（Win10 22H2 build 19045 x64）

本轮尝试对本轮新增导出的原版实现进行 REA/Ghidra 反编译对照：

- `RtlGetNtVersionNumbers`
- `RtlGetCurrentPeb`
- `RtlQueryPerformanceCounter`
- `RtlInitializeSListHead`

执行环境在 2027-01-01 多次被重置；REA Ghidra worker 在 90s/300s 限制内未完成，最终 `rc=124`（timeout），仅得到 cancelled/空 JSON，不能作为反编译证据，已删除伪证据文件。第14轮实现依据 ReactOS `sdk/lib/rtl/slist.c`、`amd64/slist.S` 以及 Windows x64 `SLIST_HEADER` / `RTL_CRITICAL_SECTION` ABI 文档和 NT10 自测验证。

已有有效 REA 证据仍见 `analysis/rea/round13/README.md`（4 个 ntdll 导出，rc=0）。待环境稳定后可重新运行：

```bash
rea decompile extract/win10_19045/System32/ntdll.dll --procedure RtlGetNtVersionNumbers --format json
```
