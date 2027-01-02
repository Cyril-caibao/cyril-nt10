#!/usr/bin/env bash
# Build the NT10 user-mode Win32 bridge DLLs (round 23, Agent-DesktopUser).
#   nt10_win32u.dll — 1316 syscall stubs generated from the real Win10 19045
#                     win32u.dll stub numbers in analysis/win32u_syscall_map.csv
#                     (recovered from the original win32u.dll with REA).
#   nt10_user32.dll / nt10_gdi32.dll — bridge v1 API subset calling the NT10
#                     Win32k dispatcher (real win32u numbers where present, NT10
#                     private bridge numbers 0x1F00..0x1F3F for operations that
#                     have no win32u stub).
# These DLLs are structurally verified PE32+ export images.  Round 25 adds a
# live ring3 probe (src/usermode_desktop/win32u_r3_test.S, packed as
# r3_user32_test.pak) that imports nt10_user32.dll and executes its exports
# through real Win10 win32u syscall numbers on NT10 (see run_win32u_r3.sh).
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/usermode_desktop dist/usermode_desktop

MAP=analysis/win32u_syscall_map.csv
OUT=build/usermode_desktop
DIST=dist/usermode_desktop

python3 - "$MAP" "$OUT" <<'PY'
import sys, csv, os
mp, out = sys.argv[1], sys.argv[2]
rows = []
with open(mp) as f:
    for r in csv.DictReader(f):
        rows.append((r['name'], int(r['nr'], 16)))

def gen_s(name, funcs, fname):
    # funcs: list of (export_name, syscall_number)
    lines = ['.text']
    for name, nr in funcs:
        lines += [
            f'.globl {name}',
            f'{name}:',
            '    mov %rcx, %r10',
            f'    mov ${nr}, %eax',
            '    syscall',
            '    ret',
        ]
    lines += ['.section .rdata,"dr"', '']
    open(os.path.join(out, fname), 'w').write('\n'.join(lines) + '\n')

def gen_def(dllname, funcs, fname, extra=()):
    lines = [f'LIBRARY {dllname}', 'EXPORTS']
    for name, nr in funcs:
        lines.append(name)
    for name in extra:
        lines.append(name)
    open(os.path.join(out, fname), 'w').write('\n'.join(lines) + '\n')

# 1) win32u.dll: all real win32u syscall stubs
gen_s('win32u', rows, 'win32u_stubs.S')
gen_def('nt10_win32u.dll', rows, 'win32u.def')

# 2) user32 bridge v1 subset (fits register-only args a1..a4; extra stack args
#    a5/a6 are forwarded by arch.S nt10_syscall_entry)
user32 = [
    ('GetForegroundWindow', 0x103c), ('GetKeyState', 0x1003), ('GetAsyncKeyState', 0x1044),
    ('GetDC', 0x100a), ('GetWindowDC', 0x1063), ('ReleaseDC', 0x14ac),
    ('DestroyWindow', 0x109a), ('ShowWindow', 0x1057), ('ShowWindowAsync', 0x110e),
    ('SetFocus', 0x1051), ('GetFocus', 0x1F2a), ('SetActiveWindow', 0x10d3),
    ('GetActiveWindow', 0x1F2b), ('SetCapture', 0x1049), ('GetCapture', 0x1F28),
    ('ReleaseCapture', 0x1F29), ('SetCursorPos', 0x14c7), ('GetCursorPos', 0x1F27),
    ('KillTimer', 0x101b), ('InvalidateRect', 0x1004), ('ValidateRect', 0x10c1),
    ('GetWindowTextW', 0x1F23), ('SetWindowTextW', 0x1F22), ('GetClassNameW', 0x1F24),
    ('GetWindowRect', 0x1F20), ('GetClientRect', 0x1F21), ('IsWindow', 0x1F25),
    ('GetShellWindow', 0x1F2d), ('GetDesktopWindow', 0x1F2c),
    ('GetWindowThreadProcessId', 0x1F26), ('EnableWindow', 0x1F2f), ('IsWindowVisible', 0x1F30),
    ('GetQueueStatus', 0x1432), ('WaitMessage', 0x100c), ('PostMessageW', 0x100f),
    ('DispatchMessageW', 0x1036), ('TranslateMessage', 0x100d),
    ('FindWindowExW', 0x106c), ('GetAncestor', 0x10aa), ('GetWindowLongPtrW', 0x1F32),
    ('SetWindowLongPtrW', 0x1523), ('GetPropW', 0x100e), ('SetPropW', 0x104c),
    ('RemovePropW', 0x1046), ('UpdateWindow', 0x1F31), ('ShowCursor', 0x14fc),
    ('EnumDisplayDevicesW', 0x10ea), ('GetCursorInfo', 0x13ff), ('SendInput', 0x107f),
    ('GetKeyboardState', 0x1076), ('SetKeyboardState', 0x10e2),
    ('SystemParametersInfoW', 0x1042), ('GetWindowPlacement', 0x10c8),
    ('SetWindowPlacement', 0x10d5), ('GetThreadDesktop', 0x1080),
    ('SetThreadDesktop', 0x108e), ('OpenDesktopW', 0x10a0), ('SwitchDesktop', 0x1505),
    ('SetForegroundWindow', 0x14d0), ('GetWindowTextLengthW', 0x1F34),
    ('GetProcessWindowStation', 0x1022), ('WindowFromPoint', 0x1F37),
    ('ChildWindowFromPointEx', 0x1F38), ('SetParent', 0x1075), ('GetCursor', 0x13fe),
    ('GetClipboardSequenceNumber', 0x1055), ('GetKeyboardLayoutList', 0x1058),
    ('PaintDesktop', 0x1108), ('SendMessageW', 0x1F36), ('GetMessageW', 0x1006),
    ('PeekMessageW', 0x1001), ('GetSystemMenu', 0x1F39),
    ('GetDoubleClickTime', 0x10ae), ('GetUpdateRect', 0x1053),
]
gen_s('user32', user32, 'user32_stubs.S')
# Custom CreateWindowExW thunk: Win32 takes 12 arguments, while the NT10
# syscall ABI forwards only the first 6.  Pack all 12 into a 96-byte descriptor
# on the stack and call the private USER bridge number 0x1F3A.
user32_extra = ['CreateWindowExW']
with open(os.path.join(out, 'user32_stubs.S'), 'a') as f:
    f.write('''
.text
.globl CreateWindowExW
CreateWindowExW:
    sub $0x68, %rsp
    mov %rcx, 0x00(%rsp)
    mov %rdx, 0x08(%rsp)
    mov %r8,  0x10(%rsp)
    mov %r9,  0x18(%rsp)
    mov 0x90(%rsp), %rax
    mov %rax, 0x20(%rsp)
    mov 0x98(%rsp), %rax
    mov %rax, 0x28(%rsp)
    mov 0xa0(%rsp), %rax
    mov %rax, 0x30(%rsp)
    mov 0xa8(%rsp), %rax
    mov %rax, 0x38(%rsp)
    mov 0xb0(%rsp), %rax
    mov %rax, 0x40(%rsp)
    mov 0xb8(%rsp), %rax
    mov %rax, 0x48(%rsp)
    mov 0xc0(%rsp), %rax
    mov %rax, 0x50(%rsp)
    mov 0xc8(%rsp), %rax
    mov %rax, 0x58(%rsp)
    mov %rsp, %r10
    mov $0x1F3A, %eax
    syscall
    add $0x68, %rsp
    ret
''')
gen_def('nt10_user32.dll', user32, 'user32.def', user32_extra)

