include $(TOPDIR)/rules.mk

PKG_NAME:=udx-notify
PKG_VERSION:=1.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Package/udx-notify
  SECTION:=net
  CATEGORY:=Network
  TITLE:=SY108 notification center and automation scheduler
  DEPENDS:=+udx-cellular +ubus +uci +libjson-c +libopenssl +libuci +libubus +libubox +libblobmsg-json +curl
endef

define Package/udx-notify/conffiles
/etc/config/udx-notify
/etc/udx-notify/
endef

define Build/Compile
	CC="$(TARGET_CC)" CFLAGS="$(TARGET_CFLAGS)" \
	 CPPFLAGS="$(TARGET_CPPFLAGS)" LDFLAGS="$(TARGET_LDFLAGS)" \
	 JSON_INCLUDE="$(STAGING_DIR)/usr/include" \
	 sh $(CURDIR)/build-native.sh $(PKG_BUILD_DIR)/bin -ljson-c
endef

define Package/udx-notify/install
	$(INSTALL_DIR) $(1)
	$(CP) ./files/. $(1)/
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/bin/udx-notifyd $(1)/usr/sbin/
endef
$(eval $(call BuildPackage,udx-notify))
