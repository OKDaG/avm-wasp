#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
#
# The two files the WASP boots from, for LuCI (Network > Wireless):
#   netboot  netboot.fw       AVM network boot firmware (stage 1, over MDIO).
#                             Not ours to ship: the user takes it from the
#                             FRITZ!OS image of the box and uploads it.
#   image    wasp-image.bin   the WASP's OpenWrt (stage 2, over ethernet)
#
#   firmware.sh status               JSON: dir, and per file
#                                    {role, name, size, sha256, state}
#   firmware.sh install ROLE FILE    FILE: /var/run/avm-wasp-ui/avm-wasp-fw-upload.ROLE
#   firmware.sh delete ROLE
#
# state: ok, unknown (a netboot.fw this package does not know; it is used
# all the same), missing. The name a file gets comes from ROLE, never from
# the caller. After install or delete the WASP is booted again.
# Answers one JSON object on stdout; exit 0, or 1 with {"error": "..."}.

DIR=${AVM_WASP_FW_DIR:-/lib/firmware/avm-wasp}
UPLOAD=/var/run/avm-wasp-ui

# netboot.fw builds known to boot the WASP (sha256, FRITZ!OS version)
KNOWN_NETBOOT="
9236a31330250ae39f406194a0da4d4220ecb4d6e26a3bda02425c48f40d65e6 07.63-7490
"

die() {
	printf '{"error":"%s"}\n' "$1"
	exit 1
}

role_name() {
	case "$1" in
	netboot) name=netboot.fw; max=65536 ;;
	image) name=wasp-image.bin; max=12582912 ;;
	*) die "role must be netboot or image" ;;
	esac
}

sha_of() {
	local s
	s=$(sha256sum "$1" 2>/dev/null) || return 1
	printf '%s' "${s%% *}"
}

size_of() {
	wc -c < "$1" | tr -d ' '
}

known_netboot() {
	printf '%s\n' "$KNOWN_NETBOOT" | while read -r h v; do
		[ "$h" = "$1" ] && echo "$v" && break
	done
}

# checks an upload for ROLE; empty answer: fine
check() {
	local f=$2 size
	size=$(size_of "$f")
	[ "$size" -gt 0 ] && [ "$size" -le "$max" ] ||
		{ echo "$size bytes; a $name is at most $max"; return; }
	case "$1" in
	image)
		# the WASP's first stage takes an image only in this size
		[ $((size % 1024)) -eq 212 ] ||
			{ echo "not a WASP image (size $size)"; return; }
		;;
	esac
}

status_of() {
	local f sum st size ver
	role_name "$1"
	f=$DIR/$name
	if [ -s "$f" ]; then
		sum=$(sha_of "$f")
		size=$(size_of "$f")
		st=ok
		ver=
		if [ "$1" = netboot ]; then
			ver=$(known_netboot "$sum")
			[ -n "$ver" ] || st=unknown
		fi
	else
		sum=; size=0; st=missing; ver=
	fi
	printf '{"role":"%s","name":"%s","size":%s,"sha256":"%s","version":"%s","state":"%s"}' \
		"$1" "$name" "$size" "$sum" "$ver" "$st"
}

restart_wasp() {
	( sleep 1; /etc/init.d/avm-wasp restart ) </dev/null >/dev/null 2>&1 &
}

case "$1" in
status)
	printf '{"dir":"%s","files":[%s,%s]}\n' "$DIR" "$(status_of netboot)" "$(status_of image)"
	;;
install)
	role_name "$2"
	[ "$3" = "$UPLOAD/avm-wasp-fw-upload.$2" ] || die "upload expected in $UPLOAD"
	[ -f "$3" ] || die "no upload"
	err=$(check "$2" "$3")
	[ -z "$err" ] || { rm -f "$3"; die "$err"; }
	mkdir -p "$DIR" &&
		cp "$3" "$DIR/.$name.new" &&
		mv "$DIR/.$name.new" "$DIR/$name" || { rm -f "$3"; die "could not write $DIR/$name"; }
	rm -f "$3"
	restart_wasp
	printf '{"installed":%s}\n' "$(status_of "$2")"
	;;
delete)
	role_name "$2"
	rm -f "$DIR/$name"
	restart_wasp
	printf '{"deleted":"%s"}\n' "$name"
	;;
*)
	die "usage: firmware.sh status | install ROLE FILE | delete ROLE"
	;;
esac