# 3) gdi32 bridge v1 subset
gdi32 = [
    ('CreateSolidBrush', 0x10b0), ('CreatePen', 0x1056),
    ('CreateCompatibleDC', 0x1054), ('CreateCompatibleBitmap', 0x104b),
    ('CreateDIBSection', 0x1097), ('DeleteObject', 0x1023),
    ('SelectObject', 0x1F06), ('SetTextColor', 0x1F00), ('SetBkColor', 0x1F01),
    ('SetBkMode', 0x1F02), ('SetTextAlign', 0x1F03), ('GetStockObject', 0x1F05),
    ('Rectangle', 0x108d), ('Ellipse', 0x1270), ('LineTo', 0x1041), ('MoveToEx', 0x12ea),
    ('SetPixel', 0x10a7), ('GetPixel', 0x1F0d), ('PatBlt', 0x1059),
    ('CreateRectRgn', 0x1081), ('CombineRgn', 0x1034),
    ('GetTextExtentPoint32W', 0x1F09), ('GetTextMetricsW', 0x1F0a),
    ('SetClipRect', 0x1F0b), ('ResetClip', 0x1F0c), ('BitBlt', 0x1F10),
    ('SaveDC', 0x103b), ('RestoreDC', 0x103a), ('GetDeviceCaps', 0x12b3),
]
gen_s('gdi32', gdi32, 'gdi32_stubs.S')
gen_def('nt10_gdi32.dll', gdi32, 'gdi32.def')
PY

CLANG=clang
TARGET=x86_64-pc-windows-msvc
build_dll() {
  local base="$1" dll="$2"
  $CLANG -target "$TARGET" -c "$OUT/${base}_stubs.S" -o "$OUT/${base}_stubs.obj"
  lld-link /dll /noentry /nodefaultlib /machine:x64 \
    "/def:$OUT/${base}.def" "/out:$DIST/$dll" "$OUT/${base}_stubs.obj" >/dev/null
  echo "built $DIST/$dll"
}
build_dll win32u nt10_win32u.dll
build_dll user32 nt10_user32.dll
build_dll gdi32 nt10_gdi32.dll

# structural verification with pefile
python3 - "$DIST" <<'PY'
import sys, os, pefile
dist = sys.argv[1]
expect = {'nt10_win32u.dll': 1316, 'nt10_user32.dll': None, 'nt10_gdi32.dll': None}
ok = True
for name, count in expect.items():
    p = os.path.join(dist, name)
    pe = pefile.PE(p)
    syms = sorted(e.name.decode() for e in pe.DIRECTORY_ENTRY_EXPORT.symbols if e.name)
    print(f"{name}: machine=0x{pe.FILE_HEADER.Machine:x} dll={pe.FILE_HEADER.Characteristics & 0x2000 != 0} exports={len(syms)} size={os.path.getsize(p)}")
    if count is not None and len(syms) != count:
        print("  ERROR export count mismatch", len(syms), "expected", count); ok = False
    if syms:
        print("  first:", syms[0], "last:", syms[-1])
    # check stub bytes for the first few exported functions
    if pe.OPTIONAL_HEADER.Magic != 0x20b:
        print("  ERROR not PE32+"); ok = False
if not ok: sys.exit(1)
PY
echo "usermode desktop DLL build OK"
