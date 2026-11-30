#!/bin/bash

# Modify default IP
sed -i 's/192.168.1.1/192.168.10.1/g' package/base-files/files/bin/config_generate

# turboacc
curl -sSL https://raw.githubusercontent.com/mufeng05/turboacc/main/add_turboacc.sh -o add_turboacc.sh && bash add_turboacc.sh

# QModem
echo "src-git qmodem https://github.com/FUjr/QModem.git;main" >> "$GITHUB_WORKSPACE/openwrt/feeds.conf.default"

# hlk7621 dts
# mkdir -p target/linux/ramips/dts/
# cp -f "$GITHUB_WORKSPACE/scripts/mt7621/mt7621_hilink_hlk-7621a-evb.dts" "target/linux/ramips/dts/mt7621_hilink_hlk-7621a-evb.dts"

# hlk7621 dts
# mkdir -p target/linux/ramips/dts/
# cp -f "$GITHUB_WORKSPACE/scripts/mt7621/mt7621_hilink_hlk-7621a.dts" "target/linux/ramips/dts/mt7621_hilink_hlk-7621a.dts"

