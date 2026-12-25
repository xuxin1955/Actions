#!/usr/bin/env bash
set -u

OW="${1:-}"
if [ -z "$OW" ]; then
	for d in openwrt /mnt/openwrt .; do
		[ -f "$d/target/linux/generic/kernel-7.4" ] && OW="$d" && break
	done
fi
if [ -z "$OW" ] || [ ! -f "$OW/target/linux/generic/kernel-7.4" ]; then
	echo "::error::openwrt tree / kernel-7.4 not found" >&2
	exit 2
fi
OW=$(cd "$OW" && pwd) || exit 2

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd) || exit 2
SCRIPTS="${2:-$SCRIPT_DIR}"
if [ ! -d "$SCRIPTS/target/linux/msm89xx/patches-7.4" ]; then
	echo "::error::scripts/msm89xx patch dirs not found under $SCRIPTS" >&2
	exit 2
fi

KVF="$OW/target/linux/generic/kernel-7.4"
SUB=$(sed -n 's/^LINUX_VERSION-7\.4 *= *//p' "$KVF" | head -1)
SUB=${SUB#.}
case "$SUB" in '') SUB=0 ;; *[!0-9]*) echo "::error::cannot parse kernel sublevel from $KVF" >&2; exit 2;; esac
if [ "$SUB" = "0" ]; then
	HASH=$(sed -n 's/^LINUX_KERNEL_HASH-7\.4 *= *//p' "$KVF" | head -1)
else
	HASH=$(sed -n "s/^LINUX_KERNEL_HASH-7\.4\.$SUB *= *//p" "$KVF" | head -1)
fi
KNAME="linux-7.4.tar.xz"
if [ "$SUB" != "0" ]; then
	KVER="7.4.$SUB"
	KNAME="linux-$KVER.tar.xz"
else
	KVER="7.4"
fi

TARBALL="$OW/dl/$KNAME"
if [ ! -f "$TARBALL" ]; then
	echo "   dl/ cache miss for $KVER, downloading..."
	mkdir -p "$OW/dl"
	URL="https://cdn.kernel.org/pub/linux/kernel/v7.x/$KNAME"
	curl -fL --retry 3 --retry-delay 2 --connect-timeout 20 --max-time 560 -o "$TARBALL" "$URL" || {
		echo "::error::kernel tarball download failed" >&2; exit 2;
	}
fi
if [ -n "$HASH" ]; then
	actual=$(sha256sum "$TARBALL" | awk '{print $1}')
	if [ "$actual" != "$HASH" ]; then
		echo "::error::kernel hash mismatch on linux-$KVER: kernel-7.4 hash=$HASH actual=$actual" >&2
		echo "::error::auto-followed kernel hash does not match source, blocked" >&2
		exit 2
	fi
fi

WORK=$(mktemp -d) || exit 2
trap 'rm -rf "$WORK"' EXIT

MAX_OFFSET=5
ok=0; fuzz=0; fail=0

apply_group() {
	local tree="$1"; shift
	local p rel out rc maxoff
	for p in "$@"; do
		[ -f "$p" ] || continue
		rel="${p#"$SCRIPTS/"}"
		out=$(patch -p1 --batch --forward --no-backup-if-mismatch --fuzz=2 -d "$tree" -i "$p" 2>&1)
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
}

check_count() {
	local label="$1" expect="$2" got="$3"
	if [ "$got" -ne "$expect" ]; then
		echo "::error::$label: expected $expect patches, found $got"
		echo "::error::patch set out of sync, blocked"
		exit 2
	fi
}

echo "== kernel patch check: $KVER"

