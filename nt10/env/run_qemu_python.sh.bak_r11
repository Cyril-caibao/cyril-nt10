#!/usr/bin/env bash
# Boot the kernel with \compat\python_mode.flag so it attempts original python.exe.
set -uo pipefail
cd "$(dirname "$0")/.."
mkdir -p build logs
OVMF=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF" ] || OVMF=/usr/share/OVMF/OVMF_CODE.fd
cp -f env/OVMF_VARS_4M.fd build/OVMF_VARS_python.fd
cp -f dist/nt10krnl-esp.img build/esp_python.img
printf '1' > build/python_mode.flag
mcopy -o -i build/esp_python.img build/python_mode.flag ::/compat/python_mode.flag
rm -f logs/qemu_python_serial.log
set +e
timeout 60 qemu-system-x86_64 -machine q35 -m 512 -smp 1 -display none \
  -serial file:logs/qemu_python_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_python.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_python.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
ec=$?
set -e
echo "QEMU exit=$ec (isa-debug-exit status=$(( (ec >> 1) & 0xff )))"
tr -d '\r' < logs/qemu_python_serial.log | tail -40
exit 0
