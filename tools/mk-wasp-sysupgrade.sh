#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Turn an official OpenWrt sysupgrade image of the FRITZ!Box 7490 into one
# whose device tree has the WASP node and the lan-wasp port
# (dts/0001-lantiq-fritz7490-add-wasp.patch). Kernel, root filesystem and
# image metadata stay as they are; only the DTB appended to the kernel is
# replaced. The signature is dropped (the image is no longer the signed one).
#
# Usage: tools/mk-wasp-sysupgrade.sh <sdk> <lantiq-dts-dir> <in.bin> <out.bin>
#   <sdk>             OpenWrt SDK for lantiq/xrx200 of the same release
#   <lantiq-dts-dir>  target/linux/lantiq/files/arch/mips/boot/dts/lantiq of
#                     that release, with the WASP patch applied
#   <in.bin>          openwrt-...-avm_fritz7490[-micron]-squashfs-sysupgrade.bin
set -e
here=$(cd "$(dirname "$0")" && pwd)
sdk=$1; dts=$2; in=$3; out=$4
[ -f "$in" ] && [ -d "$dts" ] && [ -x "$sdk/staging_dir/host/bin/fwtool" ] ||
	{ sed -n '9,15p' "$0" >&2; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fwtool="$sdk/staging_dir/host/bin/fwtool"

cp "$in" "$tmp/img"
"$fwtool" -q -i "$tmp/meta.json" "$tmp/img"
"$fwtool" -q -t -s /dev/null "$tmp/img" || true
"$fwtool" -q -t -i /dev/null "$tmp/img"
mkdir "$tmp/x"
tar -C "$tmp/x" -xf "$tmp/img"
dir=$(ls "$tmp/x")
case "$dir" in
sysupgrade-avm_fritz7490-micron) board=vr9_avm_fritz7490-micron.dts ;;
sysupgrade-avm_fritz7490) board=vr9_avm_fritz7490.dts ;;
*) echo "not a FRITZ!Box 7490 sysupgrade image ($dir)" >&2; exit 1 ;;
esac

python3 "$here/eva-split.py" "$tmp/x/$dir/kernel" "$tmp/kernel.bin" "$tmp/stock.dtb"
sh "$here/build-dtb.sh" "$sdk" "$dts" "$board" "$tmp/wasp.dtb"
sh "$here/eva-pack.sh" "$sdk" "$tmp/kernel.bin" "$tmp/wasp.dtb" "$tmp/x/$dir/kernel"
# the new kernel must still be a valid EVA image with the new DTB in it
python3 "$here/eva-split.py" "$tmp/x/$dir/kernel" "$tmp/check.bin" "$tmp/check.dtb" >/dev/null
cmp -s "$tmp/check.dtb" "$tmp/wasp.dtb" && cmp -s "$tmp/check.bin" "$tmp/kernel.bin"

(cd "$tmp/x" && tar --format=gnu --owner=0 --group=0 --numeric-owner \
	--sort=name -cf "$tmp/new" "$dir")
"$fwtool" -I "$tmp/meta.json" "$tmp/new"
cp "$tmp/new" "$out"
echo "$out: $board with the WASP node"
