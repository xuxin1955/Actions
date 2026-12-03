#!/bin/sh

PART_NAME=firmware
REQUIRE_IMAGE_METADATA=1
RAMFS_COPY_DATA="/lib/functions.sh /lib/upgrade/common.sh /lib/upgrade/fwtool.sh /lib/upgrade/luci-add-conffiles.sh /lib/upgrade/platform.sh /lib/upgrade/tar.sh"

platform_check_image() {
    local fw_image="$1"
    local board_dir

    board_dir=$(tar tf "$fw_image" 2>/dev/null | grep -m 1 '^sysupgrade-.*/$')

    if [ -z "$board_dir" ]; then
        echo "Invalid syupgrade file: $fw_image"
        return 1
    fi

    board_dir=${board_dir%/}

    if ! tar tf "$fw_image" 2>/dev/null | grep -q "^${board_dir}/CONTROL$"; then
        echo "Invalid syupgrade file: missing CONTROL"
        return 1
    fi

    if ! tar tf "$fw_image" 2>/dev/null | grep -q "^${board_dir}/kernel$"; then
        echo "Invalid syupgrade file: missing kernel"
        return 1
    fi

    if ! tar tf "$fw_image" 2>/dev/null | grep -q "^${board_dir}/root$"; then
        echo "Invalid syupgrade file: missing root"
        return 1
    fi

    return 0
}

verify_write() {
    local src="$1" dev="$2" name="$3"
    local size full remain src_md5 dst_md5 src_tail dst_tail

    size=$(wc -c < "$src")
    full=$(( size / 4096 ))
    remain=$(( size % 4096 ))
    [ "$full" -gt 0 ] || { echo "sysupgrade: $name too small"; return 1; }

    src_md5=$(dd if="$src" bs=4096 count=$full 2>/dev/null | md5sum | awk '{print $1}')
    dd if="$src" of="$dev" bs=4096 conv=fsync 2>/dev/null || return 1
    sync
    dst_md5=$(dd if="$dev" bs=4096 count=$full 2>/dev/null | md5sum | awk '{print $1}')

    [ "$src_md5" = "$dst_md5" ] || {
        echo "sysupgrade: $name verify FAILED ($src_md5 != $dst_md5)"
        return 1
    }

    if [ "$remain" -gt 0 ]; then
        src_tail=$(dd if="$src" bs=4096 skip=$full count=1 2>/dev/null | dd bs=1 count=$remain 2>/dev/null | md5sum | awk '{print $1}')
        dst_tail=$(dd if="$dev" bs=4096 skip=$full count=1 2>/dev/null | dd bs=1 count=$remain 2>/dev/null | md5sum | awk '{print $1}')
        [ "$src_tail" = "$dst_tail" ] || {
            echo "sysupgrade: $name tail verify FAILED ($src_tail != $dst_tail)"
            return 1
        }
    fi

    echo "sysupgrade: $name verified ok ($size bytes)"
    return 0
}

abort_no_reboot() {
    echo "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!"
    echo "sysupgrade: WRITE FAILED - reboot aborted, power cycle manually"
    echo "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!"
    exit 1
}

platform_do_upgrade() {
    local tar_file="$1"
    local boot_part rootfs_part
    local keep_config=0
    local board_dir tmpdir overlay_dev

    [ -n "$UPGRADE_BACKUP" ] && [ -f "$UPGRADE_BACKUP" ] && keep_config=1

    board_dir=$(tar tf "$tar_file" 2>/dev/null | grep -m 1 '^sysupgrade-.*/$')
    board_dir=${board_dir%/}
    [ -n "$board_dir" ] || { echo "sysupgrade: cannot find board directory"; abort_no_reboot; }

    boot_part=$(find_mmc_part "boot")
    rootfs_part=$(find_mmc_part "rootfs")
    [ -n "$boot_part" ] || { echo "sysupgrade: cannot find 'boot' partition"; abort_no_reboot; }
    [ -n "$rootfs_part" ] || { echo "sysupgrade: cannot find 'rootfs' partition"; abort_no_reboot; }

    tmpdir=/tmp/sysupgrade-verify
    rm -rf "$tmpdir"
    mkdir -p "$tmpdir"

    tar -xOf "$tar_file" "${board_dir}/kernel" > "$tmpdir/kernel" 2>/dev/null || { echo "sysupgrade: extract kernel failed"; abort_no_reboot; }
    tar -xOf "$tar_file" "${board_dir}/root" > "$tmpdir/root" 2>/dev/null || { echo "sysupgrade: extract root failed"; abort_no_reboot; }

    echo "sysupgrade: writing kernel to $boot_part"
    verify_write "$tmpdir/kernel" "$boot_part" kernel || {
        echo "sysupgrade: kernel not written correctly"
        abort_no_reboot
    }

    echo "sysupgrade: writing rootfs to $rootfs_part"
    verify_write "$tmpdir/root" "$rootfs_part" rootfs || {
        echo "sysupgrade: rootfs not written correctly"
        abort_no_reboot
    }

    rm -rf "$tmpdir"
    sync

    if [ "$keep_config" -ne 1 ]; then
        echo "sysupgrade: not keeping config, wiping overlay"
        overlay_dev=$(find_mmc_part "rootfs_data")
        [ -z "$overlay_dev" ] && overlay_dev=/dev/mmcblk0p15
        if [ -b "$overlay_dev" ]; then
            dd if=/dev/zero of="$overlay_dev" bs=1M count=1 2>/dev/null
            sync
            echo "sysupgrade: overlay wiped"
        fi
    else
        echo "sysupgrade: keeping config, skip overlay wipe"
    fi

    echo "sysupgrade: all writes verified, flushing before reboot"
    sync
    sync
    sleep 5
}

platform_pre_upgrade() {
    mkdir -p /overlay/upper 2>/dev/null

    if [ -n "$UPGRADE_BACKUP" ] && [ -f "$UPGRADE_BACKUP" ]; then
        echo "pre_upgrade: keeping config+packages, skip upper wipe"
        cp -f "$UPGRADE_BACKUP" "/overlay/upper/$BACKUP_FILE" 2>/dev/null
    else
        echo "pre_upgrade: not keeping config, wiping upper"
        rm -fr /overlay/upper/* /overlay/upper/.* 2>/dev/null
    fi
}
