#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Compile a lantiq board DTS with the SDK's dtc and kernel dt-bindings.
#
# Usage: tools/build-dtb.sh <sdk> <dts-dir> <board.dts> <out.dtb>
set -e
sdk=$1; dir=$2; dts=$3; out=$4
linux=$(ls -d "$sdk"/build_dir/target-*/linux-lantiq_xrx200/linux-*/ | head -1)
cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp \
	-I "$dir" -I "$linux/scripts/dtc/include-prefixes" -I "$linux/include" \
	"$dir/$dts" | "$linux/scripts/dtc/dtc" -q -I dts -O dtb -o "$out" -
