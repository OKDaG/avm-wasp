# SPDX-License-Identifier: GPL-2.0-only
#
# OpenWrt package for the AVM WASP boot driver (wifi SoC of the
# FRITZ!Box 3490/5490/7490). Build it out of tree with the SDK
# (tools/build.sh) or drop this directory into a feed.
#
include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=avm-wasp
PKG_VERSION:=0.1
PKG_RELEASE:=2
PKG_LICENSE:=GPL-2.0-only
PKG_BUILD_DIR:=$(KERNEL_BUILD_DIR)/$(PKG_NAME)-$(PKG_VERSION)

AVM_WASP_SRC:=$(abspath $(CURDIR)/src)

include $(INCLUDE_DIR)/package.mk

define KernelPackage/avm-wasp
  SUBMENU:=Other modules
  TITLE:=AVM WASP (wifi SoC) boot driver
  DEPENDS:=@TARGET_lantiq_xrx200
  FILES:=$(PKG_BUILD_DIR)/avm_wasp.ko
  AUTOLOAD:=$(call AutoLoad,50,avm_wasp)
endef

define KernelPackage/avm-wasp/description
  Boots the memory-only WASP SoC that carries the wifi radios of some
  AVM FRITZ!Box boards: network boot firmware over MDIO, then a Linux
  image over the GSWIP link. Needs a device tree node and is started
  through its sysfs "state" attribute.
endef

define Build/Prepare
	$(INSTALL_DIR) $(PKG_BUILD_DIR)
	$(CP) $(AVM_WASP_SRC)/*.c $(AVM_WASP_SRC)/Makefile $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)" EXTRA_CFLAGS="-Wall" modules
endef

$(eval $(call KernelPackage,avm-wasp))
