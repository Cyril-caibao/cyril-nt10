#!/usr/bin/env bash
# Boot NT10, run desktop_shot.exe as \compat\python.exe, and collect two
# serial RLE snapshots of the live kernel-composited 1280x720 desktop.
set -uo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build logs artifacts
OVMF=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF" ] || OVMF=/usr/share/OVMF/OVMF_CODE.fd
cp -f env/OVMF_VARS_4M.fd build/OVMF_VARS_shot.fd
cp -f dist/nt10krnl-esp.img build/esp_shot.img
mdel -i build/esp_shot.img ::/compat/python312.dll >/dev/null 2>&1 || true
mcopy -o -i build/esp_shot.img build/usermode_desktop/desktop_shot.exe ::/compat/python.exe
mcopy -o -i build/esp_shot.img dist/usermode_desktop/r3_user32_test.pak ::/compat/modules.pak
printf '1' > build/python_mode_shot.flag
mcopy -o -i build/esp_shot.img build/python_mode_shot.flag ::/compat/python_mode.flag
rm -f logs/qemu_desktop_shot_serial.log
set +e
timeout 150 qemu-system-x86_64 -machine q35 -m 512 -smp 1 -display none \
  -serial file:logs/qemu_desktop_shot_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_shot.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_shot.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
ec=$?
set -e
echo "QEMU exit=$ec"
tr -d '\r' < logs/qemu_desktop_shot_serial.log | tail -30
if grep -q "DESKTOP_SHOT_PASS" logs/qemu_desktop_shot_serial.log && \
   grep -q "PYTHON_ATTEMPT_EXIT status=0" logs/qemu_desktop_shot_serial.log; then
  echo "DESKTOP_SHOT_PASS"; exit 0
else
  echo "DESKTOP_SHOT_FAIL"; exit 1
fi
