include $(TOPDIR)/rules.mk

PKG_NAME:=luci-app-udx-home
PKG_VERSION:=1.0.0
PKG_RELEASE:=2
PKG_LICENSE:=Apache-2.0
PKGARCH:=all

include $(INCLUDE_DIR)/package.mk

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Package/luci-app-udx-home
  SECTION:=luci
  CATEGORY:=LuCI
  TITLE:=SY108 mwrt-style home overview page
  DEPENDS:=+luci-base +rpcd-mod-ucode +ucode-mod-fs +ucode-mod-uci +jsonfilter +curl
endef

define Build/Compile
endef

define Package/luci-app-udx-home/install
	$(CP) ./root/. $(1)/
	chmod 0755 $(1)/usr/libexec/udx-egress-probe \
		$(1)/usr/libexec/udx-netusage \
		$(1)/etc/init.d/udx-netusage \
		$(1)/etc/uci-defaults/96-udx-netusage-init \
		$(1)/www/cgi-bin/router3d-data
endef

$(eval $(call BuildPackage,luci-app-udx-home))
