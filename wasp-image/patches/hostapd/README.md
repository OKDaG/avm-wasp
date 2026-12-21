# hostapd patches for the CAPsMAN CAP mode

From https://github.com/DarkNikGr/openwrt-capsman-v2-client (`patches/`,
commit ff84712a, MIT, see `LICENSES/MIT-openwrt-capsman-v2-client.txt`),
rebased from hostapd 2024-09-15 (OpenWrt 24.10) onto 2025-08-26 (OpenWrt
25.12). `build-in-pod.sh` copies them into
`package/network/services/hostapd/patches/`; they apply after OpenWrt's own.
The code is only built with `CONFIG_EXTERNAL_RSN_AUTH=y`, which
`build-in-pod.sh` adds to `hostapd-full.config`; the image therefore has
`wpad-mbedtls` instead of `wpad-basic-mbedtls` (upstream builds that one
too).

They add `external_rsn_auth`/`external_rsn_ie`: hostapd relays Auth,
AssocReq and EAPOL to capagent, the RouterOS manager is the authenticator,
and hostapd holds no key. Without these options hostapd behaves as before.

Changes against upstream:

- `999`, `9998`: the EAPOL RX hunk in `ieee802_1x_receive()` rebased (the
  `osen` check is gone from hostapd).
- `9999`, `9999a`: `bss->osen` dropped from the RSN check, for the same reason.
- `9999c`: `use_existing` only when `external_rsn_auth` is set, so that an
  access point run by netifd behaves as before.

Added here:

- `9999k`: a successful Open System/SAE Authentication frame from the
  manager (`EXT_AUTH_MGMT_TX`) creates and authenticates the STA entry, so
  the Association Request is not rejected as "before authentication".
  An FT station (Mobility Domain element in its Association Request) gets
  hostapd's AssocResp with the manager's MDE and an FTE (R1KH-ID = R0KH-ID
  = BSSID, as RouterOS 7.25.1 sends it); the manager's own AssocResp is
  dropped once hostapd accepted the station (own AID, no HT/VHT).
- `9999l`: `DISCONNECT` goes to the external process for every freed
  station; the old `WLAN_STA_ASSOC` check never fired because every leave
  path clears that flag first, so the manager kept stale stations.
