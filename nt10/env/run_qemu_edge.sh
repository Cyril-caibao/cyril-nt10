#!/usr/bin/env bash
# Boot NT10 with Microsoft Edge msedge.exe placed at \compat\python.exe and an
# Edge-specific module pack, to probe how far Edge startup gets on NT10's
# private kernel. Reports the last bootstrap stage / fault.
set -uo pipefail
cd "$(dirname "$0")/.."
mkdir -p build logs
OVMF=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF" ] || OVMF=/usr/share/OVMF/OVMF_CODE.fd
[ -f build/compat/edge_modules.pak ] || python3 env/make_edge_pak.py
cp -f env/OVMF_VARS_4M.fd build/OVMF_VARS_edge.fd
cp -f dist/nt10krnl-esp.img build/esp_edge.img
# free ESP space: JVM/python runtime are not needed for the Edge probe
mdel -i build/esp_edge.img ::/compat/jvm.dll >/dev/null 2>&1 || true
mdel -i build/esp_edge.img ::/compat/python312.dll >/dev/null 2>&1 || true
mdel -i build/esp_edge.img ::/compat/python312.zip >/dev/null 2>&1 || true
mcopy -o -i build/esp_edge.img compat/tools/edge/extracted/msedge.exe ::/compat/python.exe
mcopy -o -i build/esp_edge.img build/compat/edge_modules.pak ::/compat/modules.pak
printf '1' > build/python_mode.flag
mcopy -o -i build/esp_edge.img build/python_mode.flag ::/compat/python_mode.flag
rm -f logs/qemu_edge_serial.log
set +e
timeout 60 qemu-system-x86_64 -machine q35 -m 768 -smp 1 -display none \
  -serial file:logs/qemu_edge_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_edge.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_edge.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
ec=$?
set -e
echo "QEMU exit=$ec (isa-debug-exit status=$(( (ec >> 1) & 0xff )))"
tr -d '\r' < logs/qemu_edge_serial.log | grep -E "^\[pack\]|^\[imports\]|^\[python\]|^\[dll\]|NT10_USER_EXCEPTION|^\[tool\]|^NT10_" | tail -60
exit 0
