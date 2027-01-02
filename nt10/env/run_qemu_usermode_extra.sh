#!/usr/bin/env bash
# Boot NT10 with r31_usermode_test.exe at \compat\python.exe + 4 user DLLs.
set -uo pipefail
cd "$(dirname "$0")/.."
mkdir -p build logs
OVMF=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF" ] || OVMF=/usr/share/OVMF/OVMF_CODE.fd
cp -f env/OVMF_VARS_4M.fd build/OVMF_VARS_r31um.fd
cp -f dist/nt10krnl-esp.img build/esp_r31um.img
mdel -i build/esp_r31um.img ::/compat/python312.dll >/dev/null 2>&1 || true
mdel -i build/esp_r31um.img ::/compat/tree.pak >/dev/null 2>&1 || true
mcopy -o -i build/esp_r31um.img build/usermode_desktop/usermode_r3_test.exe ::/compat/python.exe
mcopy -o -i build/esp_r31um.img dist/usermode_desktop/r31_usermode_test.pak ::/compat/modules.pak
printf '1' > build/python_mode_r31um.flag
mcopy -o -i build/esp_r31um.img build/python_mode_r31um.flag ::/compat/python_mode.flag
rm -f logs/qemu_r31um_serial.log
set +e
timeout 80 qemu-system-x86_64 -machine q35 -m 512 -smp 1 -display none \
  -serial file:logs/qemu_r31um_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_r31um.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_r31um.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
ec=$?
set -e
echo "QEMU exit=$ec"
tr -d '\r' < logs/qemu_r31um_serial.log | tail -40
if grep -q "R31_UM_R3_PASS" logs/qemu_r31um_serial.log && \
   grep -q "PYTHON_ATTEMPT_EXIT status=0" logs/qemu_r31um_serial.log; then
  echo "R31_UM_R3_PASS"; exit 0
else
  echo "R31_UM_R3_FAIL"; exit 1
fi