HACKS=$(ls "$SCRIPTS/target/linux/generic/hack-7.4"/*.patch 2>/dev/null | sort)
TP=$(ls "$SCRIPTS/target/linux/msm89xx/patches-7.4"/*.patch 2>/dev/null | sort)
TC=$(ls "$SCRIPTS/toolchain/kernel-headers/patches"/*.patch 2>/dev/null | sort)
ATH=$(ls "$SCRIPTS/package/kernel/mac80211/patches/ath"/*.patch 2>/dev/null | sort)
NH=$(printf '%s\n' "$HACKS" | grep -c .)
NTP=$(printf '%s\n' "$TP" | grep -c .)
NTC=$(printf '%s\n' "$TC" | grep -c .)
NATH=$(printf '%s\n' "$ATH" | grep -c .)
echo "== target/linux: $NH hack + $NTP patches; toolchain: $NTC; ath: $NATH"
check_count hack-7.4 2 "$NH"
K74_EXTRA=$(printf '%s\n' "$TP" | grep -cE '/100[0-4]-')
check_count patches-7.4 $((16 + K74_EXTRA)) "$NTP"
check_count toolchain 1 "$NTC"
check_count ath 13 "$NATH"
P99ZZ_OLD="$SCRIPTS/package/kernel/mac80211/patches/ath/99zz-wcn36xx-delete-old-bss-before-reconfig.patch"
if [ -f "$P99ZZ_OLD" ]; then
	echo "::error::stale 99zz-wcn36xx-delete-old-bss-before-reconfig.patch still present under $SCRIPTS/package/kernel/mac80211/patches/ath"
	echo "::error::that revision deletes the AP BSS on every beacon update (AP rate jump); replace it with 99zz-wcn36xx-sta-bss-slot-cleanup.patch, blocked"
	exit 2
fi
P99ZZ="$SCRIPTS/package/kernel/mac80211/patches/ath/99zz-wcn36xx-sta-bss-slot-cleanup.patch"
if [ ! -f "$P99ZZ" ]; then
	echo "::error::99zz-wcn36xx-sta-bss-slot-cleanup.patch missing under $SCRIPTS/package/kernel/mac80211/patches/ath"
	echo "::error::ath patch set out of sync (need 99zz STA-only BSS slot fix), blocked"
	exit 2
fi

mkdir -p "$WORK/t1"
tar -xf "$TARBALL" -C "$WORK/t1" || { echo "::error::extract failed" >&2; exit 2; }
T1=$(find "$WORK/t1" -mindepth 1 -maxdepth 1 -type d | head -1)
apply_group "$T1" $HACKS $TP

mkdir -p "$WORK/t2"
tar -xf "$TARBALL" -C "$WORK/t2" || { echo "::error::extract failed" >&2; exit 2; }
T2=$(find "$WORK/t2" -mindepth 1 -maxdepth 1 -type d | head -1)
apply_group "$T2" $TC

# prefer the mac80211 Makefile from the openwrt tree (tracks upstream);
# fall back to the local scripts copy if it exists
MAC80211_MK="$OW/package/kernel/mac80211/Makefile"
[ -f "$MAC80211_MK" ] || MAC80211_MK="$SCRIPTS/package/kernel/mac80211/Makefile"
BP_VER=$(sed -n 's/^PKG_SOURCE_VERSION *:= *//p' "$MAC80211_MK" 2>/dev/null | head -1)
BP_HASH=$(sed -n 's/^PKG_HASH *:= *//p' "$MAC80211_MK" 2>/dev/null | head -1)
case "$BP_VER" in ''|*[!0-9.]*) echo "::error::cannot parse backports version from mac80211 Makefile" >&2; exit 2;; esac
BP_TARBALL="$OW/dl/backports-$BP_VER.tar.zst"
if [ ! -f "$BP_TARBALL" ]; then
	echo "   dl/ cache miss for backports-$BP_VER, downloading..."
	mkdir -p "$OW/dl"
	BP_URL="https://github.com/openwrt/backports/releases/download/backports-v$BP_VER/backports-$BP_VER.tar.zst"
	curl -fL --retry 3 --retry-delay 2 --connect-timeout 20 --max-time 560 -o "$BP_TARBALL" "$BP_URL" || {
		echo "::error::backports tarball download failed" >&2; exit 2;
	}
fi
if [ -n "$BP_HASH" ]; then
	bp_actual=$(sha256sum "$BP_TARBALL" | awk '{print $1}')
	if [ "$bp_actual" != "$BP_HASH" ]; then
		echo "::error::backports hash mismatch: Makefile=$BP_HASH actual=$bp_actual" >&2
		exit 2
	fi
