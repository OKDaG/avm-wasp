#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Build the WASP image (wasp-image.bin) locally with Docker: runs
# wasp-image/build-in-pod.sh in a debian:13 container, as the Kubernetes pod
# of tools/mk-k3s-build.py does. The OpenWrt tree lives in the Docker volume
# avm-wasp-build (a case-sensitive filesystem, also on macOS), so a second
# run only builds what changed. Takes an hour or more the first time.
#
# Usage: tools/build-wasp-image.sh
# Result: deploy/wasp-image.bin
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$here/deploy"
# the machine's own architecture: emulating another one makes it many times slower
case $(uname -m) in
x86_64|amd64) plat=linux/amd64 ;;
arm64|aarch64) plat=linux/arm64 ;;
*) plat= ;;
esac

docker run --rm ${plat:+--platform $plat} -v "$here:/repo:ro" -v avm-wasp-build:/build \
	-v "$here/deploy:/deploy" ${OPENWRT_TAG:+-e OPENWRT_TAG=$OPENWRT_TAG} \
	debian:13-slim sh -euc '
		w=/repo/wasp-image
		mkdir /cfg
		cp $w/build-in-pod.sh $w/config.seed \
			$w/patches/0001-ath79-add-avm-fritzx490-wasp.patch \
			$w/files/target/linux/ath79/dts/qca9558_avm_fritzx490-wasp.dts /cfg/
		tar -C $w/rootfs --owner=0 --group=0 --numeric-owner -cf - . |
			base64 > /cfg/rootfs.tar.b64
		tar -C $w --owner=0 --group=0 --numeric-owner -cf - package patches/hostapd |
			base64 > /cfg/extra.tar.b64
		sh /cfg/build-in-pod.sh
		cp /build/out/wasp-image.bin /deploy/
	'
ls -l "$here/deploy/wasp-image.bin"
