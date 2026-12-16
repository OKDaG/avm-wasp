# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

LUCI_TITLE:=Wireless settings for the WASP of AVM FRITZ!Box boards
LUCI_DESCRIPTION:=Network > Wireless: the access point on the WASP (the \
	wifi SoC of the FRITZ!Box 3490/5490/7490), its state, and the two \
	files it boots from.
LUCI_DEPENDS:=+luci-base +avm-wasp
LUCI_PKGARCH:=all

PKG_LICENSE:=GPL-2.0-only

include ../../luci.mk

# call BuildPackage - OpenWrt buildroot signature