fi
command -v zstd >/dev/null 2>&1 || tar --zstd --version >/dev/null 2>&1 || {
	echo "::error::zstd required to extract backports tarball" >&2; exit 2;
}
mkdir -p "$WORK/t3"
tar --zstd -xf "$BP_TARBALL" -C "$WORK/t3" || { echo "::error::backports extract failed" >&2; exit 2; }
T3=$(find "$WORK/t3" -mindepth 1 -maxdepth 1 -type d | head -1)
echo "== package/kernel/mac80211 (backports-$BP_VER): $(echo "$ATH" | grep -c .) ath patches"
apply_group "$T3" $ATH

check_pkg_patch() {
	local mk="$1" verkey="$2" hashkey="$3" tname="$4" urlbase="$5" patchfile="$6" label="$7"
	local ver hsh tar f actual tree out rc maxoff
	[ -f "$mk" ] || { echo "  [FAIL] $label: Makefile missing: $mk" >&2; fail=$((fail+1)); return; }
	[ -f "$patchfile" ] || { echo "  [FAIL] $label: patch missing: $patchfile" >&2; fail=$((fail+1)); return; }
	ver=$(sed -n "s/^${verkey} *:= *//p" "$mk" | head -1)
	case "$ver" in ''|*[!0-9.]*) echo "  [FAIL] $label: cannot parse $verkey from $mk" >&2; fail=$((fail+1)); return;; esac
	hsh=$(sed -n "s/^${hashkey} *:= *//p" "$mk" | head -1)
	tar="$OW/dl/$tname"
	if [ ! -f "$tar" ]; then
		echo "   dl/ cache miss for $tname, downloading..."
		mkdir -p "$OW/dl"
		curl -fL --retry 3 --retry-delay 2 --connect-timeout 20 --max-time 560 -o "$tar" "$urlbase/$tname" || {
			echo "  [FAIL] $label: tarball download failed" >&2; fail=$((fail+1)); return;
		}
	fi
	if [ -n "$hsh" ]; then
		actual=$(sha256sum "$tar" | awk '{print $1}')
		if [ "$actual" != "$hsh" ]; then
			echo "  [FAIL] $label: hash mismatch: Makefile=$hsh actual=$actual" >&2
			fail=$((fail+1)); return
		fi
	fi
	mkdir -p "$WORK/$label"
	case "$tname" in
		*.tar.zst) tar --zstd -xf "$tar" -C "$WORK/$label" || { echo "  [FAIL] $label: extract failed" >&2; fail=$((fail+1)); return; };;
		*) tar -xf "$tar" -C "$WORK/$label" || { echo "  [FAIL] $label: extract failed" >&2; fail=$((fail+1)); return; };;
	esac
	tree=$(find "$WORK/$label" -mindepth 1 -maxdepth 1 -type d | head -1)
	out=$(patch -p1 --batch --forward --no-backup-if-mismatch --fuzz=2 -d "$tree" -i "$patchfile" 2>&1); rc=$?
	maxoff=$(printf '%s\n' "$out" | sed -n 's/.*offset \([0-9][0-9]*\) lines\?.*/\1/p' | sort -rn | head -1 | tr -d ' ')
	[ -z "$maxoff" ] && maxoff=0
	if [ $rc -eq 0 ] && [ "$maxoff" -le "$MAX_OFFSET" ] && ! printf '%s\n' "$out" | grep -qiE 'fuzz|offset'; then
		echo "  [OK]   $label: $(basename "$patchfile")"; ok=$((ok+1))
	elif [ $rc -eq 0 ] && [ "$maxoff" -le "$MAX_OFFSET" ]; then
		echo "  [FUZZ] $label: $(basename "$patchfile") (max offset $maxoff)"
		echo "::warning::$label patch applied with fuzz/offset"
		printf '%s\n' "$out" | grep -iE 'fuzz|offset' | sed 's/^/         /'
		fuzz=$((fuzz+1))
	elif [ $rc -eq 0 ] && [ "$maxoff" -gt "$MAX_OFFSET" ]; then
		echo "  [FAIL] $label: $(basename "$patchfile") (max offset $maxoff > $MAX_OFFSET)"
		echo "::error::$label patch applied with offset $maxoff (> $MAX_OFFSET), blocked"
		printf '%s\n' "$out" | grep -iE 'fuzz|offset' | sed 's/^/         /'
		fail=$((fail+1))
	else
		echo "  [FAIL] $label: $(basename "$patchfile")"
		echo "::error::$label patch failed, blocked"
		printf '%s\n' "$out" | grep -iE 'Hunk|FAILED|can.t find|malformed|Reversed' | head -12 | sed 's/^/         /'
		fail=$((fail+1))
	fi
}

