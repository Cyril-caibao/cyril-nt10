#!/usr/bin/env bash
# Run NT10 M1 kernel selftest in QEMU + OVMF, capture COM1 serial log.
set -uo pipefail
cd "$(dirname "$0")/.."
mkdir -p logs
OVMF_CODE=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF_CODE" ] || OVMF_CODE=/usr/share/OVMF/OVMF_CODE.fd
[ -f env/OVMF_VARS_4M.fd ] || cp /usr/share/OVMF/OVMF_VARS_4M.fd env/OVMF_VARS_4M.fd
cp env/OVMF_VARS_4M.fd build/OVMF_VARS_m1.fd
cp dist/nt10krnl-esp.img build/esp_m1.img
rm -f logs/qemu_m1_serial.log

timeout 90 qemu-system-x86_64 \
  -machine q35 -m 512 -smp 1 -display none \
  -serial file:logs/qemu_m1_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF_CODE" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_m1.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_m1.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
rc=$?
echo "qemu exit=$rc (isa-debug-exit success code 0 -> qemu rc=1)"
echo "--------------- serial log (tail) ---------------"
tr -d '\r' < logs/qemu_m1_serial.log | tail -80
echo "-------------------------------------------------"
if grep -q "NT10_SELFTEST_PASS" logs/qemu_m1_serial.log && grep -q "NT10_R3_SYSCALL_PASS" logs/qemu_m1_serial.log; then
  echo "QEMU_M1_PASS"
  exit 0
else
  echo "QEMU_M1_FAIL"
  exit 1
fi
