#!/usr/bin/env bash
# Boot NT10 with \compat\tool.exe = nmap.exe to probe the PE machine class inside the VM.
set -uo pipefail
cd "$(dirname "$0")/.."
mkdir -p build logs
OVMF=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF" ] || OVMF=/usr/share/OVMF/OVMF_CODE.fd
cp -f env/OVMF_VARS_4M.fd build/OVMF_VARS_tool.fd
cp -f dist/nt10krnl-esp.img build/esp_nmap.img
mcopy -o -i build/esp_nmap.img build/tool/nmap.exe ::/compat/tool.exe
rm -f logs/qemu_nmap_serial.log
set +e
timeout 90 qemu-system-x86_64 -machine q35 -m 512 -smp 1 -display none \
  -serial file:logs/qemu_nmap_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_tool.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_nmap.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
ec=$?
set -e
echo "QEMU exit=$ec"
tr -d '\r' < logs/qemu_nmap_serial.log | grep -E "^\[tool\]|NT10_TOOL_PROBE_DONE|loader: compat tool" | tail -12
grep -q "NT10_TOOL_PROBE_DONE" logs/qemu_nmap_serial.log && echo "NMAP_PROBE_DONE" || echo "NMAP_PROBE_FAIL"
exit 0