echo "== package patches: bluez / pulseaudio"
BLUEZ_MK="$OW/feeds/packages/utils/bluez/Makefile"
PA_MK="$OW/feeds/packages/sound/pulseaudio/Makefile"

BV=$(sed -n 's/^PKG_VERSION *:= *//p' "$BLUEZ_MK" 2>/dev/null | head -1)
BLUEZ_TAR="bluez-$BV.tar.xz"
check_pkg_patch "$BLUEZ_MK" PKG_VERSION PKG_HASH "$BLUEZ_TAR" \
	"https://www.kernel.org/pub/linux/bluetooth" \
	"$SCRIPTS/patches/300-bluez-main-conf-secure-connections-off.patch" bluez

PV=$(sed -n 's/^PKG_VERSION *:= *//p' "$PA_MK" 2>/dev/null | head -1)
PD=$(sed -n 's/^PKG_SOURCE_DATE *:= *//p' "$PA_MK" 2>/dev/null | head -1)
PSV=$(sed -n 's/^PKG_SOURCE_VERSION *:= *//p' "$PA_MK" 2>/dev/null | head -1)
PABBR=$(printf '%.8s' "$PSV")
PA_TAR="pulseaudio-$PV-$PD-$PABBR.tar.zst"
check_pkg_patch "$PA_MK" PKG_VERSION PKG_MIRROR_HASH "$PA_TAR" \
	"https://sources.openwrt.org" \
	"$SCRIPTS/patches/005-pulseaudio-system-pa-auth-anonymous.patch" pulseaudio
check_pkg_patch "$PA_MK" PKG_VERSION PKG_MIRROR_HASH "$PA_TAR" \
	"https://sources.openwrt.org" \
	"$SCRIPTS/patches/007-pulseaudio-system-pa-disable-module-detect.patch" pulseaudio007


echo "== package patches: ovpn-dco (openvpn DCO)"
OVPN_MK="$OW/feeds/packages/kernel/ovpn-dco/Makefile"
OVV=$(sed -n 's/^PKG_VERSION *:= *//p' "$OVPN_MK" 2>/dev/null | head -1)
OVPN_TAR="ovpn-backports-$OVV.tar.gz"
check_pkg_patch "$OVPN_MK" PKG_VERSION PKG_HASH "$OVPN_TAR" \
	"https://build.openvpn.net/downloads/releases" \
	"$SCRIPTS/patches/004-ovpn-backports-module-version.patch" ovpn-dco

OVPN_MAIN=$(find "$WORK/ovpn-dco" -path '*/drivers/net/ovpn/main.c' 2>/dev/null | head -1)
if [ -n "$OVPN_MAIN" ]; then
	if grep -qF '#ifndef OVPN_MODULE_VERSION' "$OVPN_MAIN"; then
		echo "  [OK]   ovpn main.c: OVPN_MODULE_VERSION fallback landed"; ok=$((ok+1))
	else
		echo "  [FAIL] ovpn main.c: fallback not landed"
		echo "::error::004 ovpn patch not landed in main.c"
		fail=$((fail+1))
	fi
fi

echo "== package patches: aic8800 (in_irq fix + OEM USB IDs, linux-$KVER)"
AIC_MK="$OW/package/kernel/aic8800/Makefile"
AIC_PATCH="$SCRIPTS/patches/090-linux7-fix-in_irq.patch"
AIC_OEM_PATCH="$SCRIPTS/patches/092-aic8800-add-oem-usb-ids.patch"
AIC_OEM_INSTALLED="$OW/package/kernel/aic8800/patches/092-aic8800-add-oem-usb-ids.patch"
AIC_TARP=$(ls "$OW/dl"/aic8800-*.tar.zst 2>/dev/null | head -1)
if [ ! -f "$AIC_PATCH" ]; then
	echo "  [FAIL] 090-linux7-fix-in_irq.patch missing under $SCRIPTS/patches"
	echo "::error::aic8800 090 patch not found, 7.4 in_irq build will break"
	fail=$((fail+1))
