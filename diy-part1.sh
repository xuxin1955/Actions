#!/bin/bash

# msm8916
cp -rf "$GITHUB_WORKSPACE/scripts/msm89xx/target/." target/
cp -rf "$GITHUB_WORKSPACE/scripts/msm89xx/package/." package/
cp -rf "$GITHUB_WORKSPACE/scripts/msm89xx/toolchain/." toolchain/
cp -rf "$GITHUB_WORKSPACE/scripts/msm89xx/feeds.conf.default" feeds.conf.default

# harbor-file
git clone --depth 1 https://github.com/destan19/luci-app-harbor-file.git package/luci-app-harbor-file

# istore
echo 'src-git istore https://github.com/linkease/istore;main' >> feeds.conf.default

# kenzo
# echo 'src-git kenzo https://github.com/kenzok8/openwrt-packages' >> feeds.conf.default

# small
# echo 'src-git small https://github.com/kenzok8/small' >> feeds.conf.default

# kernel-7.4
(
set -u
IDX=https://cdn.kernel.org/pub/linux/kernel/v7.x/
KVF=target/linux/generic/kernel-7.4
DEF_SUB=0
DEF_HASH=59e4a4492710120c2bbbb4308a230137d40e5c3addfda656ef443153f02c5db6
SUB=$DEF_SUB
HASH=$DEF_HASH
LATEST=0
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
echo "===== 上游 v7.x 现有内核包 ====="
if curl -fsS --max-time 60 "$IDX" -o "$W/i" && curl -fsS --max-time 60 "${IDX}sha256sums.asc" -o "$W/s"; then
  grep -oE 'linux-7\.[0-9]+(\.[0-9]+)?\.tar\.xz' "$W/i" | sort -V | uniq
  N=$(grep -oE 'linux-7\.4\.[0-9]+\.tar\.xz' "$W/i" | sed -E 's/^linux-7\.4\.//; s/\.tar\.xz$//' | sort -n | tail -1)
  case "$N" in ''|*[!0-9]*) N=0 ;; esac
  if [ "$N" -eq 0 ]; then
    F=linux-7.4.tar.xz
  else
    F=linux-7.4.$N.tar.xz
  fi
  if [ "$N" -ge "$DEF_SUB" ]; then
    H=$(awk -v f="$F" '$2==f{print $1}' "$W/s")
    if printf '%s' "$H" | grep -qE '^[0-9a-f]{64}$'; then
      SUB=$N
      HASH=$H
      LATEST=1
    fi
  fi
else
  echo "(CDN index or sha256sums.asc unavailable)"
fi
if [ "$SUB" -eq 0 ]; then
  # kernel.org 基础版为 linux-7.4.tar.xz，OpenWrt 要求 LINUX_VERSION-7.4 留空
  printf 'LINUX_VERSION-7.4 = \nLINUX_KERNEL_HASH-7.4 = %s\n' "$HASH" > "$KVF"
  VER=7.4
else
  printf 'LINUX_VERSION-7.4 = .%s\nLINUX_KERNEL_HASH-7.4.%s = %s\n' "$SUB" "$SUB" "$HASH" > "$KVF"
  VER=7.4.$SUB
fi
if [ "$LATEST" = 1 ]; then
  echo "kernel-7.4 -> $VER (auto latest)"
else
  echo "::warning::kernel-7.4 -> $VER (fallback: CDN unreachable or hash missing)"
fi
cat "$KVF"
)
