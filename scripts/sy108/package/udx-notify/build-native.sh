#!/bin/sh
# Compile the notification and automation daemon.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUT=${1:?output directory}
JSON_LIBRARY=${2:?OpenWrt libjson-c library or linker argument}
CC=${CC:-musl-gcc}
CFLAGS=${CFLAGS:--Os -Wall -Wextra -Werror}
JSON_INCLUDE=${JSON_INCLUDE:-/usr/include}
SOURCE=${UDX_NOTIFY_SOURCE:-$HERE/src/native}
mkdir -p "$OUT/.notify-objects"
OBJECTS=$OUT/.notify-objects
for name in common verify channels engine automation main; do
    "$CC" -I"$SOURCE" ${CPPFLAGS:-} $CFLAGS -std=c11 -I"$JSON_INCLUDE" -c "$SOURCE/$name.c" -o "$OBJECTS/$name.o"
done
"$CC" $CFLAGS $OBJECTS/common.o $OBJECTS/verify.o $OBJECTS/channels.o $OBJECTS/engine.o \
    $OBJECTS/automation.o $OBJECTS/main.o ${LDFLAGS:-} "$JSON_LIBRARY" \
    -luci -lubus -lubox -lblobmsg_json -lcrypto -o "$OUT/udx-notifyd"
