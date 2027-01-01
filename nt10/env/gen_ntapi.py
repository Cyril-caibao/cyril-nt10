#!/usr/bin/env python3
"""Regenerate src/ntapi.c from src/nt10_syscalls_19045.txt (ABI names/numbers only).
Flag field: 0 = Zw export only, 1 = Nt + Zw syscall pair, 2 = Nt-only syscall export."""
import pathlib
root = pathlib.Path(__file__).resolve().parent.parent
tbl = root / "src/nt10_syscalls_19045.txt"
out = root / "src/ntapi.c"
head = '''/* ntapi.c — 自研内核的 Windows 10 19045 Nt / Zw 系统调用入口表。
 *
 * 由 env/gen_ntapi.py 依据 src/nt10_syscalls_19045.txt 生成（仅系统调用名/编号 ABI）：
 *   - 256 个原版 ntoskrnl.exe 导出的 Zw* 系统调用名与系统调用号；
 *   - 其中 92 个原版同时导出的 Nt* 名字；
 *   - 14 个原版 Nt-only 导出的系统调用名（19045 无 Zw 名，号取自 ntdll.dll Nt* 桩）；
 *   - 8 个 NT10 已实现、原版 19045 不按 Zw 名导出的系统调用号。
 * 每个入口都是真实函数，经 Windows x64 ABI 转投 KiSystemService(nr, a1..a6)。
 * KiSystemService 已实现的调用执行真实语义，其余返回 STATUS_NOT_IMPLEMENTED。
 */
#include "nt10.h"

#define DEFINE_SYSCALL_ENTRY_NT(num, base) \\
    __declspec(dllexport) __declspec(code_seg("PAGE")) u64 Nt##base(u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) { \\
        return KiSystemService((num), a1, a2, a3, a4, a5, a6); \\
    }
#define DEFINE_SYSCALL_ENTRY_ZW(num, base) \\
    __declspec(dllexport) u64 Zw##base(u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) { \\
        return KiSystemService((num), a1, a2, a3, a4, a5, a6); \\
    }
#define DEFINE_SYSCALL_ENTRY(num, base) \\
    DEFINE_SYSCALL_ENTRY_NT(num, base) \\
    DEFINE_SYSCALL_ENTRY_ZW(num, base)
'''
lines = [head]
for line in tbl.read_text().splitlines():
    if not line.strip() or line.startswith("#"):
        continue
    name, num, flag = line.split()
    if flag == "1":
        lines.append(f"DEFINE_SYSCALL_ENTRY({num}, {name})")
    elif flag == "2":
        lines.append(f"DEFINE_SYSCALL_ENTRY_NT({num}, {name})")
    else:
        lines.append(f"DEFINE_SYSCALL_ENTRY_ZW({num}, {name})")
lines.append("")
out.write_text("\n".join(lines))
print(f"wrote {out} ({len(lines)-2} entries)")
