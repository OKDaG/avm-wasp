# SPDX-License-Identifier: GPL-2.0-only
#
# Host side of the WASP (wifi SoC of the FRITZ!Box 3490/5490/7490): boots
# it, pushes its settings from /etc/config/wasp and keeps it running. The
# two boot files are uploaded by the user (LuCI: Network > Wireless).
#
include $(TOPDIR)/rules.mk

PKG_NAME:=avm-wasp
PKG_VERSION:=0.2
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define Package/avm-wasp
  SECTION:=net
  CATEGORY:=Network
  TITLE:=Boot and set up the WASP wifi SoC of AVM FRITZ!Box boards
  DEPENDS:=@TARGET_lantiq_xrx200 +kmod-avm-wasp +uclient-fetch +jshn
  PKGARCH:=all
endef

define Package/avm-wasp/description
  Boots the WASP (the SoC with the wifi radios of the FRITZ!Box
  3490/5490/7490), pushes calibration data and the wireless settings of
  /etc/config/wasp to it over the management link, restarts it when it
  stops answering, and lights the WLAN LED while an access point is up.
endef

define Package/avm-wasp/conffiles
/etc/config/wasp
endef

define Build/Compile
endef

define Package/avm-wasp/install
	$(CP) ./files/* $(1)/
endef

$(eval $(call BuildPackage,avm-wasp))
