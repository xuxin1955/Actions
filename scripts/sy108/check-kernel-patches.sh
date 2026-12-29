#!/usr/bin/env bash
set -u

OW="${1:-}"
if [ -z "$OW" ]; then
	for d in immortalwrt openwrt .; do
		[ -f "$d/target/linux/generic/kernel-7.4" ] && OW="$d" && break
	done
fi
if [ -z "$OW" ] || [ ! -f "$OW/target/linux/generic/kernel-7.4" ]; then
	echo "::error::openwrt tree / kernel-7.4 not found" >&2
	exit 2
fi
OW=$(cd "$OW" && pwd) || exit 2

KVF="$OW/target/linux/generic/kernel-7.4"
SUB=$(sed -n 's/^LINUX_VERSION-7\.4 *= *//p' "$KVF" | head -1)
SUB=${SUB#.}
case "$SUB" in '') SUB=0 ;; *[!0-9]*) echo "::error::cannot parse kernel sublevel from $KVF" >&2; exit 2;; esac
if [ "$SUB" = "0" ]; then
	HASH=$(sed -n 's/^LINUX_KERNEL_HASH-7\.4 *= *//p' "$KVF" | head -1)
	KNAME="linux-7.4.tar.xz"
	KVER="7.4"
else
	HASH=$(sed -n "s/^LINUX_KERNEL_HASH-7\.4\.$SUB *= *//p" "$KVF" | head -1)
	KNAME="linux-7.4.$SUB.tar.xz"
	KVER="7.4.$SUB"
fi
PATCH_DIR="$GITHUB_WORKSPACE/scripts/sy108/target/linux/sprd/patches-7.4"
[ -d "$PATCH_DIR" ] || PATCH_DIR="$OW/../scripts/sy108/target/linux/sprd/patches-7.4"
[ -d "$PATCH_DIR" ] || PATCH_DIR="$(dirname "$OW")/scripts/sy108/target/linux/sprd/patches-7.4"
if [ ! -d "$PATCH_DIR" ]; then
	echo "::error::patches-7.4 dir not found" >&2
	exit 2
fi

