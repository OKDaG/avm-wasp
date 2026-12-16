# avm-wasp

Wireless for OpenWrt on AVM FRITZ!Box boards whose radios sit on a second
SoC, the **WASP** (Wireless Assist): a QCA9558 with 128 MB RAM and no flash
next to the Lantiq VR9 host. The host boots it on every start, over MDIO
(stage 1) and over a gigabit port of its switch (stage 2: an OpenWrt
initramfs built for the WASP), and then tells it what to do.

| Box | 2.4 GHz (ath9k, on the SoC) | 5 GHz (QCA988x, PCIe) |
| --- | --- | --- |
| FRITZ!Box 7490 | works | works (ath10k-ct) |
| FRITZ!Box 3490 / 5490 | untested | untested |

## How it works

- `lan-wasp` (GSWIP port 5) is the link to the WASP. Untagged it is a
  management link with IPv6 link-local addresses only (host `fe80::1`,
  WASP `fe80::2`), in a firewall zone of its own and never bridged.
  VLAN 5 on the same port carries the wifi clients and is a port of `br-lan`.
- The settings live on the host in `/etc/config/wasp`. The service
  `avm-wasp` boots the WASP, pushes the radio calibration data (read from the
  box's `urlader` partition) and a wireless config built from those settings
  to the WASP's rpcd, and pushes again on every change.
- 5 GHz: the QCA988x sits on PCIe root complex 0 of the WASP. The netboot
  firmware has already brought the link up; ath10k gets its calibration data
  (0x844 bytes from `urlader`, checked by length and checksum) as
  `cal-pci-0000:00:00.0.bin` and is bound to the radio again. Without valid
  data or without the radio only the 2.4 GHz access point comes up.
- It asks the WASP for its state every 30 s, boots it again after three
  missed answers, and lights the `green:wlan` LED while an access point is up.
- LuCI: **Network > Wireless** shows the state, the settings per band (on/off,
  SSID, password, WPA2 / WPA2+WPA3 / WPA3, channel, width, transmit power;
  2.4 GHz also 802.11b/g/n, g/n or n only and 20/40 MHz, 5 GHz 20/40/80 MHz
  on channels 36-64 and 100-140) and the two boot files, with upload buttons.

## Boot files

The WASP needs two files in `/lib/firmware/avm-wasp/` (kept across a
sysupgrade), uploaded in LuCI or copied there by hand:

- `netboot.fw`: AVM's network boot firmware for stage 1. It is **not part of
  this repository and is not shipped**; take it from the FRITZ!OS image of
  your own box. Builds known to work are listed by SHA-256 in
  `host/files/usr/share/avm-wasp/firmware.sh`.
- `wasp-image.bin`: the OpenWrt image for the WASP, built from `wasp-image/`.

## Layout

| Path | What |
| --- | --- |
| `kmod/` | `kmod-avm-wasp`: the boot driver (sysfs `state`: start/stop) |
| `host/` | `avm-wasp`: service, push and watchdog, network setup, boot file handling |
| `luci/` | `luci-app-avm-wasp`: the LuCI page |
| `dts/` | device tree patch for the 7490 (WASP node, `lan-wasp` port) |
| `wasp-image/` | WASP image: OpenWrt patch, device tree, rootfs overlay, build script |
| `tools/` | build helpers, EVA RAM boot, and `dbg/`: bare-metal and host diagnostics |
| `docs/` | notes, e.g. the settings the LuCI page offers |

## Building

- Host packages: OpenWrt SDK for `lantiq/xrx200` (25.12) with the LuCI feed.
  Copy `kmod/`, `host/` and `luci/` into the SDK's `package/` and run
  `make package/<name>/compile`; `tools/build.sh` does it for the driver.
- WASP image: `wasp-image/build-in-pod.sh` builds it in a Debian 13
  container (OpenWrt 25.12, target `ath79/generic`, device
  `avm_fritzx490-wasp`). `tools/mk-k3s-build.py` wraps it as a Kubernetes pod.
  The image size must end up as 212 modulo 1024: the stage 1 firmware
  accepts nothing else.

## Installing

```sh
apk add --allow-untrusted kmod-avm-wasp-*.apk avm-wasp-*.apk luci-app-avm-wasp-*.apk
```

Then upload `netboot.fw` and `wasp-image.bin` under Network > Wireless, set
SSID and password, and switch the access point on. The box's device tree
must have the WASP node (`dts/`).

## Credits and licence

The boot driver builds on the remoteproc `avm_wasp` driver by Andreas Böhler
and Daniel Kestrel; the WASP image support follows the Zappception OpenWrt
fork. AVM firmware is not included. Hardware facts about the vendor firmware
were gathered in a separate clean-room process; no AVM code is included or
copied here.

GPL-2.0-only, see `COPYING`.
