#!/usr/bin/env bash
# Usage: run_qemu_cmdline.sh <cmdline.txt> [timeout_sec] [tag]
set -uo pipefail
cd "$(dirname "$0")/.."
mkdir -p build logs
CMDLINE=${1:?cmdline file}
TMO=${2:-45}
TAG=${3:-pycmd}
OVMF=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF" ] || OVMF=/usr/share/OVMF/OVMF_CODE.fd
cp -f env/OVMF_VARS_4M.fd build/OVMF_VARS_${TAG}.fd
cp -f dist/nt10krnl-esp.img build/esp_${TAG}.img
mcopy -o -i build/esp_${TAG}.img "$CMDLINE" ::/compat/cmdline.txt
[ -f build/tool/tree.pak ] && mcopy -o -i build/esp_${TAG}.img build/tool/tree.pak ::/compat/tree.pak
printf '1' > build/python_mode.flag
mcopy -o -i build/esp_${TAG}.img build/python_mode.flag ::/compat/python_mode.flag
rm -f logs/qemu_${TAG}_serial.log
set +e
timeout "$TMO" qemu-system-x86_64 -machine q35 -m 512 -smp 1 -display none \
  -serial file:logs/qemu_${TAG}_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_${TAG}.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_${TAG}.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
ec=$?
set -e
echo "QEMU exit=$ec"
tr -d '\r' < logs/qemu_${TAG}_serial.log | grep -v "sys-trace\|\[fs/io\]" | tail -25
exit 0
