#!/usr/bin/env bash
# Boot NT10 with original python.exe and an arbitrary command line from argv[1] (text file).
# Usage: env/run_qemu_compat_cmd.sh <cmdline.txt> [log-name] [timeout-sec]
set -uo pipefail
cd "$(dirname "$0")/.."
mkdir -p build logs
CMDFILE="$1"
LOGNAME="${2:-compat_cmd}"
TMO="${3:-90}"
OVMF=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF" ] || OVMF=/usr/share/OVMF/OVMF_CODE.fd
cp -f env/OVMF_VARS_4M.fd build/OVMF_VARS_${LOGNAME}.fd
cp -f dist/nt10krnl-esp.img build/esp_${LOGNAME}.img
printf '1' > build/python_mode.flag
mcopy -o -i build/esp_${LOGNAME}.img build/python_mode.flag ::/compat/python_mode.flag
mcopy -o -i build/esp_${LOGNAME}.img "$CMDFILE" ::/compat/cmdline.txt
rm -f logs/qemu_${LOGNAME}_serial.log
timeout "$TMO" qemu-system-x86_64 -machine q35 -m 512 -smp 1 -display none \
  -serial file:logs/qemu_${LOGNAME}_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_${LOGNAME}.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_${LOGNAME}.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
ec=$?
echo "QEMU exit=$ec (isa-debug-exit status=$(( (ec >> 1) & 0xff ))) log=logs/qemu_${LOGNAME}_serial.log"
exit 0
