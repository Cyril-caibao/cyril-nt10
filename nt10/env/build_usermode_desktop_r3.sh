#!/usr/bin/env bash
# Build the freestanding ring3 probe exe + three-module NT10PK01 pack used to
# exercise nt10_user32.dll / nt10_gdi32.dll / nt10_win32u.dll on the live NT10
# syscall path (booted as \compat\python.exe).
set -euo pipefail
cd "$(dirname "$0")/.."
OUT=build/usermode_desktop
DIST=dist/usermode_desktop
CLANG=clang
mkdir -p "$OUT" "$DIST"
$CLANG -target x86_64-pc-windows-msvc -c src/usermode_desktop/win32u_r3_test.S \
  -o "$OUT/win32u_r3_test_start.obj"
$CLANG -target x86_64-pc-windows-msvc -std=c11 -O1 -ffreestanding -fno-builtin \
  -fno-stack-protector -mno-red-zone -fno-asynchronous-unwind-tables \
  -c src/usermode_desktop/win32u_r3_test.c -o "$OUT/win32u_r3_test.obj"
lld-link /entry:mainCRTStartup /subsystem:console /nodefaultlib /machine:x64 \
  /base:0x180000000 /fixed:no "/out:$OUT/win32u_r3_test.exe" \
  "$OUT/win32u_r3_test_start.obj" "$OUT/win32u_r3_test.obj" \
  "$DIST/nt10_user32.lib" "$DIST/nt10_gdi32.lib" "$DIST/nt10_win32u.lib" >/dev/null
$CLANG -target x86_64-pc-windows-msvc -std=c11 -O1 -ffreestanding -fno-builtin \
  -fno-stack-protector -mno-red-zone -fno-asynchronous-unwind-tables \
  -c src/usermode_desktop/desktop_shot.c -o "$OUT/desktop_shot.obj"
lld-link /entry:mainCRTStartup /subsystem:console /nodefaultlib /machine:x64 \
  /base:0x180000000 /fixed:no "/out:$OUT/desktop_shot.exe" \
  "$OUT/win32u_r3_test_start.obj" "$OUT/desktop_shot.obj" \
  "$DIST/nt10_user32.lib" "$DIST/nt10_gdi32.lib" "$DIST/nt10_win32u.lib" >/dev/null
python3 - "$OUT/win32u_r3_test.exe" "$DIST" "$DIST/r3_user32_test.pak" <<'PY'
import sys, struct, os
exe, dist, pak = sys.argv[1:4]
mods = ['nt10_user32.dll', 'nt10_gdi32.dll', 'nt10_win32u.dll']
blobs = [open(os.path.join(dist, m), 'rb').read() for m in mods]
base = 16 + 80 * len(mods)
hdr = b'NT10PK01' + struct.pack('<II', len(mods), 0)
off = base
for m, b in zip(mods, blobs):
    hdr += m.encode().ljust(64, b'\0') + struct.pack('<QQ', off, len(b))
    off += len(b)
open(pak, 'wb').write(hdr + b''.join(blobs))
print("built", exe, os.path.getsize(exe), "->", pak, os.path.getsize(pak), "modules", len(mods))
PY
