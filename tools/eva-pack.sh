#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Pack kernel binary + DTB into an AVM EVA kernel image the way OpenWrt's
# lantiq "Device/AVM" recipe does (kernel-bin | append-dtb | lzma | eva-image).
#
# Usage: tools/eva-pack.sh <sdk> <kernel.bin> <file.dtb> <out-eva.bin>
set -e
sdk=$1; kernel=$2; dtb=$3; out=$4
tmp=$(mktemp -d)
cat "$kernel" "$dtb" > "$tmp/k"
"$sdk/staging_dir/host/bin/lzma" e "$tmp/k" -lc1 -lp2 -pb2 "$tmp/k.lzma" >/dev/null
"$sdk/staging_dir/host/bin/lzma2eva" 0x80002000 0x80002000 "$tmp/k.lzma" "$out"
rm -rf "$tmp"
