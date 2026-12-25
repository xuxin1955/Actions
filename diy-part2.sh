#!/bin/bash
#

# Modify default IP
sed -i 's/192.168.1.1/192.168.10.1/g' package/base-files/files/bin/config_generate

# luci-theme-argon
sed -i "s/option online_wallpaper 'none'/option online_wallpaper 'bing'/" feeds/luci/themes/luci-theme-argon/root/etc/config/argon
grep -q "option online_wallpaper 'bing'" feeds/luci/themes/luci-theme-argon/root/etc/config/argon || { echo "ERROR: argon wallpaper source not set to bing"; exit 1; }

# lan
sed -i '/option DirectInterface/d' package/network/services/dropbear/files/dropbear.config

# eth0
sed -i "s/ucidef_set_interface_lan 'eth0'/ucidef_set_interface_lan 'br-lan'/" package/base-files/files/etc/board.d/99-default_network

# HT40
sed -i 's/^\t\t\twidth = 20;/\t\t\twidth = band.max_width;/' package/network/config/wifi-scripts/files/lib/wifi/mac80211.uc

# country CN
sed -i "s/set \${s}\.country='\${country || ''}'/set \${s}.country='CN'/" package/network/config/wifi-scripts/files/lib/wifi/mac80211.uc
perl -0pi -e "s/(\tif \(config\.country_code\) \{)/\tconfig.country_code = 'CN';\n\$1/ unless /config\.country_code = 'CN';/" package/network/config/wifi-scripts/files-ucode/lib/netifd/wireless/mac80211.sh

# uhttpd
sed -i 's/^\(\s*option script_timeout\s*\)[0-9]*/\1300/' package/network/services/uhttpd/files/uhttpd.config
sed -i 's/^\(\s*option network_timeout\s*\)[0-9]*/\1120/' package/network/services/uhttpd/files/uhttpd.config

# 北大源
cp -r "$GITHUB_WORKSPACE/scripts/files-8916" "$GITHUB_WORKSPACE/openwrt/files"


# 压制 GCC 14 类型错误 / dtc 参数（独立补丁）
[ -f include/toplevel.mk ] || cd "$GITHUB_WORKSPACE/openwrt" || exit 1
patch -p1 --forward < "$GITHUB_WORKSPACE/scripts/msm89xx/patches/001-libnftnl-no-error-incompatible-pointer-types.patch" || {
	echo "::error::001-libnftnl-no-error-incompatible-pointer-types.patch failed to apply: upstream libnftnl Makefile has drifted; re-sync scripts/msm89xx/patches/001-libnftnl-no-error-incompatible-pointer-types.patch"
	exit 1
}

patch -p1 --forward < "$GITHUB_WORKSPACE/scripts/msm89xx/patches/002-image-mk-remove-graph-child-address.patch" || {
	echo "::error::002-image-mk-remove-graph-child-address.patch failed to apply: upstream image.mk has drifted; re-sync scripts/msm89xx/patches/002-image-mk-remove-graph-child-address.patch"
	exit 1
}

patch -p1 --forward < "$GITHUB_WORKSPACE/scripts/msm89xx/patches/003-pulseaudio-init-no-disallow-module-loading.patch" || {
	echo "::error::003-pulseaudio-init-no-disallow-module-loading.patch failed to apply: upstream pulseaudio.init has drifted; re-sync scripts/msm89xx/patches/003-pulseaudio-init-no-disallow-module-loading.patch"
	exit 1
}

patch -p1 --forward < "$GITHUB_WORKSPACE/scripts/msm89xx/patches/006-pulseaudio-tools-add-libpulse-depends.patch" || {
	echo "::error::006 pulseaudio-tools libpulse depends patch failed"
	exit 1
}

patch -p1 --forward < "$GITHUB_WORKSPACE/scripts/msm89xx/patches/008-mac80211-ath-add-wcn36xx-support.patch" || {
	echo "::error::008-mac80211-ath-add-wcn36xx-support.patch failed to apply: upstream mac80211 ath.mk has drifted; re-sync scripts/msm89xx/patches/008-mac80211-ath-add-wcn36xx-support.patch"
	exit 1
}

patch -p1 --forward < "$GITHUB_WORKSPACE/scripts/msm89xx/patches/009-mac80211-add-crypto-arc4-dependency.patch" || {
	echo "::error::009-mac80211-add-crypto-arc4-dependency.patch failed to apply: upstream mac80211 Makefile has drifted; re-sync scripts/msm89xx/patches/009-mac80211-add-crypto-arc4-dependency.patch"
	exit 1
}


cp "$GITHUB_WORKSPACE/scripts/msm89xx/patches/300-bluez-main-conf-secure-connections-off.patch" "$GITHUB_WORKSPACE/openwrt/feeds/packages/utils/bluez/patches/300-bluez-main-conf-secure-connections-off.patch"

cp "$GITHUB_WORKSPACE/scripts/msm89xx/patches/005-pulseaudio-system-pa-auth-anonymous.patch" "$GITHUB_WORKSPACE/openwrt/feeds/packages/sound/pulseaudio/patches/005-pulseaudio-system-pa-auth-anonymous.patch"

cp "$GITHUB_WORKSPACE/scripts/msm89xx/patches/007-pulseaudio-system-pa-disable-module-detect.patch" "$GITHUB_WORKSPACE/openwrt/feeds/packages/sound/pulseaudio/patches/007-pulseaudio-system-pa-disable-module-detect.patch"

cp "$GITHUB_WORKSPACE/scripts/msm89xx/patches/004-ovpn-backports-module-version.patch" "$GITHUB_WORKSPACE/openwrt/feeds/packages/kernel/ovpn-dco/patches/004-ovpn-backports-module-version.patch"

cp "$GITHUB_WORKSPACE/scripts/msm89xx/patches/090-linux7-fix-in_irq.patch" "$GITHUB_WORKSPACE/openwrt/package/kernel/aic8800/patches/090-linux7-fix-in_irq.patch"

cp "$GITHUB_WORKSPACE/scripts/msm89xx/patches/091-aic8800-fix-nl80211-key-type.patch" "$GITHUB_WORKSPACE/openwrt/package/kernel/aic8800/patches/091-aic8800-fix-nl80211-key-type.patch"

cp "$GITHUB_WORKSPACE/scripts/msm89xx/patches/092-aic8800-add-oem-usb-ids.patch" "$GITHUB_WORKSPACE/openwrt/package/kernel/aic8800/patches/092-aic8800-add-oem-usb-ids.patch"
