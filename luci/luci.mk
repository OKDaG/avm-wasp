# SPDX-License-Identifier: GPL-2.0-only
#
# In the LuCI repository an application's Makefile includes ../../luci.mk,
# the LuCI feed's own build rules; here that line reaches this file, which
# hands over to the LuCI feed of the SDK (./scripts/feeds update luci).
include $(TOPDIR)/feeds/luci/luci.mk
