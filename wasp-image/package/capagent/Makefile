# SPDX-License-Identifier: GPL-2.0-only
# capagent: CAP of a MikroTik RouterOS 7 CAPsMAN ("WiFi manager"), from
# https://github.com/DarkNikGr/openwrt-capsman-v2-client (MIT), built against
# the image's mbedTLS. Needs the external-RSN hostapd patches in
# wasp-image/patches/hostapd/ and libmbedtls with AES-CCM (CONFIG_MBEDTLS_CCM_C,
# set in wasp-image/config.seed).

include $(TOPDIR)/rules.mk

PKG_NAME:=capagent
PKG_SOURCE_PROTO:=git
PKG_SOURCE_URL:=https://github.com/DarkNikGr/openwrt-capsman-v2-client.git
PKG_SOURCE_DATE:=2026-12-12
PKG_SOURCE_VERSION:=ff84712a9dbd59753bf9e26b52387d2ec38aee12
PKG_MIRROR_HASH:=skip
PKG_RELEASE:=1

PKG_LICENSE:=MIT
PKG_LICENSE_FILES:=LICENSE

include $(INCLUDE_DIR)/package.mk

define Package/capagent
  SECTION:=net
  CATEGORY:=Network
  TITLE:=CAP for a RouterOS CAPsMAN (WiFi manager)
  DEPENDS:=+libmbedtls +iw
  URL:=https://github.com/DarkNikGr/openwrt-capsman-v2-client
endef

define Package/capagent/description
 Joins a RouterOS 7 CAPsMAN as a CAP. The manager provisions SSID, security
 and channel and is the RSN authenticator; hostapd (patched for
 external_rsn_auth) relays the EAPOL exchange and holds no key.
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CPPFLAGS) $(TARGET_CFLAGS) -Wall \
		-I$(PKG_BUILD_DIR)/native/src \
		-DCAPAGENT_VERSION=\"0.7.2-$(PKG_SOURCE_VERSION)\" \
		-o $(PKG_BUILD_DIR)/capagent \
		$(PKG_BUILD_DIR)/native/capagent.c $(PKG_BUILD_DIR)/native/src/extmux.c \
		$(TARGET_LDFLAGS) -lmbedtls -lmbedx509 -lmbedcrypto
endef

define Package/capagent/install
	$(INSTALL_DIR) $(1)/usr/sbin $(1)/etc/init.d
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/capagent $(1)/usr/sbin/capagent
	$(INSTALL_BIN) ./files/capagent.init $(1)/etc/init.d/capagent
endef

$(eval $(call BuildPackage,capagent))
