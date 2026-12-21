#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Build the WASP initramfs image inside a debian:13 container.
# /cfg: this directory (ConfigMap, rootfs/ as rootfs.tar.b64),
# /build: persistent work directory.
# Result: /build/out/wasp-image.bin
set -eu
TAG=${OPENWRT_TAG:-v25.12.6}
JOBS=${JOBS:-$(nproc)}

apt-get update -qq
DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
	build-essential clang flex bison g++ gawk gettext git libncurses-dev \
	libssl-dev python3 python3-setuptools rsync swig unzip zlib1g-dev file \
	wget ca-certificates xz-utils bzip2 zstd perl time patch diffutils \
	>/dev/null

id builder >/dev/null 2>&1 || useradd -m -u 1000 builder
mkdir -p /build/out
chown builder /build /build/out

su builder -s /bin/sh -c "
set -eu
cd /build
[ -d openwrt/.git ] || git clone -q --depth 1 -b $TAG https://github.com/openwrt/openwrt.git openwrt
cd openwrt
git describe --tags --always
grep -q avm_fritzx490-wasp target/linux/ath79/image/generic.mk ||
	patch -p1 < /cfg/0001-ath79-add-avm-fritzx490-wasp.patch
cp /cfg/qca9558_avm_fritzx490-wasp.dts target/linux/ath79/dts/
# OpenWrt packages (capagent) and the external-RSN hostapd patches for the
# CAPsMAN CAP mode (wasp-image/package, wasp-image/patches/hostapd)
rm -rf /tmp/extra && mkdir /tmp/extra
base64 -d /cfg/extra.tar.b64 | tar xf - -C /tmp/extra
for p in /tmp/extra/package/*; do
	rm -rf package/\$(basename \$p) && cp -r \$p package/
done
rm -f package/network/services/hostapd/patches/999*.patch
cp /tmp/extra/patches/hostapd/*.patch package/network/services/hostapd/patches/
grep -q '^CONFIG_EXTERNAL_RSN_AUTH=y' package/network/services/hostapd/files/hostapd-full.config ||
	echo CONFIG_EXTERNAL_RSN_AUTH=y >> package/network/services/hostapd/files/hostapd-full.config
cp /cfg/config.seed .config
# rootfs overlay (wasp-image/rootfs, packed by tools/mk-k3s-build.py)
rm -rf files && mkdir files
base64 -d /cfg/rootfs.tar.b64 | tar xf - -C files
make defconfig >/dev/null
grep -E 'DEVICE_avm_fritzx490-wasp|INITRAMFS_COMPRESSION_XZ|PACKAGE_(luci|dnsmasq|firewall4|odhcpd|ppp|dropbear|wpad|kmod-ath)' .config || true
make -j$JOBS download
make -j$JOBS || make -j1 V=s
img=\$(ls bin/targets/ath79/generic/*avm_fritzx490-wasp-initramfs-kernel.bin)
cp \$img /build/out/wasp-image.bin
cp bin/targets/ath79/generic/*.manifest /build/out/ 2>/dev/null || true
sha256sum /build/out/wasp-image.bin
ls -l /build/out
"
echo BUILD-DONE
