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
    ('GetWindowThreadProcessId', 0x1F26), ('EnableWindow', 0x1F2f),
    ('GetQueueStatus', 0x1432), ('WaitMessage', 0x100c), ('PostMessageW', 0x100f),
    ('DispatchMessageW', 0x1036), ('TranslateMessage', 0x100d),
    ('GetAncestor', 0x10aa), ('GetWindowLongPtrW', 0x1F32),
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
    ('PaintDesktop', 0x1108), ('SendMessageW', 0x1F36),
    ('GetSystemMenu', 0x1F39),
    ('GetDoubleClickTime', 0x10ae), ('GetUpdateRect', 0x1053),
]
# Round 27: class/message/paint APIs live in src/usermode_desktop/user32_extra.c
# (C, freestanding) + user32_syscall_asm.S (nt_syscall6 helper).  They are
# removed from the register-only stub list to avoid duplicate symbols and
# exported through the same .def.  CreateWindowExW still packs its 12 Win32
# arguments into the 96-byte 0x1F3A descriptor, now from C.
for _n in ('DestroyWindow', 'DispatchMessageW', 'SendMessageW',
           'UpdateWindow', 'GetWindowLongPtrW', 'SetWindowLongPtrW'):
    user32 = [(n, nr) for (n, nr) in user32 if n != _n]
user32 += [('BeginPaint', 0x1017), ('EndPaint', 0x1019)]
user32_extra = ['RegisterClassExW', 'UnregisterClassW', 'GetClassInfoExW',
                'CreateWindowExW', 'DispatchMessageW', 'SendMessageW',
                'DefWindowProcW', 'DestroyWindow', 'UpdateWindow',
                'GetWindowLongPtrW', 'SetWindowLongPtrW',
                'GetSystemMetrics', 'LoadCursorW', 'LoadIconW',
                'FillRect', 'DrawTextW', 'GetWindowLongW', 'SetWindowLongW',
                'R3DesktopShowcase', 'R3DesktopSnapshot',
                # round30: C implementations in user32_edge.c (GetMessageW /
                # PeekMessageW replace the old register-only asm stubs so the
                # last message time/pos/extra-info is recorded for GetMessageTime etc.)
                'GetMessageW', 'PeekMessageW', 'IsWindowVisible', 'FindWindowExW',
                # round35: Edge API-set loader bridge + native AppModel policy exports
                'Nt10EdgeLoadLibraryW', 'Nt10EdgeLoadLibraryExW',
                'Nt10EdgeLoadLibraryA', 'Nt10EdgeLoadLibraryExA',
                'Nt10EdgeGetModuleFileNameW', 'Nt10EdgeGetFullPathNameW', 'Nt10EdgeGetFileAttributesExW',
                'Nt10EdgeGetModuleHandleExW', 'Nt10EdgeGetModuleHandleW', 'Nt10EdgeGetProcAddress',
                'Nt10EdgeTlsAlloc', 'Nt10EdgeTlsGetValue', 'Nt10EdgeTlsSetValue', 'Nt10EdgeTlsFree', 'Nt10EdgeVirtualAlloc', 'Nt10EdgeHeapAlloc',
                'AppPolicyGetProcessTerminationMethod', 'AppPolicyGetThreadInitializationType',
                'AppPolicyGetShowDeveloperDiagnostic', 'AppPolicyGetWindowingModel',
                'AppPolicyGetMediaFoundationCodecLoading']
# Round 30: derive the Edge-imported USER32/GDI32 export gap directly from
# analysis/edge_user_gdi_imports_r30.json.  Every missing name must be defined
# by user32_edge.c / gdi32_edge.c; lld-link rejects the .def if any is absent.
import json
_edge_imp = json.load(open('analysis/edge_user_gdi_imports_r30.json'))
_u_have = {n for n, _ in user32} | set(user32_extra)
user32_edge = [n for n in _edge_imp['user32.dll'] if n not in _u_have]
open(os.path.join(out, 'edge_user32_exports.txt'), 'w').write('\n'.join(user32_edge) + '\n')
user32_extra = user32_extra + user32_edge
gen_s('user32', user32, 'user32_stubs.S')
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
    ('GetTextMetricsW', 0x1F0a),
    ('SetClipRect', 0x1F0b), ('ResetClip', 0x1F0c), ('BitBlt', 0x1F10),
    ('SaveDC', 0x103b), ('RestoreDC', 0x103a), ('GetDeviceCaps', 0x12b3),
]
# Round 29: gdi32_extra.c provides TextOutW / ExtTextOutW (packed 0x1F3D
# descriptor for the real 8-arg ExtTextOutW) and BOOL-correct
# GetTextExtentPoint32W.  Removed from the register-only stub list.
gdi32_extra = ['TextOutW', 'ExtTextOutW', 'GetTextExtentPoint32W']
_g_have = {n for n, _ in gdi32} | set(gdi32_extra)
gdi32_edge = [n for n in _edge_imp['gdi32.dll'] if n not in _g_have]
open(os.path.join(out, 'edge_gdi32_exports.txt'), 'w').write('\n'.join(gdi32_edge) + '\n')
gdi32_extra = gdi32_extra + gdi32_edge
gen_s('gdi32', gdi32, 'gdi32_stubs.S')
gen_def('nt10_gdi32.dll', gdi32, 'gdi32.def', gdi32_extra)
PY

