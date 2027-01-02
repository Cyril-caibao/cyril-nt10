#!/usr/bin/env bash
# Build the Round-31 ring3 probe for shell32/shlwapi/oleaut32/ole32 user DLLs.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT=build/usermode_desktop
DIST=dist/usermode_desktop
mkdir -p "$OUT" "$DIST"
clang -target x86_64-pc-windows-msvc -std=c11 -O1 -ffreestanding -fno-builtin \
  -fno-stack-protector -mno-red-zone -fno-asynchronous-unwind-tables \
  -c src/usermode_desktop/usermode_r3_test.c -o "$OUT/usermode_r3_test.obj"
lld-link /entry:mainCRTStartup /subsystem:console /nodefaultlib /machine:x64 \
  /base:0x180000000 /fixed:no "/out:$OUT/usermode_r3_test.exe" \
  "$OUT/win32u_r3_test_start.obj" "$OUT/usermode_r3_test.obj" \
  "$DIST/nt10_shell32.lib" "$DIST/nt10_shlwapi.lib" \
  "$DIST/nt10_oleaut32.lib" "$DIST/nt10_ole32.lib" >/dev/null
python3 - "$OUT/usermode_r3_test.exe" "$DIST" "$DIST/r31_usermode_test.pak" <<'PY'
import sys, struct, os
exe, dist, pak = sys.argv[1:4]
mods = ['ntdll.dll', 'nt10_shell32.dll', 'nt10_shlwapi.dll', 'nt10_oleaut32.dll', 'nt10_ole32.dll']
srcs = ['extract/win10_19045/System32/ntdll.dll'] + [os.path.join(dist, m) for m in mods[1:]]
blobs = [open(p, 'rb').read() for p in srcs]
base = 16 + 80 * len(mods)
hdr = b'NT10PK01' + struct.pack('<II', len(mods), 0)
off = base
for m, b in zip(mods, blobs):
    hdr += m.encode().ljust(64, b'\0') + struct.pack('<QQ', off, len(b))
    off += len(b)
open(pak, 'wb').write(hdr + b''.join(blobs))
print("built", exe, os.path.getsize(exe), "->", pak, os.path.getsize(pak), "modules", len(mods))
PY
