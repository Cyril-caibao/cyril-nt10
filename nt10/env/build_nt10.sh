#!/usr/bin/env bash
# Build NT10 M1 command-line kernel + UEFI loader + FAT16 ESP
# Toolchain (round 4): clang -cfguard (real CFG instrumentation + unwind tables)
# + lld-link /guard:cf /debug (real LoadConfig, GFIDS, CodeView/PDB)
# + env/pe10_post.py (PE10 layout, 5-byte GFIDS, relocs, REPRO, checksum)
# + env/sign_nt10.sh (self-signed Authenticode).
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/m1 build/pe10 build/uefi dist logs

CLANG=clang
LLD=lld-link
TARGET=x86_64-pc-windows-msvc
CFLAGS=(-target "$TARGET" -ffreestanding -fno-builtin -funwind-tables -mno-red-zone -mno-sse -mno-mmx \
        -mno-stack-arg-probe -O2 -Wall -Wextra -Wno-dll-attribute-on-redeclaration -Isrc -Isrc/lwip/port -Isrc/lwip/port/include -Isrc/lwip/include)
CFLAGS_CFG=("${CFLAGS[@]}" -Xclang -cfguard)

echo "[1/7] build ring3 native test PE32+ image + blob"
mkdir -p build/user
x86_64-w64-mingw32-as -o build/user/umtest.o src/user/umtest.S
x86_64-w64-mingw32-ld --subsystem console --entry=_start --image-base=0x140000000 \
  --section-alignment 0x1000 --file-alignment 0x200 --enable-reloc-section --dynamicbase --nxcompat \
  -o build/user/nt10r3.exe build/user/umtest.o
$CLANG -target $TARGET -c src/arch.S -o build/m1/arch_asm.obj
$CLANG -target $TARGET -c src/umtest_blob.S -o build/m1/umtest_blob.obj

echo "[2/7] compile kernel C modules (clang -cfguard, unwind tables on)"
for src in nt10krnl arch mm lib syscall pe ps security sched ntapi ntdata \
             compat_rtl compat_ke compat_ex compat_mm compat_io compat_ps compat_se \
             compat_fsrtl compat_ob compat_misc compat_pool compat_dbg compat_vf \
             compat_bgfx compat_trace compat_kva compat_sections compat_init compat_dispatch compat_data \
             compat_more_rtl compat_more_ke compat_more_io compat_more_sys \
             compat_more_rtl2 compat_more_fs2 compat_more_hal compat_crt compat_final_gap reactos_rtl_tree reactos_rtl_ext reactos_lookas reactos_registry reactos_desktop reactos_unwind reactos_dynfntbl reactos_except reactos_env_sync reactos_sid reactos_slist reactos_ppb reactos_lwip reactos_afd reactos_rtl_extra reactos_rtl_extra_selftest reactos_timerqueue reactos_hive reactos_lznt1 reactos_workqueue reactos_wait_selftest reactos_res reactos_rangelist reactos_largeint reactos_error reactos_strsafe reactos_network reactos_edge_loader win32k_core win32k_gdi win32k_user win32k_gdi_draw win32k_display agent_selftest_kernel agent_selftest_desktop reactos_iomgr reactos_io_file reactos_ramfs reactos_io_selftest nt10_dll reactos_port_selftest; do
  echo "  - src/$src.c"
  $CLANG "${CFLAGS_CFG[@]}" -c "src/$src.c" -o "build/m1/$src.obj"
done
# Optional agent-owned source lists: each agent edits only its own list file.
AGENT_OBJS=""
for list in env/agent_sources_kernel.txt env/agent_sources_desktop.txt; do
  [ -f "$list" ] || continue
  tag="$(basename "$list" .txt)"
  while IFS= read -r line || [ -n "$line" ]; do
    src="${line%%#*}"
    src="$(printf '%s' "$src" | tr -d '[:space:]')"
    [ -z "$src" ] && continue
    obj="build/m1/${tag}_$(printf '%s' "$src" | tr '/' '_').obj"
    echo "  - [agent:$tag] src/$src.c"
    $CLANG "${CFLAGS_CFG[@]}" -c "src/$src.c" -o "$obj"
    AGENT_OBJS="$AGENT_OBJS $obj"
  done < "$list"
