#!/bin/bash

# Modify default IP
sed -i 's/192.168.1.1/192.168.10.1/g' package/base-files/files/bin/config_generate

# luci-theme-argon
sed -i "s/option online_wallpaper 'none'/option online_wallpaper 'bing'/" feeds/luci/themes/luci-theme-argon/root/etc/config/argon
grep -q "option online_wallpaper 'bing'" feeds/luci/themes/luci-theme-argon/root/etc/config/argon || { echo "ERROR: argon wallpaper source not set to bing"; exit 1; }

# OpenClash
git clone --depth 1 https://github.com/vernesong/OpenClash.git package/luci-app-openclash

# harbor-file
git clone --depth 1 https://github.com/destan19/luci-app-harbor-file.git package/luci-app-harbor-file

# luci-app-airoha-npu
git clone https://github.com/luanmuc/luci-app-airoha-npu.git package/luci-app-airoha-npu

# QModem
echo "src-git qmodem https://github.com/FUjr/QModem.git;main" >> "$GITHUB_WORKSPACE/openwrt/feeds.conf.default"

# istore
echo 'src-git istore https://github.com/linkease/istore;main' >> feeds.conf.default

