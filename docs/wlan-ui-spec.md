# WLAN settings exposed in the UI (agreed 2026-12-16)

Per band (2.4 GHz and 5 GHz):

- WLAN on/off
- SSID
- Password
- Encryption: WPA2 (psk2+ccmp), WPA2/WPA3 mixed (sae-mixed), WPA3 (sae)
- Mode (if the stack allows): 2.4 GHz b/g/n, g/n, n only
- Channel: auto or fixed (5 GHz: 36-64 and 100-140, DE; from 52 on with DFS)
- Channel width: 20 / 40 MHz (5 GHz: 20 / 40 / 80 MHz)
- Transmit power

Fixed: country DE, radio hardware. No guest network.

Lantiq LED `green:wlan` is lit while at least one WASP AP interface is up.