done
echo "  - src/loadcfg.c"
$CLANG "${CFLAGS[@]}" -c src/loadcfg.c -o build/m1/loadcfg.obj
echo "  - src/reactos_unwind.S"
$CLANG -target "$TARGET" -c src/reactos_unwind.S -o build/m1/reactos_unwind_asm.obj
echo "  - src/reactos_slist_asm.S"
$CLANG -target "$TARGET" -c src/reactos_slist_asm.S -o build/m1/reactos_slist_asm.obj
echo "  - src/retpol.S"
$CLANG -target "$TARGET" -c src/retpol.S -o build/m1/retpol.obj
echo "  - src/imageinfo.S"
$CLANG -target "$TARGET" -c src/imageinfo.S -o build/m1/imageinfo.obj
echo "  - src/nt10_msg.mc (windmc -> MSG00409.bin RT_MESSAGETABLE payload)"
rm -rf build/m1/msg && mkdir -p build/m1/msg
x86_64-w64-mingw32-windmc -r build/m1/msg -h build/m1/msg src/nt10_msg.mc
echo "  - combined resource rc (VERSION + MANIFEST + MESSAGETABLE -> build/m1/nt10.res)"
cp src/nt10.rc build/m1/nt10_all.rc
echo '1 11 "build/m1/msg/MSG00409.bin"' >> build/m1/nt10_all.rc
x86_64-w64-mingw32-windres -O coff -I src -i build/m1/nt10_all.rc -o build/m1/nt10.res

echo "[2b/7] compile ReactOS lwIP 2.2.0 core (NO_SYS loopback)"
LWIP_INC=(-Isrc/lwip/port -Isrc/lwip/port/include -Isrc/lwip/include)
for src in lwip/core/init lwip/core/def lwip/core/inet_chksum lwip/core/ip lwip/core/mem lwip/core/memp lwip/core/netif lwip/core/pbuf lwip/core/raw lwip/core/stats lwip/core/tcp lwip/core/tcp_in lwip/core/tcp_out lwip/core/timeouts lwip/core/udp lwip/core/ipv4/etharp lwip/core/ipv4/icmp lwip/core/ipv4/ip4 lwip/core/ipv4/ip4_addr lwip/core/ipv4/ip4_frag lwip/netif/ethernet; do
  obj="build/m1/$(echo "$src" | tr '/' '_').obj"
  $CLANG -target "$TARGET" -ffreestanding -fno-builtin -funwind-tables -mno-red-zone -mno-sse -mno-mmx -mno-stack-arg-probe -O2 -w -Isrc "${LWIP_INC[@]}" -c "src/$src.c" -o "$obj"
done
LWIP_OBJS="build/m1/lwip_core_init.obj build/m1/lwip_core_def.obj build/m1/lwip_core_inet_chksum.obj build/m1/lwip_core_ip.obj build/m1/lwip_core_mem.obj build/m1/lwip_core_memp.obj build/m1/lwip_core_netif.obj build/m1/lwip_core_pbuf.obj build/m1/lwip_core_raw.obj build/m1/lwip_core_stats.obj build/m1/lwip_core_tcp.obj build/m1/lwip_core_tcp_in.obj build/m1/lwip_core_tcp_out.obj build/m1/lwip_core_timeouts.obj build/m1/lwip_core_udp.obj build/m1/lwip_core_ipv4_etharp.obj build/m1/lwip_core_ipv4_icmp.obj build/m1/lwip_core_ipv4_ip4.obj build/m1/lwip_core_ipv4_ip4_addr.obj build/m1/lwip_core_ipv4_ip4_frag.obj build/m1/lwip_netif_ethernet.obj"

