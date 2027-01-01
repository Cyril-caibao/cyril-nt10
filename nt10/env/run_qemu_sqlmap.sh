#!/usr/bin/env bash
# Boot NT10 with a custom cmdline.txt that runs sqlmap.py from python312.zip (tool experiment).
set -uo pipefail
cd "$(dirname "$0")/.."
mkdir -p build logs
OVMF=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF" ] || OVMF=/usr/share/OVMF/OVMF_CODE.fd
cp -f env/OVMF_VARS_4M.fd build/OVMF_VARS_tool.fd
cp -f dist/nt10krnl-esp.img build/esp_tool.img
mcopy -o -i build/esp_tool.img build/tool/python312_sqlmap.zip ::/compat/python312.zip
python3 env/make_tree_pak.py build/tool/sqlmap_root build/tool/tree.pak
mcopy -o -i build/esp_tool.img build/tool/tree.pak ::/compat/tree.pak
mcopy -o -i build/esp_tool.img build/tool/cmdline_sqlmap_tree.txt ::/compat/cmdline.txt
printf '1' > build/python_mode.flag
mcopy -o -i build/esp_tool.img build/python_mode.flag ::/compat/python_mode.flag
rm -f logs/qemu_sqlmap_serial.log
set +e
timeout 240 qemu-system-x86_64 -machine q35 -m 512 -smp 1 -display none \
  -serial file:logs/qemu_sqlmap_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_tool.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_tool.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
ec=$?
set -e
echo "QEMU exit=$ec"
if grep -q "PYTHON_ATTEMPT_EXIT" logs/qemu_sqlmap_serial.log; then echo "SQLMAP_RUN_FINISHED"; else echo "SQLMAP_RUN_TIMEOUT_OR_HANG"; fi
exit 0