elif [ ! -f "$AIC_OEM_PATCH" ]; then
	echo "  [FAIL] 092-aic8800-add-oem-usb-ids.patch missing under $SCRIPTS/patches"
	echo "::error::aic8800 092 patch not found, OEM USB IDs (2604/3625/2357/368b/a69c 88de) will be missing"
	fail=$((fail+1))
elif [ ! -f "$AIC_OEM_INSTALLED" ] || ! cmp -s "$AIC_OEM_PATCH" "$AIC_OEM_INSTALLED"; then
	echo "  [FAIL] 092 patch not installed into openwrt/package/kernel/aic8800/patches (or content differs)"
	echo "::error::diy-part2.sh did not copy 092-aic8800-add-oem-usb-ids.patch into aic8800/patches, OEM USB IDs will be missing from firmware"
	fail=$((fail+1))
elif [ -z "$AIC_TARP" ] || [ ! -f "$AIC_TARP" ]; then
	echo "  [FAIL] aic8800 source tarball not found in dl/"
	echo "::error::aic8800 tarball missing, cannot verify 090/092 patches"
	fail=$((fail+1))
else
	AIC_HASH=$(sed -n 's/^PKG_MIRROR_HASH *:= *//p' "$AIC_MK" 2>/dev/null | head -1)
	if [ -n "$AIC_HASH" ]; then
		aic_actual=$(sha256sum "$AIC_TARP" | awk '{print $1}')
		if [ "$aic_actual" != "$AIC_HASH" ]; then
			echo "  [FAIL] aic8800 tarball hash mismatch"
			echo "::error::aic8800 tarball hash mismatch: expected $AIC_HASH got $aic_actual"
			fail=$((fail+1))
		fi
	fi
	mkdir -p "$WORK/aic8800"
	tar --zstd -xf "$AIC_TARP" -C "$WORK/aic8800" || { echo "::error::aic8800 tarball extract failed" >&2; fail=$((fail+1)); }
	AIC_TREE=$(find "$WORK/aic8800" -mindepth 1 -maxdepth 1 -type d | head -1)
	AIC_BASE=$(ls "$OW/package/kernel/aic8800/patches"/0*.patch 2>/dev/null | grep -vE '090-linux7-fix-in_irq\.patch|092-aic8800-add-oem-usb-ids\.patch' | sort)
	apply_group "$AIC_TREE" $AIC_BASE
	apply_group "$AIC_TREE" "$AIC_PATCH"
	apply_group "$AIC_TREE" "$AIC_OEM_PATCH"
	AIC_RX="$AIC_TREE/src/USB/driver_fw/drivers/aic8800/aic8800_fdrv/rwnx_rx.c"
	if [ -f "$AIC_RX" ]; then
		if grep -qF 'in_irq' "$AIC_RX"; then
			echo "  [FAIL] aic8800 rwnx_rx.c: in_irq still present after 090 patch"
			echo "::error::aic8800 090 patch did not remove in_irq, 7.4 build will break"
			fail=$((fail+1))
		else
			echo "  [OK]   aic8800 rwnx_rx.c: in_irq removed by 090 patch"; ok=$((ok+1))
		fi
	else
		echo "  [FAIL] aic8800 rwnx_rx.c not found in tarball"
		fail=$((fail+1))
	fi

	AIC_DIR="$AIC_TREE/src/USB/driver_fw/drivers"
	AIC_OEM_FAIL=0
	check_aic_oem() {
		local rel="$1" sym="$2"
		if [ ! -f "$AIC_DIR/$rel" ]; then
			echo "  [FAIL] aic8800 092 landing: missing file $rel"
			AIC_OEM_FAIL=$((AIC_OEM_FAIL+1))
		elif ! grep -qF -- "$sym" "$AIC_DIR/$rel" 2>/dev/null; then
			echo "  [FAIL] aic8800 092 landing: missing '$sym' in $rel"
			AIC_OEM_FAIL=$((AIC_OEM_FAIL+1))
		fi
	}
	check_aic_oem 'aic8800/aic8800_fdrv/aicwf_usb.c' 'USB_PRODUCT_ID_TENDA_TX1U_NANO'
	check_aic_oem 'aic8800/aic8800_fdrv/aicwf_usb.c' 'pid == USB_PRODUCT_ID_TENDA_TX1U_NANO'
	check_aic_oem 'aic8800/aic8800_fdrv/aicwf_usb.h' 'USB_VENDOR_ID_TENDA_V2'
	check_aic_oem 'aic8800/aic_load_fw/aicwf_usb.c' 'USE AIC8800D81 (368b:8d81)'
	check_aic_oem 'aic_btusb/aic_btusb.c' 'USB_PRODUCT_ID_TENDA_U11_PRO_V2'
	if grep -q '^CONFIG_USB_BT=y' "$AIC_DIR/aic8800/aic8800_fdrv/Makefile" 2>/dev/null; then
		:
	else
		echo "  [FAIL] aic8800_fdrv Makefile: CONFIG_USB_BT != y, OEM id_table entries are compiled out"
		echo "::error::aic8800_fdrv CONFIG_USB_BT!=y, 092 OEM id_table entries fall in #ifndef branch and are not built"
		AIC_OEM_FAIL=$((AIC_OEM_FAIL+1))
	fi
	if [ "$AIC_OEM_FAIL" -gt 0 ]; then
		echo "::error::aic8800 092 patch landing check failed ($AIC_OEM_FAIL), OEM USB IDs will not bind"
		fail=$((fail+1))
	else
		echo "  [OK]   aic8800 092 OEM USB IDs landed (fdrv / load_fw / btusb, CONFIG_USB_BT=y)"; ok=$((ok+1))
	fi
