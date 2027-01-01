#!/usr/bin/env bash
# 重构「负重轮」PE10 内核镜像 + UEFI 加载器 + ESP 镜像
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/pe10 dist logs

CC=x86_64-w64-mingw32-gcc
LD=x86_64-w64-mingw32-ld

echo "[1/5] compile nt10krnl.c (freestanding x86_64)"
"$CC" -ffreestanding -fno-stack-protector -mno-red-zone -mno-sse -mno-mmx \
      -mno-stack-arg-probe -O2 -Wall -Wextra \
      -c src/nt10krnl.c -o build/nt10krnl.obj

echo "[2/5] link raw PE32+ (Native 10.0, ImageBase 0x140000000, relocs enabled)"
"$LD" -nostdlib --subsystem native:10.0 \
      --image-base 0x140000000 --section-alignment 0x1000 --file-alignment 0x200 \
      --entry KiSystemStartup --enable-reloc-section --dynamicbase --high-entropy-va --nxcompat \
      --major-os-version 10 --minor-os-version 0 \
      --major-subsystem-version 10 --minor-subsystem-version 0 \
      --major-image-version 10 --minor-image-version 0 \
      --no-insert-timestamp \
      -o build/nt10krnl.exe build/nt10krnl.obj

echo "[3/5] pe10ify: 头字段/布局对齐 Win10 22H2 ntoskrnl PE10"
python3 env/pe10ify.py build/nt10krnl.exe build/pe10/nt10krnl.exe

echo "[4/5] build UEFI loader (EFI Application, subsystem 10)"
"$CC" -ffreestanding -fno-stack-protector -mno-stack-arg-probe -mno-red-zone \
      -O2 -Wall -Wextra -nostdlib \
      -Wl,--subsystem,10 -Wl,--entry,efi_main -Wl,--image-base,0x10000000 \
      -Wl,--enable-reloc-section \
      -o build/BOOTX64.EFI src/uefi_loader.c

echo "[5/5] build FAT16 ESP image"
dd if=/dev/zero of=build/esp.img bs=1M count=32 status=none
mkfs.vfat -F 16 -n NT10ESP build/esp.img >/dev/null
mmd -i build/esp.img ::/EFI ::/EFI/BOOT
mcopy -i build/esp.img build/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI
mcopy -i build/esp.img build/pe10/nt10krnl.exe ::/nt10krnl.exe

cp build/pe10/nt10krnl.exe dist/nt10krnl.exe
cp build/BOOTX64.EFI dist/BOOTX64.EFI
cp build/esp.img dist/nt10krnl-esp.img
python3 env/pe10_compare.py extract/win10_19045/System32/ntoskrnl.exe build/pe10/nt10krnl.exe analysis/pe10_compare.json || true
sha256sum dist/nt10krnl.exe dist/BOOTX64.EFI dist/nt10krnl-esp.img | tee dist/SHA256SUMS.txt
echo "build OK: dist/nt10krnl.exe (PE10), dist/BOOTX64.EFI, dist/nt10krnl-esp.img"