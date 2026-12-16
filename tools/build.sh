#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Build the host packages (kmod-avm-wasp, avm-wasp, luci-app-avm-wasp) with
# the OpenWrt SDK for lantiq/xrx200 and copy them to deploy/.
#
# Usage: tools/build.sh [path-to-sdk]
# Default SDK: build/openwrt-sdk-* in this repository (gitignored). The SDK
# needs the LuCI feed (scripts/feeds update luci; scripts/feeds install
# luci-base). The package build writes into the SDK, so use a copy of your own.
set -e

here=$(cd "$(dirname "$0")/.." && pwd)

sdk=${1:-$(ls -d "$here"/build/openwrt-sdk-*/ 2>/dev/null | head -1)}
sdk=${sdk%/}
if [ -z "$sdk" ] || [ ! -d "$sdk" ]; then
	echo "no SDK found; pass the path as an argument" >&2
	exit 1
fi

copy() {
	rm -rf "$sdk/package/$2"
	mkdir -p "$sdk/package/$2"
	cp -a "$here/$1/." "$sdk/package/$2/"
}
copy kmod kmod-avm-wasp
copy host avm-wasp
copy luci avm-wasp-luci

(
	cd "$sdk"
	# select the packages (an existing .config does not know them yet)
	for p in kmod-avm-wasp avm-wasp luci-app-avm-wasp; do
		grep -q "^CONFIG_PACKAGE_$p=" .config 2>/dev/null ||
			echo "CONFIG_PACKAGE_$p=m" >> .config
	done
	make defconfig >/dev/null
	make package/kmod-avm-wasp/compile package/avm-wasp/compile \
		package/avm-wasp-luci/applications/luci-app-avm-wasp/compile
)

mkdir -p "$here/deploy"
for p in kmod-avm-wasp avm-wasp luci-app-avm-wasp; do
	# the newest build of each (the SDK keeps older ones)
	apk=$(ls -t $(find "$sdk/bin" -name "$p-[0-9]*.apk") | head -1)
	cp -a "$apk" "$here/deploy/"
done
echo "packages in $here/deploy:"
ls -l "$here/deploy"