fi

echo "== sound Kconfig patch presence"
P0105="$SCRIPTS/target/linux/msm89xx/patches-7.4/0105-sound-core-add-prompt-to-snd-hwdep-and-compress.patch"
if [ ! -f "$P0105" ]; then
	echo "  [FAIL] 0105-sound-core-add-prompt-to-snd-hwdep-and-compress.patch missing"
	echo "::error::0105 sound Kconfig patch not found under $SCRIPTS, kmod-sound-core will hit snd-hwdep.ko is missing"
	fail=$((fail+1))
elif ! grep -q 'tristate "ALSA hwdep interface"' "$P0105"; then
	echo "  [FAIL] 0105 patch has no SND_HWDEP prompt hunk"
	echo "::error::0105 sound Kconfig patch malformed: SND_HWDEP prompt hunk absent"
	fail=$((fail+1))
elif ! grep -q 'tristate "ALSA compressed offload support"' "$P0105"; then
	echo "  [FAIL] 0105 patch has no SND_COMPRESS_OFFLOAD prompt hunk"
	echo "::error::0105 sound Kconfig patch malformed: SND_COMPRESS_OFFLOAD prompt hunk absent"
	fail=$((fail+1))
else
	echo "  [OK]   0105 both prompt hunks present, apply verified in target group above"
	ok=$((ok+1))
fi

echo "== OK=$ok FUZZ=$fuzz FAIL=$fail on linux-$KVER"
if [ "$fail" -gt 0 ]; then
	echo "::error::$fail kernel patch(es) failed on linux-$KVER, blocked" >&2
	exit 1
fi

check_landing() {
	local sym="$1" file="$2"
	if [ ! -f "$T1/$file" ]; then
		echo "::error::kernel patch landing check: missing file $file"
		return 1
	fi
	if ! grep -qF -- "$sym" "$T1/$file" 2>/dev/null; then
		echo "::error::kernel patch landing check: missing '$sym' in $file"
		return 1
	fi
	return 0
}

