#!/usr/bin/env bash
# Sign nt10krnl.exe with a real (self-signed) Authenticode PKCS#7 signature.
set -euo pipefail
cd "$(dirname "$0")/.."
IN="$1"; OUT="$2"
KEYDIR="${NT10_CODESIGN_DIR:-build/codesign}"
KEY="$KEYDIR/nt10-codesign.key.pem"
CERT="$KEYDIR/nt10-codesign.cert.pem"
mkdir -p "$KEYDIR"
if [ ! -f "$KEY" ] || [ ! -f "$CERT" ]; then
  echo "[sign] generating self-signed code-signing certificate"
  openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 3650 \
    -keyout "$KEY" -out "$CERT" \
    -subj "/O=NT10 Project/CN=NT10 Self-Signed Kernel Signer" \
    -addext "basicConstraints=critical,CA:TRUE" \
    -addext "keyUsage=critical,digitalSignature" \
    -addext "extendedKeyUsage=critical,codeSigning" >/dev/null 2>&1
fi
rm -f "$OUT"
osslsigncode sign -certs "$CERT" -key "$KEY" -n "NT10 Kernel" \
  -i "https://nt10.invalid/" -h sha256 -in "$IN" -out "$OUT" >/dev/null
echo "[sign] signed $OUT ($(stat -c%s "$OUT") bytes) with $CERT"