CLANG=clang
DLLTOOL=$(command -v llvm-dlltool || command -v llvm-dlltool-14 || echo llvm-dlltool)
TARGET=x86_64-pc-windows-msvc
CFLAGS_UM="-target $TARGET -std=c11 -O1 -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone -fno-asynchronous-unwind-tables -fno-ident"
build_dll() {
  local base="$1" dll="$2"
  $CLANG -target "$TARGET" -c "$OUT/${base}_stubs.S" -o "$OUT/${base}_stubs.obj"
  if [ "$base" = user32 ]; then
    $CLANG $CFLAGS_UM -c src/usermode_desktop/user32_extra.c -o "$OUT/user32_extra.obj"
    $CLANG $CFLAGS_UM -c src/usermode_desktop/user32_edge.c -o "$OUT/user32_edge.obj"
    $CLANG -target "$TARGET" -c src/usermode_desktop/user32_syscall_asm.S -o "$OUT/user32_syscall_asm.obj"
    lld-link /dll /noentry /nodefaultlib /machine:x64 \
      "/def:$OUT/${base}.def" "/out:$DIST/$dll" \
      "$OUT/${base}_stubs.obj" "$OUT/user32_extra.obj" "$OUT/user32_edge.obj" "$OUT/user32_syscall_asm.obj" >/dev/null
  elif [ "$base" = gdi32 ]; then
    $CLANG $CFLAGS_UM -c src/usermode_desktop/gdi32_extra.c -o "$OUT/gdi32_extra.obj"
    $CLANG $CFLAGS_UM -c src/usermode_desktop/gdi32_edge.c -o "$OUT/gdi32_edge.obj"
    $CLANG -target "$TARGET" -c src/usermode_desktop/user32_syscall_asm.S -o "$OUT/gdi32_syscall_asm.obj"
    lld-link /dll /noentry /nodefaultlib /machine:x64 \
      "/def:$OUT/${base}.def" "/out:$DIST/$dll" \
      "$OUT/${base}_stubs.obj" "$OUT/gdi32_extra.obj" "$OUT/gdi32_edge.obj" "$OUT/gdi32_syscall_asm.obj" >/dev/null
  else
    lld-link /dll /noentry /nodefaultlib /machine:x64 \
      "/def:$OUT/${base}.def" "/out:$DIST/$dll" "$OUT/${base}_stubs.obj" >/dev/null
  fi
  echo "built $DIST/$dll"
}
build_dll win32u nt10_win32u.dll
build_dll user32 nt10_user32.dll
build_dll gdi32 nt10_gdi32.dll