echo "== kernel patch landing check"
land_fail=0
check_landing 'atmsvc_msg' 'include/uapi/linux/atmsvc.h' || land_fail=$((land_fail+1))
check_landing 'wcn36xx_count_active_sessions' 'drivers/net/wireless/ath/wcn36xx/smd.c' || land_fail=$((land_fail+1))
check_landing 'wcn36xx_iface_combinations' 'drivers/net/wireless/ath/wcn36xx/main.c' || land_fail=$((land_fail+1))
check_landing '__uint128_t' 'arch/arm64/include/uapi/asm/ptrace.h' || land_fail=$((land_fail+1))
check_landing 'qcom_memshare' 'drivers/soc/qcom/Makefile' || land_fail=$((land_fail+1))
check_landing 'MEMSHARE' 'drivers/soc/qcom/Kconfig' || land_fail=$((land_fail+1))
check_landing 'static inline char *strncpy' 'include/linux/string.h' || land_fail=$((land_fail+1))
for f in include/uapi/linux/atmsvc.h include/uapi/linux/atm_eni.h include/dt-bindings/soc/qcom,memshare.h drivers/soc/qcom/memshare.c; do
	if [ ! -f "$T1/$f" ]; then
		echo "::error::kernel patch landing check: missing new file $f"
		land_fail=$((land_fail+1))
	fi
done
if [ "$land_fail" -gt 0 ]; then
	echo "::error::$land_fail kernel patch landing check(s) failed on linux-$KVER. 补丁逻辑未完整落地，已阻断编译。"
	exit 1
fi

check_ath_landing() {
	local sym="$1" file="$2" label="$3"
	if [ ! -f "$T3/$file" ]; then
		echo "::error::$label landing check: missing file $file"
		return 1
	fi
	if ! grep -qF -- "$sym" "$T3/$file" 2>/dev/null; then
		echo "::error::$label landing check: missing '$sym' in $file"
		return 1
	fi
	return 0
}

echo "== wcn36xx ath patch landing check"
ath_land_fail=0
check_ath_landing 'scan_timeout_work'   'drivers/net/wireless/ath/wcn36xx/main.c' '97-scan-timeout'      || ath_land_fail=$((ath_land_fail+1))
check_ath_landing '!wcn->scan_req'      'drivers/net/wireless/ath/wcn36xx/smd.c'  '98-drop-scan-ind'     || ath_land_fail=$((ath_land_fail+1))
check_ath_landing 'DELETE_BSS_TRIES'      'drivers/net/wireless/ath/wcn36xx/smd.c'  '99-retry-delete-bss'      || ath_land_fail=$((ath_land_fail+1))
check_ath_landing 'DEL_STA_SELF_TRIES'    'drivers/net/wireless/ath/wcn36xx/smd.c'  '99-retry-del-sta-self'    || ath_land_fail=$((ath_land_fail+1))
check_ath_landing 'RMV_STAKEY_TRIES'      'drivers/net/wireless/ath/wcn36xx/smd.c'  '99-retry-remove-stakey'   || ath_land_fail=$((ath_land_fail+1))
check_ath_landing 'flushing stale scan'   'net/wireless/core.c'                     '100-flush-stale-scan'     || ath_land_fail=$((ath_land_fail+1))
check_ath_landing 'dpu_ne = 1'         'drivers/net/wireless/ath/wcn36xx/txrx.c' '101-ampdu-latch'      || ath_land_fail=$((ath_land_fail+1))
check_ath_landing 'ieee80211_has_protected' 'drivers/net/wireless/ath/wcn36xx/txrx.c' '102-rx-decryption-flags' || ath_land_fail=$((ath_land_fail+1))
check_ath_landing 'fw_dead'          'drivers/net/wireless/ath/wcn36xx/smd.c'   '99z-dead-fw-remove'   || ath_land_fail=$((ath_land_fail+1))
check_ath_landing 'A STA that re-associates without an'                  'drivers/net/wireless/ath/wcn36xx/main.c' '99zz-sta-rejoin'   || ath_land_fail=$((ath_land_fail+1))
check_ath_landing 'Only clean up on the STA'                             'drivers/net/wireless/ath/wcn36xx/main.c' '99zz-sta-guard'    || ath_land_fail=$((ath_land_fail+1))
check_ath_landing 'Release the firmware BSS slot before removing the interface' 'drivers/net/wireless/ath/wcn36xx/main.c' '99zz-remove-vif' || ath_land_fail=$((ath_land_fail+1))
ATH_MAIN_C="$T3/drivers/net/wireless/ath/wcn36xx/main.c"
DEL_BSS_CALLS=$(grep -c 'wcn36xx_smd_delete_bss(wcn, vif);' "$ATH_MAIN_C" 2>/dev/null || true)
[ -z "$DEL_BSS_CALLS" ] && DEL_BSS_CALLS=0
if [ "$DEL_BSS_CALLS" -eq 4 ]; then
	echo "  [OK]   99zz-sta-bss-slot: main.c delete_bss call sites = 4 (2 original + STA rejoin + remove_interface)"
