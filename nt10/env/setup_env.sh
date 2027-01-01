#!/usr/bin/env bash
# Rebuild the Linux build/QEMU environment for the NT10 kernel project.
# Safe to re-run. Needs sudo (non-interactive if passwordless sudo is configured).
set -euo pipefail
cd "$(dirname "$0")/.."

SUDO=""
if [ "$(id -u)" -ne 0 ]; then SUDO="sudo"; fi

echo "[setup] apt mirror -> Tencent (backup kept at /etc/apt/sources.list.orig.bak)"
if [ -f /etc/apt/sources.list ] && [ ! -f /etc/apt/sources.list.orig.bak ]; then
  $SUDO cp /etc/apt/sources.list /etc/apt/sources.list.orig.bak
fi
if [ -f /etc/apt/sources.list ]; then
  $SUDO sed -i -E 's#https?://(archive|security)\.ubuntu\.com/ubuntu/?#https://mirrors.cloud.tencent.com/ubuntu/#g' /etc/apt/sources.list || true
fi
$SUDO apt-get update -qq
$SUDO env DEBIAN_FRONTEND=noninteractive apt-get install -y -qq \
  qemu-system-x86 ovmf dosfstools mtools \
  clang lld llvm osslsigncode \
  gcc-mingw-w64-x86-64 binutils-mingw-w64-x86-64 \
  unzip zip python3 python3-pip ca-certificates \
  p7zip-full wimtools xorriso openssl >/dev/null

python3 -m pip install --quiet --user pefile || python3 -m pip install --quiet --break-system-packages --user pefile || true

check() { command -v "$1" >/dev/null 2>&1 && echo "  OK  $1" || { echo "  MISS $1"; MISSING=1; }; }
MISSING=0
for c in qemu-system-x86_64 x86_64-w64-mingw32-gcc x86_64-w64-mingw32-ld \
         x86_64-w64-mingw32-as mcopy mkfs.vfat python3 clang lld-link llvm-objdump osslsigncode openssl; do check "$c"; done
for f in /usr/share/OVMF/OVMF_CODE_4M.fd env/OVMF_VARS_4M.fd; do
  [ -f "$f" ] && echo "  OK  $f" || { echo "  MISS $f"; MISSING=1; }
done
python3 - <<'PY' || MISSING=1
import pefile
print("  OK  python pefile", pefile.__version__)
PY
if [ "${MISSING:-0}" != 0 ]; then echo "[setup] one or more prerequisites are missing"; exit 1; fi
echo "[setup] done. Next: ./env/build_nt10.sh && ./env/run_qemu_m1.sh"
