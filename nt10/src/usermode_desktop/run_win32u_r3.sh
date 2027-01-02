#!/usr/bin/env bash
# Boot NT10 with the tiny ring3 user32 probe as \compat\python.exe:
#   nt10_user32.dll -> r3_user32_test.pak -> \compat\modules.pak
# Ring3 calls GetDoubleClickTime / ShowCursor / GetProcessWindowStation /
# GetKeyboardLayoutList through the real Win10 win32u syscall numbers.
set -uo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build logs
OVMF=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF" ] || OVMF=/usr/share/OVMF/OVMF_CODE.fd
cp -f env/OVMF_VARS_4M.fd build/OVMF_VARS_r3.fd
cp -f dist/nt10krnl-esp.img build/esp_r3.img
mdel -i build/esp_r3.img ::/compat/python312.dll >/dev/null 2>&1 || true
mcopy -o -i build/esp_r3.img build/usermode_desktop/win32u_r3_test.exe ::/compat/python.exe
mcopy -o -i build/esp_r3.img dist/usermode_desktop/r3_user32_test.pak ::/compat/modules.pak
printf '1' > build/python_mode_r3.flag
mcopy -o -i build/esp_r3.img build/python_mode_r3.flag ::/compat/python_mode.flag
rm -f logs/qemu_r3_user32_serial.log
set +e
timeout 90 qemu-system-x86_64 -machine q35 -m 512 -smp 1 -display none \
  -serial file:logs/qemu_r3_user32_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_r3.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_r3.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
ec=$?
set -e
echo "QEMU exit=$ec"
tr -d '\r' < logs/qemu_r3_user32_serial.log | tail -60
if grep -q "WIN32U_R3_PASS" logs/qemu_r3_user32_serial.log && \
   grep -q "PYTHON_ATTEMPT_EXIT status=0" logs/qemu_r3_user32_serial.log; then
  echo "R3_USER32_PASS"; exit 0
else
  echo "R3_USER32_FAIL"; exit 1
fi