else
	echo "::error::99zz-sta-bss-slot landing check: expected exactly 4 delete_bss call sites in main.c, got $DEL_BSS_CALLS"
	ath_land_fail=$((ath_land_fail+1))
fi
if grep -A10 'if (bss_conf->enable_beacon) {' "$ATH_MAIN_C" 2>/dev/null | grep -q 'wcn36xx_smd_delete_bss'; then
	echo "::error::99zz safety check: delete_bss found in AP enable_beacon path (must never happen)"
	ath_land_fail=$((ath_land_fail+1))
else
	echo "  [OK]   99zz safety: no delete_bss in AP enable_beacon path"
fi
if ls "$SCRIPTS/target/linux/msm89xx/patches-7.4"/100[0-4]-*.patch >/dev/null 2>&1; then
	check_landing 'scan_timeout_work'   'drivers/net/wireless/ath/wcn36xx/main.c' || ath_land_fail=$((ath_land_fail+1))
	check_landing '!wcn->scan_req'      'drivers/net/wireless/ath/wcn36xx/smd.c'  || ath_land_fail=$((ath_land_fail+1))
	check_landing 'DELETE_BSS_TRIES'    'drivers/net/wireless/ath/wcn36xx/smd.c'  || ath_land_fail=$((ath_land_fail+1))
	check_landing 'flushing stale scan' 'net/wireless/core.c'                     || ath_land_fail=$((ath_land_fail+1))
	check_landing 'dpu_ne = 1'         'drivers/net/wireless/ath/wcn36xx/txrx.c' || ath_land_fail=$((ath_land_fail+1))
fi
if [ "$ath_land_fail" -gt 0 ]; then
	echo "::error::$ath_land_fail wcn36xx patch landing check(s) failed, blocked"
	exit 1
fi
echo "== wcn36xx ath landing check OK"

echo "== landing check OK"

echo "== country CN landing check"
CN_UC="$OW/package/network/config/wifi-scripts/files/lib/wifi/mac80211.uc"
CN_SH="$OW/package/network/config/wifi-scripts/files-ucode/lib/netifd/wireless/mac80211.sh"
CN_FAIL=0
CN_UC_N=$(grep -cF "set \${s}.country='CN'" "$CN_UC" 2>/dev/null || echo 0)
CN_SH_N=$(grep -cF "config.country_code = 'CN'" "$CN_SH" 2>/dev/null || echo 0)
if [ "$CN_UC_N" -eq 1 ]; then
	echo "  [OK]   mac80211.uc: country CN landed once"
elif [ "$CN_UC_N" -eq 0 ]; then
	echo "  [FAIL] mac80211.uc: country CN not landed"
	echo "::error::country CN not landed in mac80211.uc; diy-part2.sh sed target drifted on current master"
	CN_FAIL=$((CN_FAIL+1))
else
	echo "  [FAIL] mac80211.uc: country CN landed $CN_UC_N times (expected 1)"
	echo "::error::country CN duplicated $CN_UC_N times in mac80211.uc, check upstream drift"
	CN_FAIL=$((CN_FAIL+1))
fi
if [ "$CN_SH_N" -eq 1 ]; then
	echo "  [OK]   mac80211.sh: country_code CN landed once"
elif [ "$CN_SH_N" -eq 0 ]; then
	echo "  [FAIL] mac80211.sh: country_code CN not landed"
	echo "::error::country CN not landed in mac80211.sh; diy-part2.sh target drifted on current master"
	CN_FAIL=$((CN_FAIL+1))
else
	echo "  [FAIL] mac80211.sh: country_code CN landed $CN_SH_N times (expected 1)"
	echo "::error::country CN duplicated $CN_SH_N times in mac80211.sh, check upstream drift"
	CN_FAIL=$((CN_FAIL+1))
fi
if [ "$CN_FAIL" -gt 0 ]; then
	echo "::error::$CN_FAIL country CN landing check(s) failed, blocked"
	exit 1
fi
echo "== country CN landing check OK"
exit 0
