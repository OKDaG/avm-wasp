# avm-wasp

Wireless for OpenWrt on AVM FRITZ!Box boards whose radios sit on a second
SoC, the **WASP** (Wireless Assist): a QCA9558 with 128 MB RAM and no flash
next to the Lantiq VR9 host. The host boots it on every start, over MDIO
(stage 1) and over a gigabit port of its switch (stage 2: an OpenWrt
initramfs built for the WASP), and then tells it what to do.

| Box | 2.4 GHz (ath9k, on the SoC) | 5 GHz (QCA988x, PCIe) |
| --- | --- | --- |
| FRITZ!Box 7490 (Micron NAND) | works | works (ath10k-ct), see [known issues](#known-issues) |
| FRITZ!Box 7490 (other NAND) | untested, same board | untested |
| FRITZ!Box 3490 / 5490 | untested | untested |

Tested on OpenWrt 25.12.6 with one FRITZ!Box 7490 (Micron NAND), flashed and
running, with clients on both bands.

- [Install step by step](#install-step-by-step)
- [Updating](#updating) · [Back to FRITZ!OS](#back-to-fritzos) ·
  [Troubleshooting](#troubleshooting) · [Known issues](#known-issues)
- [How it works](#how-it-works) · [Building](#building) · [Layout](#layout)

## Install step by step

This replaces FRITZ!OS with OpenWrt. OpenWrt on the 7490 has no DSL
telephony, no ISDN and no DECT of its own (for DECT see
[openDECTcell](https://github.com/openDECTcell/opendectcell)). The way back
is AVM's recovery tool ([Back to FRITZ!OS](#back-to-fritzos)).

### 0. What you need

- The box, and a PC with an Ethernet port, Python 3 and
  [Docker](https://docs.docker.com/get-docker/) (for the builds; on macOS and
  Windows Docker Desktop).
- From [downloads.openwrt.org](https://downloads.openwrt.org/releases/25.12.6/targets/lantiq/xrx200/),
  for your NAND type (step 1), checked against the `sha256sums` file there:
  - `openwrt-25.12.6-lantiq-xrx200-avm_fritz7490-micron-initramfs-kernel.bin`
    (other NAND: `...-avm_fritz7490-initramfs-kernel.bin`)
  - `openwrt-25.12.6-lantiq-xrx200-avm_fritz7490-micron-squashfs-sysupgrade.bin`
    (other NAND: `...-avm_fritz7490-squashfs-sysupgrade.bin`)
  - `openwrt-sdk-25.12.6-lantiq-xrx200_gcc-14.3.0_musl.Linux-x86_64.tar.zst`
    (the SDK, for building)
- The FRITZ!OS image for your box (`FRITZ.Box_7490-07.63.image`), from AVM's
  download server. You only take one file out of it (step 2); nothing of it
  goes onto the box otherwise.
- A clone of this repository and of OpenWrt at the same release:

  ```sh
  git clone https://github.com/OKDaG/avm-wasp.git
  git clone --depth 1 --filter=blob:none --sparse -b v25.12.6 https://github.com/openwrt/openwrt.git
  cd openwrt && git sparse-checkout set target/linux/lantiq/files/arch/mips/boot/dts/lantiq
  patch -p1 < ../avm-wasp/dts/0001-lantiq-fritz7490-add-wasp.patch && cd ..
  ```

### 1. Find out which NAND the box has

In FRITZ!OS open `http://192.168.178.1/support.lua`, download the support
data and search for `NAND device`. "Micron" means the `-micron` images,
anything else the images without it (from the
[OpenWrt wiki](https://openwrt.org/toh/avm/fritz.box.7490)).

### 2. Take the WASP's boot firmware out of the FRITZ!OS image

```sh
python3 -I avm-wasp/tools/wasp-fw-extract.py FRITZ.Box_7490-07.63.image
```

This writes `netboot.fw` (13 380 bytes) and says whether it is a build known
to boot the WASP. It is AVM's firmware: keep it for yourself, do not share it.

### 3. Get or build the packages, the WASP image and the flash image

The [releases](https://github.com/OKDaG/avm-wasp/releases) have all of them
ready for OpenWrt 25.12.6, with checksums in `SHA256SUMS`. Download the three
`.apk` files, `wasp-image.bin` and the sysupgrade image for your NAND type to
`avm-wasp/deploy/`, name the latter `wasp-sysupgrade.bin`, and go on with
step 4. You then need neither Docker nor the SDK and the OpenWrt clone of
step 0. To build them yourself:

The official sysupgrade image does not know the WASP: its device tree lacks
the WASP node and the `lan-wasp` switch port. `tools/mk-wasp-sysupgrade.sh`
puts a device tree with them into the official image and changes nothing
else (kernel and root filesystem stay byte for byte the same).

Everything runs in Docker. The SDK is an x86-64 Linux program; on another
machine Docker emulates it (slower, but works).

```sh
docker volume create avm-wasp-sdk
docker run --rm --platform linux/amd64 -v avm-wasp-sdk:/w -v "$PWD":/x debian:13-slim sh -euc '
  apt-get update -qq
  apt-get install -y -qq --no-install-recommends build-essential python3 file \
    rsync wget unzip gawk zstd libncurses-dev git ca-certificates patch xz-utils >/dev/null
  cd /w
  tar --zstd -xf /x/openwrt-sdk-25.12.6-lantiq-xrx200_gcc-14.3.0_musl.Linux-x86_64.tar.zst
  sdk=/w/openwrt-sdk-25.12.6-lantiq-xrx200_gcc-14.3.0_musl.Linux-x86_64
  (cd $sdk && ./scripts/feeds update base luci && ./scripts/feeds install luci-base)
  sh /x/avm-wasp/tools/build.sh $sdk
  sh /x/avm-wasp/tools/mk-wasp-sysupgrade.sh $sdk \
    /x/openwrt/target/linux/lantiq/files/arch/mips/boot/dts/lantiq \
    /x/openwrt-25.12.6-lantiq-xrx200-avm_fritz7490-micron-squashfs-sysupgrade.bin \
    /x/avm-wasp/deploy/wasp-sysupgrade.bin'
```

(Other NAND: give the `...-avm_fritz7490-squashfs-sysupgrade.bin` instead;
the script picks the matching device tree.)

The WASP image is a whole OpenWrt build for the WASP (ath79), about an hour
or more the first time:

```sh
sh avm-wasp/tools/build-wasp-image.sh
```

Afterwards `avm-wasp/deploy/` holds `kmod-avm-wasp-*.apk`,
`avm-wasp-*.apk`, `luci-app-avm-wasp-*.apk`, `wasp-sysupgrade.bin` and
`wasp-image.bin`. The Docker volumes `avm-wasp-sdk` and `avm-wasp-build`
take some 15 GB; remove them with `docker volume rm` when you are done.

### 4. Boot OpenWrt from RAM

The box's boot loader (EVA) accepts an image over FTP for a few seconds
after power-on. Connect **only the PC** to a LAN port of the box (the RAM
system hands out addresses by DHCP). Give the PC the address
`192.168.178.2/24` and, as a second one, `192.168.1.2/24`. Then start:

```sh
python3 avm-wasp/tools/eva-ramboot.py openwrt-25.12.6-lantiq-xrx200-avm_fritz7490-micron-initramfs-kernel.bin --ip 192.168.178.1 --wait 600
```

and switch the box off and on within those 600 seconds. The script waits for
EVA, sends the image and ends with `image sent, EVA boots it`. About 30
seconds later OpenWrt answers at `192.168.1.1` (`ssh root@192.168.1.1`, no
password). The flash is untouched so far: switching the box off and on
brings FRITZ!OS back.

### 5. Save the SPI flash (recommended)

The 1 MB SPI flash holds the boot loader with the box's calibration data
and the FRITZ!OS settings (TFFS). OpenWrt does not write to it, but keep a
copy:

```sh
for m in 2 3 4; do ssh root@192.168.1.1 "cat /dev/mtd${m}ro" > mtd$m.bin; done
```

(`mtd2` urlader, `mtd3` and `mtd4` tffs, as `/proc/mtd` of the RAM system
lists them.)

### 6. Flash

```sh
ssh root@192.168.1.1 'cat > /tmp/openwrt.bin' < avm-wasp/deploy/wasp-sysupgrade.bin
sha256sum avm-wasp/deploy/wasp-sysupgrade.bin        # macOS: shasum -a 256
ssh root@192.168.1.1 'sha256sum /tmp/openwrt.bin && sysupgrade -T /tmp/openwrt.bin && sysupgrade -n /tmp/openwrt.bin'
```

Both checksums must be the same, and `sysupgrade -T` must pass. The box
writes the NAND and starts OpenWrt from it (the SSH session ends with
`Connection failed`, that is normal). It comes back at `192.168.1.1`.

### 7. Set a password, install the packages and the boot files

```sh
ssh root@192.168.1.1 passwd
scp -O avm-wasp/deploy/*.apk root@192.168.1.1:/tmp/
ssh root@192.168.1.1 'apk add --allow-untrusted /tmp/kmod-avm-wasp-*.apk /tmp/avm-wasp-*.apk /tmp/luci-app-avm-wasp-*.apk'
ssh root@192.168.1.1 mkdir -p /lib/firmware/avm-wasp
scp -O netboot.fw avm-wasp/deploy/wasp-image.bin root@192.168.1.1:/lib/firmware/avm-wasp/
ssh root@192.168.1.1 reboot
```

The packages need nothing beyond the official image, so no internet
connection is needed. The reboot brings up the WASP's network (`br-lan`
filtering VLANs, see [How it works](#how-it-works)), which the installation
configured. Instead of `scp` the
two boot files can also be uploaded on the LuCI page.

### 8. Switch on wifi

Log in to LuCI at `http://192.168.1.1`, open **Network > Wireless**. The
page shows the WASP (`running` after about two minutes), the boot files and,
per band, the access point settings: switch it on, set SSID and password,
save. 5 GHz channels from 52 on need about a minute of radar detection (DFS)
before the access point sends.

On the command line the same settings are `/etc/config/wasp`
(`uci show wasp`); every change is pushed to the WASP.

### 9. Fit the box into your network

The box is now a router with OpenWrt's defaults (LAN `192.168.1.1`, DHCP
server on). As an access point in an existing network, for example: LAN as
DHCP client, own DHCP and router advertisements off:

```sh
uci set network.lan.proto=dhcp
uci delete network.lan.ipaddr; uci delete network.lan.netmask; uci -q delete network.lan.ip6assign
uci set dhcp.lan.ignore=1; uci set dhcp.lan.ra=disabled; uci set dhcp.lan.dhcpv6=disabled
uci commit; /etc/init.d/odhcpd disable; reboot
```

Then plug it into your network; it gets an address from your router, and
its IPv6 link-local address still reaches it directly from the PC.

### CAP of a RouterOS CAPsMAN (experimental)

Instead of its own access points the WASP can be a CAP of a MikroTik
RouterOS 7 CAPsMAN (the `wifi` package, CAPsMAN v2). It runs
[capagent](https://github.com/DarkNikGr/openwrt-capsman-v2-client): the
manager hands out SSIDs, channels and security, and does the WPA handshake
itself; the WASP sends the clients' traffic into the LAN (datapath without
VLAN, traffic processed on the CAP).

```sh
uci set wasp.capsman.enabled=1
uci set wasp.capsman.manager=192.168.88.1   # empty: discovery on the LAN
uci commit wasp; wasp-push wireless
```

or **Network > Wireless > CAPsMAN** in LuCI. The WASP then takes an address
by DHCP on the LAN. It joins without a certificate (it keeps nothing over a
reboot); the manager must not require one (`require-peer-certificate=no`).
The local access point settings are not used while CAPsMAN is on.

Best give the WASP a configuration with a fixed `channel.frequency` per
radio. Without one CAPsMAN asks for a channel scan, and the WASP answers with
the first allowed channel without radar detection (DFS); it does not measure
how busy the channels are. The radios offer 2.4 GHz `2ghz-g`/`2ghz-n` and
5 GHz `5ghz-a`/`5ghz-n`/`5ghz-ac`, so provisioning rules for `ax` do not
match them. With `wasp.capsman.announce_ax=1` (LuCI: "Offer the radios as
Wi-Fi 6 (ax)") they are offered as `2ghz-ax`/`5ghz-ax` as well and take such
rules; they still send 802.11n/ac.

Security comes from the manager. Tested with RouterOS 7.25.1 and a
`wpa2-psk,wpa3-psk` profile with `ft=yes`: an Android phone, an iPhone and
an Apple Watch connected on both radios, got their address from the LAN and
passed traffic. The WASP advertises the manager's mobility domain, so a
client may take FT-PSK/FT-SAE for its first association; fast roaming
between access points (FT authentication) is not relayed, a roaming client
does a full handshake. Other security profiles are untested.

The WASP's log goes to the host's remote syslog, if the host has one
(`system.@system[0].log_ip`), under the host name `<host>-wasp`; capagent's
and hostapd's lines are in it. `wasp-push log` shows the last lines of
hostapd and the raw manager messages as well.

## Updating

- **OpenWrt**: always flash an image made with `tools/mk-wasp-sysupgrade.sh`
  (an official one would boot without the WASP), with `sysupgrade` but
  **without** `-n` to keep the settings. `/lib/firmware/avm-wasp/` is kept.
  Install the three packages again afterwards (step 7).
- **avm-wasp**: install the new packages with `apk add --allow-untrusted`,
  and copy a new `wasp-image.bin` to `/lib/firmware/avm-wasp/`, then
  `service avm-wasp restart`. From 0.4 or older: the installation moves the
  network to the VLAN layout of [How it works](#how-it-works); reboot the box
  once afterwards.

## Back to FRITZ!OS

AVM's recovery program for the 7490 (`FRITZ.Box_7490-<version>.recover.exe`,
Windows, from AVM's download server) writes FRITZ!OS over EVA. The SPI flash
is not touched by OpenWrt, so the box keeps its identity and calibration
data; the saved copies of step 5 are a reserve.

## Troubleshooting

| What | Where to look |
| --- | --- |
| state of the WASP and its access points | `wasp-push status` |
| what the service did | `logread -e avm-wasp` |
| the WASP's own kernel and system log | `wasp-push log` |
| `boot file missing` | `/lib/firmware/avm-wasp/netboot.fw` and `wasp-image.bin` |
| `the WASP booted but does not answer` | `ip -6 addr show br-lan.4094` must have `fe80::1`, and `bridge vlan show` must list `lan-wasp` with VLAN 5 and 4094 (PVID); else reboot |
| `5 GHz radio not set up: no 5 GHz radio on PCIe`, or the WASP stops answering | is an openDECTcell without the FPGA init running? See [known issues](#known-issues) |

The service asks the WASP every 30 s, boots it again after three missed
answers and pushes the settings again; a first boot that gets no answer is
repeated by itself.

## Known issues

- **DECT next to the WASP needs openDECTcell with the 7490 FPGA init.** On
  the 7490, openDECTcell loads an FPGA on the PCM bus. FRITZ!OS sends that
  FPGA a set of register commands right after loading it and keeps idle PCM
  frames running from then on. An FPGA left without them stops the WASP: it
  no longer answers, or it comes back without 5 GHz (`wasp-push log | grep
  ar724x` shows `PCIe link is down`). The init is in openDECTcell
  [PR #20](https://github.com/openDECTcell/opendectcell/pull/20) with
  kmod-lantiq-tdm-pcm
  [PR #2](https://github.com/openDECTcell/kmod-lantiq-tdm-pcm/pull/2); with
  both, DECT and 2.4/5 GHz run together on the test box, over box reboots
  and restarts of either service. avm-wasp starts after openDECTcell
  (START=96), so the WASP boots once the FPGA is set up. An openDECTcell
  without these changes has to stay disabled (`service opendectcell
  disable`, then reboot the box).
- A WASP boot sometimes gets no answer and is repeated by the service
  (seen after box boots and after restarts); the access points then come up
  three to six minutes later.
- With openDECTcell installed, one of two box boots logged an SPI timeout of
  the flash that holds the calibration data, while the WASP was booting; the
  DECT firmware upload failed on that boot, and the WASP service read the
  data on its next attempt.

## How it works

- `lan-wasp` (GSWIP port 5) is the link to the WASP. The WASP sends its
  management link untagged and its wifi clients on VLAN 5, as FRITZ!OS does.
  On the host `lan-wasp` is a port of `br-lan`, and `br-lan` filters VLANs,
  so the switch forwards between the wifi clients and the LAN ports itself,
  without the host's CPU:
  - VLAN 5 is the LAN: `lan1`-`lan4` untagged, `lan-wasp` tagged; the `lan`
    interface sits on `br-lan.5`.
  - VLAN 4094 is the management link: `lan-wasp` untagged and nothing else,
    so the switch keeps it apart from the LAN. Interface `waspmgmt` on
    `br-lan.4094`, IPv6 link-local only (host `fe80::1`, WASP `fe80::2`),
    firewall zone of its own.

  On the test box a 5 GHz client got about 230-240 Mbit/s down and
  250-320 Mbit/s up to the internet this way; bridged in software by the
  host it was about 90/65.

  The package sets this up and moves boxes over from the earlier layout
  (`lan-wasp.5` bridged in software). A `br-lan` that already filters VLANs
  without a VLAN 5 is left alone (logged): add `lan-wasp:t` to the LAN's
  VLAN and a VLAN 4094 with `lan-wasp:u*` by hand.
- The settings live on the host in `/etc/config/wasp`. The service
  `avm-wasp` boots the WASP, pushes the radio calibration data (read from the
  box's `urlader` partition) and a wireless config built from those settings
  to the WASP's rpcd, and pushes again on every change. On the 7490 the
  calibration data are found by the type of their factory record, whose order
  differs between units.
- 5 GHz: the QCA988x sits on PCIe root complex 0 of the WASP. The netboot
  firmware has already brought the link up; ath10k gets its calibration data
  (0x844 bytes from `urlader`, checked by length and checksum) as
  `cal-pci-0000:00:00.0.bin` and is bound to the radio again. Without valid
  data or without the radio only the 2.4 GHz access point comes up.
- Only where `lan-wasp` stays a standalone port (a bridge set up by hand
  without it): the GSWIP driver of Linux 6.12 gives such a port its own
  forwarding domain but does not point the port at it (GSWIP 2.0 and 2.1),
  and the switch then forwards frames between the WASP and the LAN ports
  past the host, with the wrong VLAN tagging (wifi clients got under
  1 Mbit/s). `kmod-avm-wasp` points the port at it when it boots the WASP
  (`switch port 5 isolated` in the kernel log).
- It asks the WASP for its state every 30 s, boots it again after three
  missed answers, and lights the `green:wlan` LED while an access point is up.
- LuCI: **Network > Wireless** shows the state, the settings per band (on/off,
  SSID, password, WPA2 / WPA2+WPA3 / WPA3, channel, width, transmit power;
  2.4 GHz also 802.11b/g/n, g/n or n only and 20/40 MHz, 5 GHz 20/40/80 MHz
  on channels 36-64 and 100-140) and the two boot files, with upload buttons.

### Boot files

The WASP needs two files in `/lib/firmware/avm-wasp/` (kept across a
sysupgrade):

- `netboot.fw`: AVM's network boot firmware for stage 1
  (`/lib/firmware/ath_tgt_fw1.fw` inside FRITZ!OS). It is **not part of this
  repository and is not shipped**; `tools/wasp-fw-extract.py` takes it from
  the FRITZ!OS image of your own box. Builds known to work are listed by
  SHA-256 in `host/files/usr/share/avm-wasp/firmware.sh`.
- `wasp-image.bin`: the OpenWrt image for the WASP, built from `wasp-image/`.

## Building

- Host packages: `tools/build.sh <sdk>` with the OpenWrt SDK for
  `lantiq/xrx200` (25.12) and the LuCI feed; it copies `kmod/`, `host/` and
  `luci/` into the SDK, builds them and puts the packages into `deploy/`.
- WASP image: `tools/build-wasp-image.sh` runs `wasp-image/build-in-pod.sh`
  in a Debian 13 container (OpenWrt 25.12, target `ath79/generic`, device
  `avm_fritzx490-wasp`); `tools/mk-k3s-build.py` does the same as a
  Kubernetes pod. The build pads the image to 212 modulo 1024 bytes, and
  `firmware.sh` on the box checks for that.
- Flash image: `tools/mk-wasp-sysupgrade.sh` (step 3), with
  `tools/eva-split.py`, `tools/build-dtb.sh` and `tools/eva-pack.sh`.

## Layout

| Path | What |
| --- | --- |
| `kmod/` | `kmod-avm-wasp`: the boot driver (sysfs `state`: start/stop) |
| `host/` | `avm-wasp`: service, push and watchdog, network setup, boot file handling |
| `luci/` | `luci-app-avm-wasp`: the LuCI page |
| `dts/` | device tree patch for the 7490 (WASP node, `lan-wasp` port) |
| `wasp-image/` | WASP image: OpenWrt patch, device tree, rootfs overlay, build script |
| `tools/` | build helpers, flash image, firmware extraction, EVA RAM boot, and `dbg/`: bare-metal and host diagnostics |
| `docs/` | notes, e.g. the settings the LuCI page offers |

## Credits and licence

The boot driver builds on the remoteproc `avm_wasp` driver by Andreas Böhler
and Daniel Kestrel; the WASP image support follows the Zappception OpenWrt
fork. `tools/sqfs_be.py` comes from openDECTcell (GPL-2.0-or-later). The
CAPsMAN mode uses capagent and the hostapd patches of
[openwrt-capsman-v2-client](https://github.com/DarkNikGr/openwrt-capsman-v2-client)
(MIT, see `LICENSES/MIT-openwrt-capsman-v2-client.txt`); the patches in
`wasp-image/patches/hostapd` are rebased onto OpenWrt 25.12's hostapd. AVM
firmware is not included. Hardware facts about the vendor firmware were
gathered in a separate clean-room process; no AVM code is included or copied
here.

GPL-2.0-only (`tools/sqfs_be.py`: GPL-2.0-or-later), see `COPYING`.
