include $(TOPDIR)/rules.mk

PKG_NAME:=sy108-usbmode
PKG_VERSION:=1.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only
PKGARCH:=all

include $(INCLUDE_DIR)/package.mk

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Package/sy108-usbmode
  SECTION:=net
  CATEGORY:=Network
  TITLE:=SY108 USB host/device runtime role switch
  DEPENDS:=+luci-base +luci-app-udx +rpcd +busybox +ip-full
endef

define Package/sy108-usbmode/description
  Manual USB role switching between Host (USB NIC) and Device (USB gadget)
  via the kernel's sy108_role sysfs node, with a LuCI control page. No
  boot-time policy, no auto-detection, no auto-rollback. Requires a kernel
  whose dwc3 driver exposes /sys/devices/.../sy108_role; without it the
  scripts refuse to switch.
endef

define Build/Compile
endef

define Package/sy108-usbmode/install
	$(INSTALL_DIR) $(1)
	$(CP) ./files/. $(1)/
endef

$(eval $(call BuildPackage,sy108-usbmode))