NPATCH=$(ls "$PATCH_DIR"/*.patch 2>/dev/null | wc -l | tr -d ' ')
EXPECT_PATCHES=9
echo "== kernel patch check: $KVER against $NPATCH patches"
if [ "$NPATCH" -ne "$EXPECT_PATCHES" ]; then
	echo "::error::expected $EXPECT_PATCHES kernel patches, found $NPATCH"
	exit 2
fi
NEW_PATCHES="0001-soc-sprd-orca-platform-peripherals-and-bindings.patch 0002-mtd-rawnand-sprd-orca.patch 0003-soc-sprd-udx710-sipc-sipa-cellular.patch 0004-soc-sprd-orca-clocks-dvfs-thermal.patch 0005-soc-sprd-sy108-peripherals-and-remoteproc.patch 0006-arm64-sy108-rtc-boot-state.patch 0007-usb-sprd-orca-typec-and-role-switch.patch 0008-sound-soc-sprd-udx710-voice.patch 0009-net-permit-ieee80211_ptr-without-cfg80211.patch"
for p in $NEW_PATCHES; do
	[ -f "$PATCH_DIR/$p" ] || { echo "::error::missing kernel patch: $p" >&2; exit 2; }
done

TARBALL="$OW/dl/$KNAME"
DL=0
if [ ! -f "$TARBALL" ]; then
	echo "   dl/ 未缓存 $KVER，临时下载..."
	mkdir -p "$OW/dl"
	URL="https://cdn.kernel.org/pub/linux/kernel/v7.x/$KNAME"
	curl -fL --retry 3 --retry-delay 2 --connect-timeout 20 --max-time 560 -o "$TARBALL" "$URL" || {
		echo "::error::kernel tarball download failed" >&2; exit 2;
	}
	DL=1
fi

if [ -n "$HASH" ]; then
	actual=$(sha256sum "$TARBALL" | awk '{print $1}')
	if [ "$actual" != "$HASH" ]; then
		echo "::error::kernel hash mismatch on linux-$KVER: kernel-7.4 hash=$HASH actual=$actual" >&2
		echo "::error::自动跟随写入的内核 hash 与实际源码不符，已阻断编译" >&2
		exit 2
	fi
fi

WORK=$(mktemp -d) || exit 2
trap 'rm -rf "$WORK"' EXIT
tar --no-delay-directory-restore -xf "$TARBALL" -C "$WORK" || {
	rm -rf "$WORK"; mkdir -p "$WORK"
	tar --no-delay-directory-restore -xf "$TARBALL" -C "$WORK" || { echo "::error::extract failed" >&2; exit 2; }
}
TREE="$WORK/${KNAME%.tar.xz}"
[ -d "$TREE" ] || TREE=$(find "$WORK" -mindepth 1 -maxdepth 1 -type d | head -1)

MAX_OFFSET=5
ok=0; fuzz=0; fail=0
for p in $(ls "$PATCH_DIR"/*.patch 2>/dev/null | sort); do
	rel=$(basename "$p")
	out=$(patch -p1 --batch --forward --no-backup-if-mismatch --fuzz=2 -d "$TREE" -i "$p" 2>&1)
	rc=$?
	maxoff=$(printf '%s\n' "$out" | sed -n 's/.*offset \([0-9][0-9]*\) lines\?.*/\1/p' | sort -rn | head -1 | tr -d ' ')
	[ -z "$maxoff" ] && maxoff=0
	if [ $rc -eq 0 ] && [ "$maxoff" -le "$MAX_OFFSET" ] && ! printf '%s\n' "$out" | grep -qiE 'fuzz|offset'; then
		echo "  [OK]   $rel"; ok=$((ok+1))
	elif [ $rc -eq 0 ] && [ "$maxoff" -le "$MAX_OFFSET" ]; then
		echo "  [FUZZ] $rel (max offset $maxoff)"
		echo "::warning::kernel patch applied with fuzz/offset: $rel"
		printf '%s\n' "$out" | grep -iE 'fuzz|offset' | sed 's/^/         /'
		fuzz=$((fuzz+1))
	elif [ $rc -eq 0 ] && [ "$maxoff" -gt "$MAX_OFFSET" ]; then
		echo "  [FAIL] $rel (max offset $maxoff > $MAX_OFFSET)"
		echo "::error::kernel patch $rel applied with offset $maxoff (> $MAX_OFFSET), likely wrong location: linux-$KVER"
		printf '%s\n' "$out" | grep -iE 'fuzz|offset' | sed 's/^/         /'
		fail=$((fail+1)); break
	else
		echo "  [FAIL] $rel"
		echo "::error::kernel patch failed on linux-$KVER: $rel"
		printf '%s\n' "$out" | grep -iE 'Hunk|FAILED|can.t find|malformed|Reversed' | head -12 | sed 's/^/         /'
		fail=$((fail+1)); break
	fi
done

echo "== OK=$ok FUZZ=$fuzz FAIL=$fail on linux-$KVER"
if [ "$fail" -gt 0 ]; then
	echo "::error::$fail kernel patch(es) failed on linux-$KVER. 自动跟随到的新版本与补丁不兼容，请回退内核版本或重同步补丁。"
	exit 1
fi

check_sym() {
	sym="$1"
	if grep -rqF -- "$sym" "$TREE" 2>/dev/null; then
		return 0
	fi
	echo "::error::kernel patch landing check: missing '$sym' in linux-$KVER tree"
	return 1
}

echo "== kernel patch landing check"
LAND_SYMS="sprd_orca_pins_info sprd_orca_attach_chip SIPA_ETH sprd_orca_clk_ids dwc3_pamu3_claim dwc3_pamu3_ep_owned rx_fifo_bytes udx_boot_policy sy108_poweroff_notify sc27xx-typec sy108_raw_uevent sprd_dma_poll_timer MCDT_DMA_EN_BIT udx710_voice SPRD_INBOX_RECV_TIMEOUT SIPC_AT_RINGS sy108_set_role dev_attr_sy108_role xhci_plat_is_orca"
land_fail=0
for sym in $LAND_SYMS; do
	check_sym "$sym" || land_fail=$((land_fail+1))
done
if ! grep -qF 'old = usb->mode == PHY_MODE_USB_HOST ?' "$TREE/drivers/phy/sprd/phy-sprd-orca-usb.c" 2>/dev/null; then
	echo "::error::kernel patch landing check: missing runtime role rollback in drivers/phy/sprd/phy-sprd-orca-usb.c"
	land_fail=$((land_fail+1))
fi
DTS_SRC="$GITHUB_WORKSPACE/scripts/sy108/target/linux/sprd/dts"
[ -d "$DTS_SRC" ] || DTS_SRC="$(dirname "$OW")/scripts/sy108/target/linux/sprd/dts"
for f in sc2730.dtsi udx710.dtsi udx710-sy108.dts udx710-sy108.dtsi \
         udx710-sy108-firmware.dtsi udx710-sy108-pinctrl.dtsi udx710-sy108-recovery.dts; do
	if [ ! -f "$DTS_SRC/$f" ]; then
		echo "::error::kernel DTS landing check: missing scripts/sy108/target/linux/sprd/dts/$f"
		land_fail=$((land_fail+1))
	fi
done
for sym in udx710-sy108 ap-ahb-bus sc27xx-typec; do
	if ! grep -rqF -- "$sym" "$DTS_SRC" 2>/dev/null; then
		echo "::error::kernel DTS landing check: missing '$sym' in scripts/sy108/target/linux/sprd/dts"
		land_fail=$((land_fail+1))
	fi
done
if ! grep -qF 'config CFG80211_HEADERS' "$TREE/net/wireless/Kconfig" 2>/dev/null || \
   ! grep -qF 'IS_ENABLED(CONFIG_CFG80211_HEADERS)' "$TREE/include/linux/netdevice.h" 2>/dev/null; then
	echo "::error::kernel patch landing check: CFG80211_HEADERS not found (0009-net-permit-ieee80211_ptr-without-cfg80211.patch)"
	land_fail=$((land_fail+1))
fi
if [ "$land_fail" -gt 0 ]; then
	echo "::error::$land_fail kernel patch landing check(s) failed on linux-$KVER. 补丁逻辑未完整落地，已阻断编译。"
	exit 1
fi
echo "== landing check OK"

MAC_PATCH_DIR="$GITHUB_WORKSPACE/scripts/sy108/package/kernel/mac80211/patches/subsys"
[ -d "$MAC_PATCH_DIR" ] || MAC_PATCH_DIR="$(dirname "$OW")/scripts/sy108/package/kernel/mac80211/patches/subsys"
if [ ! -d "$MAC_PATCH_DIR" ]; then
	echo "::error::mac80211 patch dir not found" >&2
	exit 2
fi
MAC_MK="$OW/package/kernel/mac80211/Makefile"
BPVER=$(sed -n 's/^PKG_SOURCE_VERSION:= *//p' "$MAC_MK" 2>/dev/null | head -1)
if [ -z "$BPVER" ]; then
	echo "::error::cannot parse PKG_SOURCE_VERSION from $MAC_MK for mac80211 patch check"
	exit 2
fi
P611="$MAC_PATCH_DIR/611-wifi-cfg80211-add-linux-hex-include.patch"
P900="$MAC_PATCH_DIR/900-mac80211-fix-hw-addr-list-count.patch"
for p in "$P611" "$P900"; do
	[ -f "$p" ] || { echo "::error::mac80211 patch not found: $(basename "$p")" >&2; exit 2; }
done
echo "== mac80211 patch check: backports-$BPVER"
MWORK=$(mktemp -d) || exit 2
curl -fL --retry 3 --connect-timeout 20 --max-time 300 -o "$MWORK/backports.tar.zst" \
	"https://github.com/openwrt/backports/releases/download/backports-v$BPVER/backports-$BPVER.tar.zst" || {
	echo "::error::backports source download failed"
	rm -rf "$MWORK"; exit 2
}
tar --zstd -xf "$MWORK/backports.tar.zst" -C "$MWORK" || { echo "::error::backports extract failed"; rm -rf "$MWORK"; exit 2; }
MTREE=$(find "$MWORK" -mindepth 1 -maxdepth 1 -type d | head -1)
for p in "$P611" "$P900"; do
	rel=$(basename "$p")
	out=$(patch -p1 --batch --forward --no-backup-if-mismatch --fuzz=0 --dry-run -d "$MTREE" -i "$p" 2>&1)
	rc=$?
	if [ $rc -eq 0 ] && ! printf '%s\n' "$out" | grep -qiE 'fuzz|offset'; then
		echo "  [OK]   $rel (mac80211)"
	elif [ $rc -eq 0 ]; then
		echo "  [FUZZ] $rel (mac80211)"
		echo "::warning::mac80211 patch applied with fuzz/offset: $rel"
		printf '%s\n' "$out" | grep -iE 'fuzz|offset' | sed 's/^/         /'
	else
		echo "  [FAIL] $rel (mac80211)"
		echo "::error::mac80211 patch failed: $rel"
		printf '%s\n' "$out" | grep -iE 'Hunk|FAILED|can.t find|malformed' | head -12 | sed 's/^/         /'
		rm -rf "$MWORK"; exit 1
	fi
done
rm -rf "$MWORK"

PROCD_MK="$OW/package/system/procd/Makefile"
PROCD_VER=$(sed -n 's/^PKG_SOURCE_VERSION:= *//p' "$PROCD_MK" 2>/dev/null | head -1)
P991="$GITHUB_WORKSPACE/scripts/sy108/package/system/procd/patches/991-jail-pidfile-status.patch"
[ -f "$P991" ] || P991="$(dirname "$OW")/scripts/sy108/package/system/procd/patches/991-jail-pidfile-status.patch"
if [ -z "$PROCD_VER" ]; then
	echo "::error::cannot parse PKG_SOURCE_VERSION from $PROCD_MK for procd patch check"
	exit 2
fi
if [ ! -f "$P991" ]; then
	echo "::error::procd patch not found: 991-jail-pidfile-status.patch"
	exit 2
fi
echo "== procd patch check: $PROCD_VER"
PWORK=$(mktemp -d) || exit 2
curl -fL --retry 3 --connect-timeout 20 --max-time 300 -o "$PWORK/procd.tar.gz" \
	"https://github.com/openwrt/procd/archive/$PROCD_VER.tar.gz" || {
	echo "::error::procd source download failed" >&2
	rm -rf "$PWORK"; exit 2
}
tar -xzf "$PWORK/procd.tar.gz" -C "$PWORK" || { echo "::error::procd extract failed" >&2; rm -rf "$PWORK"; exit 2; }
PTREE=$(find "$PWORK" -mindepth 1 -maxdepth 1 -type d | head -1)
pout=$(patch -p1 --batch --forward --no-backup-if-mismatch --fuzz=0 -d "$PTREE" -i "$P991" 2>&1)
prc=$?
if [ $prc -eq 0 ] && ! echo "$pout" | grep -qiE 'fuzz|offset'; then
	echo "  [OK]   991-jail-pidfile-status.patch (procd)"
elif [ $prc -eq 0 ]; then
	echo "  [FUZZ] 991-jail-pidfile-status.patch (procd)"
	echo "::warning::procd patch applied with fuzz/offset: 991-jail-pidfile-status.patch"
else
	echo "  [FAIL] 991-jail-pidfile-status.patch (procd)"
	echo "::error::procd patch failed: 991-jail-pidfile-status.patch"
	echo "$pout" | grep -iE 'Hunk|FAILED|can.t find|malformed' | head -12 | sed 's/^/         /'
	rm -rf "$PWORK"; exit 1
fi
rm -rf "$PWORK"
exit 0
