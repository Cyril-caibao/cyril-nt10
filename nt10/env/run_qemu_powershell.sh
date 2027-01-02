#!/usr/bin/env bash
# Boot NT10 with PowerShell 7.4.6 pwsh.exe placed at \compat\python.exe and a
# PowerShell-specific module/tree/rootfs pack, to probe how far the real
# PowerShell apphost + CoreCLR startup gets on NT10's private kernel.
set -uo pipefail
cd "$(dirname "$0")/.."
mkdir -p build logs
OVMF=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF" ] || OVMF=/usr/share/OVMF/OVMF_CODE.fd
python3 env/make_powershell_pak.py
cp -f env/OVMF_VARS_4M.fd build/OVMF_VARS_ps.fd
cp -f dist/nt10krnl-esp.img build/esp_ps.img
mdel -i build/esp_ps.img ::/compat/jvm.dll >/dev/null 2>&1 || true
mdel -i build/esp_ps.img ::/compat/python312.dll >/dev/null 2>&1 || true
mdel -i build/esp_ps.img ::/compat/python312.zip >/dev/null 2>&1 || true
mdel -i build/esp_ps.img ::/compat/java.exe >/dev/null 2>&1 || true
mdel -i build/esp_ps.img ::/compat/tree.pak >/dev/null 2>&1 || true
mcopy -o -i build/esp_ps.img build/tool/powershell/zip/pwsh.exe ::/compat/python.exe
mcopy -o -i build/esp_ps.img build/compat/powershell_modules.pak ::/compat/modules.pak
mcopy -o -i build/esp_ps.img build/compat/powershell_tree.pak ::/compat/tree.pak
mcopy -o -i build/esp_ps.img build/compat/powershell_rootfs.pak ::/compat/rootfs.pak
printf '1' > build/python_mode.flag
mcopy -o -i build/esp_ps.img build/python_mode.flag ::/compat/python_mode.flag
rm -f logs/qemu_ps_serial.log
set +e
timeout 75 qemu-system-x86_64 -machine q35 -m 1024 -smp 1 -display none \
  -serial file:logs/qemu_ps_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_ps.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_ps.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
ec=$?
set -e
echo "QEMU exit=$ec (isa-debug-exit status=$(( (ec >> 1) & 0xff )))"
tr -d '\r' < logs/qemu_ps_serial.log | grep -E "^\[pack\]|^\[imports\]|^\[python\]|^\[dll\]|NT10_USER_EXCEPTION|^\[tool\]|^NT10_|unresolved|missing import|api-ms-win|API-SET" | tail -80
echo "----- PowerShell/CoreCLR probe milestones -----"
tr -d '\r' < logs/qemu_ps_serial.log | grep -E "^\[r3\] (CLRINIT_HR|MAP_IMG_OK|NTRAISE|RAISE_EXC e0434352|VEH_IN e0434352|VEH_RET e0434352|HOOK_NTRAISE|INIT_DFT)|^PYTHON_ATTEMPT_EXIT" | tail -20
exit 0
