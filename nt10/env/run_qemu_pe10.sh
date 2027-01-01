#!/usr/bin/env bash
# 用 QEMU + OVMF 启动 ESP，UEFI 加载器映射并执行 PE10 内核 nt10krnl.exe
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p logs

OVMF_CODE=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF_CODE" ] || OVMF_CODE=/usr/share/OVMF/OVMF_CODE.fd
cp env/OVMF_VARS_4M.fd build/OVMF_VARS_run.fd
cp dist/nt10krnl-esp.img build/esp_run.img
rm -f logs/qemu_pe10_serial.log

set +e
timeout 60 qemu-system-x86_64 \
  -machine q35 -m 512 -smp 2 -display none \
  -serial file:logs/qemu_pe10_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF_CODE" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_run.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_run.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -net none -no-reboot
rc=$?
set -e
echo "qemu exit=$rc"
tr -d '\r' < logs/qemu_pe10_serial.log | tail -45
if grep -q "loader: RESULT = PASS" logs/qemu_pe10_serial.log; then
  echo "QEMU_PE10_PASS"
else
  echo "QEMU_PE10_FAIL"
  exit 1
fi