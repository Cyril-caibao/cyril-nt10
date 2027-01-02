#!/usr/bin/env bash
# Boot NT10 with Microsoft Edge msedge.exe placed at \compat\python.exe and an
# Edge-specific module pack, to probe how far Edge startup gets on NT10's
# private kernel. Reports the last bootstrap stage / fault.
# Round 25: when the real 365 MiB msedge.dll is available, build a 600 MiB
# FAT32 ESP and a full module pack (msedge.dll + stubs) and boot with 1024 MiB
# RAM so the whole preloaded pack and the mapped 384 MiB image stay below the
# kernel's 1 GiB identity map.
set -uo pipefail
cd "$(dirname "$0")/.."
mkdir -p build logs
OVMF=/usr/share/OVMF/OVMF_CODE_4M.fd
[ -f "$OVMF" ] || OVMF=/usr/share/OVMF/OVMF_CODE.fd
MSEDGE_DLL=compat/downloads/edge/work/edge_payload/Chrome-bin/159.0.4402.78/msedge.dll
FULL_PAK=build/compat/edge_modules_full.pak
cp -f env/OVMF_VARS_4M.fd build/OVMF_VARS_edge.fd
rm -f build/esp_edge.img
if [ -f "$MSEDGE_DLL" ]; then
  [ -f "$FULL_PAK" ] || python3 env/make_edge_pak.py --with-msedge-dll "$FULL_PAK"
  rm -f build/esp_edge.img
  dd if=/dev/zero of=build/esp_edge.img bs=1M count=600 status=none
  mkfs.vfat -F 32 -n NT10ESP build/esp_edge.img >/dev/null
  mmd -i build/esp_edge.img ::/EFI ::/EFI/BOOT ::/compat
  mcopy -i build/esp_edge.img dist/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI
  mcopy -i build/esp_edge.img dist/nt10krnl.exe ::/nt10krnl.exe
  [ -f compat/nls/locale.nls ] && mcopy -i build/esp_edge.img compat/nls/locale.nls ::/compat/locale.nls
  mcopy -i build/esp_edge.img compat/tools/edge/extracted/msedge.exe ::/compat/python.exe
  mcopy -i build/esp_edge.img "$FULL_PAK" ::/compat/modules.pak
  # Edge data files are served through the NT10RF01 rootfs archive (fs_lookup
  # reads RAMFS, not the ESP FAT directly). Build an Edge-flavoured rootfs.
  EDGE_RES="compat/downloads/edge/work/edge_payload/Chrome-bin/159.0.4402.78"
  if [ -d "$EDGE_RES" ]; then
    python3 env/make_rootfs_pak.py build/compat/rootfs_edge.pak --with-edge-data >/dev/null
    mcopy -o -i build/esp_edge.img build/compat/rootfs_edge.pak ::/compat/rootfs.pak
  else
    [ -f build/compat/rootfs.pak ] && mcopy -o -i build/esp_edge.img build/compat/rootfs.pak ::/compat/rootfs.pak
  fi
  printf '1' > build/python_mode.flag
  mcopy -o -i build/esp_edge.img build/python_mode.flag ::/compat/python_mode.flag
  printf '"C:\\compat\\msedge.exe" --no-sandbox --single-process --disable-gpu --in-process-gpu about:blank' > build/edge_cmdline.txt
  mcopy -o -i build/esp_edge.img build/edge_cmdline.txt ::/compat/cmdline.txt
  QMEM=2560
else
  cp -f dist/nt10krnl-esp.img build/esp_edge.img
  # free ESP space: JVM/python runtime are not needed for the Edge probe
  mdel -i build/esp_edge.img ::/compat/jvm.dll >/dev/null 2>&1 || true
  mdel -i build/esp_edge.img ::/compat/python312.dll >/dev/null 2>&1 || true
  mdel -i build/esp_edge.img ::/compat/python312.zip >/dev/null 2>&1 || true
  mcopy -o -i build/esp_edge.img compat/tools/edge/extracted/msedge.exe ::/compat/python.exe
  mcopy -o -i build/esp_edge.img build/compat/edge_modules.pak ::/compat/modules.pak
  printf '1' > build/python_mode.flag
  mcopy -o -i build/esp_edge.img build/python_mode.flag ::/compat/python_mode.flag
  # Present the launch image as msedge.exe (Edge exits 13 if its module name is python.exe)
  printf '"C:\\compat\\msedge.exe" --no-sandbox --single-process --disable-gpu --in-process-gpu about:blank' > build/edge_cmdline.txt
  mcopy -o -i build/esp_edge.img build/edge_cmdline.txt ::/compat/cmdline.txt
  QMEM=2560
fi
rm -f logs/qemu_edge_serial_prev.log; [ -f logs/qemu_edge_serial.log ] && cp -f logs/qemu_edge_serial.log logs/qemu_edge_serial_prev.log; rm -f logs/qemu_edge_serial.log
set +e
timeout 300 qemu-system-x86_64 -machine q35 -m "$QMEM" -smp 1 -display none \
  -serial file:logs/qemu_edge_serial.log \
  -drive if=pflash,format=raw,readonly=on,file="$OVMF" \
  -drive if=pflash,format=raw,file=build/OVMF_VARS_edge.fd \
  -drive if=none,id=esp,format=raw,file=build/esp_edge.img,file.locking=off \
  -device virtio-blk-pci,drive=esp \
  -device isa-debug-exit,iobase=0x501,iosize=4 \
  -net none -no-reboot
ec=$?
set -e
echo "QEMU exit=$ec (isa-debug-exit status=$(( (ec >> 1) & 0xff )))"
tr -d '\r' < logs/qemu_edge_serial.log | grep -E "^\[pack\]|^\[imports\]|^\[python\]|^\[dll\]|^\[ps\]|NT10_USER_EXCEPTION|^\[tool\]|^NT10_|msedge\.dll|ChromeMain|edge_modules" | tail -80
exit 0
