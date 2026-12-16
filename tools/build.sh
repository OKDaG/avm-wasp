#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Build kmod-avm-wasp with the OpenWrt SDK and stage it in deploy/.
#
# Usage: tools/build.sh [path-to-sdk]
# Default SDK: build/openwrt-sdk-* in this repository (gitignored). The
# package build writes into the SDK, so use a copy of your own.
set -e

here=$(cd "$(dirname "$0")/.." && pwd)

sdk=${1:-$(ls -d "$here"/build/openwrt-sdk-*/ 2>/dev/null | head -1)}
sdk=${sdk%/}
if [ -z "$sdk" ] || [ ! -d "$sdk" ]; then
	echo "no SDK found; pass the path as an argument" >&2
	exit 1
fi

pkgdir="$sdk/package/kmod-avm-wasp"
mkdir -p "$pkgdir"
cp -a "$here/kmod/Makefile" "$pkgdir/"
rm -rf "$pkgdir/src"
cp -a "$here/kmod/src" "$pkgdir/"

(
	cd "$sdk"
	# select the package (an existing .config does not know it yet)
	grep -q '^CONFIG_PACKAGE_kmod-avm-wasp=' .config 2>/dev/null ||
		echo 'CONFIG_PACKAGE_kmod-avm-wasp=m' >> .config
	make defconfig >/dev/null
	make package/kmod-avm-wasp/clean >/dev/null 2>&1 || true
	make package/kmod-avm-wasp/compile V=s
)

apk=$(ls "$sdk"/bin/targets/lantiq/xrx200/packages/kmod-avm-wasp-*.apk 2>/dev/null | head -1)

mkdir -p "$here/deploy"
[ -n "$apk" ] && cp -a "$apk" "$here/deploy/"
# the SDK removes its build directory; take the bare module from the package
if [ -n "$apk" ]; then
	x=$(mktemp -d)
	"$sdk/staging_dir/host/bin/apk" extract --allow-untrusted \
		--destination "$x" "$apk" >/dev/null
	cp -a "$x"/lib/modules/*/avm_wasp.ko "$here/deploy/"
	rm -rf "$x"
fi

echo "artifacts in $here/deploy:"
ls -l "$here/deploy"