echo "[3/7] link via lld-link /guard:cf /debug (real LoadConfig + GFIDS + CodeView/PDB)"
rm -f build/pe10/nt10krnl.pdb build/pe10/nt10krnl_lld.exe
$LLD /machine:x64 /entry:nt10_stack_entry /subsystem:native /nodefaultlib \
      /base:0x140000000 /align:0x1000 /filealign:0x200 /merge:.bss=.data \
      /guard:cf /debug /pdb:build/pe10/nt10krnl.pdb /pdbaltpath:nt10krnl.pdb \
      /map:build/pe10/nt10krnl.map \
      /out:build/pe10/nt10krnl_lld.exe \
      build/m1/nt10krnl.obj build/m1/arch.obj build/m1/arch_asm.obj build/m1/mm.obj build/m1/lib.obj \
      build/m1/syscall.obj build/m1/pe.obj build/m1/ps.obj build/m1/security.obj build/m1/sched.obj \
      build/m1/ntapi.obj build/m1/ntdata.obj build/m1/loadcfg.obj build/m1/umtest_blob.obj build/m1/nt10.res \
      build/m1/compat_rtl.obj build/m1/compat_ke.obj build/m1/compat_ex.obj build/m1/compat_mm.obj \
      build/m1/compat_io.obj build/m1/compat_ps.obj build/m1/compat_se.obj build/m1/compat_fsrtl.obj \
      build/m1/compat_ob.obj build/m1/compat_misc.obj build/m1/compat_pool.obj build/m1/compat_dbg.obj \
      build/m1/compat_vf.obj build/m1/compat_bgfx.obj build/m1/compat_trace.obj build/m1/compat_kva.obj \
      build/m1/compat_sections.obj build/m1/compat_init.obj build/m1/compat_dispatch.obj build/m1/compat_data.obj build/m1/compat_more_rtl.obj \
      build/m1/compat_more_ke.obj build/m1/compat_more_io.obj build/m1/compat_more_sys.obj \
      build/m1/compat_more_rtl2.obj build/m1/compat_more_fs2.obj build/m1/compat_more_hal.obj build/m1/compat_crt.obj build/m1/compat_final_gap.obj build/m1/reactos_rtl_tree.obj build/m1/reactos_rtl_ext.obj build/m1/reactos_lookas.obj build/m1/reactos_registry.obj build/m1/reactos_desktop.obj build/m1/reactos_unwind.obj build/m1/reactos_unwind_asm.obj build/m1/reactos_dynfntbl.obj build/m1/reactos_except.obj build/m1/reactos_env_sync.obj build/m1/reactos_sid.obj build/m1/reactos_slist.obj build/m1/reactos_slist_asm.obj build/m1/reactos_ppb.obj build/m1/reactos_lwip.obj build/m1/reactos_afd.obj build/m1/reactos_rtl_extra.obj build/m1/reactos_rtl_extra_selftest.obj build/m1/reactos_timerqueue.obj build/m1/reactos_hive.obj build/m1/reactos_lznt1.obj build/m1/reactos_workqueue.obj build/m1/reactos_wait_selftest.obj build/m1/reactos_res.obj build/m1/reactos_rangelist.obj build/m1/reactos_largeint.obj build/m1/reactos_error.obj build/m1/reactos_strsafe.obj build/m1/reactos_network.obj build/m1/reactos_edge_loader.obj build/m1/win32k_core.obj build/m1/win32k_gdi.obj build/m1/win32k_user.obj build/m1/win32k_gdi_draw.obj build/m1/win32k_display.obj build/m1/agent_selftest_kernel.obj build/m1/agent_selftest_desktop.obj build/m1/reactos_iomgr.obj build/m1/reactos_io_file.obj build/m1/reactos_ramfs.obj build/m1/reactos_io_selftest.obj build/m1/nt10_dll.obj build/m1/reactos_port_selftest.obj $AGENT_OBJS $LWIP_OBJS build/m1/retpol.obj build/m1/imageinfo.obj

echo "[4/7] pe10_post: PE10 headers, 5-byte GFIDS section, relocs, CodeView+REPRO, checksum"
python3 env/pe10_post.py build/pe10/nt10krnl_lld.exe build/pe10/nt10krnl.map build/pe10/nt10krnl_unsigned.exe --pdb-name nt10krnl.pdb