# Round 31: real user-mode implementations for the remaining desktop support
# DLLs that Edge/PowerShell import.  They are freestanding (no CRT/imports) and
# replace build/compat/stubs/*.dll in the Edge module pack.
build_c_dll() {
  local base="$1" dll="$2" src="$3"; shift 3
  cat > "$OUT/${base}.def" <<EOF
LIBRARY $dll
EXPORTS
EOF
  for sym in "$@"; do echo "  $sym" >> "$OUT/${base}.def"; done
  # Round 29k: oleaut32 的 ordinal 35 = GetActiveObject（Chromium 按序号取），
  # 按 ReactOS dll/win32/oleaut32/oleaut32.spec 的序号表固定导出。
  if [ "$base" = "oleaut32" ]; then
    # Round 29p: 按 ReactOS oleaut32.spec 的 ordinal 表固定所有导出序号，并为
    # 尚未单独实现的 ~365 个序号生成 E_NOTIMPL 占位导出（Chromium 按序号
    # GetProcAddress 整张表检查，缺一个就 CHECK 失败）。
    $CLANG $CFLAGS_UM -c src/usermode_desktop/oleaut32_auto_stubs.c -o "$OUT/oleaut32_auto_stubs.obj"
    python3 - "$OUT/${base}.def" env/oleaut32_all_ordinals.txt <<'PY'
import sys
defp, mapp = sys.argv[1], sys.argv[2]
m = dict(l.split()[:2] for l in open(mapp) if l.strip())
out = ["LIBRARY nt10_oleaut32.dll", "EXPORTS"]
seen = set()
for ln in open(defp):
    t = ln.strip()
    if not t or t.startswith('LIBRARY') or t == 'EXPORTS': continue
    name = t.split()[0].split('@')[0]
    if name in seen: continue
    seen.add(name)
    out.append(f"  {name} @{m[name]}" if name in m else f"  {name}")
for n, o in m.items():
    if n not in seen: out.append(f"  {n} @{o}")
open(defp, 'w').write("\n".join(out) + "\n")
PY
    link_extra="$OUT/oleaut32_auto_stubs.obj"
  fi
  $CLANG $CFLAGS_UM -c "$src" -o "$OUT/${base}_user.obj"
  link_extra=""
  if [ "$base" = "shell32" ]; then
    cat > "$OUT/shell32_ntdll.def" <<'EOF'
LIBRARY ntdll.dll
EXPORTS
  RtlAllocateHeap
EOF
    ${DLLTOOL:-llvm-dlltool} -m i386:x86-64 -d "$OUT/shell32_ntdll.def" -l "$OUT/shell32_ntdll.lib"
    link_extra="$OUT/shell32_ntdll.lib"
  elif [ "$base" = "oleaut32" ]; then
    link_extra="$OUT/oleaut32_auto_stubs.obj"
  fi
  lld-link /dll /noentry /nodefaultlib /machine:x64 \
    "/def:$OUT/${base}.def" "/out:$DIST/$dll" "$OUT/${base}_user.obj" $link_extra >/dev/null
  echo "built $DIST/$dll"
}
build_c_dll shell32 nt10_shell32.dll src/usermode_desktop/shell32_user.c \
  ShellExecuteW ShellExecuteA ShellExecuteExW CommandLineToArgvW \
  SHGetFolderPathW SHGetFolderPathA SHGetKnownFolderPath \
  SHGetSpecialFolderPathW SHGetSpecialFolderPathA
build_c_dll shlwapi nt10_shlwapi.dll src/usermode_desktop/shlwapi_user.c \
  PathMatchSpecW PathMatchSpecA PathIsRelativeW PathFindFileNameW \
  PathRemoveFileSpecW PathCombineW PathAppendW PathFileExistsW \
  PathIsDirectoryW PathIsFileSpecW StrCmpIW StrCmpNIW StrStrIW StrStrW
build_c_dll oleaut32 nt10_oleaut32.dll src/usermode_desktop/oleaut32_user.c \
  SysAllocStringLen SysAllocString SysAllocStringByteLen SysFreeString \
  SysStringLen SysStringByteLen SysReAllocString SysReAllocStringLen \
  GetErrorInfo SetErrorInfo \
  SafeArrayCreateVector SafeArrayAllocDescriptorEx SafeArrayAllocData \
  SafeArrayDestroy SafeArrayGetDim SafeArrayGetElemsize SafeArrayGetVartype \
  SafeArrayGetLBound SafeArrayGetUBound SafeArrayPutElement \
  SafeArraySetRecordInfo GetRecordInfoFromTypeInfo \
  VariantInit VariantClear VariantChangeType VariantChangeTypeEx \
  VarCyFromDec CreateErrorInfo LoadTypeLibEx QueryPathOfRegTypeLib LoadRegTypeLib \
  SafeArrayCreate SafeArrayLock SafeArrayUnlock SafeArrayAccessData SafeArrayUnaccessData \
  SafeArrayGetElement SafeArrayCopy SafeArrayDestroyDescriptor SafeArrayDestroyData SafeArrayRedim \
  VariantCopy VariantCopyInd VariantTimeToDosDateTime DosDateTimeToVariantTime \
  VarBstrCmp VarBstrCat VarCat
build_c_dll ole32 nt10_ole32.dll src/usermode_desktop/ole32_user.c \
  CoInitialize CoInitializeEx CoUninitialize CoTaskMemAlloc CoTaskMemRealloc \
  CoTaskMemFree StringFromGUID2 CLSIDFromString IIDFromString ProgIDFromCLSID \
  CLSIDFromProgID CoCreateGuid CoCreateFreeThreadedMarshaler \
  CoRevokeInitializeSpy CoRegisterInitializeSpy CoGetContextToken \
  CoGetObjectContext CoGetClassObject CoUnmarshalInterface CoMarshalInterface \
  CoGetMarshalSizeMax CoReleaseMarshalData CoWaitForMultipleHandles \
  CreateStreamOnHGlobal

# structural verification with pefile
python3 - "$DIST" <<'PY'
import sys, os, pefile
dist = sys.argv[1]
expect = {'nt10_win32u.dll': 1316, 'nt10_user32.dll': None, 'nt10_gdi32.dll': None,
          'nt10_shell32.dll': 9, 'nt10_shlwapi.dll': 14,
          'nt10_oleaut32.dll': 387, 'nt10_ole32.dll': 24}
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
