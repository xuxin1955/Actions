#!/bin/bash

# Modify default IP
sed -i 's/192.168.1.1/192.168.10.1/g' package/base-files/files/bin/config_generate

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

# 北大源
cp -r "$GITHUB_WORKSPACE/scripts/files-an7581" "$GITHUB_WORKSPACE/openwrt/files"
