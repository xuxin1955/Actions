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

# kernel-7.3
(
set -u
IDX=https://cdn.kernel.org/pub/linux/kernel/v7.x/
KVF=target/linux/generic/kernel-7.3
DEF_SUB=10
DEF_HASH=42d0e97a7573f377b98f372b69a71c4e7551c9694937917134f076d4961030a1
SUB=$DEF_SUB
HASH=$DEF_HASH
LATEST=0
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
echo "===== 上游 v7.x 现有内核包 ====="
if curl -fsS --max-time 60 "$IDX" -o "$W/i" && curl -fsS --max-time 60 "${IDX}sha256sums.asc" -o "$W/s"; then
  grep -oE 'linux-7\.[0-9]+(\.[0-9]+)?\.tar\.xz' "$W/i" | sort -V | uniq
  N=$(grep -oE 'linux-7\.3\.[0-9]+\.tar\.xz' "$W/i" | sed -E 's/^linux-7\.3\.//; s/\.tar\.xz$//' | sort -n | tail -1)
  case "$N" in ''|*[!0-9]*) N=$DEF_SUB ;; esac
  if [ "$N" -ge "$DEF_SUB" ]; then
    H=$(awk -v f="linux-7.3.$N.tar.xz" '$2==f{print $1}' "$W/s")
    if printf '%s' "$H" | grep -qE '^[0-9a-f]{64}$'; then
      SUB=$N
      HASH=$H
      LATEST=1
    fi
  fi
else
  echo "(CDN index or sha256sums.asc unavailable)"
fi
printf 'LINUX_VERSION-7.3 = .%s\nLINUX_KERNEL_HASH-7.3.%s = %s\n' "$SUB" "$SUB" "$HASH" > "$KVF"
if [ "$LATEST" = 1 ]; then
  echo "kernel-7.3 -> 7.3.$SUB (auto latest)"
else
  echo "::warning::kernel-7.3 -> 7.3.$SUB (fallback: CDN unreachable or hash missing)"
fi
cat "$KVF"
)
