include $(TOPDIR)/rules.mk

PKG_NAME:=luci-theme-mwrt
PKG_VERSION:=1.0.0
PKG_RELEASE:=1
PKG_LICENSE:=Apache-2.0
PKGARCH:=all

include $(INCLUDE_DIR)/package.mk

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Package/luci-theme-mwrt
  SECTION:=luci
  CATEGORY:=LuCI
  TITLE:=luci-theme-mwrt for LuCI
  DEPENDS:=+luci-base +rpcd-mod-ucode +ucode-mod-fs +ucode-mod-uci +uclient-fetch +jsonfilter
endef

define Build/Compile
endef

define Package/luci-theme-mwrt/install
	$(CP) ./root/. $(1)/
	chmod 0755 $(1)/etc/uci-defaults/99_luci-theme-mwrt
endef

$(eval $(call BuildPackage,luci-theme-mwrt))
