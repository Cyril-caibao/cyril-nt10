#!/bin/bash
set -x
cat > /tmp/aliyun.sources.list <<'LIST'
deb https://mirrors.huaweicloud.com/ubuntu/ jammy main restricted universe multiverse
deb https://mirrors.huaweicloud.com/ubuntu/ jammy-updates main restricted universe multiverse
deb https://mirrors.huaweicloud.com/ubuntu/ jammy-backports main restricted universe multiverse
deb https://mirrors.huaweicloud.com/ubuntu/ jammy-security main restricted universe multiverse
LIST
sudo -n cp /tmp/aliyun.sources.list /etc/apt/sources.list
sudo -n apt-get update -o Acquire::Retries=3
sudo -n DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
  clang lld llvm qemu-system-x86 mtools dosfstools ovmf \
  gcc-mingw-w64-x86-64 binutils-mingw-w64-x86-64 osslsigncode
which clang lld-link llvm-objcopy qemu-system-x86_64 x86_64-w64-mingw32-as mcopy osslsigncode