echo "[5/7] Authenticode sign (real PKCS#7, self-signed cert)"
./env/sign_nt10.sh build/pe10/nt10krnl_unsigned.exe build/pe10/nt10krnl.exe

echo "[6/7] build UEFI loader (EFI Application, subsystem 10)"
x86_64-w64-mingw32-gcc -ffreestanding -fno-builtin -fno-stack-protector -mno-stack-arg-probe -mno-red-zone \
      -O2 -Wall -Wextra -nostdlib \
      -Wl,--subsystem,10 -Wl,--entry,efi_main -Wl,--image-base,0x10000000 \
      -Wl,--enable-reloc-section \
      -o build/BOOTX64.EFI src/uefi_loader.c

echo "[7/7] build FAT16 ESP image (64 MiB) with compat probe payloads"
python3 env/build_stub_dlls.py >/dev/null
python3 env/make_compat_pak.py build/compat/modules.pak >/dev/null
python3 env/make_rootfs_pak.py build/compat/rootfs.pak >/dev/null
dd if=/dev/zero of=build/esp.img bs=1M count=128 status=none
mkfs.vfat -F 16 -n NT10ESP build/esp.img >/dev/null
mmd -i build/esp.img ::/EFI ::/EFI/BOOT ::/compat
mcopy -i build/esp.img build/BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI
mcopy -i build/esp.img build/pe10/nt10krnl.exe ::/nt10krnl.exe
if [ -f compat/python/python.exe ] && [ -f compat/python/python312.dll ] && [ -f compat/jre/jdk-21.0.5+11-jre/bin/java.exe ] && [ -f compat/jre/jdk-21.0.5+11-jre/bin/server/jvm.dll ]; then
  if [ -f compat/nls/locale.nls ]; then
    mcopy -i build/esp.img compat/nls/locale.nls ::/compat/locale.nls
  fi
  mcopy -i build/esp.img compat/python/python.exe ::/compat/python.exe
  mcopy -i build/esp.img compat/python/python312.dll ::/compat/python312.dll
  if [ -f compat/python/python312.zip ]; then
    mcopy -i build/esp.img compat/python/python312.zip ::/compat/python312.zip
    mcopy -i build/esp.img compat/python/python312._pth ::/compat/python312._pth
  fi
  mcopy -i build/esp.img compat/jre/jdk-21.0.5+11-jre/bin/java.exe ::/compat/java.exe
  mcopy -i build/esp.img compat/jre/jdk-21.0.5+11-jre/bin/server/jvm.dll ::/compat/jvm.dll
  mcopy -i build/esp.img build/compat/modules.pak ::/compat/modules.pak
  if [ -f build/compat/rootfs.pak ]; then
    mcopy -i build/esp.img build/compat/rootfs.pak ::/compat/rootfs.pak
  fi
  echo "  compat payloads: python.exe, python312.dll, java.exe, jvm.dll, modules.pak ($(stat -c%s build/compat/modules.pak) bytes), rootfs.pak ($(stat -c%s build/compat/rootfs.pak) bytes)"
else
  echo "  WARN: compat payloads missing (run env/fetch_compat.sh)"
fi

cp build/pe10/nt10krnl.exe dist/nt10krnl.exe
cp build/pe10/nt10krnl.pdb dist/nt10krnl.pdb
cp build/BOOTX64.EFI dist/BOOTX64.EFI
cp build/esp.img dist/nt10krnl-esp.img
python3 env/pe10_compare.py extract/win10_19045/System32/ntoskrnl.exe build/pe10/nt10krnl.exe analysis/pe10_compare.json || true
sha256sum dist/nt10krnl.exe dist/nt10krnl.pdb dist/BOOTX64.EFI dist/nt10krnl-esp.img | tee dist/SHA256SUMS.txt
ls -l build/pe10/nt10krnl.exe build/pe10/nt10krnl.pdb build/BOOTX64.EFI
echo "build OK: NT10 kernel (CFG instrumented, CodeView/PDB+AUTH, PE10 PE32+) -> dist/nt10krnl.exe"
