#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Diagnostic reference build: the WASP image exactly as the Zappception fork
# builds it (OpenWrt 24.10, kernel 6.6), to compare against our 25.12 image.
# /cfg: ConfigMap with config.seed, /build: persistent work directory.
# Result: /build/out-ref/wasp-image-ref-2410.bin
set -eu
REPO=${REF_REPO:-https://github.com/Zappception/openwrt.git}
TAG=${REF_TAG:-v24.10.0-fritz.box.7490}
JOBS=${JOBS:-$(nproc)}

apt-get update -qq
DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
	build-essential clang flex bison g++ gawk gettext git libncurses-dev \
	libssl-dev python3 python3-setuptools rsync swig unzip zlib1g-dev file \
	wget ca-certificates xz-utils bzip2 zstd perl time patch diffutils \
	>/dev/null

id builder >/dev/null 2>&1 || useradd -m -u 1000 builder
mkdir -p /build/out-ref
chown builder /build /build/out-ref

su builder -s /bin/sh -c "
set -eu
cd /build
[ -d ref-2410/.git ] || git clone -q --depth 1 -b $TAG $REPO ref-2410
cd ref-2410
git describe --tags --always
cp /cfg/config.seed .config
make defconfig >/dev/null
grep -E 'DEVICE_avm_fritzx490-wasp|INITRAMFS_COMPRESSION_XZ|LINUX_6' .config || true
make -j$JOBS download
make -j$JOBS || make -j1 V=s
img=\$(ls bin/targets/ath79/generic/*avm_fritzx490-wasp-initramfs-kernel.bin)
cp \$img /build/out-ref/wasp-image-ref-2410.bin
sha256sum /build/out-ref/wasp-image-ref-2410.bin
"
echo BUILD-DONE
